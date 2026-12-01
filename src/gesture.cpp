// Ported from Huetune firmware/main/core.hpp (mc::Gesture) by heimumumu.
// PolyForm Noncommercial License 1.0.0 — see include/gesture.h and NOTICE.
#include "gesture.h"

namespace gesture {

bool Engine::canWaitForPartner() const {
    return splitAllowed_ && max_ == 1 && !longOn_ &&
           movement_ < 10 && released_ - start_ <= SPLIT_PRESS_MS;
}

uint32_t Engine::releaseDelay() const {
    return canWaitForPartner() ? SPLIT_GAP_MS : RELEASE_MS;
}

bool Engine::followsFirstTap(uint32_t now, Point next) const {
    if (!splitAllowed_ || max_ != 1 || longOn_ || movement_ >= 10) return false;
    if (allUp_) {
        if (!canWaitForPartner() || now - released_ > SPLIT_GAP_MS) return false;
    } else if (origin_.id < 0 || origin_.id >= 15 || next.id < 0 || next.id >= 15 ||
               next.id == origin_.id ||
               now - lastSingle_ > SPLIT_GAP_MS || now - start_ > SPLIT_PRESS_MS) {
        return false;
    }
    return std::hypot(next.x - origin_.x, next.y - origin_.y) >= 24;
}

void Engine::beginSplitTap(uint32_t now, Point next) {
    splitTap_ = true;
    allUp_ = false;
    max_ = 2;
    twoStart_ = lastTwo_ = now;
    origin_ = next;
    dx_ = dy_ = movement_ = 0;
    if (emit) { emit(Action::CancelControl, 0, 0); emit(Action::TwoBegin, 0, 0); }
}

bool Engine::twoTapFinished(uint32_t up) const {
    if (splitTap_) return up - twoStart_ <= SPLIT_PRESS_MS && movement_ < 14;
    return lastTwo_ - twoStart_ <= TWO_CONTACT_TAP_MS &&
           up - start_ <= TWO_TAP_TOTAL_MS &&
           movement_ < TWO_TAP_MOVEMENT && fingerTravel_ < TWO_TAP_FINGER_TRAVEL;
}

bool Engine::pairIsSwapped(const Point* p) const {
    // Contact IDs stay with the finger even if the controller swaps slots.
    if (p[0].id != p[1].id) {
        if (pairLast_[0].id >= 0 && pairLast_[0].id < 15) {
            if (pairLast_[0].id == p[0].id) return false;
            if (pairLast_[0].id == p[1].id) return true;
        }
        if (pairLast_[1].id >= 0 && pairLast_[1].id < 15) {
            if (pairLast_[1].id == p[1].id) return false;
            if (pairLast_[1].id == p[0].id) return true;
        }
    }
    return distanceSquared(p[1], pairLast_[0]) + distanceSquared(p[0], pairLast_[1]) <
           distanceSquared(p[0], pairLast_[0]) + distanceSquared(p[1], pairLast_[1]);
}

bool Engine::volumeSwipe() const { return axis_ == (reverseGestures_ ? 2 : 1); }
bool Engine::trackSwipe() const { return axis_ == (reverseGestures_ ? 1 : 2); }
float Engine::volumeTravel() const { return reverseGestures_ ? -pairSmoothedDy_ : dx_; }
float Engine::trackTravel() const { return reverseGestures_ ? -pairDx_ : dy_; }

void Engine::finish(uint32_t up) {
    if (longOn_) {
        if (emit) emit(Action::PageEnd, dx_, 0);
    } else if (max_ == 2) {
        if (volumeSwipe()) {
            if (emit) emit(Action::VolumeEnd, volumeTravel(), 0);
        } else if (trackSwipe()) {
            const float travel = trackTravel();
            if (std::abs(travel) >= 60 && up >= switchUntil_) {
                if (emit) emit(Action::Track, travel > 0 ? 1 : -1, 0);
                switchUntil_ = up + 300;
            } else if (emit) {
                emit(Action::Spring, 0, 0);
            }
        } else if (twoTapFinished(up)) {
            if (splitTap_) ++staggeredTaps_;
            if (doubleDue_ && start_ <= doubleDue_) {
                doubleDue_ = 0;
                if (emit) emit(Action::Mute, 0, 0);
            } else {
                doubleDue_ = up + DOUBLE_TAP_MS;
            }
        } else {
            doubleDue_ = 0;
        }
    } else {
        doubleDue_ = 0;
        if (up - start_ < 300 && movement_ < 10) {
            if (emit) emit(Action::ControlEnd, origin_.x, origin_.y);
            singleDue_ = up + SINGLE_WAIT_MS;
        } else if (emit) {
            emit(Action::ControlEnd, origin_.x + dx_, origin_.y + dy_);
        }
    }
    active_ = false;
    allUp_ = false;
    max_ = previous_ = 0;
}

void Engine::tick(uint32_t now) {
    if (active_ && allUp_ && elapsed(now, released_, releaseDelay())) finish(released_);
    if (singleDue_ && now >= singleDue_ && !active_) {
        singleDue_ = 0;
        if (emit) emit(Action::Tap, 0, 0);
    }
    if (doubleDue_ && now >= doubleDue_ && !active_) doubleDue_ = 0;
    if (active_ && !allUp_ && max_ == 1 && !longOn_ && !cancelLong_ &&
        elapsed(now, start_, 500)) {
        longOn_ = true;
        doubleDue_ = 0;
        if (emit) { emit(Action::CancelControl, 0, 0); emit(Action::Long, 0, 0); }
    }
}

void Engine::sample(uint32_t now, const Point* p, int n, bool allowSplit, bool reverse) {
    if (active_ && n == 1 && followsFirstTap(now, p[0])) beginSplitTap(now, p[0]);
    // A brief all-up report is contact bounce, not a second press.
    if (active_ && allUp_ && elapsed(now, released_, n == 1 ? RELEASE_MS : releaseDelay())) {
        finish(released_);
    }
    if (!active_ && n) {
        active_ = true;
        start_ = now;
        origin_ = p[0];
        max_ = 1;
        axis_ = 0;
        dx_ = dy_ = movement_ = 0;
        reverseGestures_ = reverse;
        splitAllowed_ = allowSplit;
        splitTap_ = false;
        lastSingle_ = now;
        longOn_ = cancelLong_ = frozen_ = allUp_ = false;
        singleDue_ = 0;
        if (emit) { emit(Action::Begin, 0, 0); emit(Action::Control, p[0].x, p[0].y); }
    }
    if (!active_) {
        tick(now);
        return;
    }
    if (!n) {
        if (!allUp_) { allUp_ = true; released_ = now; }
        previous_ = 0;
        tick(now);
        return;
    }

    const bool bounced = allUp_;
    allUp_ = false;
    if (n >= 2) {
        Point pair[2]{p[0], p[1]};
        const bool initialPair = max_ < 2 || splitTap_;
        if (!initialPair && pairIsSwapped(p)) std::swap(pair[0], pair[1]);
        const Point center{(pair[0].x + pair[1].x) / 2, (pair[0].y + pair[1].y) / 2};
        lastTwo_ = now;
        if (initialPair) {
            const bool firstDual = max_ < 2;
            filtered_ = center;
            twoStart_ = now;
            max_ = 2;
            dx_ = dy_ = movement_ = fingerTravel_ = 0;
            for (int i = 0; i < 2; i++) pairAnchor_[i] = pair[i];
            splitTap_ = false;
            if (firstDual && emit) {
                emit(Action::CancelControl, 0, 0);
                emit(Action::TwoBegin, 0, 0);
            }
        } else if (frozen_ || bounced || previous_ != 2) {
            // Keep each finger's displacement across a missing report.
            for (int i = 0; i < 2; i++) {
                pairAnchor_[i].x += pair[i].x - pairLast_[i].x;
                pairAnchor_[i].y += pair[i].y - pairLast_[i].y;
            }
            filtered_ = center;
        } else {
            filtered_.x += .6f * (center.x - filtered_.x);
            filtered_.y += .6f * (center.y - filtered_.y);
        }
        frozen_ = false;
        const Point a{pair[0].x - pairAnchor_[0].x, pair[0].y - pairAnchor_[0].y};
        const Point b{pair[1].x - pairAnchor_[1].x, pair[1].y - pairAnchor_[1].y};
        for (int i = 0; i < 2; i++) pairLast_[i] = pair[i];
        const float rawDx = (a.x + b.x) / 2, rawDy = (a.y + b.y) / 2;
        dx_ = rawDx + filtered_.x - center.x;
        dy_ = rawDy;
        pairDx_ = rawDx;
        pairSmoothedDy_ = rawDy + filtered_.y - center.y;
        // Measure motion in the direction both contacts moved. The angle of the
        // line between the fingers is irrelevant to tap recognition.
        const float distance = std::hypot(rawDx, rawDy);
        if (distance > 0) {
            const float aForward = (a.x * rawDx + a.y * rawDy) / distance;
            const float bForward = (b.x * rawDx + b.y * rawDy) / distance;
            movement_ = std::max(movement_, std::min(aForward, bForward));
        }
        fingerTravel_ = std::max({fingerTravel_, std::hypot(a.x, a.y), std::hypot(b.x, b.y)});
        if (!axis_ && elapsed(now, twoStart_, 30)) {
            const float x = std::abs(rawDx), y = std::abs(rawDy);
            if (x >= .75f * y && x >= 24 && sharedAxis(a.x, b.x) >= 16) axis_ = 1;
            else if (y > 1.35f * x && y >= 28 && sharedAxis(a.y, b.y) >= 18) axis_ = 2;
            if (axis_) doubleDue_ = 0;
        }
        if (volumeSwipe() && emit) emit(Action::Volume, volumeTravel(), 0);
        if (trackSwipe() && now >= switchUntil_ && emit) emit(Action::Drag, trackTravel(), 0);
        cancelLong_ = true;
        if (longOn_) {
            longOn_ = false;
            if (emit) emit(Action::PageEnd, 0, 1);
        }
    } else {
        if (splitTap_) {
            movement_ = std::max(movement_, std::hypot(p[0].x - origin_.x, p[0].y - origin_.y));
        } else if (max_ == 2) {
            frozen_ = true;
        } else {
            lastSingle_ = now;
            dx_ = p[0].x - origin_.x;
            dy_ = p[0].y - origin_.y;
            movement_ = std::max(movement_, std::hypot(dx_, dy_));
            if (!longOn_ && movement_ > 10) cancelLong_ = true;
            if (longOn_) {
                if (emit) emit(Action::Pager, dx_, 0);
            } else if (emit) {
                emit(Action::Control, p[0].x, p[0].y);
            }
        }
    }
    previous_ = n;
    tick(now);
}

void Engine::reset() {
    active_ = allUp_ = longOn_ = frozen_ = splitTap_ = false;
    max_ = previous_ = 0;
    singleDue_ = doubleDue_ = 0;
}

// ---- Arduino-side singleton -------------------------------------------------
namespace {
Engine s_engine;
}  // namespace

void gestureBegin() { s_engine.reset(); }

void gestureSetHandler(Emit handler) { s_engine.emit = std::move(handler); }

void gestureFeed(uint32_t now, const Point* points, int count) {
    s_engine.sample(now, points, count, true, false);
}

void gestureTick(uint32_t now) { s_engine.tick(now); }

}  // namespace gesture