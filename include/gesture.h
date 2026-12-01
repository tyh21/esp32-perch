// Two-finger gesture recogniser.
//
// PORTED from Huetune's firmware/main/core.hpp (mc::Gesture) by heimumumu,
// published under PolyForm Noncommercial License 1.0.0:
//   https://github.com/heimumumu/ESP32_S3_Touch_LCD_3.5_Huetune
// Only the gesture state machine is kept here; the framing/host-protocol parts
// of that file are omitted. See NOTICE for the full attribution.
//
// Behaviour (unchanged from the original):
//   one finger  : tap / long-press / drag       -> Control, Long, Pager, PageEnd
//   two fingers : horizontal swipe              -> Volume, VolumeEnd
//                 vertical swipe                -> Drag, Track (>=60 px), Spring
//                 two-finger double tap         -> Mute
//
// Timing constants are the original ones; the only adaptation is the clock:
// the original used esp_timer microseconds, here we use millis().
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>

namespace gesture {

struct Point {
    float x = 0, y = 0;
    int id = -1;
};

enum class Action {
    Begin,
    TwoBegin,
    Tap,
    Long,
    Pager,
    PageEnd,
    Volume,
    VolumeEnd,
    Drag,
    Track,
    Spring,
    Mute,
    Control,
    ControlEnd,
    CancelControl,
};

using Emit = std::function<void(Action, float, float)>;

class Engine {
public:
    Emit emit;

    // allowSplit: a second finger arriving shortly after a single-finger press
    // may still start a two-finger gesture. reverse: swap the swipe axes.
    void sample(uint32_t now, const Point* points, int count,
                bool allowSplit = true, bool reverse = false);
    void tick(uint32_t now);
    void reset();

private:
    void finish(uint32_t up);
    bool canWaitForPartner() const;
    uint32_t releaseDelay() const;
    bool followsFirstTap(uint32_t now, Point next) const;
    void beginSplitTap(uint32_t now, Point next);
    bool twoTapFinished(uint32_t up) const;
    bool pairIsSwapped(const Point* p) const;
    bool volumeSwipe() const;
    bool trackSwipe() const;
    float volumeTravel() const;
    float trackTravel() const;

    static float distanceSquared(Point a, Point b) {
        const float x = a.x - b.x, y = a.y - b.y;
        return x * x + y * y;
    }
    static float sharedAxis(float a, float b) {
        return a * b > 0 ? std::min(std::abs(a), std::abs(b)) : 0.f;
    }
    static bool elapsed(uint32_t now, uint32_t since, uint32_t delay) {
        return now >= since && now - since >= delay;
    }

    int max_ = 0, axis_ = 0, previous_ = 0;
    bool active_ = false, longOn_ = false, cancelLong_ = false, frozen_ = false;
    bool allUp_ = false;
    uint32_t start_ = 0, twoStart_ = 0, lastTwo_ = 0, released_ = 0;
    uint32_t singleDue_ = 0, doubleDue_ = 0, switchUntil_ = 0, lastSingle_ = 0;
    bool splitAllowed_ = false, splitTap_ = false, reverseGestures_ = false;
    uint32_t staggeredTaps_ = 0;
    Point origin_{}, filtered_{};
    Point pairLast_[2]{}, pairAnchor_[2]{};
    float dx_ = 0, dy_ = 0, movement_ = 0;
    float pairDx_ = 0, pairSmoothedDy_ = 0;
    float fingerTravel_ = 0;

    static constexpr uint32_t RELEASE_MS = 60;
    static constexpr uint32_t SINGLE_WAIT_MS = 220;
    static constexpr uint32_t DOUBLE_TAP_MS = 300;
    static constexpr uint32_t TWO_CONTACT_TAP_MS = 420;
    static constexpr uint32_t TWO_TAP_TOTAL_MS = 800;
    static constexpr float TWO_TAP_MOVEMENT = 30;
    static constexpr float TWO_TAP_FINGER_TRAVEL = 56;
    static constexpr uint32_t SPLIT_GAP_MS = 110;
    static constexpr uint32_t SPLIT_PRESS_MS = 240;
};

// Arduino wiring lives in src/gesture.cpp so this header stays portable.
void gestureBegin();
void gestureFeed(uint32_t now, const Point* points, int count);
void gestureTick(uint32_t now);
void gestureSetHandler(Emit handler);

}  // namespace gesture