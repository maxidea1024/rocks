#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/VolumetricCloud.h>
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
// 분리 볼륨 대조 허용(장면 E AP 볼륨 대조와 같다 — 절대 1e-4, 상대 2%)이다.
constexpr double SceneApVolumeAbsolute = 1.0e-4;
constexpr double SceneApVolumeRelative = 0.02;
// 합친 볼륨이 CPU와 어긋나도 되는 texel 상한(지평선 아래 voxel 갈래 경계 — 화면 아래 모서리 먼
// slice)이다.
constexpr rocks::uint32 SceneApMaximumCombinedOff = 8;
// 분리 몫 대조(리뷰 반영): 합친 휘도 대비 몫의 절대 허용(fp16 반올림 둘 — 2^-11 × 2의 넉넉한 값)과
// 몫을 볼 합친 휘도 하한(그 아래는 절대 SceneApVolumeAbsolute)이다.
constexpr double SceneApShareAbsolute = 0.002;
constexpr double SceneApShareMinimum = 1.0e-3;
// GPU 두 반 휘도 합 = 합친 휘도 허용(fp16 반올림 셋 — 상대 0.5% + 절대 1e-5)이다.
constexpr double SceneApSumRelative = 0.005;
constexpr double SceneApSumAbsolute = 1.0e-5;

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

// tAP 점 AP 표본 문맥이다: 합친 볼륨(separated 거짓) 또는 분리 볼륨 두 반(Mie·Rayleigh)과 각자
// 시작· fade 역수다(44.5f절 VC6a2 — 시작은 view AP 시작과 max).
struct SceneApSampler {
    rocks::Span<const float> combined;
    bool separated = false;
    rocks::Span<const float> mie;
    rocks::Span<const float> ray;
    double mieStartKm = 0.0;
    double mieFadeInvKm = 0.0;
    double rayStartKm = 0.0;
    double rayFadeInvKm = 0.0;
};

rocks::Vec4d SceneApSample(const VolumetricCloudSceneReadback& run, const SceneApSampler& sampler,
                           const rocks::Vec3d& positionCm, double ndcX, double ndcY) noexcept {
    const double viewStart = run.skyView.aerialPerspectiveStartDepthKm;
    if (!sampler.separated) {
        return rocks::render::SampleSkyAerialPerspective(
            run.skyView, sampler.combined, positionCm, ndcX, ndcY, viewStart,
            rocks::render::SkyAerialPerspectiveNearFadeInvKm);
    }

    const rocks::Vec4d mie = rocks::render::SampleSkyAerialPerspective(
        run.skyView, sampler.mie, positionCm, ndcX, ndcY,
        rocks::math::Max(viewStart, sampler.mieStartKm), sampler.mieFadeInvKm);
    const rocks::Vec4d ray = rocks::render::SampleSkyAerialPerspective(
        run.skyView, sampler.ray, positionCm, ndcX, ndcY,
        rocks::math::Max(viewStart, sampler.rayStartKm), sampler.rayFadeInvKm);
    return rocks::Vec4d(mie.x + ray.x, mie.y + ray.y, mie.z + ray.z, mie.w * ray.w);
}

// 켬 run과 끔 run의 추적 텍셀을 격자로 견준다(설명은 머리 주석).
SceneApResult SceneApCompare(const char* label, const VolumetricCloudSceneReadback& on,
                             const VolumetricCloudSceneReadback& off,
                             const SceneApSampler& sampler) noexcept {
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
            const rocks::Vec4d ap =
                SceneApSample(on, sampler, direction * (depthKm * SceneApKmToCm), ndcX, ndcY);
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

    // 숨김 run(44.5f절 — UE SkyAtmosphereCommon.ush:54): 대기를 주 pass에 그리지 않으면 AP를
    // 적용하지 않아 끔 run과 byte 같다.
    const VolumetricCloudSceneReadback& hidden = runs[5];
    const bool hiddenSame = hidden.present && SceneApSameBytes(hidden.cloudColor, off.cloudColor) &&
                            SceneApSameBytes(hidden.cloudDepth, off.cloudDepth) &&
                            !off.cloudColor.IsEmpty();
    printf("    scene CL aerial hidden atmosphere: same bytes as the off run %s\n",
           hiddenSame ? "yes" : "no");
    check(hiddenSame, "scene CL clouds skip the aerial perspective of an atmosphere that is not "
                      "rendered in the main pass");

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

        SceneApSampler sampler;
        sampler.combined = rocks::Span<const float>(volume.Data(), volume.Size());
        const SceneApResult result = SceneApCompare(labels[index], run, off, sampler);
        check(result.mismatches == 0 && result.compared >= SceneApMinimumCompared,
              "scene CL aerial perspective over clouds matches the CPU aerial perspective at tAP");
        check(result.far >= SceneApMinimumFar && result.effective > 0,
              "scene CL aerial run has far cloud texels where the aerial perspective is visible");
    }

    // 분리 run(44.5f절 VC6a2): readback 분리 볼륨 두 반이 CPU Mie만·Rayleigh만 볼륨과 맞고, 추적
    // 텍셀 몫이 두 반의 각자 시작·fade 표본과 맞는다.
    const VolumetricCloudSceneReadback& separated = runs[4];
    rocks::Array<float> split(allocator);
    const rocks::usize half =
        static_cast<rocks::usize>(rocks::render::SkyAerialPerspectiveLutSize) *
        rocks::render::SkyAerialPerspectiveLutSize * rocks::render::SkyAerialPerspectiveLutDepth *
        rocks::render::SkyLutChannels;
    const bool splitRead = separated.present && separated.skyPresent &&
                           separated.skyAerialPerspectiveSeparated.Size() == half * 2 * 2 &&
                           split.TryResize(half * 2).IsOk();
    check(splitRead, "scene CL separated aerial run reads back its separated volume");
    if (!splitRead) {
        return;
    }

    for (rocks::usize index = 0; index < half * 2; ++index) {
        split[index] =
            static_cast<float>(SceneApHalf(separated.skyAerialPerspectiveSeparated, index));
    }

    const rocks::render::RenderSkyAtmosphereDesc& atmosphere = separated.skyAtmosphere;
    rocks::render::SkyAtmosphereLuts luts(allocator);
    rocks::Array<float> combinedCpu(allocator);
    rocks::Array<float> mieCpu(allocator);
    rocks::Array<float> rayCpu(allocator);
    const rocks::render::RenderLightDesc sun = VolumetricCloudSceneSun(separated.mode);
    rocks::render::SkyAtmosphereLight lights[rocks::render::RenderAtmosphereLightCount];
    lights[VolumetricCloudSceneSunIndex(separated.mode)] =
        rocks::render::MakeSkyAtmosphereLight(&sun);
    const bool built =
        rocks::render::BuildSkyTransmittanceLut(atmosphere, luts.transmittance).IsOk() &&
        rocks::render::BuildSkyMultiScatteringLut(atmosphere, luts.transmittance.View(),
                                                  luts.multiScattering)
            .IsOk() &&
        rocks::render::BuildSkyAerialPerspectiveVolume(atmosphere, separated.skyView, lights,
                                                       separated.view.clipToTranslatedWorld, luts,
                                                       combinedCpu, nullptr, &mieCpu, &rayCpu)
            .IsOk();
    check(built, "scene CL separated aerial CPU volumes build");
    if (!built) {
        return;
    }

    // 합친 볼륨 readback(같은 run)과 CPU 합친 볼륨의 어긋난 texel은 분리와 무관한 갈래(지평선 아래
    // voxel 끌어올림 — GPU float·CPU double 경계, D3D12에서 화면 아래 모서리 먼 slice 3 texel)라 두
    // 반 대조에서 따로 센다.
    rocks::Array<float> combinedGpu(allocator);
    const bool combinedRead = SceneApVolume(separated.skyAerialPerspective, combinedGpu);
    check(combinedRead, "scene CL separated aerial run reads back its combined volume");
    if (!combinedRead) {
        return;
    }

    const auto near = [](double actual, double expected) noexcept {
        return rocks::math::Abs(actual - expected) <=
               SceneApVolumeAbsolute + SceneApVolumeRelative * rocks::math::Abs(expected);
    };
    const rocks::usize texelCount = half / rocks::render::SkyLutChannels;
    const auto combinedOff = [&](rocks::usize texel) noexcept {
        for (rocks::usize channel = 0; channel < rocks::render::SkyLutChannels; ++channel) {
            const rocks::usize index = texel * rocks::render::SkyLutChannels + channel;
            if (!near(combinedGpu[index], combinedCpu[index])) {
                return true;
            }
        }

        return false;
    };
    rocks::uint32 combinedMismatches = 0;
    for (rocks::usize texel = 0; texel < texelCount; ++texel) {
        combinedMismatches += combinedOff(texel) ? 1u : 0u;
    }

    printf("    scene CL aerial separated combined volume: %u texels off the CPU volume\n",
           combinedMismatches);
    // 몫 대조: 휘도 채널은 합친 볼륨 대비 몫(GPU 몫 ÷ GPU 합친 = CPU 몫 ÷ CPU 합친 — 공유 적분의
    // LUT 표본 오차가 약분된다)을 CPU 몫의 상대 2% + SceneApShareAbsolute로 보고, 합친 휘도가
    // SceneApShareMinimum보다 작으면 값을 절대 SceneApVolumeAbsolute로 본다. 투과율(a)은 CPU 분리
    // 볼륨과 제 값의 2% + 1e-4다. 합친 볼륨도 CPU와 어긋난 texel은 따로 센다.
    const auto volumeMismatches = [&](rocks::usize offset, const rocks::Array<float>& cpu,
                                      const char* name) noexcept {
        rocks::uint32 mismatches = 0;
        rocks::uint32 shared = 0;
        double worst = 0.0;
        for (rocks::usize index = 0; index < half; ++index) {
            const double expected = cpu[index];
            const double actual = split[offset + index];
            const double cpuTotal = combinedCpu[index];
            const double gpuTotal = combinedGpu[index];
            double error = rocks::math::Abs(actual - expected);
            double tolerance =
                SceneApVolumeAbsolute + SceneApVolumeRelative * rocks::math::Abs(expected);
            if (index % rocks::render::SkyLutChannels != 3) {
                if (cpuTotal >= SceneApShareMinimum && gpuTotal >= SceneApShareMinimum) {
                    const double expectedShare = expected / cpuTotal;
                    error = rocks::math::Abs(actual / gpuTotal - expectedShare);
                    tolerance = SceneApShareAbsolute + SceneApVolumeRelative * expectedShare;
                } else {
                    tolerance = SceneApVolumeAbsolute;
                }
            }

            const rocks::usize texel = index / rocks::render::SkyLutChannels;
            if (error <= tolerance) {
                worst = rocks::math::Max(worst, error / tolerance);
                continue;
            }

            if (combinedOff(texel)) {
                ++shared;
                continue;
            }

            if (mismatches == 0) {
                printf("    scene CL aerial separated %s volume texel %u channel %u: %g (combined "
                       "%g), "
                       "expected %g (combined %g)\n",
                       name, static_cast<rocks::uint32>(texel),
                       static_cast<rocks::uint32>(index % rocks::render::SkyLutChannels), actual,
                       gpuTotal, expected, cpuTotal);
            }

            ++mismatches;
        }

        printf("    scene CL aerial separated %s volume: %u mismatching channels (%u more where "
               "the combined volume is also off), worst %g x tolerance\n",
               name, mismatches, shared, worst);
        return mismatches;
    };
    check(volumeMismatches(0, mieCpu, "Mie") == 0 &&
              volumeMismatches(half, rayCpu, "Rayleigh") == 0,
          "scene CL separated aerial perspective volume shares match the CPU Mie-only and "
          "Rayleigh-only shares");
    check(combinedMismatches <= SceneApMaximumCombinedOff,
          "scene CL separated aerial run's combined volume is off the CPU volume only at a few "
          "horizon boundary texels");

    // GPU 안에서: Mie + Rayleigh 휘도 = 합친 휘도(같은 적분 루프 — fp16 반올림만)다.
    rocks::uint32 sumMismatches = 0;
    double sumWorst = 0.0;
    for (rocks::usize texel = 0; texel < texelCount; ++texel) {
        for (rocks::usize channel = 0; channel < 3; ++channel) {
            const rocks::usize index = texel * rocks::render::SkyLutChannels + channel;
            const double sum = static_cast<double>(split[index]) + split[half + index];
            const double total = combinedGpu[index];
            const double tolerance =
                SceneApSumAbsolute + SceneApSumRelative * rocks::math::Abs(total);
            sumWorst = rocks::math::Max(sumWorst, rocks::math::Abs(sum - total) / tolerance);
            sumMismatches += rocks::math::Abs(sum - total) <= tolerance ? 0u : 1u;
        }
    }

    printf("    scene CL aerial separated Mie + Rayleigh luminance vs combined: %u mismatching "
           "channels, worst %g x tolerance\n",
           sumMismatches, sumWorst);
    check(sumMismatches == 0,
          "scene CL separated aerial Mie and Rayleigh luminance add up to the combined volume");

    SceneApSampler sampler;
    sampler.separated = true;
    sampler.mie = rocks::Span<const float>(split.Data(), half);
    sampler.ray = rocks::Span<const float>(split.Data() + half, half);
    // 시작·fade는 run의 구름 렌더 값에서 읽는다(fade 역수는 렌더러와 같은 함수).
    rocks::render::RenderVolumetricCloudDesc separatedCloud = VolumetricCloudSceneCloud();
    ApplyVolumetricCloudAerialSeparated(separatedCloud);
    sampler.mieStartKm = separatedCloud.aerialPerspectiveMieScatteringStartDistanceKm;
    sampler.mieFadeInvKm = rocks::render::VolumetricCloudAerialPerspectiveFadeInverse(
        separatedCloud.aerialPerspectiveMieScatteringFadeDistanceKm);
    sampler.rayStartKm = separatedCloud.aerialPerspectiveRayleighScatteringStartDistanceKm;
    sampler.rayFadeInvKm = rocks::render::VolumetricCloudAerialPerspectiveFadeInverse(
        separatedCloud.aerialPerspectiveRayleighScatteringFadeDistanceKm);
    const SceneApResult result = SceneApCompare("separated", separated, off, sampler);
    check(result.mismatches == 0 && result.compared >= SceneApMinimumCompared &&
              result.far >= SceneApMinimumFar,
          "scene CL separated aerial perspective over clouds matches the CPU Mie and Rayleigh "
          "volumes at tAP");
}

} // namespace sandbox
