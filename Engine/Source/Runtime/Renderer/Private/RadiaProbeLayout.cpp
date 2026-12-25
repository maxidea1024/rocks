#include <Renderer/RadiaProbeLayout.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/RadiaProbeLayout.h>

#include "PowerOfTwo.h"

namespace rocks::render {

namespace {

constexpr uint32 RadiaProbeMinTileSize = 4;
constexpr uint32 RadiaProbeMaxTileSize = 64;
constexpr uint32 RadiaProbeMinRaySide = 4;
constexpr uint32 RadiaProbeMaxRaySide = 16;
// 품질이 이 값 이상이면 probe를 두 배로 촘촘히 놓는다.
constexpr float RadiaProbeFineQuality = 6.0f;
// 품질이 이 값 이상이면 픽셀을 흔드는 폭이 절반이다.
constexpr float RadiaGatherSteadyQuality = 4.0f;
// 갱신 속도의 범위다.
constexpr float RadiaGatherMinUpdateSpeed = 0.5f;
constexpr float RadiaGatherMaxUpdateSpeed = 8.0f;
// 거친 반사의 표본 수(Radia/RadiaRoughReflection.rsh)다.
constexpr float RadiaRoughSamples = 4.0f;
// 모든 backend가 만들 수 있는 2D 텍스처 한 변의 상한이다.
constexpr uint32 RadiaProbeMaxAtlasSize = 16384;

static_assert(RadiaProbeMaxRaySide * RadiaProbeMaxRaySide == RadiaProbeMaxRays);

uint32 RaySideOf(const RadiaProbeSettings& settings, float quality) noexcept {
    const float scale = platform::PlatformMath::Sqrt(math::Max(quality, 0.0f));
    const float side = math::Clamp(static_cast<float>(settings.traceResolution) * scale,
                                   static_cast<float>(RadiaProbeMinRaySide),
                                   static_cast<float>(RadiaProbeMaxRaySide));
    return RoundUpToPowerOfTwo(static_cast<uint32>(side + 0.5f));
}

RadiaProbeLayout LayoutOf(const RadiaProbeSettings& settings, uint32 tileSize, uint32 rays,
                          IntVec2 renderSize) noexcept {
    RadiaProbeLayout layout;
    layout.tileSize = tileSize;
    layout.rays = rays;
    layout.width = (static_cast<uint32>(renderSize.x) + tileSize - 1) / tileSize;
    layout.height = (static_cast<uint32>(renderSize.y) + tileSize - 1) / tileSize;
    const float fraction =
        settings.adaptive ? math::Clamp(settings.adaptiveFraction, 0.0f, 1.0f) : 0.0f;
    layout.extraRows = static_cast<uint32>(
        platform::PlatformMath::Ceil(static_cast<float>(layout.height) * fraction));
    const uint32 extra =
        math::Min(static_cast<uint32>(static_cast<float>(layout.TileCount()) * fraction),
                  layout.width * layout.extraRows);
    layout.maxProbes = layout.TileCount() + extra;
    return layout;
}

} // namespace

IntVec2 RadiaProbeLayout::ProbeAtlasSize() const noexcept {
    return IntVec2{static_cast<int32>(width), static_cast<int32>(height + extraRows)};
}

IntVec2 RadiaProbeLayout::RayAtlasSize() const noexcept {
    const IntVec2 probes = ProbeAtlasSize();
    const int32 side = static_cast<int32>(rays);
    return IntVec2{probes.x * side, probes.y * side};
}

IntVec2 RadiaProbeLayout::IrradianceAtlasSize() const noexcept {
    const IntVec2 probes = ProbeAtlasSize();
    const int32 side = static_cast<int32>(rays) + 2;
    return IntVec2{probes.x * side, probes.y * side};
}

uint64 RadiaProbeLayout::MaxRays() const noexcept {
    return uint64{maxProbes} * rays * rays;
}

IntVec2 RadiaProbeLayout::JitterOf(uint32 sequence) const noexcept {
    // Hammersley 수열이다(Math/LowDiscrepancy.rsh Hammersley16, 난수 0).
    const uint32 index = sequence % RadiaProbeSequenceLength;
    uint32 reversed = 0;
    for (uint32 bit = 0; (1u << bit) < RadiaProbeSequenceLength; ++bit) {
        reversed = (reversed << 1) | ((index >> bit) & 1u);
    }

    return IntVec2{static_cast<int32>(index * tileSize / RadiaProbeSequenceLength),
                   static_cast<int32>(reversed * tileSize / RadiaProbeSequenceLength)};
}

RadiaProbeLayout MakeRadiaProbeLayout(const RadiaProbeSettings& settings, float quality,
                                      IntVec2 renderSize) noexcept {
    if (renderSize.x <= 0 || renderSize.y <= 0) {
        return RadiaProbeLayout{};
    }

    const uint32 wanted =
        quality >= RadiaProbeFineQuality ? settings.downsample / 2 : settings.downsample;
    uint32 tileSize = math::Clamp(wanted, RadiaProbeMinTileSize, RadiaProbeMaxTileSize);
    const uint32 rays = RaySideOf(settings, quality);
    RadiaProbeLayout layout = LayoutOf(settings, tileSize, rays, renderSize);
    // 조도 atlas가 가장 크다. 화면이 16384보다 크지 않으면 64까지 가기 전에 들어간다.
    while (tileSize<RadiaProbeMaxTileSize&& static_cast<uint32>(
               math::Max(layout.IrradianceAtlasSize().x, layout.IrradianceAtlasSize().y))>
               RadiaProbeMaxAtlasSize) {
        ++tileSize;
        layout = LayoutOf(settings, tileSize, rays, renderSize);
    }

    return layout;
}

float RadiaGatherJitterWidth(float quality) noexcept {
    return quality >= RadiaGatherSteadyQuality ? 0.5f : 1.0f;
}

float RadiaGatherFrameLimit(const RadiaProbeSettings& settings, float updateSpeed) noexcept {
    const float speed =
        math::Clamp(updateSpeed, RadiaGatherMinUpdateSpeed, RadiaGatherMaxUpdateSpeed);
    return static_cast<float>(settings.temporalMaxFrames) / platform::PlatformMath::Sqrt(speed);
}

float RadiaProbeRoughBlend(uint32 rays) noexcept {
    // 표본 하나가 맡는 입체각(1 ÷ 표본 수)의 원뿔이 칸 몇 개를 덮는가다. 그 수의 log2가 mip이다.
    const float covered = 1.0f / (RadiaRoughSamples * 2.0f * math::Pi<float>);
    const float texels = platform::PlatformMath::Sqrt(covered) * static_cast<float>(rays);
    return math::Clamp(platform::PlatformMath::Log2(math::Max(texels, 1.0f)), 0.0f, 1.0f);
}

uint32 RadiaProbeSequenceOf(const RadiaProbeSettings& settings, uint64 frame) noexcept {
    return settings.fixedJitter < 0 ? static_cast<uint32>(frame)
                                    : static_cast<uint32>(settings.fixedJitter);
}

} // namespace rocks::render
