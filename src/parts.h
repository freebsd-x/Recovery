#pragma once
// What the installer's and Recovery's pages are made of: the same look in both.
#include "xkit/translator.h"
#include "xkit/widget.h"
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <strings.h>
#include <unistd.h>
#include <vector>

namespace installer {

using namespace fbx::xkit;
using W = std::shared_ptr<Widget>;
using Widgets = std::vector<W>;

inline std::shared_ptr<TextWidget> text(const std::string& s, TextRole size, bool faint = false, uint16_t weight = 400) {
    auto t = std::make_shared<TextWidget>(s, textSize(size));
    if (faint) t->setColor(ThemeRole::TextSecondary);
    if (weight != 400) t->setFontWeight(weight);
    return t;
}
inline std::shared_ptr<FlexRow> row(Widgets w, float gap = 10) {
    auto r = std::make_shared<FlexRow>(std::move(w));
    r->setGap(gap);
    r->setCrossAxisAlignment(CrossAxisAlignment::Center);
    return r;
}
inline std::shared_ptr<FlexColumn> column(Widgets w, float gap = 8) {
    auto c = std::make_shared<FlexColumn>(std::move(w));
    c->setGap(gap);
    c->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    return c;
}
inline W push() { return std::make_shared<Spacer>(1, 1, true); }
inline std::shared_ptr<ButtonWidget> button(const std::string& label, std::function<void()> on, bool main = false) {
    auto b = std::make_shared<ButtonWidget>(tr(label), std::move(on));
    b->setPadding(10);
    if (main) {
        b->setBackgroundColor(ThemeRole::AccentFill);
        b->setColor(ThemeRole::OnAccent);
        b->setBorderRadius(radius::control);
    }
    b->setAccessibilityLabel(tr(label));
    return b;
}
inline W card(W inside) {
    auto r = row({std::move(inside)}, 16);
    r->setPadding(14);
    r->setBackgroundColor(ThemeRole::Surface);
    r->setBorderRadius(radius::card);
    return r;
}
// A row in a card: what it is, a line saying more, and its control at the right.
inline W setting(const std::string& title, W more, W control) {
    auto words = column({text(tr(title), TextRole::Subtitle)}, 2);
    if (more) words->addChild(std::move(more));
    words->setFlexGrow(1.0f);
    auto r = row({words, std::move(control)}, 16);
    r->setFlexGrow(1.0f);
    return card(r);
}

// A field looks like one: the window's colour, on the card's.
inline void boxed(TextInputWidget& f) {
    f.setPadding(8);
    f.setBorderRadius(radius::control);
    f.setBackgroundColor(ThemeRole::Background);
}

// In lines that fit the column (text doesn't wrap by itself); a Hangul letter is two wide.
inline std::vector<std::string> wrapped(const std::string& s) {
    const auto cols = [](std::string_view t) {
        size_t n = 0;
        for (const unsigned char c : t) n += (c & 0xC0) == 0x80 ? 0 : c >= 0xE0 ? 2 : 1;
        return n;
    };
    std::vector<std::string> out(1);
    for (size_t at = 0; at < s.size();) {
        const size_t sp = std::min(s.find(' ', at), s.size());
        const std::string word = s.substr(at, sp - at);
        if (!out.back().empty() && cols(out.back()) + 1 + cols(word) > 88) out.emplace_back();
        out.back() += (out.back().empty() ? "" : " ") + word;
        at = sp + 1;
    }
    return out;
}

// The password leaves this app only as a hash (crypt's SHA-512), the way it will be kept.
inline std::string hashed(const std::string& password) {
    static constexpr char kSet[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    std::string salt = "$6$";
    for (int i = 0; i < 16; ++i) salt += kSet[::arc4random_uniform(64)];
    const char* h = ::crypt(password.c_str(), salt.c_str());
    return h && std::string_view(h).starts_with("$6$") ? h : "";
}
inline void wipe(std::string& s) { ::explicit_bzero(s.data(), s.size()); s.clear(); }

}  // namespace installer
