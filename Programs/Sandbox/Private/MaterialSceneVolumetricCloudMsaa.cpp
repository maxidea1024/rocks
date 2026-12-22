#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <stdio.h>
#include <string.h>

// 장면 CL MSAA(Docs/Design/Renderer 44.5f절 VC6g) 대조다. MSAA view는 1/2 깊이·추적이 resolve 깊이를
// 읽고 합성이 표본마다 MSAA 깊이를 읽는다(직교 view는 MSAA 장면 색에 픽셀 빈도로 바로 그린다). 물체
// 가장자리가 아니면 모든 표본의 값이 같으므로 resolve된 장면 색이 같은 설정 1표본 run과 같다.
namespace sandbox {

namespace {

// 대조 허용(상대 1%, 절대 1e-3 × 노출), 맞지 않는 픽셀 비율 상한(물체 가장자리), 구름이 있는 맞는
// 픽셀의 최소 수, 구름 있음 문턱(× 노출)이다.
constexpr double MsaaRelative = 0.01;
constexpr double MsaaAbsolute = 1.0e-3;
constexpr double MsaaMaxMismatchRatio = 0.02;
constexpr rocks::uint32 MsaaMinimumClouded = 100;
constexpr double MsaaCloudedThreshold = 1.0e-3;

double MsaaHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec3d MsaaRgb(const rocks::Array<rocks::uint8>& bytes, rocks::usize pixel) noexcept {
    return rocks::Vec3d(MsaaHalf(bytes, pixel * 4), MsaaHalf(bytes, pixel * 4 + 1),
                        MsaaHalf(bytes, pixel * 4 + 2));
}

bool MsaaNear(double actual, double expected, double absolute) noexcept {
    return rocks::math::Abs(actual - expected) <=
           absolute + MsaaRelative * rocks::math::Abs(expected);
}

} // namespace

void CheckVolumetricCloudMsaaScene(const VolumetricCloudSceneReadback& msaa,
                                   const VolumetricCloudSceneReadback& single, bool edges,
                                   VolumetricCloudSceneCheck check) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(msaa.size.x) * msaa.size.y;
    const bool read = msaa.present && single.present && pixels != 0 && msaa.size == single.size &&
                      msaa.color.Size() == pixels * 8 && single.color.Size() == pixels * 8 &&
                      msaa.view.preExposure > 0.0f;
    check(read, "scene CL MSAA run reads back its resolved scene color and the one-sample run");
    if (!read) {
        return;
    }

    printf("    scene CL MSAA %s: %u samples\n", edges ? "perspective" : "orthographic",
           msaa.sampleCount);
    check(msaa.sampleCount == VolumetricCloudSceneMsaaSamples,
          "scene CL MSAA run draws with four samples");
    const double exposure = static_cast<double>(msaa.view.preExposure);
    const double absolute = MsaaAbsolute * exposure;
    rocks::uint32 mismatched = 0;
    rocks::uint32 clouded = 0;
    for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
        const rocks::Vec3d actual = MsaaRgb(msaa.color, pixel);
        const rocks::Vec3d expected = MsaaRgb(single.color, pixel);
        const bool matches = MsaaNear(actual.x, expected.x, absolute) &&
                             MsaaNear(actual.y, expected.y, absolute) &&
                             MsaaNear(actual.z, expected.z, absolute);
        if (!matches) {
            if (mismatched == 0) {
                printf("    scene CL MSAA pixel (%d, %d): (%.5f, %.5f, %.5f) one sample "
                       "(%.5f, %.5f, %.5f)\n",
                       static_cast<rocks::int32>(pixel % msaa.size.x),
                       static_cast<rocks::int32>(pixel / msaa.size.x), actual.x, actual.y,
                       actual.z, expected.x, expected.y, expected.z);
            }

            ++mismatched;
            continue;
        }

        const double luminance = rocks::math::Max(expected.x, rocks::math::Max(expected.y,
                                                                                expected.z));
        clouded += luminance > MsaaCloudedThreshold * exposure ? 1u : 0u;
    }

    printf("    scene CL MSAA %s: %u pixels, %u differ, %u clouded\n",
           edges ? "perspective" : "orthographic", static_cast<rocks::uint32>(pixels), mismatched,
           clouded);
    check(mismatched <= static_cast<double>(pixels) * MsaaMaxMismatchRatio,
          "scene CL MSAA resolved clouds match the one-sample run away from object edges");
    check(clouded >= MsaaMinimumClouded, "scene CL MSAA run composes the clouds");
    if (edges) {
        check(mismatched > 0, "scene CL MSAA run blends the box edges (MSAA is on)");
    }
}

} // namespace sandbox
