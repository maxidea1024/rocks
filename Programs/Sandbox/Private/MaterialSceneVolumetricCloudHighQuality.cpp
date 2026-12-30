#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Renderer/HeightFog.h>
#include <Renderer/SkyAtmosphere.h>
#include <stdio.h>
#include <string.h>

// 장면 CL 고품질 공중 원근(Docs/Design/Renderer 44.5f절 VC6h1) 대조다. 고품질 run의 추적은 AP·추적 안
// 안개를 빼므로 공중 원근 끔 run(CloudAerialOff)과 같은 (L, T)·앞 깊이를 내고, AP pass가 그 위에 앞
// 깊이까지의 대기 직접 ray march를 덮는다: L_hq = L × 회색 T_atm + (1 − T) × L_atm × 노출. 안개 run은
// 그 위에 구름 위 안개를 덮는다: L = L_hq × fog.a + fog.rgb × 노출 × (1 − T)(위치 = 화면 광선 ÷
// cos × 깊이 — 셰이더와 같은 UE 단순화).
namespace sandbox {

namespace {

// 대조 허용(상대 2% + 절대 2e-3 × 노출 + 큰 값의 fp16 반올림 2^-10)이다.
constexpr double HighQualityRelative = 0.02;
constexpr double HighQualityAbsolute = 2.0e-3;
constexpr double HighQualityHalfRounding = 1.0 / 1024.0;
// 구름으로 볼 투과율 상한(AP pass 0.999)과 멈춤 문턱(구름 기본 0.005 — 회색 값이 0이면 실제 평균은
// 그보다 작다)이다.
constexpr double HighQualityCloudTransmittance = 0.999;
constexpr double HighQualityStopThreshold = 0.005;
// AP·안개가 휘도를 분명히 바꾼 텍셀의 비율, 최소 대조 수, 추적 → 장면 픽셀 배율(Mode 1), 격자
// 간격이다.
constexpr double HighQualityEffectRatio = 0.05;
constexpr rocks::uint32 HighQualityMinimumCompared = 40;
constexpr double HighQualityTraceScale = 2.0;
constexpr rocks::int32 HighQualityGridStep = 2;
constexpr double HighQualityKmToCm = 100000.0;

double HighQualityHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

struct HighQualityResult {
    rocks::uint32 compared = 0;
    rocks::uint32 effective = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 empty = 0;
    rocks::uint32 emptyMismatches = 0;
    double worst = 0.0;
};

// 대기 CPU 문맥이다(렌더러와 같은 장면 대기·해, CPU LUT, 안개 하늘 ambient의 먼 하늘빛).
struct HighQualitySky {
    const rocks::render::RenderSkyAtmosphereDesc* atmosphere = nullptr;
    const rocks::render::SkyAtmosphereLuts* luts = nullptr;
    rocks::render::SkyAtmosphereLight lights[rocks::render::RenderAtmosphereLightCount];
    rocks::Vec3d distantSkyLight;
};

// 고품질 run과 끔 run의 추적 텍셀을 격자로 견준다(설명은 헤더 주석). fog가 있으면 구름 위 안개도
// 덮는다.
HighQualityResult HighQualityCompare(const char* label, const VolumetricCloudSceneReadback& run,
                                     const VolumetricCloudSceneReadback& off,
                                     const HighQualitySky& sky, bool fog) noexcept {
    HighQualityResult result;
    const rocks::usize texels =
        static_cast<rocks::usize>(run.traceSize.x) * static_cast<rocks::usize>(run.traceSize.y);
    if (run.traceSize != off.traceSize || run.cloudColor.Size() != texels * 8 ||
        off.cloudColor.Size() != texels * 8 || run.cloudDepth.Size() != texels * 4 ||
        off.cloudDepth.Size() != texels * 4) {
        result.mismatches = 1;
        printf("    scene CL high quality %s: trace sizes differ\n", label);
        return result;
    }

    const double exposure = run.view.preExposure;
    const rocks::Vec3d forward =
        VolumetricCloudScenePixelRay(run, run.size.x * 0.5, run.size.y * 0.5);
    rocks::render::SkyAtmosphereRayMarchOptions options;
    options.startKm = run.skyView.aerialPerspectiveStartDepthKm;
    options.viewDistanceScale = sky.atmosphere->aerialPerspectiveViewDistanceScale;
    options.applyLuminanceFactor = false;
    for (rocks::int32 y = 0; y < run.traceSize.y; y += HighQualityGridStep) {
        for (rocks::int32 x = 0; x < run.traceSize.x; x += HighQualityGridStep) {
            const rocks::usize texel = static_cast<rocks::usize>(y) * run.traceSize.x + x;
            const double offT = HighQualityHalf(off.cloudColor, texel * 4 + 3);
            const double runT = HighQualityHalf(run.cloudColor, texel * 4 + 3);
            if (!(offT <= HighQualityCloudTransmittance)) {
                // 구름 없는 텍셀은 AP·안개 pass가 (0, 0, 0, 1)을 쓴다(UE 이른 반환).
                const bool cleared = HighQualityHalf(run.cloudColor, texel * 4) == 0.0 &&
                                     HighQualityHalf(run.cloudColor, texel * 4 + 1) == 0.0 &&
                                     HighQualityHalf(run.cloudColor, texel * 4 + 2) == 0.0 &&
                                     runT == 1.0;
                ++result.empty;
                result.emptyMismatches += cleared ? 0u : 1u;
                continue;
            }

            const double depthKm = HighQualityHalf(off.cloudDepth, texel * 2);
            const bool same =
                runT == offT && HighQualityHalf(run.cloudDepth, texel * 2) == depthKm;
            const double pixelX = (x + 0.5) * HighQualityTraceScale;
            const double pixelY = (y + 0.5) * HighQualityTraceScale;
            const rocks::Vec3d direction = VolumetricCloudScenePixelRay(run, pixelX, pixelY);
            options.maxDistanceKm = depthKm;
            const rocks::render::SkyAtmospherePixel atmosphere =
                rocks::render::EvaluateSkyAtmosphereRayMarch(*sky.atmosphere, run.skyView,
                                                             sky.lights, *sky.luts, direction,
                                                             nullptr, options);
            rocks::render::HeightFogSample fogSample;
            fogSample.transmittance = 1.0;
            if (fog) {
                const double cosine = rocks::Dot(direction, forward);
                fogSample = rocks::render::EvaluateHeightFog(
                    run.fogConstants, direction * (depthKm * HighQualityKmToCm / cosine),
                    sky.distantSkyLight);
            }

            const double coverage = 1.0 - offT;
            const double skyChannels[3] = {atmosphere.luminance.x, atmosphere.luminance.y,
                                           atmosphere.luminance.z};
            const double fogChannels[3] = {fogSample.color.x, fogSample.color.y,
                                           fogSample.color.z};
            bool texelMatches = same;
            bool texelEffective = false;
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                const double offValue = HighQualityHalf(off.cloudColor, texel * 4 + channel);
                const double value = HighQualityHalf(run.cloudColor, texel * 4 + channel);
                const double inscatter = skyChannels[channel] * exposure;
                double expected = rocks::math::Min(
                    offValue * atmosphere.transmittance + coverage * inscatter,
                    rocks::render::SkyMaxOutputLuminance);
                expected = expected * fogSample.transmittance +
                           fogChannels[channel] * exposure * coverage;
                // 회색 투과율이 0이면 실제 평균은 [0, 문턱)이다 — 덮개 차만큼 더 허용한다.
                const double tolerance =
                    HighQualityRelative * rocks::math::Abs(expected) +
                    HighQualityHalfRounding *
                        rocks::math::Max(rocks::math::Abs(value), rocks::math::Abs(offValue)) +
                    HighQualityAbsolute * exposure +
                    (offT == 0.0 ? (inscatter + fogChannels[channel] * exposure) *
                                       HighQualityStopThreshold
                                 : 0.0);
                const double ratio = rocks::math::Abs(value - expected) / tolerance;
                result.worst = rocks::math::Max(result.worst, ratio);
                texelMatches = texelMatches && ratio <= 1.0;
                texelEffective = texelEffective || rocks::math::Abs(expected - offValue) >
                                                       HighQualityEffectRatio *
                                                           rocks::math::Abs(offValue);
            }

            if (!texelMatches && result.mismatches == 0) {
                printf("    scene CL high quality %s texel (%d, %d): depth %.3f km, off (%.5f, "
                       "%.5f, %.5f, %.4f), run (%.5f, %.5f, %.5f, %.4f), atmosphere (%.5f, %.5f, "
                       "%.5f, %.4f), fog (%.5f, %.5f, %.5f, %.4f)%s\n",
                       label, x, y, depthKm, HighQualityHalf(off.cloudColor, texel * 4),
                       HighQualityHalf(off.cloudColor, texel * 4 + 1),
                       HighQualityHalf(off.cloudColor, texel * 4 + 2), offT,
                       HighQualityHalf(run.cloudColor, texel * 4),
                       HighQualityHalf(run.cloudColor, texel * 4 + 1),
                       HighQualityHalf(run.cloudColor, texel * 4 + 2), runT,
                       atmosphere.luminance.x * exposure, atmosphere.luminance.y * exposure,
                       atmosphere.luminance.z * exposure, atmosphere.transmittance,
                       fogSample.color.x * exposure, fogSample.color.y * exposure,
                       fogSample.color.z * exposure, fogSample.transmittance,
                       same ? "" : " (transmittance or depth changed)");
            }

            result.mismatches += texelMatches ? 0u : 1u;
            ++result.compared;
            result.effective += texelEffective ? 1u : 0u;
        }
    }

    printf("    scene CL high quality %s: %u cloud texels (%u changed > %.0f%%), %u mismatches, "
           "worst %g x tolerance; %u empty texels (%u not cleared)\n",
           label, result.compared, result.effective, HighQualityEffectRatio * 100.0,
           result.mismatches, result.worst, result.empty, result.emptyMismatches);
    return result;
}

} // namespace

void CheckVolumetricCloudHighQualityScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudHighQualitySceneRunCount],
    const VolumetricCloudSceneReadback& off, rocks::Allocator& allocator,
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& aerial = runs[0];
    const VolumetricCloudSceneReadback& fogged = runs[1];
    check(aerial.present && fogged.present && off.present,
          "scene CL high quality aerial runs read back their traces");
    check(aerial.cloudSettings.highQualityAerialPerspective &&
              fogged.cloudSettings.highQualityAerialPerspective &&
              !off.cloudSettings.highQualityAerialPerspective,
          "scene CL high quality aerial runs enable the high quality aerial perspective CVar");
    if (!aerial.present || !fogged.present || !off.present) {
        return;
    }

    const rocks::render::RenderSkyAtmosphereDesc& atmosphere = aerial.skyAtmosphere;
    rocks::render::SkyAtmosphereLuts luts(allocator);
    const bool built =
        rocks::render::BuildSkyTransmittanceLut(atmosphere, luts.transmittance).IsOk() &&
        rocks::render::BuildSkyMultiScatteringLut(atmosphere, luts.transmittance.View(),
                                                  luts.multiScattering)
            .IsOk();
    check(built, "scene CL high quality aerial CPU atmosphere LUTs build");
    if (!built) {
        return;
    }

    HighQualitySky sky;
    sky.atmosphere = &atmosphere;
    sky.luts = &luts;
    const rocks::render::RenderLightDesc sun = VolumetricCloudSceneSun(aerial.mode);
    sky.lights[VolumetricCloudSceneSunIndex(aerial.mode)] =
        rocks::render::MakeSkyAtmosphereLight(&sun);
    // 안개 하늘 ambient(대기 heightFogContribution × 먼 하늘빛 — 렌더러 상수가 배율을 싣는다)다.
    sky.distantSkyLight = rocks::render::ComputeSkyDistantLight(atmosphere, sky.lights, luts);
    const HighQualityResult aerialResult = HighQualityCompare("aerial", aerial, off, sky, false);
    check(aerialResult.mismatches == 0 && aerialResult.compared >= HighQualityMinimumCompared &&
              aerialResult.effective > 0,
          "scene CL high quality aerial perspective over clouds matches the CPU atmosphere ray "
          "march to the cloud front depth");
    check(aerialResult.emptyMismatches == 0,
          "scene CL high quality aerial perspective clears texels without clouds");

    const HighQualityResult fogResult = HighQualityCompare("fog", fogged, off, sky, true);
    check(fogResult.mismatches == 0 && fogResult.compared >= HighQualityMinimumCompared &&
              fogResult.effective > 0,
          "scene CL high quality fog over clouds matches the CPU atmosphere ray march and height "
          "fog at the cloud front depth");
    check(fogResult.emptyMismatches == 0,
          "scene CL high quality fog over clouds clears texels without clouds");
}

} // namespace sandbox
