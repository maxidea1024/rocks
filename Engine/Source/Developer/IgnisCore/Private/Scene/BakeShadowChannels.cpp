#include <IgnisCore/Scene/BakeShadowChannels.h>

#include <Core/Algorithms.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

#include "BakeLightBounds.h"

namespace rocks {

namespace BakeShadowChannels_cpp {

namespace {

// 채널을 정하는 순서의 한 자리다.
struct Candidate {
    uint32 light = 0;
    uint32 overlaps = 0;
    bool isDirectional = false;
};

bool Overlap(const BakeLight& left, const BakeLight& right) noexcept {
    if (left.type == BakeLightType::Directional || right.type == BakeLightType::Directional) {
        return true;
    }

    return ignis::DoesBakeLightReachSphere(left, ignis::BakeLightSphere(right)) &&
           ignis::DoesBakeLightReachSphere(right, ignis::BakeLightSphere(left));
}

// directional 먼저, 겹침이 많은 순서, 광원 번호 순서다(번호가 달라 같은 자리는 없다).
bool CandidateLess(const Candidate& left, const Candidate& right) noexcept {
    if (left.isDirectional != right.isDirectional) {
        return left.isDirectional;
    }

    if (left.overlaps != right.overlaps) {
        return left.overlaps > right.overlaps;
    }

    return left.light < right.light;
}

// 겹치는 광원이 쓰지 않은 가장 낮은 채널이다.
int32 FreeChannelOf(const BakeScene& scene, Span<const Candidate> assigned, uint32 light,
                    const Array<int32>& channels) noexcept {
    uint32 used = 0;
    for (const Candidate& other : assigned) {
        const int32 channel = channels[other.light];
        if (channel != NoShadowMapChannel &&
            Overlap(scene.lights[light], scene.lights[other.light])) {
            used |= 1u << static_cast<uint32>(channel);
        }
    }

    for (uint32 channel = 0; channel < StaticShadowChannelCount; ++channel) {
        if ((used & (1u << channel)) == 0) {
            return static_cast<int32>(channel);
        }
    }

    return NoShadowMapChannel;
}

void Assign(const BakeScene& scene, Array<Candidate>& candidates, Array<int32>& channels) noexcept {
    for (usize first = 0; first < candidates.Size(); ++first) {
        for (usize second = first + 1; second < candidates.Size(); ++second) {
            if (Overlap(scene.lights[candidates[first].light],
                        scene.lights[candidates[second].light])) {
                ++candidates[first].overlaps;
                ++candidates[second].overlaps;
            }
        }
    }

    algo::Sort(candidates.View(), CandidateLess);
    for (usize index = 0; index < candidates.Size(); ++index) {
        const uint32 light = candidates[index].light;
        channels[light] =
            FreeChannelOf(scene, Span<const Candidate>(candidates.Data(), index), light, channels);
    }
}

} // namespace

} // namespace BakeShadowChannels_cpp

bool IsShadowChannelCandidate(const BakeLight& light) noexcept {
    return light.mobility == BakeLightMobility::Stationary && light.usesShadowChannel;
}

bool DoBakeLightsOverlap(const BakeLight& left, const BakeLight& right) noexcept {
    bool result = false;
    ignis::RunDeterministicBody(
        [&]() noexcept { result = BakeShadowChannels_cpp::Overlap(left, right); });
    return result;
}

Result<Array<int32>> AssignShadowChannels(const BakeScene& scene, Allocator& allocator) noexcept {
    using namespace BakeShadowChannels_cpp;
    using AssignResult = Result<Array<int32>>;
    Array<int32> channels(allocator);
    Array<Candidate> candidates(allocator);
    if (!channels.TryReserve(scene.lights.Size()) || !candidates.TryReserve(scene.lights.Size())) {
        return AssignResult::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < scene.lights.Size(); ++index) {
        const BakeLight& light = scene.lights[index];
        (void)channels.TryPushBack(NoShadowMapChannel);
        if (IsShadowChannelCandidate(light)) {
            (void)candidates.TryPushBack(
                Candidate{static_cast<uint32>(index), 0, light.type == BakeLightType::Directional});
        }
    }

    ignis::RunDeterministicBody([&]() noexcept { Assign(scene, candidates, channels); });
    return AssignResult::Success(Move(channels));
}

} // namespace rocks
