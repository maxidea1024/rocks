#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <stdio.h>
#include <string.h>

// 장면 CL 구름 holdout(Docs/Design/Renderer 44.5f절 VC6i) 대조다. 구름 run은 대기가 없어 하늘이
// 검고 Unlit 가림 상자가 있다. 전파 view의 합성은 알파에 투과율을 곱하고, holdout이면 추적 휘도가
// 0이라 하늘 픽셀 색이 검은 하늘 × T + 0 = 0이다.
namespace sandbox {

namespace {

// 색 대조 허용(상대 1%, 절대 1e-3 × 노출), holdout 하늘 색 상한(1e-4 × 노출), 알파 허용, 상자
// 문턱(× 노출), 구름 있음 문턱(× 노출), 구름 덮개 알파 문턱, 상자 가장자리 어긋남 비율 상한, 최소
// 픽셀 수다.
constexpr double HoldoutRelative = 0.01;
constexpr double HoldoutAbsolute = 1.0e-3;
constexpr double HoldoutSkyLimit = 1.0e-4;
constexpr double HoldoutAlphaTolerance = 1.0e-3;
constexpr double HoldoutBoxThreshold = 1.0e-3;
constexpr double HoldoutCloudedThreshold = 1.0e-3;
constexpr double HoldoutCoveredAlpha = 0.98;
constexpr double HoldoutMaxMismatchRatio = 0.02;
constexpr rocks::uint32 HoldoutMinimumPixels = 100;

double HoldoutHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec3d HoldoutRgb(const rocks::Array<rocks::uint8>& bytes, rocks::usize pixel) noexcept {
    return rocks::Vec3d(HoldoutHalf(bytes, pixel * 4), HoldoutHalf(bytes, pixel * 4 + 1),
                        HoldoutHalf(bytes, pixel * 4 + 2));
}

double HoldoutAlpha(const rocks::Array<rocks::uint8>& bytes, rocks::usize pixel) noexcept {
    return HoldoutHalf(bytes, pixel * 4 + 3);
}

double HoldoutMax(const rocks::Vec3d& value) noexcept {
    return rocks::math::Max(value.x, rocks::math::Max(value.y, value.z));
}

bool HoldoutNear(const rocks::Vec3d& actual, const rocks::Vec3d& expected,
                 double absolute) noexcept {
    const auto near = [&](double a, double e) noexcept {
        return rocks::math::Abs(a - e) <= absolute + HoldoutRelative * rocks::math::Abs(e);
    };
    return near(actual.x, expected.x) && near(actual.y, expected.y) && near(actual.z, expected.z);
}

bool HoldoutReadable(const VolumetricCloudSceneReadback& run,
                     const VolumetricCloudSceneReadback& cloud, rocks::usize pixels) noexcept {
    return run.present && run.size == cloud.size && run.color.Size() == pixels * 8;
}

} // namespace

void CheckVolumetricCloudHoldoutScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudHoldoutSceneRunCount],
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& noCloud = cloudRuns[0];
    const VolumetricCloudSceneReadback& cloud = cloudRuns[1];
    const VolumetricCloudSceneReadback& propagate = runs[0];
    const VolumetricCloudSceneReadback& holdout = runs[1];
    const VolumetricCloudSceneReadback& unpropagated = runs[2];
    const rocks::usize pixels = static_cast<rocks::usize>(cloud.size.x) * cloud.size.y;
    const bool read = cloud.present && pixels != 0 && cloud.color.Size() == pixels * 8 &&
                      cloud.view.preExposure > 0.0f && HoldoutReadable(noCloud, cloud, pixels) &&
                      HoldoutReadable(propagate, cloud, pixels) &&
                      HoldoutReadable(holdout, cloud, pixels) &&
                      HoldoutReadable(unpropagated, cloud, pixels);
    check(read, "scene CL holdout runs read back their scene colors with the cloud runs");
    if (!read) {
        return;
    }

    const double exposure = static_cast<double>(cloud.view.preExposure);
    const double absolute = HoldoutAbsolute * exposure;
    rocks::uint32 boxPixels = 0;
    rocks::uint32 skyPixels = 0;
    rocks::uint32 propagateColorMismatches = 0;
    rocks::uint32 alphaOutOfRange = 0;
    rocks::uint32 boxAlphaMismatches = 0;
    rocks::uint32 coveredPixels = 0;
    rocks::uint32 coveredClear = 0;
    rocks::uint32 holdoutAlphaMismatches = 0;
    rocks::uint32 holdoutSkyLit = 0;
    rocks::uint32 holdoutBoxMismatches = 0;
    for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
        const bool box =
            HoldoutMax(HoldoutRgb(noCloud.color, pixel)) > HoldoutBoxThreshold * exposure;
        boxPixels += box ? 1u : 0u;
        skyPixels += box ? 0u : 1u;
        const rocks::Vec3d cloudRgb = HoldoutRgb(cloud.color, pixel);
        const rocks::Vec3d propagateRgb = HoldoutRgb(propagate.color, pixel);
        const double alpha = HoldoutAlpha(propagate.color, pixel);
        if (!HoldoutNear(propagateRgb, cloudRgb, absolute)) {
            if (propagateColorMismatches == 0) {
                printf("    scene CL propagate pixel %u: (%.5f, %.5f, %.5f) cloud run "
                       "(%.5f, %.5f, %.5f)\n",
                       static_cast<rocks::uint32>(pixel), propagateRgb.x, propagateRgb.y,
                       propagateRgb.z, cloudRgb.x, cloudRgb.y, cloudRgb.z);
            }

            ++propagateColorMismatches;
        }

        alphaOutOfRange += alpha < -HoldoutAlphaTolerance || alpha > 1.0 + HoldoutAlphaTolerance
                               ? 1u
                               : 0u;
        if (box) {
            boxAlphaMismatches += alpha > HoldoutAlphaTolerance ? 1u : 0u;
        } else if (alpha < HoldoutCoveredAlpha) {
            ++coveredPixels;
            coveredClear += HoldoutMax(cloudRgb) > HoldoutCloudedThreshold * exposure ? 0u : 1u;
        }

        const rocks::Vec3d holdoutRgb = HoldoutRgb(holdout.color, pixel);
        holdoutAlphaMismatches +=
            rocks::math::Abs(HoldoutAlpha(holdout.color, pixel) - alpha) > HoldoutAlphaTolerance
                ? 1u
                : 0u;
        if (box) {
            holdoutBoxMismatches += HoldoutNear(holdoutRgb, cloudRgb, absolute) ? 0u : 1u;
        } else if (HoldoutMax(holdoutRgb) > HoldoutSkyLimit * exposure) {
            if (holdoutSkyLit == 0) {
                printf("    scene CL holdout sky pixel %u: (%.5f, %.5f, %.5f)\n",
                       static_cast<rocks::uint32>(pixel), holdoutRgb.x, holdoutRgb.y,
                       holdoutRgb.z);
            }

            ++holdoutSkyLit;
        }
    }

    printf("    scene CL holdout: %u box, %u sky, %u covered (%u clear), propagate color %u, "
           "box alpha %u, holdout alpha %u, holdout sky %u, holdout box %u\n",
           boxPixels, skyPixels, coveredPixels, coveredClear, propagateColorMismatches,
           boxAlphaMismatches, holdoutAlphaMismatches, holdoutSkyLit, holdoutBoxMismatches);
    check(boxPixels >= HoldoutMinimumPixels && skyPixels >= HoldoutMinimumPixels,
          "scene CL holdout runs see both the box and the sky");
    check(propagateColorMismatches == 0,
          "scene CL propagating run keeps the cloud run colors (alpha propagation is alpha only)");
    check(alphaOutOfRange == 0, "scene CL propagating run alpha stays in 0..1");
    check(boxAlphaMismatches <= static_cast<double>(boxPixels) * HoldoutMaxMismatchRatio,
          "scene CL propagating run keeps the opaque box alpha at 0");
    check(coveredPixels >= HoldoutMinimumPixels,
          "scene CL propagating run lowers the sky alpha under the clouds");
    check(coveredClear <= static_cast<double>(coveredPixels) * HoldoutMaxMismatchRatio,
          "scene CL propagating run lowers the alpha only where the cloud run has clouds");
    check(holdoutAlphaMismatches == 0,
          "scene CL holdout run alpha matches the propagating run (sky alpha times T)");
    check(holdoutSkyLit == 0, "scene CL holdout run draws the held-out clouds black");
    check(holdoutBoxMismatches <= static_cast<double>(boxPixels) * HoldoutMaxMismatchRatio,
          "scene CL holdout run keeps the box colors away from its edges");
    check(unpropagated.color.Size() == cloud.color.Size() &&
              memcmp(unpropagated.color.Data(), cloud.color.Data(), cloud.color.Size()) == 0,
          "scene CL holdout run without alpha propagation matches the cloud run byte for byte");
}

} // namespace sandbox
