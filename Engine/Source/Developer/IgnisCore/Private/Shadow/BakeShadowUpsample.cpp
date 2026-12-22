#include <IgnisCore/Backend/BakeShadowUpsample.h>

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/DeterministicBody.h>

#include "../Estimate/BakeTexelTriangleReader.h"
#include "BakeCellBits.h"
#include "BakeShadowDistance.h"

namespace rocks::ignis {

namespace BakeShadowUpsample_cpp {

// 품질마다의 값이다(UE BaseLightmass.ini ApproximateHighResTexelsPerMaxTransitionDistance 50 ×
// 배율과 MinDistanceFieldUpsampleFactor).
struct QualityValues {
    double texelsPerTransition = 0.0;
    uint32 minimum = 1;
};

QualityValues ValuesOf(LightBakeQuality quality) noexcept {
    switch (quality) {
    case LightBakeQuality::Preview:
        return QualityValues{50.0, 3};
    case LightBakeQuality::Medium:
        return QualityValues{150.0, 3};
    case LightBakeQuality::High:
    case LightBakeQuality::Production:
        break;
    }

    return QualityValues{300.0, 5};
}

// 삼각형마다의 (UV texel 넓이의 두 배 / 장면 넓이)의 평균이다. UE처럼 퇴화 삼각형은 합에서만
// 빠진다.
double MeasureDensity(const BakeTexelTriangleReader& reader) noexcept {
    // UE DELTA다(cm²).
    constexpr double MinimumArea = 1.0e-5;
    double sum = 0.0;
    for (uint32 triangle = 0; triangle < reader.TriangleCount(); ++triangle) {
        BakeTexelTriangle texels;
        const double area = 0.5 * reader.FrontOf(triangle).Length();
        if (area > MinimumArea && reader.Read(triangle, texels)) {
            sum +=
                math::Abs(BakeTexelEdge(texels.corners[0], texels.corners[1], texels.corners[2])) /
                area;
        }
    }

    // 평균이 아니라 합으로 본다(UE). 평균으로 보면 큰 바닥처럼 성긴 메시가 배율 1이 된다.
    constexpr double MinimumSum = 1.0e-5;
    return sum > MinimumSum ? sum / reader.TriangleCount() : 0.0;
}

uint32 Measure(const BakeScene& scene, uint32 allocation) noexcept {
    // 정수로 바꾸기 전에 자르는 값이다. 어차피 BakeMaxShadowUpsample로 잘린다.
    constexpr double MaximumTarget = 1000.0;
    const BakeAllocation& target = scene.allocations[allocation];
    const BakeInstance& instance = scene.instances[target.instance];
    const double density = MeasureDensity(
        BakeTexelTriangleReader(scene.meshes[instance.mesh], instance, target.resolution));
    if (density == 0.0) {
        return 1;
    }

    // 밀도가 같은 직각 이등변 삼각형의 한 변(cm마다의 texel)이다.
    const double side = math::Sqrt(2.0 * density);
    const QualityValues values = ValuesOf(scene.settings.quality);
    const uint32 factor = static_cast<uint32>(math::Min(
        values.texelsPerTransition / (side * BakeShadowTransitionDistance), MaximumTarget));
    return math::Clamp(factor - factor % 2 + 1, values.minimum, BakeMaxShadowUpsample);
}

} // namespace BakeShadowUpsample_cpp

uint32 MeasureBakeShadowUpsample(const BakeScene& scene, uint32 allocation) noexcept {
    uint32 upsample = 1;
    RunDeterministicBody(
        [&]() noexcept { upsample = BakeShadowUpsample_cpp::Measure(scene, allocation); });
    return upsample;
}

} // namespace rocks::ignis
