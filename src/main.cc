// Recovery: what a computer offers when its system doesn't start, or was asked to at the boot
// menu. It runs from a partition of its own. First an administrator of the installed system
// gives their password; then: an earlier version, FreeBSD-X put in again, the disk checked, a
// password set. This app asks and shows; the root helper behind service.h does it.
#include "flow.h"
#include "service.h"
#include "parts.h"
#include "shared/icons.h"
#include "shared/protocol.h"
#include "xkit/application.h"
#include <algorithm>
#include <chrono>

using namespace fbx::shared;
using namespace installer;
using recovery::Page;
using recovery::What;

namespace {

class App {
public:
    ~App() { wipe(password_); wipe(new_); wipe(again_); }
    App() = default;
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    W build() {
        title_ = std::make_shared<TextWidget>("", textSize(TextRole::LargeTitle));
        title_->setFontWeight(600);
        body_ = column({}, 12);
        auto scroll = std::make_shared<ScrollViewWidget>(body_);
        scroll->setFlexGrow(1.0f);
        back_ = button("Back", [this] { go(Page::Home); });
        next_ = button("Next", [] {}, true);
        inside_ = column({title_, scroll, row({back_, push(), next_})}, 16);
        inside_->setPadding(32);
        inside_->setFlexGrow(1.0f);
        show();
        return column({inside_}, 0);
    }

    void start(XBusClient& bus) {
        service_ = recovery::makeService(bus);
        XApplication::setTitle(tr("Recovery"));
        XApplication::setOnResize([this](int w, int) { fit(w); });
        int w = 0, h = 0;
        XApplication::windowSize(w, h);
        if (w > 0) fit(w);
        look();
        XApplication::setOnEscape([this] {                     // Back, where there's one
            if (!back_->isVisible() || back_->accessibilityLabel() != tr("Back") || !back_->onPressed()) return false;
            const auto back = back_->onPressed();              // (its own: the page made anew gives it another)
            back();
            return true;
        });
        XApplication::setOnFrame([this] { tick(); });
    }

private:
    using Clock = std::chrono::steady_clock;
    using State = recovery::Progress::State;

    void fit(int window_w) {
        const float side = std::max(0.0f, (static_cast<float>(window_w) - 760.0f) / 2.0f);
        inside_->setMargin(0, side, 0, side);
        XApplication::requestFrame();
    }
    void go(Page p) {
        page_ = p;
        wrong_say_.clear();
        if (p == Page::GoBack) env_.clear();
        if (p == Page::Erase) { sure_ = false; over_ = true; }
        if (p == Page::Password) { wipe(new_); wipe(again_); }
        show();
        XApplication::announce(title_->getText());
        if (p == Page::Reinstall) askOnline();
        if (p == Page::Copy) { asked_sticks_ = false; askSticks(); }
    }
    void show() {
        title_->setText(tr(recovery::titleOf(page_)));
        body_->clearChildren();
        wrong_ = say_ = nullptr;
        bar_ = nullptr;
        focus_ = nullptr;
        left("Back", [this] { go(page_ == Page::Erase ? Page::Reset : Page::Home); });
        back_->setVisibility(page_ == Page::GoBack || page_ == Page::Reinstall || page_ == Page::Password || page_ == Page::Copy || page_ == Page::Reset || page_ == Page::Erase);
        next_->setVisibility(true);
        switch (page_) {
        case Page::Unlock:    unlockPage(); break;
        case Page::Home:      homePage(); break;
        case Page::GoBack:    goBackPage(); break;
        case Page::Reinstall: reinstallPage(); break;
        case Page::Password:  passwordPage(); break;
        case Page::Copy:      copyPage(); break;
        case Page::Reset:     resetPage(); break;
        case Page::Erase:     erasePage(); break;
        case Page::Working:   workingPage(); break;
        }
        enable();
        XApplication::requestFrame();
    }
    // The button at the bottom right: what it's called and does.
    void left(const char* label, std::function<void()> on) {
        back_->setText(tr(label));
        back_->setAccessibilityLabel(tr(label));
        back_->setOnPressed(std::move(on));
    }
    void main(const char* label, std::function<void()> on) {
        next_->setText(tr(label));
        next_->setAccessibilityLabel(tr(label));
        next_->setOnPressed(std::move(on));
    }
    void enable() {
        bool ok = !waiting_;
        if (page_ == Page::Unlock && system_.found) ok = ok && !password_.empty() && (system_.locked || !system_.admins.empty());
        if (page_ == Page::GoBack) ok = ok && !env_.empty();
        if (page_ == Page::Reinstall) ok = ok && online_;
        if (page_ == Page::Erase) ok = ok && sure_;
        if (page_ == Page::Copy) ok = ok && !stick_.empty() && !details_.people.empty();
        if (page_ == Page::Password) ok = ok && !*recovery::passwordWrong(new_, again_);
        next_->setDisabled(!ok);
        XApplication::requestFrame();
    }
    void add(W w) { body_->addChild(std::move(w)); }
    void say(const std::string& s, bool faint = true) {
        for (const auto& line : wrapped(tr(s))) add(text(line, TextRole::Subtitle, faint));
    }
    void warn(const std::string& s) {
        wrong_ = text(tr(s), TextRole::Subtitle);
        wrong_->setColor(ThemeRole::Danger);
        add(wrong_);
    }
    std::shared_ptr<TextInputWidget> secret(const char* label, std::string& keep, std::function<void()> submit) {
        auto f = std::make_shared<TextInputWidget>(keep);
        f->setAccessibilityLabel(tr(label));
        f->setPasswordMode(true);
        f->setFixedSize(300, 36);
        boxed(*f);
        f->setOnChanged([this, &keep](const std::string& s) {
            keep = s;
            if (page_ == Page::Password && wrong_) wrong_->setText(tr(recovery::passwordWrong(new_, again_)));
            enable();
        });
        // (With something missing, on to the next field.)
        f->setOnSubmit([this, submit = std::move(submit)](const std::string& s) {
            if (next_->isDisabled() && !waiting_ && !s.empty()) XApplication::post([] { XApplication::moveFocus(true); });
            else XApplication::post(submit);
        });
        return f;
    }
    // Which person: by name, or a list to choose from when there are more.
    W people(const std::vector<recovery::Person>& all, int& which, const char* label) {
        which = std::clamp(which, 0, std::max(0, static_cast<int>(all.size()) - 1));
        if (all.size() == 1) return text(recovery::called(all[0]), TextRole::Subtitle);
        std::vector<std::string> names;
        for (const auto& p : all) names.push_back(p.full_name.empty() ? p.login : p.full_name + " (" + p.login + ")");
        auto d = std::make_shared<DropdownWidget>(names, which, [&which](int i) { which = i; });
        d->setAccessibilityLabel(tr(label));
        return d;
    }

    // ── Who's there ──────────────────────────────────────────────────────────
    void look() {
        waiting_ = true;
        service_->look([this](const recovery::System& s) {
            waiting_ = false;
            looked_ = true;
            system_ = s;
            if (page_ == Page::Unlock) show();
        });
    }
    void unlockPage() {
        if (!looked_) { say("Looking for the system on this computer…"); main("Continue", [] {}); return; }
        if (!system_.found) {
            title_->setText(tr("The system can't be read"));
            say("Recovery found no FreeBSD-X on this computer's disk that it can read, so there is nothing it can mend.", false);
            say("To install again, start the computer from a FreeBSD-X USB stick. That erases the disk.");
            main("Look again", [this] { looked_ = false; show(); look(); });
            return;
        }
        if (system_.locked) {
            title_->setText(tr("The disk is encrypted"));
            say("Its password is the one this computer asks for when it starts.");
            auto f = secret("Password for the disk", password_, [this] { openDisk(); });
            add(setting("Password for the disk", nullptr, f));
            if (!wrong_say_.empty()) warn(wrong_say_);
            // (The loader starts Recovery after a few wrong ones, even if the last was right.)
            say("Nothing to repair, only a mistyped password? Restart, and type it again.");
            left("Restart", [this] { service_->restart(); });
            back_->setVisibility(true);
            main("Continue", [this] { openDisk(); });
            focus_ = f;
            return;
        }
        say("Recovery can mend the FreeBSD-X on this computer. "
            "The password is that of someone who may manage this computer.");
        add(setting("Administrator", nullptr, people(system_.admins, admin_, "Administrator")));
        auto f = secret("Password", password_, [this] { unlock(); });
        add(setting("Password", nullptr, f));
        if (!wrong_say_.empty()) warn(wrong_say_);
        main("Continue", [this] { unlock(); });
        focus_ = f;
    }
    void openDisk() {
        if (next_->isDisabled()) return;
        waiting_ = true;
        enable();
        service_->openDisk(password_, [this](const std::string& why) {
            waiting_ = false;
            wipe(password_);
            wrong_say_ = why;
            if (why.empty()) { was_locked_ = true; looked_ = false; look(); }
            show();
            XApplication::announce(title_->getText());
        });
    }
    void unlock() {
        if (next_->isDisabled()) return;
        waiting_ = true;
        enable();
        service_->unlock(system_.admins[admin_].login, password_, [this](const std::string& why, const recovery::Details& d) {
            waiting_ = false;
            wipe(password_);
            if (!why.empty()) { wrong_say_ = why; show(); return; }
            details_ = d;
            go(Page::Home);
        });
    }

    // ── What to do ───────────────────────────────────────────────────────────
    void choice(const char* icon, const char* title, const char* more, std::function<void()> on) {
        auto i = std::make_shared<TextWidget>(icon, textSize(TextRole::LargeTitle));
        i->setColor(ThemeRole::AccentText);
        auto words = column({text(tr(title), TextRole::Subtitle, false, 600), text(tr(more), TextRole::Body, true)}, 2);
        words->setFlexGrow(1.0f);
        auto b = std::make_shared<ButtonWidget>(row({i, words}, 16), std::move(on));
        b->setPadding(14);
        b->setBorderRadius(radius::card);
        b->setBackgroundColor(ThemeRole::Surface);
        b->setAccessibilityLabel(tr(title));
        add(b);
    }
    void homePage() {
        choice(ICON_CLOCK, "Go back to an earlier version", "FreeBSD-X as it was before an update", [this] { go(Page::GoBack); });
        choice(ICON_DOWNLOAD, "Reinstall FreeBSD-X", "Your files, accounts and settings stay", [this] { go(Page::Reinstall); });
        choice(ICON_DRIVE, "Check the disk", "Reads all of it, and mends what it can", [this] { begin({.what = What::Check, .env = "", .login = "", .password_hash = ""}); });
        choice(ICON_LOCK, "Set a new password", "For anyone who has forgotten theirs", [this] { go(Page::Password); });
        choice(ICON_FOLDER, "Copy files to a USB stick", "For when nothing else helps, or before the disk is erased", [this] { go(Page::Copy); });
        if (details_.fresh) choice(ICON_RESET, "Reset this computer", "As it was when it was new. Your files and accounts stay", [this] { go(Page::Reset); });
        main("Restart", [this] { service_->restart(); });
    }

    void askSticks() {
        service_->sticks([this](std::vector<recovery::Stick> now) {
            const bool changed = !asked_sticks_ || !std::ranges::equal(now, sticks_, {}, &recovery::Stick::dev, &recovery::Stick::dev);
            asked_sticks_ = true;
            sticks_ = std::move(now);
            if (std::ranges::find(sticks_, stick_, &recovery::Stick::dev) == sticks_.end()) stick_ = sticks_.size() == 1 ? sticks_[0].dev : "";
            if (changed && page_ == Page::Copy) show();
        });
    }
    void copyPage() {
        say("Everything in that person's own folder is copied into a new folder on the stick. What's on the stick stays, and nothing on this computer is changed.");
        add(setting("Whose files", nullptr, people(details_.people, person_, "Whose files")));
        if (asked_sticks_ && sticks_.empty()) say("Put in a USB stick with enough room.", false);
        for (const auto& s : sticks_) {
            const bool picked = s.dev == stick_;
            auto words = column({text(s.name, TextRole::Subtitle, false, picked ? 600 : 400), text(recovery::sizeOf(s.bytes), TextRole::Body, true)}, 2);
            words->setFlexGrow(1.0f);
            auto b = std::make_shared<ButtonWidget>(row({text(ICON_DRIVE, TextRole::Title), words, text(picked ? ICON_CHECK : "", TextRole::Subtitle)}, 16), [this, d = s.dev] { stick_ = d; show(); });
            b->setPadding(14);
            b->setBorderRadius(radius::card);
            b->setBackgroundColor(picked ? ThemeRole::AccentSubtle : ThemeRole::Surface);
            b->setKey("stick:" + s.dev);
            b->setAccessibilityLabel(s.name + (picked ? ", " + tr("chosen") : ""));
            add(b);
        }
        if (was_locked_) say("The disk is encrypted, but the copies won't be: whoever has the stick can read them.");
        main("Copy", [this] {
            if (next_->isDisabled()) return;
            begin({.what = What::Copy, .env = "", .login = details_.people[person_].login, .password_hash = "", .stick = stick_});
        });
    }

    void goBackPage() {
        bool any = false;
        for (const auto& e : details_.envs) any = any || !e.now;
        if (!any) { say("There is no earlier version on this computer. One is kept each time FreeBSD-X is updated."); next_->setVisibility(false); return; }
        say("Your files stay as they are now. Programs and system settings go back to how they were. "
            "The version of today is kept too, so you can come back to it the same way.");
        for (const auto& e : details_.envs) {
            const auto date = recovery::dateOf(e.name);
            const bool picked = e.name == env_;
            // (The one in use mostly has a plain name, "default": only updates' copies say when.)
            const std::string title = !date.empty() ? trf("The version of {0}", {date}) : e.now ? tr("The version there is now") : e.name;
            auto words = column({text(title, TextRole::Subtitle, e.now, picked ? 600 : 400)}, 2);
            if (e.now) words->addChild(text(tr("In use now"), TextRole::Body, true));
            else if (title != e.name) words->addChild(text(e.name, TextRole::Body, true));
            words->setFlexGrow(1.0f);
            auto b = std::make_shared<ButtonWidget>(row({words, text(picked ? ICON_CHECK : "", TextRole::Subtitle)}, 16), [this, n = e.name] { env_ = n; show(); });
            b->setPadding(14);
            b->setBorderRadius(radius::card);
            b->setBackgroundColor(picked ? ThemeRole::AccentSubtle : ThemeRole::Surface);
            b->setDisabled(e.now);
            b->setKey("env:" + e.name);                              // (chosen, it's called something else: the keyboard stays on it)
            b->setAccessibilityLabel(title + (e.now ? ", " + tr("In use now") : picked ? ", " + tr("chosen") : ""));
            add(b);
        }
        main("Go back", [this] { begin({.what = What::GoBack, .env = env_, .login = "", .password_hash = ""}); });
    }

    void askOnline() {
        service_->online([this](bool on) {
            const bool changed = !asked_online_ || on != online_;
            asked_online_ = true;
            online_ = on;
            if (changed && page_ == Page::Reinstall) show();
        });
    }
    static W line(const char* icon, const char* what) {
        auto i = std::make_shared<TextWidget>(icon, textSize(TextRole::Title));
        i->setColor(ThemeRole::AccentText);
        return row({i, text(tr(what), TextRole::Subtitle)}, 14);
    }
    void resetPage() {
        say("FreeBSD-X goes back to how it was when it was put on this computer. Nothing is downloaded, and it takes a minute.");
        add(card(column({line(ICON_CHECK, "Everyone's files, accounts and networks stay"),
                         line(ICON_CHECK, "The system there is now is kept, to go back to"),
                         line(ICON_WARNING, "Programs you added have to be added again"),
                         line(ICON_WARNING, "Changes made to the system's own files are undone"),
                         line(ICON_WARNING, "Updates since then have to be installed again")}, 10)));
        add(setting("Giving the computer away?", text(tr("Everyone's files and accounts can be removed too"), TextRole::Body, true),
                    button("Remove everything…", [this] { go(Page::Erase); })));
        main("Reset", [this] { begin({.what = What::Reset, .env = "", .login = "", .password_hash = ""}); });
    }
    void erasePage() {
        say("For giving the computer away. It can't be undone.");
        add(card(column({line(ICON_WARNING, "Everyone's files, accounts and networks are erased"),
                         line(ICON_WARNING, "So are earlier versions, and all else on this disk but Recovery"),
                         line(ICON_CHECK, "The next start asks who will use the computer")}, 10)));
        auto over = std::make_shared<SwitchWidget>(over_, [this](bool on) { over_ = on; });
        over->setAccessibilityLabel(tr("Write over what was erased"));
        add(setting("Write over what was erased", text(tr("So that it can't be brought back. It takes as long as filling the disk once"), TextRole::Body, true), over));
        if (was_locked_) say("The disk stays encrypted, with the password it has now. Whoever gets the computer needs it, and can change it in Settings.");
        else say("An SSD keeps a few spare parts that no program can reach, so a little may be left in them.");
        auto sure = std::make_shared<CheckboxWidget>(sure_, [this](bool on) { sure_ = on; enable(); });
        sure->setAccessibilityLabel(tr("I have copied what I want to keep"));
        add(setting("I have copied what I want to keep", nullptr, sure));
        main("Remove everything", [this] {
            if (next_->isDisabled()) return;
            begin({.what = What::Erase, .env = "", .login = over_ ? "" : "quick", .password_hash = ""});
        });
    }
    void reinstallPage() {
        say("The newest FreeBSD-X is downloaded and put in beside the one there is now.");
        add(card(column({line(ICON_CHECK, "Your files, accounts, networks and settings stay"),
                         line(ICON_CHECK, "The system there is now is kept, to go back to"),
                         line(ICON_WARNING, "Programs you added have to be added again")}, 10)));
        if (asked_online_ && !online_) warn("This needs the internet. Connect a cable, or choose a Wi-Fi network at the bottom right.");
        main("Reinstall", [this] { begin({.what = What::Reinstall, .env = "", .login = "", .password_hash = ""}); });
    }

    void passwordPage() {
        const auto submit = [this] { setPassword(); };
        add(setting("Whose password", nullptr, people(details_.people, person_, "Whose password")));
        auto a = secret("New password", new_, submit);
        add(setting("New password", text(tr("At least 8 letters"), TextRole::Body, true), a));
        add(setting("New password again", nullptr, secret("New password again", again_, submit)));
        wrong_ = text(tr(recovery::passwordWrong(new_, again_)), TextRole::Body, true);
        add(wrong_);
        main("Set password", submit);
        focus_ = a;
    }
    void setPassword() {
        if (next_->isDisabled() || details_.people.empty()) return;
        const auto hash = hashed(new_);
        wipe(new_);
        wipe(again_);
        begin({.what = What::Password, .env = "", .login = details_.people[person_].login, .password_hash = hash});
    }

    // ── How it's going, and how it ended ─────────────────────────────────────
    void begin(const recovery::Action& a) {
        what_ = a.what;
        ejected_.clear();
        waiting_ = true;                                        // (once, however often it's pressed)
        enable();
        service_->start(a, [this](const std::string& why) {
            waiting_ = false;
            progress_ = {.state = why.empty() ? State::Running : State::Failed, .percent = -1, .say = "", .error = why};
            page_ = Page::Working;
            show();
            XApplication::announce(title_->getText());
            follow();
        });
    }
    void workingPage() {
        if (progress_.state != State::Running) { endPage(); return; }
        title_->setText(tr(recovery::workingTitle(what_)));
        next_->setVisibility(false);
        say_ = text("", TextRole::Subtitle);
        bar_ = std::make_shared<ProgressBarWidget>(0.0f);
        bar_->setFixedSize(668, 8);
        add(card(column({say_, bar_}, 12)));
        if (what_ == What::Check) say("On a large disk this takes a while. Stopping it does no harm.");
        if (what_ == What::Erase) say("Leave the computer on until it's done.");
        if (what_ == What::Copy) say("Leave the stick in until it's done.");
        if (what_ == What::Reinstall) say("Leave the computer on. If this is stopped, it still starts the way it did before.");
        if (recovery::canStop(what_)) add(row({button("Stop", [this] { service_->cancel(); }), push()}));
        sayProgress();
    }
    void sayProgress() {
        if (!say_ || !bar_) return;
        const bool known = progress_.percent >= 0;
        say_->setText((progress_.say.empty() ? tr("Starting…") : tr(progress_.say)) + (known ? "  ·  " + std::to_string(progress_.percent) + "%" : ""));
        bar_->setValue(known ? static_cast<float>(progress_.percent) / 100.0f : 0.0f);
        bar_->setAccessibilityLabel(known ? std::to_string(progress_.percent) + "%" : "");
        XApplication::requestFrame();
    }
    void endPage() {
        title_->setText(tr(recovery::endTitle(what_, progress_)));
        if (progress_.state == State::Failed) {
            const auto room = recovery::roomOf(progress_.error);
            const std::string why = room.empty() ? tr(progress_.error) : trf("There isn't enough room on the stick. The files need {0}, and {1} is free.", {room[0], room[1]});
            for (const auto& l : wrapped(why)) add(text(l, TextRole::Subtitle));
            if (recovery::thenRestart(what_, {.state = State::Done})) say("The computer still starts the way it did before.");
        } else if (progress_.state == State::Cancelled) {
            say(what_ == What::Copy ? "What was copied until then is on the stick." : what_ == What::Reinstall ? "The computer still starts the way it did before." : "Nothing was changed.");
        } else if (what_ == What::GoBack) say("Restart, and the computer starts the version you chose.");
        else if (what_ == What::Reinstall) say("Restart, and sign in with the same name and password as before.");
        else if (what_ == What::Erase) say(progress_.damage ? "Something couldn't be erased or written over. Before you give the computer away, install FreeBSD-X on it again from a stick: that erases the whole disk." : "The next start asks who will use the computer. It can be turned off now.");
        else if (what_ == What::Reset) say("Restart, and sign in with the same name and password as before. Then look for updates in Settings.");
        else if (what_ == What::Password) say("It works from the next start on.");
        else if (what_ == What::Copy) {
            for (const auto& l : wrapped(trf("They are in the folder \"{0}\" on the stick.", {progress_.folder}))) add(text(l, TextRole::Subtitle));
            if (progress_.missed) for (const auto& l : wrapped(trf("{0} couldn't be copied: the disk couldn't read them, or the stick can't hold them.", {std::to_string(progress_.missed)}))) add(text(l, TextRole::Subtitle));
            say(ejected_.empty() ? "Closing the stick. Leave it in…" : ejected_, ejected_.empty());
        }
        else if (progress_.damage) say("Some files on it can't be read any more. Copy what matters to another disk soon: this one may be failing.");
        else say("All of it was read, and no errors are left.");
        const bool restart = recovery::thenRestart(what_, progress_);
        main(restart ? "Restart now" : "Done", [this, restart] { if (restart) service_->restart(); else go(Page::Home); });
    }
    void follow() {
        if (page_ != Page::Working || progress_.state != State::Running || following_) return;
        following_ = true;
        asked_ = Clock::now();
        service_->progress([this](const recovery::Progress& p) {
            following_ = false;
            if (page_ != Page::Working || progress_.state != State::Running) return;
            progress_ = p;
            if (p.state == State::Running) { sayProgress(); return; }
            show();
            XApplication::announce(title_->getText());
            // (What's still on its way to the stick is written when it's closed.)
            if (what_ == What::Copy && p.state == State::Done)
                service_->eject(stick_, [this](const std::string& no) {
                    ejected_ = no.empty() ? "You can take the stick out now." : no;
                    if (page_ == Page::Working) show();
                });
        });
    }
    void tick() {
        if (focus_) { if (XApplication::focusWidget(focus_)) focus_ = nullptr; XApplication::requestFrame(); }
        const bool working = page_ == Page::Working && progress_.state == State::Running;
        if (!working && page_ != Page::Reinstall && page_ != Page::Copy) return;
        XApplication::wakeIn(500);
        const auto now = Clock::now();
        if (now - asked_ < std::chrono::milliseconds(500)) return;
        asked_ = now;
        if (working) follow(); else if (page_ == Page::Copy) askSticks(); else askOnline();
    }

    std::unique_ptr<recovery::Service> service_;
    Page page_ = Page::Unlock;
    recovery::System system_;
    recovery::Details details_;
    recovery::Progress progress_;
    What what_ = What::Check;
    int admin_ = 0, person_ = 0;
    std::string password_, new_, again_, env_, wrong_say_, stick_, ejected_;
    bool looked_ = false, waiting_ = false, following_ = false, asked_online_ = false, online_ = false, asked_sticks_ = false, was_locked_ = false, sure_ = false, over_ = true;
    std::vector<recovery::Stick> sticks_;
    Clock::time_point asked_{};
    std::shared_ptr<FlexColumn> inside_, body_;
    std::shared_ptr<TextWidget> title_, wrong_, say_;
    std::shared_ptr<ButtonWidget> back_, next_;
    std::shared_ptr<TextInputWidget> focus_;
    std::shared_ptr<ProgressBarWidget> bar_;
};

}  // namespace

int main() {
    static App app;
    const auto root = app.build();
    return XApplication::Run(root, "/tmp/freebsdx.sock", true, false, [](XBusClient& bus) { app.start(bus); });
}
