#include <IgnisCore/Volume/BakeVolumeSampler.h>

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeLayerList.h>
#include <IgnisCore/Estimate/BakeSequence.h>

namespace rocks::ignis {

namespace BakeVolumeSampler_cpp {

// 자리를 뽑는 표본열의 salt다. 0과 1은 반구 번호다.
constexpr uint32 PositionSalt = BakeVolumeHemisphereCount;

// 볼륨의 directional 가림 층은 그림자 채널 0의 광원 하나를 담는다(Docs/Design/Renderer
// 30.6.10절).
uint32 FindShadowLight(const BakeScene& scene, uint32 none) noexcept {
    for (usize index = 0; index < scene.lights.Size(); ++index) {
        const BakeLight& light = scene.lights[index];
        if (light.type == BakeLightType::Directional &&
            light.mobility == BakeLightMobility::Stationary && light.castShadow &&
            scene.shadowChannels[index] == 0) {
            return static_cast<uint32>(index);
        }
    }

    return none;
}

} // namespace BakeVolumeSampler_cpp

BakeVolumeSampler::BakeVolumeSampler(const BakeTraceScene& trace, const BakeLighting& lighting,
                                     const BakeRayQuery& query) noexcept
    : trace_(&trace), lighting_(&lighting), query_(&query), estimator_(trace, lighting, query),
      shadowLight_(BakeVolumeSampler_cpp::FindShadowLight(trace.Scene(), lighting.EmitterCount())) {
}

void BakeVolumeSampler::Add(const BakeVolumePoint& point, uint32 sample,
                            BakeVolumeAccumulator& out) const noexcept {
    using namespace BakeVolumeSampler_cpp;
    const uint64 sceneSeed = trace_->Scene().settings.seed;
    BakeSequence positions(BakeVolumePointSeed(sceneSeed, point.gridPoint, PositionSalt), sample);
    const Vec3 position = PositionOf(point, positions.Next4D(), out);
    for (uint32 hemisphere = 0; hemisphere < BakeVolumeHemisphereCount; ++hemisphere) {
        const uint32 seed = BakeVolumePointSeed(sceneSeed, point.gridPoint, hemisphere);
        const BakeVolumePathSample path =
            estimator_.EstimateVolume(position, hemisphere == 0, BakeSequence(seed, sample));
        out.hemispheres[hemisphere].Add(path);
        out.overflowRays += path.overflowRays;
    }

    if (sample < BakeVolumeShadowSamples && shadowLight_ != lighting_->EmitterCount()) {
        AddShadow(position, positions.Next4D(), out);
    }
}

Vec3 BakeVolumeSampler::PositionOf(const BakeVolumePoint& point, const BakeSample4& random,
                                   BakeVolumeAccumulator& out) const noexcept {
    const Vec3 center(point.position);
    const Vec3d offset = Vec3d(random.x - 0.5, random.y - 0.5, random.z - 0.5) * point.spacing;
    const Vec3 target(point.position + offset);
    const Vec3 path = target - center;
    const float distance = path.Length();
    if (!(distance > 0.0f)) {
        return center;
    }

    const BakeRay ray{
        .origin = center, .direction = path * (1.0f / distance), .maxDistance = distance};
    const BakeRayHit hit = query_->TraceClosest(ray);
    out.overflowRays += hit.isOverflow ? 1u : 0u;
    return hit.IsHit() ? center : target;
}

void BakeVolumeSampler::AddShadow(const Vec3& position, const BakeSample4& random,
                                  BakeVolumeAccumulator& out) const noexcept {
    const BakeLightSample light =
        lighting_->Sample(shadowLight_, position, random.y, random.z, BakeLightUse::Direct);
    const BakeRay ray{
        .origin = position, .direction = light.direction, .maxDistance = trace_->MaxDistance()};
    ++out.shadowSampleCount;
    out.shadowOpenCount += query_->TraceOccluder(ray) < 0.0f ? 1u : 0u;
}

} // namespace rocks::ignis
