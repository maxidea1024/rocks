#include <Renderer/RayTracedGiSettings.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

// view가 고르는 횟수의 상한(PostSettings::rayTracedGiMaxBounces)과, CVar의 상한이다.
constexpr uint32 RayTracedGiMaxViewBounces = 8;
constexpr uint32 RayTracedGiMaxBounces = 64;

} // namespace

uint32 RayTracedGiBouncesOf(const RayTracedGiSettings& settings, uint32 view) noexcept {
    return settings.maxBounces >= 0
               ? math::Min(static_cast<uint32>(settings.maxBounces), RayTracedGiMaxBounces)
               : math::Clamp(view, uint32{1}, RayTracedGiMaxViewBounces);
}

IntVec2 RayTracedGiSizeOf(IntVec2 renderSize, uint32 downsample) noexcept {
    if (renderSize.x <= 0 || renderSize.y <= 0) {
        return IntVec2{0, 0};
    }

    const int32 factor = static_cast<int32>(math::Max(downsample, uint32{1}));
    return IntVec2{(renderSize.x + factor - 1) / factor, (renderSize.y + factor - 1) / factor};
}

} // namespace rocks::render
