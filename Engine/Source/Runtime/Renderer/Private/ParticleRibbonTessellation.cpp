#include <Renderer/ParticleRibbonTessellation.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

// 호의 곡률 반지름 상한이다(약 2.5 km — UE MAX_CURVATURE_FACTOR). 아주 큰 반지름에서 acos의 수치
// 오차를 막는다.
constexpr float MinRibbonStepAngle = 0.002f;
constexpr float MinRibbonCurvature = 1.0e-8f;

// 반지름 curvature인 호를 angle만큼 그릴 때 현과의 차이가 error 안에 드는 나눔 수다.
float RibbonArcSteps(float angle, float curvature, float error) noexcept {
    return angle / math::Max(MinRibbonStepAngle, math::Acos(curvature / (curvature + error)));
}

float RoundHalfUp(float value) noexcept {
    return math::Floor(value + 0.5f);
}

} // namespace

double DistanceToBounds(const Vec3d& center, const Vec3d& extent, const Vec3d& point) noexcept {
    const Vec3d offset = point - center;
    const Vec3d outside(math::Max(math::Abs(offset.x) - extent.x, 0.0),
                        math::Max(math::Abs(offset.y) - extent.y, 0.0),
                        math::Max(math::Abs(offset.z) - extent.z, 0.0));
    return math::Sqrt(Dot(outside, outside));
}

uint32 RibbonTessellationFactor(const RenderRibbonTessellation& tessellation,
                                const ParticleDrawSettings& settings, double distance,
                                double lodDistanceFactor) noexcept {
    const uint32 platformLimit = math::Max(settings.ribbonMaxTessellation, 1u);
    const uint32 limit = tessellation.automatic
                             ? platformLimit
                             : math::Min(platformLimit, math::Max(tessellation.maxFactor, 1u));
    if (!tessellation.automatic && tessellation.constantFactor) {
        return limit;
    }

    if (!settings.ribbonTessellation || limit == 1 ||
        tessellation.segmentCurvature <= MinRibbonCurvature) {
        return 1;
    }

    const float minAngle = tessellation.automatic ? settings.ribbonMinAngle : tessellation.minAngle;
    const float screenError =
        tessellation.automatic || tessellation.screenSpace ? settings.ribbonMaxScreenError : 0.0f;
    // 각만으로 정한 하한이다.
    const float minimum =
        minAngle <= 0.0f
            ? static_cast<float>(limit)
            : math::Max(1.0f, math::Max(tessellation.twistAngle, tessellation.segmentAngle) /
                                  math::Max(MinRibbonCurvature, minAngle));
    const double viewDistance = tessellation.distanceOverride >= 0.0f
                                    ? static_cast<double>(tessellation.distanceOverride)
                                    : distance;
    const double scaled = viewDistance / math::Max(lodDistanceFactor, 1.0e-8);
    const float error =
        math::Max(settings.ribbonMinError,
                  static_cast<float>(math::Min(static_cast<double>(screenError) * scaled, 1.0e30)));
    float steps = RibbonArcSteps(tessellation.segmentAngle, tessellation.segmentCurvature, error);
    if (tessellation.twistAngle > 0.0f && tessellation.twistCurvature > 0.0f) {
        steps = math::Max(
            steps, RibbonArcSteps(tessellation.twistAngle, tessellation.twistCurvature, error));
    }

    // 상한이 하한을 이긴다(UE FMath::Clamp의 순서).
    const float clamped =
        math::Min(math::Max(RoundHalfUp(steps), RoundHalfUp(minimum)), static_cast<float>(limit));
    return static_cast<uint32>(math::Max(clamped, 1.0f));
}

} // namespace rocks::render
