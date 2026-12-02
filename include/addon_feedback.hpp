#ifndef MM64R_ADDON_FEEDBACK_HPP
#define MM64R_ADDON_FEEDBACK_HPP

#include <mutex>
#include <string>

/* Player-visible cues for add-ons. The HUD line is drawn by update_addon_hud
 * into assets/addon_hud.rml. The sound is an index into the bank
 * MusFxBankGetCurrent returns. remaster_api plays it with MusStartEffect
 * (func_8008AA50_65E50) only when MusFxBankNumberOfEffects says the index
 * exists. __MusIntStartEffect reads header->effects[number] with no check
 * (libmus player.c). */

namespace remaster {

constexpr int kFeedbackAddons = 47;
constexpr int kFeedbackCooldown = 20;

/* Effect indices passed to MusStartEffect. They are not new samples. */
constexpr int kSePing = 1;
constexpr int kSeItem = 2;
constexpr int kSeHeal = 3;
constexpr int kSeShot = 4;
constexpr int kSeStop = 5;
constexpr int kSeDoor = 6;
constexpr int kSeZenny = 7;
constexpr int kSeAlert = 8;
constexpr int kSeWater = 9;
constexpr int kSeMove = 10;
constexpr int kSeFish = 11;
constexpr int kSePart = 12;

struct FeedbackStore {
    std::mutex mu;
    std::string text;
    int ttl = 0;
    int queue[8] = {};
    int count = 0;
    int frame = 0;
    int last_frame[kFeedbackAddons] = {};
    bool latched[kFeedbackAddons] = {};

    FeedbackStore() {
        for (int i = 0; i < kFeedbackAddons; ++i) {
            last_frame[i] = -1000;
        }
    }
};

inline FeedbackStore& feedback_store() {
    static FeedbackStore store;
    return store;
}

inline void addon_feedback_reset() {
    FeedbackStore& store = feedback_store();
    std::lock_guard<std::mutex> lock(store.mu);
    store.text.clear();
    store.ttl = 0;
    store.count = 0;
    store.frame = 0;
    for (int i = 0; i < kFeedbackAddons; ++i) {
        store.last_frame[i] = -1000;
        store.latched[i] = false;
    }
}

inline void addon_feedback_tick() {
    FeedbackStore& store = feedback_store();
    std::lock_guard<std::mutex> lock(store.mu);
    store.frame += 1;
    if (store.ttl > 0) {
        store.ttl -= 1;
        if (store.ttl == 0) {
            store.text.clear();
        }
    }
}

inline void addon_feedback(int addon, int se, const char* text, bool force = false) {
    if (addon < 1 || addon >= kFeedbackAddons || text == nullptr || text[0] == '\0') {
        return;
    }
    FeedbackStore& store = feedback_store();
    std::lock_guard<std::mutex> lock(store.mu);
    if (!force && store.frame - store.last_frame[addon] < kFeedbackCooldown) {
        return;
    }
    store.last_frame[addon] = store.frame;
    store.text = text;
    store.ttl = 180;
    if (se < 0 || store.count >= 8) {
        return;
    }
    store.queue[store.count++] = se;
}

inline void addon_feedback_edge(int addon, int se, const char* text, bool active) {
    if (addon < 1 || addon >= kFeedbackAddons) {
        return;
    }
    FeedbackStore& store = feedback_store();
    bool rising = false;
    {
        std::lock_guard<std::mutex> lock(store.mu);
        if (!active) {
            store.latched[addon] = false;
            return;
        }
        if (store.latched[addon]) {
            return;
        }
        store.latched[addon] = true;
        rising = true;
    }
    if (rising) {
        addon_feedback(addon, se, text, true);
    }
}

inline bool addon_feedback_take_se(int& se) {
    FeedbackStore& store = feedback_store();
    std::lock_guard<std::mutex> lock(store.mu);
    if (store.count <= 0) {
        return false;
    }
    se = store.queue[0];
    for (int i = 1; i < store.count; ++i) {
        store.queue[i - 1] = store.queue[i];
    }
    store.count -= 1;
    return true;
}

inline std::string addon_feedback_line() {
    FeedbackStore& store = feedback_store();
    std::lock_guard<std::mutex> lock(store.mu);
    if (store.ttl <= 0) {
        return {};
    }
    return store.text;
}

} // namespace remaster

#endif
