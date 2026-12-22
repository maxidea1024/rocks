#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <stdio.h>
#include <string.h>

// 장면 CL 물 위 구름(Docs/Design/Renderer 44.5f절 VC6j) 대조다. 물 pass는 하늘·안개·구름 합성 앞이라
// 물 없는 장면 복사본에 구름이 없고 합성은 물 깊이 앞 구름만 덮는다. 물 상자 뒤 구름은 1/2 깊이가
// 물을 빼므로 추적 결과에는 있다.
namespace sandbox {

namespace {

// 색 대조 허용(상대 1%, 절대 1e-3 × 노출), 물 문턱(× 노출), 구름 투과율 문턱, 어긋남 비율 상한,
// 최소 물 픽셀 수, 물 위 최소 구름 텍셀 수다.
constexpr double WaterRelative = 0.01;
constexpr double WaterAbsolute = 1.0e-3;
constexpr double WaterBoxThreshold = 1.0e-3;
constexpr double WaterCloudTransmittance = 0.98;
constexpr double WaterMaxMismatchRatio = 0.02;
constexpr rocks::uint32 WaterMinimumPixels = 100;
constexpr rocks::uint32 WaterMinimumCloudTexels = 16;

double WaterHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec3d WaterRgb(const rocks::Array<rocks::uint8>& bytes, rocks::usize pixel) noexcept {
    return rocks::Vec3d(WaterHalf(bytes, pixel * 4), WaterHalf(bytes, pixel * 4 + 1),
                        WaterHalf(bytes, pixel * 4 + 2));
}

double WaterMax(const rocks::Vec3d& value) noexcept {
    return rocks::math::Max(value.x, rocks::math::Max(value.y, value.z));
}

bool WaterNear(const rocks::Vec3d& actual, const rocks::Vec3d& expected, double absolute) noexcept {
    const auto near = [&](double a, double e) noexcept {
        return rocks::math::Abs(a - e) <= absolute + WaterRelative * rocks::math::Abs(e);
    };
    return near(actual.x, expected.x) && near(actual.y, expected.y) && near(actual.z, expected.z);
}

} // namespace

void CheckVolumetricCloudWaterScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudWaterSceneRunCount],
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& noCloud = cloudRuns[0];
    const VolumetricCloudSceneReadback& cloud = cloudRuns[1];
    const VolumetricCloudSceneReadback& water = runs[0];
    const VolumetricCloudSceneReadback& waterNoCloud = runs[1];
    const rocks::usize pixels = static_cast<rocks::usize>(cloud.size.x) * cloud.size.y;
    const rocks::usize traceTexels =
        static_cast<rocks::usize>(water.traceSize.x) * water.traceSize.y;
    const auto readable = [&](const VolumetricCloudSceneReadback& run) noexcept {
        return run.present && run.size == cloud.size && run.color.Size() == pixels * 8;
    };
    const bool read = pixels != 0 && cloud.view.preExposure > 0.0f && readable(cloud) &&
                      readable(noCloud) && readable(water) && readable(waterNoCloud) &&
                      traceTexels != 0 && water.cloudColor.Size() == traceTexels * 8;
    check(read, "scene CL water runs read back their scene colors and the cloud trace");
    if (!read) {
        return;
    }

    const double exposure = static_cast<double>(cloud.view.preExposure);
    const double absolute = WaterAbsolute * exposure;
    rocks::uint32 waterPixels = 0;
    rocks::uint32 skyPixels = 0;
    rocks::uint32 waterMismatches = 0;
    rocks::uint32 skyMismatches = 0;
    for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
        const bool box = WaterMax(WaterRgb(noCloud.color, pixel)) > WaterBoxThreshold * exposure;
        const rocks::Vec3d actual = WaterRgb(water.color, pixel);
        if (box) {
            ++waterPixels;
            const rocks::Vec3d expected = WaterRgb(waterNoCloud.color, pixel);
            if (!WaterNear(actual, expected, absolute)) {
                if (waterMismatches == 0) {
                    printf("    scene CL water pixel %u: (%.5f, %.5f, %.5f) without clouds "
                           "(%.5f, %.5f, %.5f)\n",
                           static_cast<rocks::uint32>(pixel), actual.x, actual.y, actual.z,
                           expected.x, expected.y, expected.z);
                }

                ++waterMismatches;
            }

            continue;
        }

        ++skyPixels;
        skyMismatches += WaterNear(actual, WaterRgb(cloud.color, pixel), absolute) ? 0u : 1u;
    }

    // 물 픽셀 위 추적 텍셀(Mode 1 — 추적 텍셀 하나가 2×2 픽셀)의 구름이다.
    rocks::uint32 cloudOverWater = 0;
    for (rocks::int32 y = 0; y < water.traceSize.y; ++y) {
        for (rocks::int32 x = 0; x < water.traceSize.x; ++x) {
            const rocks::int32 px = rocks::math::Min(x * 2, cloud.size.x - 1);
            const rocks::int32 py = rocks::math::Min(y * 2, cloud.size.y - 1);
            const rocks::usize pixel = static_cast<rocks::usize>(py) * cloud.size.x + px;
            const bool box =
                WaterMax(WaterRgb(noCloud.color, pixel)) > WaterBoxThreshold * exposure;
            const rocks::usize texel = static_cast<rocks::usize>(y) * water.traceSize.x + x;
            const double transmittance = WaterHalf(water.cloudColor, texel * 4 + 3);
            cloudOverWater += box && transmittance < WaterCloudTransmittance ? 1u : 0u;
        }
    }

    printf("    scene CL water: %u water pixels (%u differ), %u sky pixels (%u differ), %u cloud "
           "texels over the water\n",
           waterPixels, waterMismatches, skyPixels, skyMismatches, cloudOverWater);
    check(waterPixels >= WaterMinimumPixels && skyPixels >= WaterMinimumPixels,
          "scene CL water runs see both the water box and the sky");
    check(waterMismatches <= static_cast<double>(waterPixels) * WaterMaxMismatchRatio,
          "scene CL water pixels do not change with clouds (the water draws before the clouds)");
    check(skyMismatches <= static_cast<double>(skyPixels) * WaterMaxMismatchRatio,
          "scene CL water run composes the sky clouds like the cloud run");
    check(cloudOverWater >= WaterMinimumCloudTexels,
          "scene CL water run traces the clouds behind the water (half depth without water)");
}

} // namespace sandbox
