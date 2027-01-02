#include "NetPlacementTrack.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::net {
namespace {

// 서 있던 것이 움직이기 시작할 때 잇는 가장 긴 시간이다.
constexpr double MaxStartSeconds = 0.25;
// 마지막 표본에서 이만큼 지나도 새것이 없으면 그 자리에 선 것이다.
constexpr double StuckSeconds = 0.5;
// 이보다 작게 남은 차이는 보이지 않는다.
constexpr double SettledDistance = 0.01;
constexpr double SettledTurnDot = 1.0 - 1.0e-9;

double SpeedOf(const Vec3d& velocity) noexcept {
    return velocity.IsFinite() ? velocity.Length() : 0.0;
}

bool IsSamePlace(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

} // namespace

bool NetPlaceSample::HasSameContent(const NetPlaceSample& other) const noexcept {
    return link == other.link && teleports == other.teleports && velocity == other.velocity &&
           IsSamePlace(transform, other.transform);
}

NetPlaceLink NetPlaceLink::Of(const NetPlacement& placement) noexcept {
    return {.mode = placement.mode,
            .target = placement.target,
            .declared = placement.declared,
            .welded = placement.welded,
            .absolute = placement.absolute,
            .parent = placement.parent.Handle(),
            .part = placement.part.Handle(),
            .socket = placement.socket};
}

NetPlacementTrack::NetPlacementTrack(Allocator& allocator, const NetPlaceSample& here,
                                     const NetViewTime& now) noexcept
    : base_(here), next_(allocator), now_(now), isStuck_(now.Since(here.tick) > 0.0) {
}

bool NetPlacementTrack::CanBlend() const noexcept {
    return !next_.IsEmpty() && !next_[0].jumps;
}

double NetPlacementTrack::BlendAt(const NetViewTime& at) const noexcept {
    const NetPlaceSample& to = next_[0];
    const double passed = at.Since(to.tick) + to.span;
    return to.span > 0.0 ? math::Min(math::Max(passed / to.span, 0.0), 1.0)
                         : (passed < 0.0 ? 0.0 : 1.0);
}

bool NetPlacementTrack::IsContinuous(const NetPlaceSample& last,
                                     const NetPlaceSample& to) noexcept {
    const double speed = math::Max(SpeedOf(last.velocity), SpeedOf(to.velocity));
    const double moved = (to.transform.translation - last.transform.translation).Length();
    return to.link == last.link && to.teleports == last.teleports &&
           moved <= JumpDistance + JumpSeconds * math::Max(speed, last.speed);
}

Transform NetPlacementTrack::PlaceAt(const NetViewTime& at,
                                     const NetTrackSettings& settings) const noexcept {
    const Transform& from = base_.transform;
    if (CanBlend()) {
        const double blend = BlendAt(at);
        const Transform& to = next_[0].transform;
        Transform result = from;
        if (blend >= 1.0) {
            result = to;
        } else if (blend > 0.0) {
            result.translation = Lerp(from.translation, to.translation, blend);
            result.rotation = from.rotation == to.rotation
                                  ? from.rotation
                                  : Slerp(from.rotation, to.rotation, blend);
            result.scale = Lerp(from.scale, to.scale, blend);
        }

        return result;
    }

    Transform result = from;
    const double passed = at.Since(base_.tick) * settings.stepSeconds;
    if (base_.link.mode == NetPlacementMode::World && !isStuck_ && passed > 0.0 &&
        base_.velocity.IsFinite()) {
        result.translation += base_.velocity * math::Min(passed, settings.extrapolateSeconds);
    }

    return result;
}

void NetPlacementTrack::KeepDifference(const Transform& before, const Transform& after,
                                       const NetTrackSettings& settings) noexcept {
    if (IsSamePlace(before, after)) {
        return;
    }

    offset_ += before.translation - after.translation;
    turn_ = turn_ * before.rotation * after.rotation.Conjugate();
    const double speed = math::Max(SpeedOf(Newest().velocity), Newest().speed);
    if (settings.halfLifeMs == 0 || !(offset_.Length() <= JumpDistance + JumpSeconds * speed)) {
        offset_ = {};
        turn_ = Quatd::Identity();
        jumps_ = true;
    }
}

void NetPlacementTrack::PopFront() noexcept {
    const NetPlaceSample to = next_[0];
    (void)next_.TryRemoveAt(0);
    if (to.jumps) {
        offset_ = {};
        turn_ = Quatd::Identity();
        jumps_ = true;
    }

    base_ = to;
    isStuck_ = false;
}

void NetPlacementTrack::PassUntil(const NetViewTime& now) noexcept {
    while (!next_.IsEmpty() && now.Since(next_[0].tick) >= 0.0) {
        PopFront();
    }
}

Result<void> NetPlacementTrack::Add(const NetPlaceSample& sample,
                                    const NetTrackSettings& settings) noexcept {
    const bool isReplacing = sample.tick <= Newest().tick;
    if (!isReplacing && next_.Size() < MaxSamples) {
        if (auto reserved = next_.TryEnsureCapacity(next_.Size() + 1); !reserved) {
            return reserved;
        }
    }

    // 보던 시각의 자리가 이 표본으로 달라질 수 있다.
    const Transform before = PlaceAt(now_, settings);
    if (isReplacing) {
        NetPlaceSample& newest = next_.IsEmpty() ? base_ : next_.Last();
        const bool isContinuous =
            sample.teleports == newest.teleports && sample.link == newest.link;
        NetPlaceSample changed = sample;
        changed.tick = newest.tick;
        changed.span = newest.span;
        changed.speed = newest.speed;
        changed.jumps = newest.jumps || !isContinuous;
        newest = changed;
        if (next_.IsEmpty() && !isContinuous) {
            Restart();
            jumps_ = true;
        }
    } else {
        if (next_.Size() == MaxSamples) {
            PopFront();
        }

        const NetPlaceSample& last = Newest();
        const auto gap = static_cast<double>(sample.tick - last.tick);
        NetPlaceSample added = sample;
        added.span = gap;
        if (SpeedOf(last.velocity) == 0.0) {
            const double start = math::Min(math::Max(settings.sendTicks, last.span),
                                           MaxStartSeconds / settings.stepSeconds);
            added.span = math::Min(gap, start);
        }

        // 멀어서 뛴 것도 빠르기를 남긴다. 그래야 빠른 승강기의 다음 것이 이어진다(6.32절).
        if (sample.link == last.link && sample.teleports == last.teleports) {
            added.speed = (sample.transform.translation - last.transform.translation).Length() /
                          math::Min(gap * settings.stepSeconds, MaxSampleSeconds);
        }

        added.jumps = !IsContinuous(last, sample);
        (void)next_.TryPushBack(added);
    }

    PassUntil(now_);
    if (!jumps_) {
        KeepDifference(before, PlaceAt(now_, settings), settings);
    }

    return Result<void>::Success();
}

void NetPlacementTrack::Advance(const NetViewTime& now, const NetTrackSettings& settings) noexcept {
    now_ = now;
    PassUntil(now);
    if (!isStuck_ && next_.IsEmpty() && SpeedOf(base_.velocity) != 0.0 &&
        now.Since(base_.tick) * settings.stepSeconds >= StuckSeconds) {
        const Transform before = PlaceAt(now, settings);
        isStuck_ = true;
        KeepDifference(before, PlaceAt(now, settings), settings);
    }
}

void NetPlacementTrack::Restart() noexcept {
    offset_ = {};
    turn_ = Quatd::Identity();
}

void NetPlacementTrack::ResumeFrom(const Transform& here,
                                   const NetTrackSettings& settings) noexcept {
    Restart();
    isStuck_ = false;
    KeepDifference(here, PlaceAt(now_, settings), settings);
}

NetShownPlace NetPlacementTrack::Show(double elapsedSeconds,
                                      const NetTrackSettings& settings) noexcept {
    const bool hasOffset = !(offset_ == Vec3d{}) || !(turn_ == Quatd::Identity());
    if (hasOffset) {
        const double left =
            settings.halfLifeMs != 0
                ? platform::PlatformMath::Pow(0.5, math::Max(elapsedSeconds, 0.0) * 1000.0 /
                                                       static_cast<double>(settings.halfLifeMs))
                : 0.0;
        offset_ = offset_ * left;
        turn_ = Slerp(Quatd::Identity(), turn_, left);
        if (offset_.Length() < SettledDistance && math::Abs(turn_.w) > SettledTurnDot) {
            offset_ = {};
            turn_ = Quatd::Identity();
        }
    }

    NetShownPlace shown{
        .transform = PlaceAt(now_, settings), .velocity = base_.velocity, .jumps = jumps_};
    if (CanBlend()) {
        shown.velocity = Lerp(base_.velocity, next_[0].velocity, BlendAt(now_));
    }

    shown.transform.translation += offset_;
    if (!(turn_ == Quatd::Identity())) {
        const auto turned = (turn_ * shown.transform.rotation).TryNormalize();
        shown.transform.rotation = turned ? turned.Value() : shown.transform.rotation;
    }

    jumps_ = false;
    return shown;
}

bool NetPlacementTrack::IsSettled() const noexcept {
    const bool isMoving =
        base_.link.mode == NetPlacementMode::World && !isStuck_ && SpeedOf(base_.velocity) != 0.0;
    return next_.IsEmpty() && !isMoving && !jumps_ && offset_ == Vec3d{} &&
           turn_ == Quatd::Identity();
}

} // namespace rocks::net
