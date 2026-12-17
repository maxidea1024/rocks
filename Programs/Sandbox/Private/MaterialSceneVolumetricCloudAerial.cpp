#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/SkyAtmosphere.h>
#include <stdio.h>
#include <string.h>

// 장면 CL 공중 원근(Docs/Design/Renderer 44.5f절 VC6a) 대조다. 대기 있는 구름 추적의 AP 몫을 같은
// 장면의 AP 끔 run에서 바뀐 몫으로 본다: 끔 run 추적 텍셀 (L, T)과 앞 깊이 tAP에서 readback AP
// 볼륨을 CPU로 표본해 L_켬 = AP.rgb × 노출 × (1 − T) + AP.a × L을 예측한다.
namespace sandbox {

namespace {

// 몫 대조 허용(몫의 상대 10% + 큰 값의 fp16 반올림 2^-10 + 절대)이다.
constexpr double SceneApDecreaseRelative = 0.1;
constexpr double SceneApHalfRounding = 1.0 / 1024.0;
constexpr double SceneApAbsolute = 1.0e-5;
// 구름 텍셀로 볼 투과율 상한(셰이더 앞 깊이 판정 0.99)과 멈춤 문턱(구름 기본 0.005 — 회색 값이
// 0이면 실제 평균은 그보다 작다)이다.
constexpr double SceneApCloudTransmittance = 0.99;
constexpr double SceneApStopThreshold = 0.005;
// 먼 텍셀 거리·최소 수, AP가 휘도를 분명히 바꾼 텍셀의 비율, 최소 대조 수, 추적 → 장면 픽셀 배율
// (Mode 1), 격자 간격이다.
constexpr double SceneApFarKm = 20.0;
constexpr rocks::uint32 SceneApMinimumFar = 8;
constexpr double SceneApEffectRatio = 0.05;
constexpr rocks::uint32 SceneApMinimumCompared = 40;
constexpr double SceneApTraceScale = 2.0;
constexpr rocks::int32 SceneApGridStep = 2;
constexpr double SceneApKmToCm = 100000.0;

double SceneApHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

bool SceneApSameBytes(const rocks::Array<rocks::uint8>& left,
                      const rocks::Array<rocks::uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

// AP 볼륨 readback(RGBA16Float)을 CPU texel(float)로 바꾼다. 크기가 다르면 거짓이다.
bool SceneApVolume(const rocks::Array<rocks::uint8>& bytes, rocks::Array<float>& out) noexcept {
    const rocks::usize channels =
        static_cast<rocks::usize>(rocks::render::SkyAerialPerspectiveLutSize) *
        rocks::render::SkyAerialPerspectiveLutSize * rocks::render::SkyAerialPerspectiveLutDepth *
        rocks::render::SkyLutChannels;
    if (bytes.Size() != channels * sizeof(rocks::uint16) || !out.TryResize(channels).IsOk()) {
        return false;
    }

    for (rocks::usize index = 0; index < channels; ++index) {
        out[index] = static_cast<float>(SceneApHalf(bytes, index));
    }

    return true;
}

struct SceneApResult {
    rocks::uint32 compared = 0;
    rocks::uint32 far = 0;
    rocks::uint32 effective = 0;
    rocks::uint32 mismatches = 0;
    double worst = 0.0;
};

// 켬 run과 끔 run의 추적 텍셀을 격자로 견준다(설명은 머리 주석).
SceneApResult SceneApCompare(const char* label, const VolumetricCloudSceneReadback& on,
                             const VolumetricCloudSceneReadback& off,
                             const rocks::Array<float>& volume) noexcept {
    SceneApResult result;
    const rocks::usize texels =
        static_cast<rocks::usize>(on.traceSize.x) * static_cast<rocks::usize>(on.traceSize.y);
    if (on.traceSize != off.traceSize || on.cloudColor.Size() != texels * 8 ||
        off.cloudColor.Size() != texels * 8 || on.cloudDepth.Size() != texels * 4 ||
        off.cloudDepth.Size() != texels * 4) {
        result.mismatches = 1;
        printf("    scene CL aerial %s: trace sizes differ\n", label);
        return result;
    }

    const double exposure = on.view.preExposure;
    const rocks::Span<const float> apTexels(volume.Data(), volume.Size());
    for (rocks::int32 y = 0; y < on.traceSize.y; y += SceneApGridStep) {
        for (rocks::int32 x = 0; x < on.traceSize.x; x += SceneApGridStep) {
            const rocks::usize texel = static_cast<rocks::usize>(y) * on.traceSize.x + x;
            const double offT = SceneApHalf(off.cloudColor, texel * 4 + 3);
            if (!(offT < SceneApCloudTransmittance)) {
                continue;
            }

            const double depthKm = SceneApHalf(off.cloudDepth, texel * 2);
            const bool same = SceneApHalf(on.cloudColor, texel * 4 + 3) == offT &&
                              SceneApHalf(on.cloudDepth, texel * 2) == depthKm;
            const double pixelX = (x + 0.5) * SceneApTraceScale;
            const double pixelY = (y + 0.5) * SceneApTraceScale;
            const double ndcX = pixelX / on.view.renderSize.x * 2.0 - 1.0;
            const double ndcY = 1.0 - pixelY / on.view.renderSize.y * 2.0;
            const rocks::Vec3d direction = VolumetricCloudScenePixelRay(on, pixelX, pixelY);
            const rocks::Vec4d ap = rocks::render::SampleSkyAerialPerspective(
                on.skyView, apTexels, direction * (depthKm * SceneApKmToCm), ndcX, ndcY,
                on.skyView.aerialPerspectiveStartDepthKm,
                rocks::render::SkyAerialPerspectiveNearFadeInvKm);
            const double coverage = 1.0 - offT;
            const double apChannels[3] = {ap.x, ap.y, ap.z};
            bool texelMatches = same;
            bool texelEffective = false;
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                const double offValue = SceneApHalf(off.cloudColor, texel * 4 + channel);
                const double onValue = SceneApHalf(on.cloudColor, texel * 4 + channel);
                const double inscatter = apChannels[channel] * exposure;
                const double expected = inscatter * coverage + ap.w * offValue;
                const double expectedChange = expected - offValue;
                const double actualChange = onValue - offValue;
                // 회색 투과율이 0이면 실제 평균은 [0, 문턱)이다 — 덮개 차만큼 더 허용한다.
                const double tolerance =
                    SceneApDecreaseRelative * rocks::math::Abs(expectedChange) +
                    SceneApHalfRounding *
                        rocks::math::Max(rocks::math::Abs(onValue), rocks::math::Abs(offValue)) +
                    SceneApAbsolute + (offT == 0.0 ? inscatter * SceneApStopThreshold : 0.0);
                const double ratio = rocks::math::Abs(actualChange - expectedChange) / tolerance;
                result.worst = rocks::math::Max(result.worst, ratio);
                texelMatches = texelMatches && ratio <= 1.0;
                texelEffective =
                    texelEffective || rocks::math::Abs(expectedChange) >
                                          SceneApEffectRatio * rocks::math::Abs(offValue);
            }

            if (!texelMatches && result.mismatches == 0) {
                printf("    scene CL aerial %s texel (%d, %d): tAP %.3f km, off (%.5f, %.5f, %.5f, "
                       "%.4f), on (%.5f, %.5f, %.5f, %.4f), AP (%.5f, %.5f, %.5f, %.4f)%s\n",
                       label, x, y, depthKm, SceneApHalf(off.cloudColor, texel * 4),
                       SceneApHalf(off.cloudColor, texel * 4 + 1),
                       SceneApHalf(off.cloudColor, texel * 4 + 2), offT,
                       SceneApHalf(on.cloudColor, texel * 4),
                       SceneApHalf(on.cloudColor, texel * 4 + 1),
                       SceneApHalf(on.cloudColor, texel * 4 + 2),
                       SceneApHalf(on.cloudColor, texel * 4 + 3), ap.x * exposure, ap.y * exposure,
                       ap.z * exposure, ap.w, same ? "" : " (transmittance or depth changed)");
            }

            result.mismatches += texelMatches ? 0u : 1u;
            ++result.compared;
            result.far += depthKm >= SceneApFarKm ? 1u : 0u;
            result.effective += texelEffective ? 1u : 0u;
        }
    }

    printf(
        "    scene CL aerial %s: %u cloud texels (%u at tAP >= %.0f km, %u changed > %.0f%%), %u "
        "mismatches, worst %g x tolerance\n",
        label, result.compared, result.far, SceneApFarKm, result.effective,
        SceneApEffectRatio * 100.0, result.mismatches, result.worst);
    return result;
}

} // namespace

void CheckVolumetricCloudAerialScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudAerialSceneRunCount],
    const VolumetricCloudSceneReadback& tilted, rocks::Allocator& allocator,
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& on = runs[0];
    const VolumetricCloudSceneReadback& off = runs[1];
    const VolumetricCloudSceneReadback& start = runs[2];
    const VolumetricCloudSceneReadback& noAtmosphere = runs[3];
    check(on.present && off.present && start.present && noAtmosphere.present && on.skyPresent &&
              start.skyPresent,
          "scene CL aerial runs read back their traces and aerial perspective volumes");

    // (1) 대기가 없으면 CVar 켬(기운 run)·끔이 byte 같다.
    const bool same = SceneApSameBytes(noAtmosphere.cloudColor, tilted.cloudColor) &&
                      SceneApSameBytes(noAtmosphere.cloudDepth, tilted.cloudDepth) &&
                      !tilted.cloudColor.IsEmpty();
    printf("    scene CL aerial without atmosphere: same bytes as the tilted run %s\n",
           same ? "yes" : "no");
    check(same, "scene CL clouds without an atmosphere ignore the aerial perspective CVar");

    const VolumetricCloudSceneReadback* const runsWithAp[] = {&on, &start};
    const char* const labels[] = {"default start", "start 3 km"};
    for (rocks::uint32 index = 0; index < 2; ++index) {
        const VolumetricCloudSceneReadback& run = *runsWithAp[index];
        rocks::Array<float> volume(allocator);
        const bool converted = SceneApVolume(run.skyAerialPerspective, volume);
        check(converted, "scene CL aerial run aerial perspective volume converts to CPU texels");
        if (!converted) {
            continue;
        }

        const SceneApResult result = SceneApCompare(labels[index], run, off, volume);
        check(result.mismatches == 0 && result.compared >= SceneApMinimumCompared,
              "scene CL aerial perspective over clouds matches the CPU aerial perspective at tAP");
        check(result.far >= SceneApMinimumFar && result.effective > 0,
              "scene CL aerial run has far cloud texels where the aerial perspective is visible");
    }
}

} // namespace sandbox
