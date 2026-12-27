#pragma once
// What Recovery asks of the system it repairs. The real one goes through xsessiond to a root
// helper, which has every command in a fixed list (xserver's recovery_plan.h) and does nothing
// before an administrator of that system gave their password; previews have one made up.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fbx::xkit { class XBusClient; }

namespace recovery {

struct Person { std::string login, full_name; };
struct Env { std::string name; bool now = false; };         // now: the one the computer starts

struct System {
    bool found = false;                     // false: the disk can't be read, or has no FreeBSD-X
    bool locked = false;                    // it's encrypted, and its password comes first (then look again)
    std::vector<Person> admins;             // who may use Recovery
};
struct Details {                            // only once unlocked
    std::vector<Person> people;
    std::vector<Env> envs;                  // the newest first
    bool fresh = false;                     // the system as it was installed is kept: Reset can be done
};

enum class What : uint8_t { GoBack, Reinstall, Check, Password, Copy, Reset, Erase };
struct Action {
    What what = What::Check;
    std::string env;                        // GoBack
    std::string login, password_hash;       // Password; Copy: whose files; Erase: "quick", or "" (written over too)
    std::string stick = {};                 // Copy: to which, "da0s1"
};
struct Stick { std::string dev, name; uint64_t bytes = 0; };

struct Progress {
    enum class State : uint8_t { Idle, Running, Done, Failed, Cancelled };
    State state = State::Idle;
    int percent = -1;                       // -1: not known
    std::string say, error;
    bool damage = false;                    // Done. Check: something couldn't be mended; Erase: something is left
    uint64_t missed = 0;                    // Copy, Done: files that couldn't be copied,
    std::string folder = {};                // and where the others are
};

class Service {
public:
    virtual ~Service() = default;
    virtual void look(std::function<void(System)> then) = 0;
    // An encrypted disk's: "" once it's open, or why it isn't.
    virtual void openDisk(const std::string& password, std::function<void(std::string)> then) = 0;
    // "" and the details, or why not.
    virtual void unlock(const std::string& login, const std::string& password, std::function<void(std::string, Details)> then) = 0;
    virtual void online(std::function<void(bool)> then) = 0;
    virtual void sticks(std::function<void(std::vector<Stick>)> then) = 0;
    // "" when it can be taken out, or why not.
    virtual void eject(const std::string& stick, std::function<void(std::string)> then) = 0;
    virtual void start(const Action& a, std::function<void(std::string)> then) = 0;
    virtual void progress(std::function<void(Progress)> then) = 0;
    virtual void cancel() = 0;
    virtual void restart() = 0;
};

std::unique_ptr<Service> makeService(fbx::xkit::XBusClient& bus);

}  // namespace recovery
