#include "MaterialSceneVolumetricCloud.h"

#include <Core/Containers/Span.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Renderer/VolumetricCloud.h>
#include <stdio.h>
#include <string.h>

// 장면 CL 반투명 위 구름(Docs/Design/Renderer 44.5f절 VC6h2) 대조다. 두 run은 같은 구름(위를 보는
// 카메라, Mode 1)과 구름 층 위 Unlit 반투명 판(발광 E, opacity α)을 그리고 soft blending 거리만
// 다르다. 판 뒤 장면(구름 합성)이 같으므로 장면 색의 차는 반투명 출력의 차 α × (E × 노출 × (위A.a −
// 위B.a) + 위A.rgb − 위B.rgb)다(Translucent 출력 = (색 × 안개.a + 안개.rgb) × α + 뒤 × (1 − α), 판
// 아래 안개는 없다 — (0, 0, 0, 1)). 위는 CPU 덮기 식(VolumetricCloudOverTranslucentFog)이고 구름
// 표본은 셰이더와 같다: UV = min(픽셀 중심 ÷ 크기, (n − 0.51) / n), 둘레 추적 텍셀 넷(clamp)과
// bilinear 가중이다. 판 뒤 화면 반쪽은 불투명 상자가 막아 그쪽 추적 깊이가 판 바로 뒤다.
namespace sandbox {

namespace {

// 대조 허용: 상대 2%(GPU bilinear 가중 양자화 포함) + 절대 2e-3 × 노출 + 장면 색 fp16 반올림
// 2^-10이다.
constexpr double OnTranslucentRelative = 0.02;
constexpr double OnTranslucentAbsolute = 2.0e-3;
constexpr double OnTranslucentHalfRounding = 1.0 / 1024.0;
// 구름이 분명히 덮었다고 볼 차(노출 배율 곱)와 그런 픽셀의 최소 수, UV 상한 texel 여유(셰이더와
// 같다), cm → km다.
constexpr double OnTranslucentEffect = 0.01;
constexpr rocks::uint32 OnTranslucentMinimumCovered = 40;
constexpr double OnTranslucentUvMargin = 0.51;
// 판 뒤 상자가 막은 텍셀로 볼 추적 깊이의 위 끝(km — 하늘은 65504)과 그런 텍셀에서 soft run도 판을
// 덮은 픽셀의 최소 수다.
constexpr double OnTranslucentBackedKm = 1000.0;
constexpr rocks::uint32 OnTranslucentMinimumBacked = 40;
constexpr double OnTranslucentCmToKm = 0.00001;

double OnTranslucentHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec4d OnTranslucentRgba(const rocks::Array<rocks::uint8>& bytes, rocks::int32 width,
                               rocks::int32 x, rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * width + x;
    return rocks::Vec4d(
        OnTranslucentHalf(bytes, pixel * 4), OnTranslucentHalf(bytes, pixel * 4 + 1),
        OnTranslucentHalf(bytes, pixel * 4 + 2), OnTranslucentHalf(bytes, pixel * 4 + 3));
}

constexpr int OnTranslucentTexelCount = 4;

// 구름 버퍼 텍셀 넷이다(휘도는 저장 값 — 노출 배율이 곱해진 값).
struct OnTranslucentCloud {
    rocks::render::VolumetricCloudOnTranslucentTexel texels[OnTranslucentTexelCount];

    rocks::Span<const rocks::render::VolumetricCloudOnTranslucentTexel> View() const noexcept {
        return {texels, OnTranslucentTexelCount};
    }
};

// 장면 UV(u, v)의 구름 텍셀이다(셰이더 CloudOverTranslucentFog와 같다 — 설명은 파일 주석).
OnTranslucentCloud OnTranslucentSample(const VolumetricCloudSceneReadback& run, double u,
                                       double v) noexcept {
    const rocks::int32 width = run.traceSize.x;
    const rocks::int32 height = run.traceSize.y;
    const double maxU = (width - OnTranslucentUvMargin) / width;
    const double maxV = (height - OnTranslucentUvMargin) / height;
    const double tx = rocks::math::Min(u, maxU) * width - 0.5;
    const double ty = rocks::math::Min(v, maxV) * height - 0.5;
    const double fx = rocks::math::Floor(tx);
    const double fy = rocks::math::Floor(ty);
    OnTranslucentCloud out;
    for (int corner = 0; corner < OnTranslucentTexelCount; ++corner) {
        const int right = corner % 2;
        const int down = corner / 2;
        const rocks::int32 x =
            rocks::math::Clamp(static_cast<rocks::int32>(fx) + right, 0, width - 1);
        const rocks::int32 y =
            rocks::math::Clamp(static_cast<rocks::int32>(fy) + down, 0, height - 1);
        // 깊이 버퍼는 RG16Float이고 r이 앞 깊이, g가 추적 깊이다.
        const rocks::usize depth = (static_cast<rocks::usize>(y) * width + x) * 2;
        rocks::render::VolumetricCloudOnTranslucentTexel& texel = out.texels[corner];
        texel.cloud = OnTranslucentRgba(run.cloudColor, width, x, y);
        texel.frontKm = OnTranslucentHalf(run.cloudDepth, depth);
        texel.traceKm = OnTranslucentHalf(run.cloudDepth, depth + 1);
        texel.weight =
            (right != 0 ? tx - fx : 1.0 - (tx - fx)) * (down != 0 ? ty - fy : 1.0 - (ty - fy));
    }

    return out;
}

bool OnTranslucentSameBytes(const rocks::Array<rocks::uint8>& a,
                            const rocks::Array<rocks::uint8>& b) noexcept {
    return a.Size() == b.Size() && (a.Size() == 0 || memcmp(a.Data(), b.Data(), a.Size()) == 0);
}

// run의 실제 soft blending 거리(km — 상수와 같은 아래 끝)다.
double OnTranslucentSoftKm(const VolumetricCloudSceneReadback& run) noexcept {
    return rocks::math::Max(
        static_cast<double>(run.cloudSettings.softBlendingDistanceOnTranslucentKm),
        static_cast<double>(rocks::render::VolumetricCloudMinSoftBlendingDistanceOnTranslucentKm));
}

} // namespace

void CheckVolumetricCloudOnTranslucentScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudOnTranslucentSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& covered = runs[0];
    const VolumetricCloudSceneReadback& soft = runs[1];
    const rocks::usize pixels =
        static_cast<rocks::usize>(covered.size.x) * static_cast<rocks::usize>(covered.size.y);
    const rocks::usize texels = static_cast<rocks::usize>(covered.traceSize.x) *
                                static_cast<rocks::usize>(covered.traceSize.y);
    const bool present = covered.present && soft.present && covered.size == soft.size &&
                         covered.traceSize == soft.traceSize && pixels > 0 && texels > 0 &&
                         covered.color.Size() == pixels * 8 && soft.color.Size() == pixels * 8 &&
                         covered.cloudColor.Size() == texels * 8 &&
                         covered.cloudDepth.Size() == texels * 4;
    check(present, "scene CL cloud-on-translucent runs read back the scene color and the traced "
                   "cloud");
    if (!present) {
        return;
    }

    // (1) soft blending 거리는 추적에 쓰이지 않는다.
    check(OnTranslucentSameBytes(covered.cloudColor, soft.cloudColor) &&
              OnTranslucentSameBytes(covered.cloudDepth, soft.cloudDepth),
          "scene CL cloud-on-translucent runs trace the same clouds");
    check(OnTranslucentSoftKm(covered) == 0.5 &&
              OnTranslucentSoftKm(soft) == VolumetricCloudOnTranslucentSoftKm,
          "scene CL cloud-on-translucent runs use the default and the CVar soft blending distance");

    // (2) 픽셀마다 두 run 색의 차다.
    const double exposure = covered.view.preExposure;
    const double plateBottomCm =
        VolumetricCloudSceneCloudPlateCenter.z - VolumetricCloudSceneCloudPlateHalf.z;
    const double coveredSoftKm = OnTranslucentSoftKm(covered);
    const double softSoftKm = OnTranslucentSoftKm(soft);
    const rocks::Vec4d noFog(0.0, 0.0, 0.0, 1.0);
    const double emissive[3] = {VolumetricCloudOnTranslucentEmissive.x,
                                VolumetricCloudOnTranslucentEmissive.y,
                                VolumetricCloudOnTranslucentEmissive.z};
    const double alpha = VolumetricCloudOnTranslucentOpacity;
    rocks::uint32 compared = 0;
    rocks::uint32 coveredPixels = 0;
    rocks::uint32 backedPixels = 0;
    rocks::uint32 mismatches = 0;
    double worst = 0.0;
    for (rocks::int32 y = 0; y < covered.size.y; ++y) {
        for (rocks::int32 x = 0; x < covered.size.x; ++x) {
            const double pixelX = x + 0.5;
            const double pixelY = y + 0.5;
            const rocks::Vec3d direction = VolumetricCloudScenePixelRay(covered, pixelX, pixelY);
            if (!(direction.z > 0.0)) {
                ++mismatches;
                continue;
            }

            const double distanceKm = plateBottomCm / direction.z * OnTranslucentCmToKm;
            const OnTranslucentCloud cloud =
                OnTranslucentSample(covered, pixelX / covered.size.x, pixelY / covered.size.y);
            const rocks::Vec4d overA = rocks::render::VolumetricCloudOverTranslucentFog(
                noFog, cloud.View(), distanceKm, coveredSoftKm);
            const rocks::Vec4d overB = rocks::render::VolumetricCloudOverTranslucentFog(
                noFog, cloud.View(), distanceKm, softSoftKm);
            const rocks::Vec4d a = OnTranslucentRgba(covered.color, covered.size.x, x, y);
            const rocks::Vec4d b = OnTranslucentRgba(soft.color, soft.size.x, x, y);
            const double overDelta[3] = {overA.x - overB.x, overA.y - overB.y, overA.z - overB.z};
            const double overMagnitude[3] = {overA.x + overB.x, overA.y + overB.y,
                                             overA.z + overB.z};
            const double actual[3] = {a.x - b.x, a.y - b.y, a.z - b.z};
            const double sum[3] = {a.x + b.x, a.y + b.y, a.z + b.z};
            bool effect = false;
            bool match = true;
            for (int channel = 0; channel < 3; ++channel) {
                const double color = emissive[channel] * exposure;
                const double expected = alpha * (color * (overA.w - overB.w) + overDelta[channel]);
                const double tolerance =
                    OnTranslucentRelative * alpha * (overMagnitude[channel] + color) +
                    OnTranslucentAbsolute * exposure +
                    OnTranslucentHalfRounding * rocks::math::Abs(sum[channel]);
                const double error = rocks::math::Abs(actual[channel] - expected);
                effect = effect || rocks::math::Abs(expected) > OnTranslucentEffect * exposure;
                if (error > tolerance) {
                    match = false;
                    worst = rocks::math::Max(worst, error - tolerance);
                }
            }

            ++compared;
            backedPixels += cloud.texels[0].traceKm < OnTranslucentBackedKm &&
                                    softSoftKm > OnTranslucentBackedKm && overB.w < 0.9
                                ? 1u
                                : 0u;
            coveredPixels += effect ? 1u : 0u;
            if (!match) {
                if (mismatches < 4) {
                    printf(
                        "    scene CL cloud-on-translucent (%d, %d): expected difference "
                        "(%.5f, %.5f, %.5f) got (%.5f, %.5f, %.5f), first cloud texel "
                        "(%.5f, %.5f, %.5f, %.5f) front %.4f km traced %.4f km, plate %.4f "
                        "km\n",
                        x, y, alpha * (emissive[0] * exposure * (overA.w - overB.w) + overDelta[0]),
                        alpha * (emissive[1] * exposure * (overA.w - overB.w) + overDelta[1]),
                        alpha * (emissive[2] * exposure * (overA.w - overB.w) + overDelta[2]),
                        actual[0], actual[1], actual[2], cloud.texels[0].cloud.x,
                        cloud.texels[0].cloud.y, cloud.texels[0].cloud.z, cloud.texels[0].cloud.w,
                        cloud.texels[0].frontKm, cloud.texels[0].traceKm, distanceKm);
                }

                ++mismatches;
            }
        }
    }

    if (mismatches > 0) {
        printf("    scene CL cloud-on-translucent: %u of %u pixels differ (worst %.5f over)\n",
               mismatches, compared, worst);
    }

    check(compared > 0 && mismatches == 0,
          "scene CL translucent plate with cloud fogging is covered by the clouds in front of it "
          "(CPU soft blending reference)");
    check(coveredPixels >= OnTranslucentMinimumCovered,
          "scene CL clouds visibly cover the translucent plate behind them");
    check(backedPixels >= OnTranslucentMinimumBacked,
          "scene CL clouds cover the plate in front of the opaque box at any soft distance");
}

} // namespace sandbox
