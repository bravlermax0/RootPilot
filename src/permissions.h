// Permission manager: master switch, per-domain toggles and the emergency kill-switch.
#pragma once

#include <atomic>
#include <mutex>
#include <string>

enum class Perm : int { Screen = 0, Input = 1, Files = 2, Commands = 3, Count = 4 };

inline const char* perm_name(Perm p) {
    switch (p) {
    case Perm::Screen: return "Screen";
    case Perm::Input: return "Input";
    case Perm::Files: return "Files";
    case Perm::Commands: return "Commands";
    default: return "?";
    }
}

class Permissions {
public:
    void set_master(bool on) {
        std::lock_guard<std::mutex> lock(mutex_);
        master_ = on;
    }
    void set(Perm p, bool on) {
        std::lock_guard<std::mutex> lock(mutex_);
        flags_[(int)p] = on;
    }
    void apply_preset_readonly() {
        std::lock_guard<std::mutex> lock(mutex_);
        master_ = true;
        flags_[(int)Perm::Screen] = true;
        flags_[(int)Perm::Input] = false;
        flags_[(int)Perm::Files] = true;
        flags_[(int)Perm::Commands] = false;
    }
    void apply_preset_full() {
        std::lock_guard<std::mutex> lock(mutex_);
        master_ = true;
        for (int i = 0; i < (int)Perm::Count; ++i) flags_[i] = true;
    }
    void apply_preset_reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        master_ = false;
        for (int i = 0; i < (int)Perm::Count; ++i) flags_[i] = false;
    }

    bool master() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return master_;
    }
    bool get(Perm p) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return flags_[(int)p];
    }

    // Emergency kill-switch: instantly blocks every action until explicitly reset.
    void set_killed(bool on) { killed_.store(on); }
    bool killed() const { return killed_.load(); }

    // A domain action is allowed only with master ON + domain toggle ON + no kill-switch.
    bool allow(Perm p) const { return !killed_.load() && master() && get(p); }

    struct Snapshot {
        bool master;
        bool flags[(int)Perm::Count];
        bool killed;
    };
    Snapshot snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        Snapshot s;
        s.master = master_;
        for (int i = 0; i < (int)Perm::Count; ++i) s.flags[i] = flags_[i];
        s.killed = killed_.load();
        return s;
    }

private:
    mutable std::mutex mutex_;
    bool master_ = false;
    bool flags_[(int)Perm::Count] = {false, false, false, false};
    std::atomic<bool> killed_{false};
};

inline std::string denied_reason(const Permissions& perms, Perm p) {
    if (perms.killed()) return "access denied: EMERGENCY STOP is active, all actions are blocked";
    if (!perms.master()) return "access denied: master switch ('Full access') is OFF";
    return std::string("access denied: permission '") + perm_name(p) + "' is disabled by the user";
}
