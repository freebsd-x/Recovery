#pragma once
// Recovery's pages, and what they say that has to be worked out. No widgets.
#include "service.h"
#include <algorithm>
#include <cstdlib>
#include <string>
#include <string_view>

namespace recovery {

enum class Page : uint8_t { Unlock, Home, GoBack, Reinstall, Password, Copy, Reset, Erase, Working };

inline const char* titleOf(Page p) {
    switch (p) {
    case Page::Unlock:    return "Recovery";
    case Page::Home:      return "What would you like to do?";
    case Page::GoBack:    return "Go back to an earlier version";
    case Page::Reinstall: return "Reinstall FreeBSD-X";
    case Page::Password:  return "Set a new password";
    case Page::Copy:      return "Copy files to a USB stick";
    case Page::Reset:     return "Reset this computer";
    case Page::Erase:     return "Remove everything";
    case Page::Working:   return "";                            // (by what it's doing)
    }
    return "";
}

// When the version in a boot environment was built: the updates name theirs
// freebsdx-<version>.<YYYYMMDDHHMM>. "" when the name doesn't say.
inline std::string dateOf(std::string_view env) {
    const size_t dot = env.rfind('.');
    if (!env.starts_with("freebsdx-") || dot == std::string_view::npos) return "";
    const auto d = env.substr(dot + 1);
    if (d.size() != 12 || !std::ranges::all_of(d, [](char c) { return c >= '0' && c <= '9'; })) return "";
    const auto two = [d](size_t at) { return (d[at] - '0') * 10 + (d[at + 1] - '0'); };
    if (two(4) < 1 || two(4) > 12 || two(6) < 1 || two(6) > 31 || two(8) > 23 || two(10) > 59) return "";
    const std::string s(d);
    return s.substr(0, 4) + "-" + s.substr(4, 2) + "-" + s.substr(6, 2) + " " + s.substr(8, 2) + ":" + s.substr(10, 2);
}

inline std::string called(const Person& p) { return p.full_name.empty() ? p.login : p.full_name; }

inline const char* passwordWrong(std::string_view a, std::string_view b) {
    if (a.empty()) return "Choose a password";
    if (a.size() < 8) return "The password needs at least 8 letters";
    if (a != b) return "The two passwords aren't the same";
    return "";
}

// Its title while it works, and how it ended.
inline const char* workingTitle(What w) {
    switch (w) {
    case What::GoBack:    return "Going back";
    case What::Reinstall: return "Reinstalling FreeBSD-X";
    case What::Check:     return "Checking the disk";
    case What::Password:  return "Setting the password";
    case What::Copy:      return "Copying the files";
    case What::Reset:     return "Resetting this computer";
    case What::Erase:     return "Removing everything";
    }
    return "";
}
inline const char* endTitle(What w, const Progress& p) {
    if (p.state == Progress::State::Cancelled) return "Stopped";
    if (p.state != Progress::State::Done) return "That didn't work";
    switch (w) {
    case What::GoBack:    return "Ready to go back";
    case What::Reinstall: return "FreeBSD-X is reinstalled";
    case What::Check:     return p.damage ? "The disk has damage" : "The disk is fine";
    case What::Password:  return "The password is set";
    case What::Reset:     return "This computer is reset";
    case What::Erase:     return p.damage ? "Not everything could be removed" : "Everything is removed";
    case What::Copy:      return p.missed ? "Most files are copied" : "The files are copied";
    }
    return "";
}
// Whether the next thing is to restart (or to go on choosing).
inline bool thenRestart(What w, const Progress& p) {
    return p.state == Progress::State::Done && (w == What::GoBack || w == What::Reinstall || w == What::Reset || w == What::Erase);
}
inline bool canStop(What w) { return w == What::Reinstall || w == What::Check || w == What::Copy; }

// "15.5 GB", as sticks are sold.
inline std::string sizeOf(uint64_t bytes) {
    const char* const units[] = {"MB", "GB", "TB"};
    uint64_t tenths = bytes / 100'000;
    int u = 0;
    while (tenths >= 10'000 && u < 2) { tenths /= 1000; ++u; }
    return std::to_string(tenths / 10) + (tenths < 1000 && tenths % 10 ? "." + std::to_string(tenths % 10) : "") + " " + units[u];
}
// "room:<needed>:<free>": the two sizes; empty when it says something else.
inline std::vector<std::string> roomOf(std::string_view error) {
    if (!error.starts_with("room:")) return {};
    error.remove_prefix(5);
    const size_t colon = error.find(':');
    if (colon == std::string_view::npos) return {};
    return {sizeOf(std::strtoull(std::string(error.substr(0, colon)).c_str(), nullptr, 10)), sizeOf(std::strtoull(std::string(error.substr(colon + 1)).c_str(), nullptr, 10))};
}

}  // namespace recovery
