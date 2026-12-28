#include <Renderer/StationaryLightOverlap.h>

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

// 광원 하나가 더하는 값이다(UE).
constexpr float ChannelledWeight = 0.04f;
constexpr float UnchannelledWeight = 0.4f;

// UE ColorizeComplexity의 색(BaseEngine.ini StationaryLightOverlapColors)이다.
constexpr Vec3 OverlapColors[] = {
    {0.0f, 1.0f, 0.127f},   {0.0f, 1.0f, 0.0f},    {0.046f, 0.52f, 0.0f},
    {0.215f, 0.215f, 0.0f}, {0.52f, 0.046f, 0.0f}, {0.7f, 0.0f, 0.0f},
    {1.0f, 0.0f, 0.0f},     {1.0f, 0.0f, 0.5f},    {1.0f, 0.9f, 0.9f}};
constexpr uint32 OverlapColorCount = sizeof(OverlapColors) / sizeof(OverlapColors[0]);

shader::ShaderFloat4 SphereOf(const RenderOverlapLight& light,
                              const Vec3d& cameraLocation) noexcept {
    if (light.kind == RenderLightKind::Directional) {
        return shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
    }

    const Vec3d translated = light.position - cameraLocation;
    return shader::ShaderFloat4{static_cast<float>(translated.x), static_cast<float>(translated.y),
                                static_cast<float>(translated.z),
                                static_cast<float>(1.0 / light.attenuationRadius)};
}

shader::ShaderFloat4 ConeOf(const RenderOverlapLight& light) noexcept {
    if (light.kind != RenderLightKind::Spot) {
        return shader::ShaderFloat4{0.0f, 0.0f, 0.0f, RenderPointLightCosOuterCone};
    }

    return shader::ShaderFloat4{static_cast<float>(light.direction.x),
                                static_cast<float>(light.direction.y),
                                static_cast<float>(light.direction.z), light.cosOuterConeAngle};
}

bool Reaches(const RenderOverlapLight& light, const Vec3d& worldPosition) noexcept {
    if (light.kind == RenderLightKind::Directional) {
        return true;
    }

    const Vec3d offset = worldPosition - light.position;
    const double reach = offset.Length();
    if (!(reach < light.attenuationRadius)) {
        return false;
    }

    return light.kind != RenderLightKind::Spot ||
           Dot(light.direction, offset) >= static_cast<double>(light.cosOuterConeAngle) * reach;
}

} // namespace

StationaryLightOverlapCount CountStationaryLightOverlap(Span<const RenderOverlapLight> lights,
                                                        const Vec3d& worldPosition) noexcept {
    StationaryLightOverlapCount count;
    for (const RenderOverlapLight& light : lights) {
        if (!Reaches(light, worldPosition)) {
            continue;
        }

        if (light.shadowMapChannel != RenderNoShadowMapChannel) {
            ++count.withChannel;
        } else {
            ++count.withoutChannel;
        }
    }

    return count;
}

Vec3 ReferenceStationaryLightOverlapColor(const StationaryLightOverlapCount& count) noexcept {
    const float complexity = ChannelledWeight * static_cast<float>(count.withChannel) +
                             UnchannelledWeight * static_cast<float>(count.withoutChannel);
    const float value = math::Clamp(complexity, 0.0f, 0.999f);
    const float low = value * 18.0f;
    const float high = (value - 1.0f / 3.0f) * 3.0f;
    const float cell = low < 6.0f ? low : 6.0f + high;
    const uint32 index = math::Min(static_cast<uint32>(cell), OverlapColorCount - 2);
    const float fraction = cell - static_cast<float>(index);
    return OverlapColors[index] * (1.0f - fraction) + OverlapColors[index + 1] * fraction;
}

uint32 PackStationaryLightOverlap(Span<const RenderOverlapLight> lights,
                                  const Vec3d& cameraLocation,
                                  Span<shader::ShaderFloat4> out) noexcept {
    ROCKS_ASSERT(out.Size() == lights.Size() * StationaryLightOverlapVectorsPerLight);
    usize next = 0;
    uint32 channelled = 0;
    for (const bool withChannel : {true, false}) {
        for (const RenderOverlapLight& light : lights) {
            if ((light.shadowMapChannel != RenderNoShadowMapChannel) != withChannel) {
                continue;
            }

            out[next++] = SphereOf(light, cameraLocation);
            out[next++] = ConeOf(light);
            channelled += withChannel ? 1u : 0u;
        }
    }

    return channelled;
}

} // namespace rocks::render
