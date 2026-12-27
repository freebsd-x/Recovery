// Recovery's Service through the desktop: com.freebsdx.Recovery for all but the network's
// state and restarting.
#include "service.h"
#include "shared/protocol.h"
#include "xkit/xbus_client.h"
#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace recovery {
namespace {

using namespace fbx::shared;
using fbx::xkit::XBusClient;

template <size_t N> void put(char (&to)[N], const std::string& s) { std::memset(to, 0, N); std::memcpy(to, s.data(), std::min(s.size(), N - 1)); }
template <size_t N> std::string str(const char (&s)[N]) { return std::string(s, ::strnlen(s, N)); }
template <typename T> T as(const XBusMessage& m) { T t{}; std::memcpy(&t, m.payload_, std::min(sizeof(t), sizeof(m.payload_))); return t; }

class Desktop final : public Service {
public:
    explicit Desktop(XBusClient& bus) : bus_(bus) {}

    void look(std::function<void(System)> then) override {
        call("Recovery", RecoveryOpcode::Look, 0u, [this, then = std::move(then)](const XBusMessage& m) {
            if (!as<InstallResult>(m).ok_) { then({}); return; }
            rows([then] (const std::vector<RecoveryRow>& all) {
                System s;
                s.found = true;
                for (const auto& r : all) s.locked = s.locked || kind(r) == RecoveryRowKind::Locked;
                for (const auto& r : all)
                    if (kind(r) == RecoveryRowKind::Admin) s.admins.push_back({str(r.name_), str(r.full_name_)});
                then(s);
            });
        });
    }
    void openDisk(const std::string& password, std::function<void(std::string)> then) override {
        RecoveryKey k{};
        if (password.size() >= sizeof(k.password_)) { then("That password isn't right"); return; }
        put(k.password_, password);
        call("Recovery", RecoveryOpcode::OpenDisk, k, [then = std::move(then)](const XBusMessage& m) {
            const auto r = as<InstallResult>(m);
            then(r.ok_ ? "" : str(r.why_));
        });
        ::explicit_bzero(&k, sizeof(k));
    }
    void unlock(const std::string& login, const std::string& password, std::function<void(std::string, Details)> then) override {
        RecoveryKey k{};
        if (password.size() >= sizeof(k.password_)) { then("That password isn't right", {}); return; }
        put(k.login_, login);
        put(k.password_, password);
        call("Recovery", RecoveryOpcode::Unlock, k, [this, then = std::move(then)](const XBusMessage& m) {
            const auto r = as<InstallResult>(m);
            if (!r.ok_) { then(str(r.why_), {}); return; }
            rows([then](const std::vector<RecoveryRow>& all) {
                Details d;
                for (const auto& r : all) {
                    if (kind(r) == RecoveryRowKind::Person) d.people.push_back({str(r.name_), str(r.full_name_)});
                    if (kind(r) == RecoveryRowKind::Env || kind(r) == RecoveryRowKind::EnvNow)
                        d.envs.push_back({str(r.name_), kind(r) == RecoveryRowKind::EnvNow});
                    d.fresh = d.fresh || kind(r) == RecoveryRowKind::Fresh;
                }
                then("", d);
            });
        });
        ::explicit_bzero(&k, sizeof(k));
    }
    void online(std::function<void(bool)> then) override {
        call("Network", NetworkOpcode::GetStatus, 0u, [then = std::move(then)](const XBusMessage& m) { then(as<NetworkStatus>(m).is_connected_ != 0); });
    }
    void sticks(std::function<void(std::vector<Stick>)> then) override {
        there_.clear();
        nextStick(0, std::move(then));
    }
    void eject(const std::string& stick, std::function<void(std::string)> then) override {
        StickName n{};
        put(n.dev_, stick);
        call("Sticks", StickOpcode::Eject, n, [then = std::move(then)](const XBusMessage& m) {
            const auto r = as<StickReply>(m);
            then(r.ok_ ? "" : str(r.text_));
        });
    }
    void start(const Action& a, std::function<void(std::string)> then) override {
        if (a.what != What::Copy) { ask(a, std::move(then)); return; }
        StickName n{};                              // (open first: the root helper copies to where it is then)
        put(n.dev_, a.stick);
        call("Sticks", StickOpcode::Open, n, [this, a, then = std::move(then)](const XBusMessage& m) {
            const auto r = as<StickReply>(m);
            if (r.ok_) ask(a, then); else then(str(r.text_));
        });
    }
    void ask(const Action& a, std::function<void(std::string)> then) {
        RecoveryAsk r{};
        r.what_ = static_cast<uint32_t>(a.what);
        put(r.name_, a.what == What::GoBack ? a.env : a.login);
        put(r.hash_, a.what == What::Copy ? a.stick : a.password_hash);
        if (a.password_hash.size() >= sizeof(r.hash_)) { then("The password couldn't be set."); return; }
        call("Recovery", RecoveryOpcode::Start, r, [then = std::move(then)](const XBusMessage& m) {
            const auto s = as<InstallResult>(m);
            then(s.ok_ ? "" : str(s.why_));
        });
        ::explicit_bzero(&r, sizeof(r));
    }
    void progress(std::function<void(Progress)> then) override {
        call("Recovery", RecoveryOpcode::GetProgress, 0u, [then = std::move(then)](const XBusMessage& m) {
            const auto r = as<InstallProgress>(m);
            Progress p;
            if (r.state_ <= static_cast<uint32_t>(InstallState::Cancelled)) p.state = static_cast<Progress::State>(r.state_);
            p.percent = static_cast<int>(std::min(r.percent_, 100u));
            p.say = str(r.say_);
            p.error = str(r.error_);
            p.damage = p.state == Progress::State::Done && (p.error == "damage" || p.error == "left");
            if (a_copy(p)) p.error.clear();
            then(p);
        });
    }
    void cancel() override { call("Recovery", RecoveryOpcode::Cancel, 0u); }
    void restart() override { call("Power", PowerOpcode::Reboot, 0u); }

private:
    // "copied:<how many weren't>:<the folder>"
    static bool a_copy(Progress& p) {
        constexpr std::string_view kSaid = "copied:";
        const size_t colon = p.error.find(':', kSaid.size());
        if (p.state != Progress::State::Done || !p.error.starts_with(kSaid) || colon == std::string::npos) return false;
        p.missed = std::strtoull(p.error.c_str() + kSaid.size(), nullptr, 10);
        p.folder = p.error.substr(colon + 1);
        return true;
    }
    void nextStick(uint32_t index, std::function<void(std::vector<Stick>)> then) {
        call("Sticks", StickOpcode::List, index, [this, index, then = std::move(then)](const XBusMessage& m) {
            const auto r = as<StickPage>(m);
            const auto k = static_cast<StickKind>(r.stick_.kind_);
            if (index < r.count_ && !r.stick_.unreadable_ && (k == StickKind::Stick || k == StickKind::Card))
                there_.push_back({str(r.stick_.dev_), str(r.stick_.name_), r.stick_.bytes_});
            if (index + 1 < r.count_ && index < 50) nextStick(index + 1, then);
            else then(there_);
        });
    }
    static RecoveryRowKind kind(const RecoveryRow& r) { return static_cast<RecoveryRowKind>(r.kind_); }
    template <typename T>
    void call(const char* service, auto op, const T& payload, XBusClient::ResponseCallback then = nullptr) {
        bus_.Call(std::string("com.freebsdx.") + service, static_cast<uint32_t>(op),
                  {reinterpret_cast<const uint8_t*>(&payload), sizeof(payload)}, std::move(then));
    }
    // What was found, all of it, one row after another.
    void rows(std::function<void(const std::vector<RecoveryRow>&)> then) {
        found_.clear();
        next(0, std::move(then));
    }
    void next(uint32_t index, std::function<void(const std::vector<RecoveryRow>&)> then) {
        call("Recovery", RecoveryOpcode::Row, index, [this, index, then = std::move(then)](const XBusMessage& m) {
            const auto r = as<RecoveryRow>(m);
            if (index < r.count_) found_.push_back(r);
            if (index + 1 < r.count_ && index < 200) next(index + 1, then);
            else then(found_);
        });
    }

    XBusClient& bus_;
    std::vector<RecoveryRow> found_;
    std::vector<Stick> there_;
};

}  // namespace

std::unique_ptr<Service> makeService(XBusClient& bus) { return std::make_unique<Desktop>(bus); }

}  // namespace recovery
