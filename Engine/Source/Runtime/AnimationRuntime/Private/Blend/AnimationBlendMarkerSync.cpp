#include "AnimationBlendSampleTime.h"

#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <AnimationRuntime/Blend/AnimationBlendMarkerSync.h>
#include <AnimationRuntime/SyncMarkerCoordinate.h>
#include <AnimationRuntime/SyncMarkerPlace.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {
namespace animation_blend_marker_sync {

using animation_blend_detail::ClampDistance;
using animation_blend_detail::ClipSeconds;
using animation_blend_detail::RateScaleOf;
using animation_blend_detail::WrappedValue;
using animation_blend_detail::WrapToLength;

const AnimationClipData& ClipOf(const AnimationBlendData& data, uint32 sample) noexcept {
    return *data.clips[data.samples[sample].clip].data;
}

// 표본의 클립 시간에 놓인 재생 위치다.
double PositionOf(const AnimationBlendSample& sample, const AnimationClipData& clip,
                  double seconds) noexcept {
    const double ratio = seconds / static_cast<double>(clip.playLength);
    return RateScaleOf(sample, clip) < 0.0 ? 1.0 - ratio : ratio;
}

// 마커로 맞추는 표본인지다. 같은 클립을 한 장만 쓰는 표본은 아니다.
bool HasMarkers(const AnimationBlendData& data, uint32 sample) noexcept {
    return data.markers.IsUsable() &&
           animation_blend_detail::IsMovingSample(data.samples[sample], ClipOf(data, sample)) &&
           data.markers.tracks[data.samples[sample].clip].count > 0;
}

const AnimationBlendMarkerTrack& TrackOf(const AnimationBlendData& data, uint32 sample) noexcept {
    return data.markers.tracks[data.samples[sample].clip];
}

SyncMarkerTimes TimesOf(const AnimationBlendData& data, uint32 sample, bool loop) noexcept {
    const AnimationBlendMarkerTrack& track = TrackOf(data, sample);
    SyncMarkerTimes times;
    times.seconds = data.markers.seconds.View().Slice(track.first, track.count);
    times.playLength = static_cast<double>(ClipOf(data, sample).playLength);
    times.loop = loop;
    return times;
}

// 클립의 마커 좌표에 이 값을 더하면 공통 순서로 잰 자리다.
double PhaseOffset(const AnimationBlendData& data, uint32 sample) noexcept {
    return static_cast<double>(TrackOf(data, sample).phase);
}

// 이 비율 × 클립 길이보다 가까운 두 시간은 같은 자리다. 밖에서 구간을 만들며 생긴 반올림이다.
constexpr double SamePlaceRatio = 1.0e-9;

} // namespace animation_blend_marker_sync

Result<void> AnimationBlendMarkerSync::Initialize(const AnimationBlendData& data) noexcept {
    AnimationBlendMarkerSync created(states_.GetAllocator());
    // 마커를 쓰지 않으면 상태가 필요 없다.
    if (auto sized = created.states_.TryResize(data.markers.IsUsable() ? data.samples.Size() : 0);
        !sized) {
        return sized;
    }

    *this = Move(created);
    return Result<void>::Success();
}

void AnimationBlendMarkerSync::Reset() noexcept {
    // 상태의 번호는 늘 step_ 이하이므로 하나 올리면 모두 지난 것이 된다.
    ++step_;
    synced_ = false;
}

uint32 AnimationBlendMarkerSync::FindLeader(const AnimationBlendData& data,
                                            Span<const AnimationBlendWeight> weights) noexcept {
    for (const AnimationBlendWeight& weight : weights) {
        if (weight.weight > ZeroAnimationBlendWeight &&
            animation_blend_marker_sync::HasMarkers(data, weight.sample)) {
            return weight.sample;
        }
    }

    return NoAnimationBlendSample;
}

AnimationBlendMarkerSync::LeaderStart
AnimationBlendMarkerSync::FindStart(const AnimationBlendData& data, uint32 leader, double position,
                                    bool loop) const noexcept {
    using namespace animation_blend_marker_sync;
    ROCKS_ASSERT(leader < states_.Size() && states_.Size() == data.samples.Size());
    const SyncMarkerTimes times = TimesOf(data, leader, loop);
    const double here = ClipSeconds(data.samples[leader], ClipOf(data, leader), position);
    if (!synced_) {
        return {here, SyncMarkerCoordinate(times, here)};
    }

    const State& lead = states_[leader];
    if (lead.step != step_) {
        // 따르지 않던 표본이다. phase_는 지난 진행의 반복 여부로 잰 값이고, 처음과 끝 구간에서
        // 좌표가 다르다.
        const double phase = loop == loop_
                                 ? phase_
                                 : SyncMarkerCoordinate(TimesOf(data, leader_, loop),
                                                        states_[leader_].travel.endSeconds) +
                                       PhaseOffset(data, leader_);
        const SyncMarkerPlace place = FindNearestSyncMarker(
            times, data.markers.period, phase - PhaseOffset(data, leader), here);
        return {place.seconds, place.coordinate};
    }

    if (loop != loop_) {
        return {lead.travel.endSeconds, SyncMarkerCoordinate(times, lead.travel.endSeconds)};
    }

    // 따르는 동안 처음이나 끝을 넘은 만큼은 이끌기 시작할 때 버린다.
    return {lead.travel.endSeconds,
            loop ? lead.coordinate
                 : math::Clamp(lead.coordinate, -1.0, static_cast<double>(times.seconds.Size()))};
}

double AnimationBlendMarkerSync::StartSeconds(const AnimationBlendData& data, uint32 leader,
                                              double position, bool loop) const noexcept {
    return FindStart(data, leader, position, loop).seconds;
}

// 새 진행을 시작하고, 이끄는 표본을 start에, 나머지를 같은 마커 지점에 놓는다. keepsPlaces가 참이면
// 앞 진행에 있던 표본은 그 자리에 둔다. 새로 나타난 표본은 재생 위치 position에서 찾는다.
void AnimationBlendMarkerSync::AlignAll(const AnimationBlendData& data,
                                        Span<const AnimationBlendWeight> weights, uint32 leader,
                                        const LeaderStart& start, double position, bool keepsPlaces,
                                        bool loop) noexcept {
    using namespace animation_blend_marker_sync;
    BeginStep();
    State& lead = states_[leader];
    lead.travel.endSeconds = start.seconds;
    lead.coordinate = start.coordinate;
    const double phase = lead.coordinate + PhaseOffset(data, leader);
    for (const AnimationBlendWeight& weight : weights) {
        const uint32 sample = weight.sample;
        const bool isKnown = synced_ && WasInLastStep(sample);
        if (sample == leader || !HasMarkers(data, sample) || (isKnown && keepsPlaces)) {
            continue;
        }

        const double near = isKnown
                                ? states_[sample].travel.endSeconds
                                : ClipSeconds(data.samples[sample], ClipOf(data, sample), position);
        Align(data, sample, phase, near, loop);
    }
}

// 이끄는 표본을 target으로 보내고, 좌표가 간 만큼 나머지를 보낸다.
void AnimationBlendMarkerSync::MoveAll(const AnimationBlendData& data,
                                       Span<const AnimationBlendWeight> weights, uint32 leader,
                                       const LeaderEnd& target, bool loop) noexcept {
    using namespace animation_blend_marker_sync;
    const SyncMarkerTimes leaderTimes = TimesOf(data, leader, loop);
    State& lead = states_[leader];
    const double endCoordinate = SyncMarkerCoordinate(leaderTimes, target.end);
    const bool isStill = target.laps == 0.0 && target.end == target.start;
    // 처음과 끝을 같은 자리로 보고 건너뛴 만큼은 나머지에게 움직임이 아니다.
    const bool keepsCoordinate = isStill && target.end == lead.travel.endSeconds;
    const double moved = isStill
                             ? 0.0
                             : endCoordinate - lead.coordinate +
                                   target.laps * static_cast<double>(leaderTimes.seconds.Size());
    for (const AnimationBlendWeight& weight : weights) {
        if (weight.sample != leader && HasMarkers(data, weight.sample)) {
            MoveTo(data, weight.sample, states_[weight.sample].coordinate + moved, loop);
        }
    }

    lead.travel = {target.start, target.end, CountClipTravelLoops(target.laps)};
    lead.coordinate = keepsCoordinate ? lead.coordinate : endCoordinate;
    lead.step = step_;
    phase_ = lead.coordinate + PhaseOffset(data, leader);
    synced_ = true;
    leader_ = leader;
    loop_ = loop;
}

AnimationBlendPositionMove AnimationBlendMarkerSync::Follow(
    const AnimationBlendData& data, Span<const AnimationBlendWeight> weights, uint32 leader,
    double position, double deltaSeconds, double rate, bool loop) noexcept {
    using namespace animation_blend_marker_sync;
    // 이끄는 표본이 그대로면 지난 위치를 그대로 돌려준다. 다시 나누면 반올림이 달라질 수 있다.
    const bool keepsPosition = !synced_ || leader == leader_;
    AlignAll(data, weights, leader, FindStart(data, leader, position, loop), position,
             synced_ && loop == loop_, loop);
    const AnimationBlendSample& sample = data.samples[leader];
    const AnimationClipData& clip = ClipOf(data, leader);
    const double length = static_cast<double>(clip.playLength);
    const double scale = RateScaleOf(sample, clip);
    const double start = states_[leader].travel.endSeconds;
    const WrappedValue end =
        WrapToLength(start + ClampDistance(deltaSeconds * (rate * scale), length), length, loop);
    MoveAll(data, weights, leader, {start, end.value, end.laps}, loop);

    const ClipTravel& travel = states_[leader].travel;
    const double from = keepsPosition ? position : PositionOf(sample, clip, start);
    return {from, travel.Moved() ? PositionOf(sample, clip, end.value) : from,
            scale < 0.0 ? -travel.loops : travel.loops};
}

AnimationBlendPositionMove
AnimationBlendMarkerSync::FollowTo(const AnimationBlendData& data,
                                   Span<const AnimationBlendWeight> weights, uint32 leader,
                                   const AnimationBlendPositionMove& move, bool loop) noexcept {
    using namespace animation_blend_marker_sync;
    const bool keepsPosition = !synced_ || leader == leader_;
    AlignAll(data, weights, leader, FindStart(data, leader, move.from, loop), move.from,
             synced_ && loop == loop_, loop);
    const AnimationBlendSample& sample = data.samples[leader];
    const AnimationClipData& clip = ClipOf(data, leader);
    const ClipTravel travel =
        TravelClipTo(states_[leader].travel.endSeconds, ClipSeconds(sample, clip, move.to),
                     static_cast<double>(clip.playLength), loop);
    MoveAll(data, weights, leader,
            {travel.startSeconds, travel.endSeconds, static_cast<double>(travel.loops)}, loop);
    if (keepsPosition) {
        return move;
    }

    return {PositionOf(sample, clip, travel.startSeconds), move.to,
            RateScaleOf(sample, clip) < 0.0 ? -travel.loops : travel.loops};
}

AnimationBlendPositionMove AnimationBlendMarkerSync::FollowWith(
    const AnimationBlendData& data, Span<const AnimationBlendWeight> weights, uint32 leader,
    double position, const ClipTravel& travel, bool loop) noexcept {
    using namespace animation_blend_marker_sync;
    const AnimationBlendSample& sample = data.samples[leader];
    const AnimationClipData& clip = ClipOf(data, leader);
    const double length = static_cast<double>(clip.playLength);
    LeaderStart start = FindStart(data, leader, position, loop);
    const bool jumps = math::Abs(travel.startSeconds - start.seconds) > SamePlaceRatio * length;
    if (jumps) {
        start = {travel.startSeconds,
                 SyncMarkerCoordinate(TimesOf(data, leader, loop), travel.startSeconds)};
    }

    const double from = !jumps && (!synced_ || leader == leader_)
                            ? position
                            : PositionOf(sample, clip, start.seconds);
    AlignAll(data, weights, leader, start, jumps ? from : position,
             synced_ && loop == loop_ && !jumps, loop);
    const double end = travel.Moved() ? travel.endSeconds : start.seconds;
    MoveAll(data, weights, leader, {start.seconds, end, static_cast<double>(travel.loops)}, loop);
    return {from, travel.Moved() ? PositionOf(sample, clip, end) : from,
            RateScaleOf(sample, clip) < 0.0 ? -travel.loops : travel.loops};
}

void AnimationBlendMarkerSync::MatchPhases(const AnimationBlendData& data,
                                           Span<const AnimationBlendWeight> weights, uint32 leader,
                                           const AnimationBlendPositionMove& move,
                                           bool loop) noexcept {
    using namespace animation_blend_marker_sync;
    ROCKS_ASSERT(leader < states_.Size() && states_.Size() == data.samples.Size());
    Reset();
    const AnimationBlendSample& leaderSample = data.samples[leader];
    const AnimationClipData& leaderClip = ClipOf(data, leader);
    const SyncMarkerTimes leaderTimes = TimesOf(data, leader, loop);
    const double origin = SyncMarkerCoordinate(leaderTimes, 0.0);
    // 재생 위치까지 이끄는 표본의 좌표가 0초부터 간 거리다.
    const auto passed = [&](double position) noexcept {
        return SyncMarkerCoordinate(leaderTimes, ClipSeconds(leaderSample, leaderClip, position)) -
               origin;
    };
    const uint32 leaderCount = TrackOf(data, leader).count;
    // 이끄는 클립이 돈 바퀴다. 배율이 음수면 재생 위치와 반대로 돈다.
    const int32 leaderLoops =
        RateScaleOf(leaderSample, leaderClip) < 0.0 ? -move.loops : move.loops;
    for (const AnimationBlendWeight& weight : weights) {
        const uint32 sample = weight.sample;
        if (!HasMarkers(data, sample)) {
            continue;
        }

        State& state = states_[sample];
        state.step = step_;
        if (sample == leader) {
            state.travel = {ClipSeconds(leaderSample, leaderClip, move.from),
                            ClipSeconds(leaderSample, leaderClip, move.to), leaderLoops};
            continue;
        }

        const SyncMarkerTimes times = TimesOf(data, sample, loop);
        const double first =
            FindNearestSyncMarker(times, data.markers.period,
                                  origin + PhaseOffset(data, leader) - PhaseOffset(data, sample),
                                  0.0)
                .coordinate;
        const uint32 count = TrackOf(data, sample).count;
        const bool isWhole = leaderCount % count == 0;
        // 온전한 바퀴를 돌지 않으면 재생 위치가 바퀴를 넘을 때 뛴다. 뛴 뒤의 구간만 남긴다.
        const double from = isWhole || move.loops == 0 ? move.from : (move.loops > 0 ? 0.0 : 1.0);
        const SyncMarkerPlace start = PlaceSyncMarker(times, first + passed(from));
        const SyncMarkerPlace end = PlaceSyncMarker(times, first + passed(move.to));
        const double cycles =
            isWhole ? static_cast<double>(leaderLoops) * static_cast<double>(leaderCount / count)
                    : 0.0;
        state.travel = {start.seconds, end.seconds,
                        CountClipTravelLoops(end.laps - start.laps + cycles)};
    }
}

const ClipTravel* AnimationBlendMarkerSync::Travel(uint32 sample) const noexcept {
    return sample < states_.Size() && states_[sample].step == step_ ? &states_[sample].travel
                                                                    : nullptr;
}

void AnimationBlendMarkerSync::BeginStep() noexcept {
    ++step_;
}

bool AnimationBlendMarkerSync::WasInLastStep(uint32 sample) const noexcept {
    return states_[sample].step + 1 == step_;
}

// 표본을 phase와 같은 지점 가운데 near초에 가장 가까운 곳에 놓는다.
void AnimationBlendMarkerSync::Align(const AnimationBlendData& data, uint32 sample, double phase,
                                     double near, bool loop) noexcept {
    using namespace animation_blend_marker_sync;
    const SyncMarkerPlace place = FindNearestSyncMarker(
        TimesOf(data, sample, loop), data.markers.period, phase - PhaseOffset(data, sample), near);
    states_[sample].coordinate = place.coordinate;
    states_[sample].travel.endSeconds = place.seconds;
}

// 표본을 지난 자리에서 coordinate까지 보내고 지나간 구간을 남긴다.
void AnimationBlendMarkerSync::MoveTo(const AnimationBlendData& data, uint32 sample,
                                      double coordinate, bool loop) noexcept {
    using namespace animation_blend_marker_sync;
    State& state = states_[sample];
    const double start = state.travel.endSeconds;
    state.step = step_;
    // 멈춰 있으면 반올림으로도 움직이지 않는다.
    if (coordinate == state.coordinate) {
        state.travel = {start, start, 0};
        return;
    }

    const SyncMarkerPlace place = PlaceSyncMarker(TimesOf(data, sample, loop), coordinate);
    state.coordinate = place.coordinate;
    state.travel = {start, place.seconds, CountClipTravelLoops(place.laps)};
}

} // namespace rocks
