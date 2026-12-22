#include <Renderer/ExposureIlluminance.h>

#include <Core/Math/MathUtility.h>

// illuminance 노출의 선택·사각형·CPU 참조다(Docs/Design/Renderer 51.4.6절 PP1f4).
namespace rocks::render {

namespace {

int32 ClampFactor(int32 factor) noexcept {
    return math::Clamp(factor, MinExposureIlluminanceDownscaleFactor,
                       MaxExposureIlluminanceDownscaleFactor);
}

int32 DivideRoundUp(int32 value, int32 divisor) noexcept {
    return (value + divisor - 1) / divisor;
}

} // namespace

bool UsesExposureIlluminance(const ExposureIlluminanceOptions& options,
                             AutoExposureMethod method) noexcept {
    return options.ignoreMaterials && method == AutoExposureMethod::Histogram;
}

IntVec2 ExposureIlluminanceExtent(IntVec2 sceneExtent, int32 factor) noexcept {
    const int32 divisor = ClampFactor(factor);
    return IntVec2(math::Max(DivideRoundUp(sceneExtent.x, divisor), 1),
                   math::Max(DivideRoundUp(sceneExtent.y, divisor), 1));
}

ExposureIlluminanceRect ExposureIlluminanceViewRect(IntVec2 viewRectMin, IntVec2 viewSize,
                                                    int32 factor) noexcept {
    const int32 divisor = ClampFactor(factor);
    ExposureIlluminanceRect rect;
    rect.min = IntVec2(viewRectMin.x / divisor, viewRectMin.y / divisor);
    const IntVec2 end(DivideRoundUp(viewRectMin.x + viewSize.x, divisor),
                      DivideRoundUp(viewRectMin.y + viewSize.y, divisor));
    rect.size = IntVec2(math::Max(end.x - rect.min.x, 1), math::Max(end.y - rect.min.y, 1));
    return rect;
}

IntVec2 ExposureIlluminanceSceneTexel(IntVec2 texel, IntVec2 rectSize, IntVec2 viewRectMin,
                                      IntVec2 viewSize) noexcept {
    const auto axis = [](int32 at, int32 size, int32 sceneMin, int32 sceneSize) noexcept {
        // 정수 식이다 — (at + 0.5) × 장면 ÷ 사각형이 정수에 맞아떨어질 때(반해상도) float 나눗셈의
        // 반올림에 기대지 않는다. 셰이더(ExposureIlluminanceCommon.rsh)와 같다.
        const uint32 position = (2u * static_cast<uint32>(at) + 1u) *
                                static_cast<uint32>(sceneSize) / (2u * static_cast<uint32>(size));
        return sceneMin + math::Min(static_cast<int32>(position), sceneSize - 1);
    };
    return IntVec2(axis(texel.x, rectSize.x, viewRectMin.x, viewSize.x),
                   axis(texel.y, rectSize.y, viewRectMin.y, viewSize.y));
}

bool ExposureIlluminanceReconstructs(const ExposureIlluminanceOptions& options,
                                     double diffuseLuminance) noexcept {
    return options.reconstructFromSceneColor &&
           diffuseLuminance > static_cast<double>(options.minBaseColorLuminance);
}

double ReconstructExposureIlluminance(const ExposureIlluminanceOptions& options,
                                      double sceneLuminance, double emissiveLuminance,
                                      double albedoLuminance) noexcept {
    // 하한이 0이어도 재구성하는 픽셀은 확산 albedo가 하한보다 밝아 분모가 0이 아니다.
    const double denominator =
        math::Max(albedoLuminance, static_cast<double>(options.minBaseColorLuminance));
    return math::Max(sceneLuminance - emissiveLuminance, 0.0) / denominator;
}

double ExposureIlluminanceToLuminance(const ExposureIlluminanceOptions& options,
                                      double illuminance) noexcept {
    const double scale = static_cast<double>(options.luminanceScale);
    return illuminance *
           (scale + (1.0 - scale) * static_cast<double>(options.minBaseColorLuminance));
}

} // namespace rocks::render
