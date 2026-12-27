#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/SkyLight.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <stdio.h>
#include <string.h>

// 장면 CS 대기(구름 그림자의 대기 적용 — Docs/Design/Renderer 44.5d절 VC4b5) 대조다. 렌더러가 만든
// sky view LUT·AP 볼륨과 하늘 픽셀을 readback한 구름 그림자 맵을 표본하는 CPU 대기 참조와 견준다.
namespace sandbox {

namespace {

// LUT 허용(장면 E 대기 대조와 같다 — 절대 1e−4, 상대 2%)과 픽셀 허용(장면 E 안개 허용 — 절대
// 2/255, 상대 2%)이다.
constexpr double SceneCsSkyLutTolerance = 1.0e-4;
// WARP는 볼륨의 칸 하나(15095)가 2.1% 다르다. 하드웨어는 2% 안이다.
constexpr double SceneCsSkyLutRelativeTolerance = 0.025;
constexpr double SceneCsSkyPixelTolerance = 2.0 / 255.0;
constexpr double SceneCsSkyPixelRelativeTolerance = 0.02;
// 픽셀 광선을 만드는 두 device 깊이(근평면 1, 가운데 0.5 — reversed Z)다.
constexpr double SceneCsSkyNearDeviceDepth = 1.0;
constexpr double SceneCsSkyMidDeviceDepth = 0.5;
// RGBA16Float 한 texel의 byte 수다.
constexpr rocks::usize SceneCsSkyTexelBytes = 8;
// LUT의 회색 transmittance 채널(a)이다. 구름 그림자는 산란 휘도(rgb)만 곱하고 a는 바꾸지 않아 이
// 대조는 rgb만 본다(a는 장면 E 대기 대조 — 28.5절 RS5d2 — 가 본다. 이 장면의 지평을 스치는 먼 AP
// texel에서 lavapipe가 허용 경계 1.002배에 걸렸고 광원 0·1 run이 같은 값이었다).
constexpr rocks::usize SceneCsSkyTransmittanceChannel = 3;
// 대기 밖 run의 비공허(화면 휘도 합): CPU 구름 그림자가 합을 줄이는 최소 비율과 GPU 감소가 CPU
// 감소에 맞아야 하는 상대 범위다.
constexpr double SceneCsSkySpaceMinimumDarkening = 0.005;
constexpr double SceneCsSkySpaceDarkeningAgreement = 0.25;
// sky light capture view의 근평면(cm — 렌더러 SkyLightCaptureNearPlane, ray march에는 쓰이지
// 않는다)이다.
constexpr double SceneCsSkyCaptureNearPlane = 5.0;
// sky AO 맵 공간 대조 허용이다(렌더러와 같은 double 식 — 반올림만 덮는다): 스칼라·방향과 기준점
// cm다.
constexpr double SceneCsSkyAoSpaceTolerance = 1.0e-9;
constexpr double SceneCsSkyAoSpaceToleranceCm = 1.0e-3;
// sky AO 최종 맵의 CPU 원뿔 필터 대조 허용이다: 상대 2%에 채널별 절대(앞 깊이 km, 평균 소멸,
// 광학 깊이)를 더한다. 하드웨어 bilinear(8비트 subtexel)·fp16 저장이 반공간 경계를 지나는 표본의
// 값을 조금 옮긴다.
constexpr double SceneCsSkyAoFilterRelative = 0.02;
constexpr double SceneCsSkyAoFilterDepthKm = 0.05;
constexpr double SceneCsSkyAoFilterExtinction = 1.0e-3;
constexpr double SceneCsSkyAoFilterOpticalDepth = 0.02;
// sky AO run 가운데 대기 안 run 수다(세기 1·세기 0·컴포넌트 끔·CVar 끔 — 뒤 둘은 대기 밖 run).
constexpr rocks::uint32 SceneCsSkyAoInsideRunCount = 4;

// 구름 그림자 표본 문맥이다: readback 최종 맵 texel과 크기, view 카메라 기준 translated → 광원
// clip, far km, 맵을 만든 대기 광원 번호와 그 광원의 대기 강도, 그리고 표본 값이다: bounded가
// 거짓이면 정확한 값(SampleVolumetricCloudShadow), 참이면 bound 쪽 하드웨어 정밀도 끝
// (SampleVolumetricCloudShadowBound)이다.
struct SceneCsSkySampler {
    rocks::Span<const rocks::render::VolumetricCloudShadowTexel> texels;
    rocks::IntVec2 size;
    rocks::Mat4d translatedToClip;
    double farDepthKm = 0.0;
    rocks::uint32 light = 0;
    double strength = 1.0;
    bool bounded = false;
    rocks::render::VolumetricCloudShadowBound bound =
        rocks::render::VolumetricCloudShadowBound::Lower;
};

// 셰이더 SkyCloudShadow와 같은 식이다: 맵을 만든 광원이고 대기 강도가 0보다 크면
// saturate(lerp(1, T, 강도)), 아니면 1이다(강도 ≥ 0이라 T의 하한·상한이 결과의 하한·상한이다).
double SceneCsSkyCloudShadow(rocks::uint32 light, const rocks::Vec3d& translatedCm,
                             const void* context) noexcept {
    const SceneCsSkySampler& sampler = *static_cast<const SceneCsSkySampler*>(context);
    double shadow = 1.0;
    if (light == sampler.light && sampler.strength > 0.0) {
        const double transmittance =
            sampler.bounded ? rocks::render::SampleVolumetricCloudShadowBound(
                                  sampler.texels, sampler.size, sampler.translatedToClip,
                                  sampler.farDepthKm, translatedCm, sampler.bound)
                            : rocks::render::SampleVolumetricCloudShadow(
                                  sampler.texels, sampler.size, sampler.translatedToClip,
                                  sampler.farDepthKm, translatedCm, nullptr);
        shadow = rocks::math::Clamp(1.0 + (transmittance - 1.0) * sampler.strength, 0.0, 1.0);
    }

    return shadow;
}

double SceneCsSkyHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec3d SceneCsSkyUnproject(const rocks::Mat4d& clipToTranslatedWorld, double ndcX,
                                 double ndcY, double depth) noexcept {
    const rocks::Vec4d point =
        clipToTranslatedWorld.TransformVector4(rocks::Vec4d(ndcX, ndcY, depth, 1.0));
    return rocks::Vec3d(point.x, point.y, point.z) / point.w;
}

bool SceneCsSkyNear(double actual, double expected, double absolute, double relative) noexcept {
    return rocks::math::Abs(actual - expected) <= absolute + relative * rocks::math::Abs(expected);
}

// GPU LUT(RGBA16Float readback)와 CPU LUT의 rgb를 대조한다: 채널이 CPU 값·하한·상한 LUT의 범위에서
// 허용 (CPU 값 기준) 안이면 맞다. 틀린 채널 수를 돌려주고 첫 틀림·가장 나쁜 비율(CPU 값 기준)과
// 범위로만 맞은 채널 수를 출력한다. 크기가 다르면 채널 수 전체를 돌려준다.
rocks::usize SceneCsSkyLutMismatches(const char* label, const rocks::Array<rocks::uint8>& gpu,
                                     const rocks::Array<float>& cpu, const rocks::Array<float>& low,
                                     const rocks::Array<float>& high) noexcept {
    if (gpu.Size() != cpu.Size() * sizeof(rocks::uint16) || low.Size() != cpu.Size() ||
        high.Size() != cpu.Size()) {
        printf("    scene CS sky %s: %u bytes, expected %u\n", label,
               static_cast<rocks::uint32>(gpu.Size()),
               static_cast<rocks::uint32>(cpu.Size() * sizeof(rocks::uint16)));
        return cpu.Size() + 1;
    }

    rocks::usize mismatches = 0;
    rocks::usize bracketed = 0;
    double worst = 0.0;
    for (rocks::usize index = 0; index < cpu.Size(); ++index) {
        if (index % rocks::render::SkyLutChannels == SceneCsSkyTransmittanceChannel) {
            continue;
        }

        const double expected = cpu[index];
        const double lowest =
            rocks::math::Min(expected, rocks::math::Min<double>(low[index], high[index]));
        const double highest =
            rocks::math::Max(expected, rocks::math::Max<double>(low[index], high[index]));
        const double actual = SceneCsSkyHalf(gpu, index);
        const double tolerance =
            SceneCsSkyLutTolerance + SceneCsSkyLutRelativeTolerance * rocks::math::Abs(expected);
        worst = rocks::math::Max(worst, rocks::math::Abs(actual - expected) / tolerance);
        const bool exact = rocks::math::Abs(actual - expected) <= tolerance;
        const bool inRange = actual >= lowest - tolerance && actual <= highest + tolerance;
        bracketed += !exact && inRange ? 1u : 0u;
        if (!inRange) {
            if (mismatches == 0) {
                printf("    scene CS sky %s texel %u channel %u: %g, expected %g (range %g to "
                       "%g)\n",
                       label, static_cast<rocks::uint32>(index / rocks::render::SkyLutChannels),
                       static_cast<rocks::uint32>(index % rocks::render::SkyLutChannels), actual,
                       expected, lowest, highest);
            }

            ++mismatches;
        }
    }

    printf("    scene CS sky %s: %u mismatching channels, %u inside only the hardware filter "
           "range, worst "
           "%g x tolerance\n",
           label, static_cast<rocks::uint32>(mismatches), static_cast<rocks::uint32>(bracketed),
           worst);
    return mismatches;
}

// GPU LUT 채널 가운데 CPU LUT(구름 그림자 없음)와 허용보다 다른 수다.
rocks::usize SceneCsSkyLutDiffering(const rocks::Array<rocks::uint8>& gpu,
                                    const rocks::Array<float>& cpu) noexcept {
    rocks::usize differing = 0;
    if (gpu.Size() == cpu.Size() * sizeof(rocks::uint16)) {
        for (rocks::usize index = 0; index < cpu.Size(); ++index) {
            differing += SceneCsSkyNear(SceneCsSkyHalf(gpu, index), cpu[index],
                                        SceneCsSkyLutTolerance, SceneCsSkyLutRelativeTolerance)
                             ? 0u
                             : 1u;
        }
    }

    return differing;
}

// run 하나의 픽셀 대조 결과다: 틀린 픽셀 수, 구름 그림자 없는 CPU 값과 허용보다 다른 픽셀 수, 화면
// 휘도 합(GPU, 구름 그림자 CPU, 구름 그림자 없는 CPU — RGB 모두, preExposure 곱)이다.
struct SceneCsSkyPixelResult {
    rocks::uint32 mismatches = 0;
    rocks::uint32 differing = 0;
    double actualSum = 0.0;
    double expectedSum = 0.0;
    double plainSum = 0.0;
};

// 모든 픽셀(물체 없음 — 하늘, 배경 0)을 CPU 하늘 pass 값 × preExposure와 대조한다. withShadow는
// 구름 그림자 표본, withoutShadow는 null 표본(비공허 기준)이다.
SceneCsSkyPixelResult SceneCsSkyPixels(
    const char* label, const VolumetricCloudSceneReadback& run,
    const rocks::render::RenderSkyAtmosphereDesc& atmosphere,
    const rocks::render::SkyAtmosphereLight (&lights)[rocks::render::RenderAtmosphereLightCount],
    const rocks::render::SkyAtmosphereLuts& withShadowLuts,
    const rocks::render::SkyAtmosphereLuts& withoutShadowLuts,
    const rocks::render::SkyCloudShadowSampler& sampler) noexcept {
    SceneCsSkyPixelResult result;
    const rocks::usize pixels = static_cast<rocks::usize>(run.size.x) * run.size.y;
    if (run.color.Size() != pixels * SceneCsSkyTexelBytes) {
        result.mismatches = static_cast<rocks::uint32>(pixels) + 1u;
        printf("    scene CS sky %s colors: %u bytes, expected %u\n", label,
               static_cast<rocks::uint32>(run.color.Size()),
               static_cast<rocks::uint32>(pixels * SceneCsSkyTexelBytes));
        return result;
    }

    const double exposure = run.view.preExposure;
    for (rocks::int32 y = 0; y < run.size.y; ++y) {
        for (rocks::int32 x = 0; x < run.size.x; ++x) {
            const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
            const double ndcX = (x + 0.5) / run.size.x * 2.0 - 1.0;
            const double ndcY = 1.0 - (y + 0.5) / run.size.y * 2.0;
            const rocks::Vec3d nearPoint = SceneCsSkyUnproject(run.view.clipToTranslatedWorld, ndcX,
                                                               ndcY, SceneCsSkyNearDeviceDepth);
            const rocks::Vec3d midPoint = SceneCsSkyUnproject(run.view.clipToTranslatedWorld, ndcX,
                                                              ndcY, SceneCsSkyMidDeviceDepth);
            const rocks::Vec3d direction = (midPoint - nearPoint).TryNormalize().Value();
            const rocks::render::SkyAtmospherePixel expected =
                rocks::render::EvaluateSkyAtmospherePixel(atmosphere, run.skyView, lights,
                                                          withShadowLuts, direction, 0.0,
                                                          rocks::Vec3d(), ndcX, ndcY, &sampler);
            const rocks::render::SkyAtmospherePixel plain =
                rocks::render::EvaluateSkyAtmospherePixel(atmosphere, run.skyView, lights,
                                                          withoutShadowLuts, direction, 0.0,
                                                          rocks::Vec3d(), ndcX, ndcY, nullptr);
            const double values[3] = {expected.luminance.x, expected.luminance.y,
                                      expected.luminance.z};
            const double plainValues[3] = {plain.luminance.x, plain.luminance.y, plain.luminance.z};
            bool pixelMismatch = false;
            bool pixelDiffers = false;
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                const double actual = SceneCsSkyHalf(run.color, pixel * 4 + channel);
                const double value = values[channel] * exposure;
                const bool off = !SceneCsSkyNear(actual, value, SceneCsSkyPixelTolerance,
                                                 SceneCsSkyPixelRelativeTolerance);
                if (off && result.mismatches == 0 && !pixelMismatch) {
                    printf("    scene CS sky %s pixel (%d, %d) channel %u: %f, expected %f "
                           "(without cloud shadow %f)\n",
                           label, x, y, channel, actual, value, plainValues[channel] * exposure);
                }

                pixelMismatch = pixelMismatch || off;
                result.actualSum += actual;
                result.expectedSum += value;
                result.plainSum += plainValues[channel] * exposure;
                pixelDiffers =
                    pixelDiffers ||
                    !SceneCsSkyNear(actual, plainValues[channel] * exposure,
                                    SceneCsSkyPixelTolerance, SceneCsSkyPixelRelativeTolerance);
            }

            result.mismatches += pixelMismatch ? 1u : 0u;
            result.differing += pixelDiffers ? 1u : 0u;
        }
    }

    printf("    scene CS sky %s pixels: %u mismatches, %u differ from the sky without cloud "
           "shadow (of %u), luminance sum %g (CPU %g, without cloud shadow %g)\n",
           label, result.mismatches, result.differing, static_cast<rocks::uint32>(pixels),
           result.actualSum, result.expectedSum, result.plainSum);
    return result;
}

// sky light 실시간 capture(44.5d절 VC4b5b·44.5e절 VC5b)의 대조다: 구름 없는 첫 프레임·구름 넣은
// 마지막 프레임의 convolved cube mip 0 입체각 가중 휘도 합의 감소가 CPU capture mip 0(sampler —
// readback 맵 정확 표본, capture 위치 기준 translated) 합의 감소 ±25% 안이고 CPU 감소가 0.5%를
// 넘는다. convolved mip 0은 좁은 GGX 필터라 합이 capture 합과 거의 같고, 두 프레임이 같은 필터를
// 지나므로 비로 본다. label은 출력 머리, message는 check 문구다.
void SceneCsSkyCaptureDarkening(
    const char* label, const char* message, const VolumetricCloudSceneReadback& run,
    const rocks::render::RenderSkyAtmosphereDesc& atmosphere,
    const rocks::render::SkyAtmosphereLight (&lights)[rocks::render::RenderAtmosphereLightCount],
    const rocks::render::SkyAtmosphereLuts& luts,
    const rocks::render::SkyCloudShadowSampler& sampler, VolumetricCloudSceneCheck check) noexcept {
    const rocks::uint32 size = run.skyCaptureSize;
    const rocks::usize bytes =
        rocks::usize{rocks::render::CubeFaceCount} * size * size * SceneCsSkyTexelBytes;
    const bool ready =
        size != 0 && run.skyCaptureClear.Size() == bytes && run.skyCaptureClouded.Size() == bytes;
    check(ready, "scene CS sky capture run reads back both sky light captures");
    if (!ready) {
        return;
    }

    const rocks::Vec3d capturePosition = VolumetricCloudSceneSkyLight(run.mode).capturePosition;
    const rocks::render::SkyAtmosphereViewData view = rocks::render::ComputeSkyAtmosphereViewData(
        atmosphere, capturePosition, rocks::Vec3d(1.0, 0.0, 0.0), SceneCsSkyCaptureNearPlane);
    double clearSum = 0.0;
    double cloudedSum = 0.0;
    double cpuPlainSum = 0.0;
    double cpuShadowSum = 0.0;
    for (rocks::uint32 face = 0; face < rocks::render::CubeFaceCount; ++face) {
        for (rocks::uint32 y = 0; y < size; ++y) {
            for (rocks::uint32 x = 0; x < size; ++x) {
                const rocks::Vec3d vector = rocks::render::CubemapVector(
                    rocks::Vec2d((x + 0.5) / size * 2.0 - 1.0, (y + 0.5) / size * 2.0 - 1.0), face);
                const double length = vector.Length();
                // cube texel 입체각은 1 / |v|³에 비례한다(face 평면 거리 1).
                const double weight = 1.0 / (length * length * length);
                const rocks::Vec3d direction = vector * (1.0 / length);
                const rocks::render::SkyAtmospherePixel plain =
                    rocks::render::EvaluateSkyAtmosphereRayMarch(atmosphere, view, lights, luts,
                                                                 direction);
                const rocks::render::SkyAtmospherePixel shadowed =
                    rocks::render::EvaluateSkyAtmosphereRayMarch(atmosphere, view, lights, luts,
                                                                 direction, &sampler);
                cpuPlainSum += weight * (plain.luminance.x + plain.luminance.y + plain.luminance.z);
                cpuShadowSum +=
                    weight * (shadowed.luminance.x + shadowed.luminance.y + shadowed.luminance.z);
                const rocks::usize texel = (static_cast<rocks::usize>(face) * size + y) * size + x;
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    clearSum += weight * SceneCsSkyHalf(run.skyCaptureClear, texel * 4 + channel);
                    cloudedSum +=
                        weight * SceneCsSkyHalf(run.skyCaptureClouded, texel * 4 + channel);
                }
            }
        }
    }

    const double cpuDarkening = cpuPlainSum > 0.0 ? 1.0 - cpuShadowSum / cpuPlainSum : 0.0;
    const double gpuDarkening = clearSum > 0.0 ? 1.0 - cloudedSum / clearSum : 0.0;
    printf("    scene CS sky %s light capture darkening: GPU %g, CPU %g\n", label, gpuDarkening,
           cpuDarkening);
    check(cpuDarkening > SceneCsSkySpaceMinimumDarkening &&
              rocks::math::Abs(gpuDarkening - cpuDarkening) <=
                  SceneCsSkySpaceDarkeningAgreement * cpuDarkening,
          message);
}

// sky AO 표본 문맥이다(44.5e절 VC5b): readback 최종 sky AO 맵 texel과 크기, 표본 위치 기준
// translated → 맵 clip, far km, 그리고 표본 값이다: bounded가 거짓이면 정확한 값
// (SampleVolumetricCloudShadow), 참이면 bound 쪽 하드웨어 정밀도 끝
// (SampleVolumetricCloudShadowBound)이다.
struct SceneCsSkyAoSampler {
    rocks::Span<const rocks::render::VolumetricCloudShadowTexel> texels;
    rocks::IntVec2 size;
    rocks::Mat4d translatedToClip;
    double farDepthKm = 0.0;
    bool bounded = false;
    rocks::render::VolumetricCloudShadowBound bound =
        rocks::render::VolumetricCloudShadowBound::Lower;
};

// 셰이더 SampleCloudSkyAoTransmittance와 같은 식이다: saturate(exp(−광학 깊이))다(세기는 추적할 때
// 맵 광학 깊이에 들었다).
double SceneCsSkyAo(const rocks::Vec3d& translatedCm, const void* context) noexcept {
    const SceneCsSkyAoSampler& sampler = *static_cast<const SceneCsSkyAoSampler*>(context);
    return sampler.bounded ? rocks::render::SampleVolumetricCloudShadowBound(
                                 sampler.texels, sampler.size, sampler.translatedToClip,
                                 sampler.farDepthKm, translatedCm, sampler.bound)
                           : rocks::render::SampleVolumetricCloudShadow(
                                 sampler.texels, sampler.size, sampler.translatedToClip,
                                 sampler.farDepthKm, translatedCm, nullptr);
}

// sky AO만 표본하는 대기 표본기다(sky AO run의 해는 구름 그림자 맵을 만들지 않는다).
rocks::render::SkyCloudShadowSampler
SceneCsSkyAoSamplerOf(const SceneCsSkyAoSampler& context) noexcept {
    rocks::render::SkyCloudShadowSampler sampler;
    sampler.context = &context;
    sampler.skyAo = &SceneCsSkyAo;
    return sampler;
}

bool SceneCsSkySameBytes(const rocks::Array<rocks::uint8>& left,
                         const rocks::Array<rocks::uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

// (2) 렌더러 맵 공간이 따로 구한 공간과 같은가다(같은 double 식이라 허용은 반올림만 덮는다).
bool SceneCsSkyAoSameSpace(const rocks::render::VolumetricCloudShadowMap& actual,
                           const rocks::render::VolumetricCloudShadowMap& expected) noexcept {
    return actual.resolution == expected.resolution &&
           actual.tracingResolution == expected.tracingResolution &&
           actual.tracingScale == expected.tracingScale &&
           actual.tracingOffset == expected.tracingOffset &&
           rocks::math::Abs(actual.strength - expected.strength) <= SceneCsSkyAoSpaceTolerance &&
           rocks::math::Abs(actual.sampleCount - expected.sampleCount) <=
               SceneCsSkyAoSpaceTolerance &&
           rocks::math::Abs(actual.farDepthKm - expected.farDepthKm) <=
               SceneCsSkyAoSpaceTolerance &&
           (actual.anchorCm - expected.anchorCm).Length() <= SceneCsSkyAoSpaceToleranceCm &&
           (actual.traceDirection - expected.traceDirection).Length() <= SceneCsSkyAoSpaceTolerance;
}

bool SceneCsSkyAoNear(double actual, double expected, double absolute) noexcept {
    return SceneCsSkyNear(actual, expected, absolute, SceneCsSkyAoFilterRelative);
}

// (4) 최종 sky AO 맵이 readback 추적 맵의 CPU 원뿔 필터(FilterVolumetricCloudSkyAoTexel)와 같은
// texel 수를 센다. 틀린 texel 수를 돌려주고 첫 틀림과 가장 나쁜 광학 깊이 차를 출력한다.
rocks::uint32 SceneCsSkyAoFilterMismatches(
    const char* label, rocks::Span<const rocks::render::VolumetricCloudShadowTexel> traced,
    rocks::Span<const rocks::render::VolumetricCloudShadowTexel> map, const rocks::IntVec2& size,
    const rocks::render::VolumetricCloudLayer& layer,
    const rocks::render::RenderSkyLightDesc& sky) noexcept {
    rocks::uint32 mismatches = 0;
    double worst = 0.0;
    for (rocks::int32 y = 0; y < size.y; ++y) {
        for (rocks::int32 x = 0; x < size.x; ++x) {
            const rocks::render::VolumetricCloudShadowTexel expected =
                rocks::render::FilterVolumetricCloudSkyAoTexel(traced, size, rocks::IntVec2(x, y),
                                                               layer, sky);
            const rocks::render::VolumetricCloudShadowTexel& actual =
                map[static_cast<rocks::usize>(y) * size.x + x];
            worst = rocks::math::Max(
                worst, rocks::math::Abs(actual.maxOpticalDepth - expected.maxOpticalDepth));
            const bool matches = SceneCsSkyAoNear(actual.frontDepthKm, expected.frontDepthKm,
                                                  SceneCsSkyAoFilterDepthKm) &&
                                 SceneCsSkyAoNear(actual.meanExtinction, expected.meanExtinction,
                                                  SceneCsSkyAoFilterExtinction) &&
                                 SceneCsSkyAoNear(actual.maxOpticalDepth, expected.maxOpticalDepth,
                                                  SceneCsSkyAoFilterOpticalDepth);
            if (!matches) {
                if (mismatches == 0) {
                    printf("    scene CS sky AO %s filtered texel (%d, %d): GPU (%.4f, %.6f, "
                           "%.4f) CPU (%.4f, %.6f, %.4f)\n",
                           label, x, y, actual.frontDepthKm, actual.meanExtinction,
                           actual.maxOpticalDepth, expected.frontDepthKm, expected.meanExtinction,
                           expected.maxOpticalDepth);
                }

                ++mismatches;
            }
        }
    }

    printf("    scene CS sky AO %s filtered map: %u mismatching texels, worst optical depth "
           "difference %g\n",
           label, mismatches, worst);
    return mismatches;
}

// GPU LUT 둘(RGBA16Float readback)의 채널을 견준다: darker는 허용보다 어두운, brighter는 허용보다
// 밝은 채널 수다(기준은 reference 값).
void SceneCsSkyAoCompareLuts(const rocks::Array<rocks::uint8>& actual,
                             const rocks::Array<rocks::uint8>& reference, rocks::uint32& darker,
                             rocks::uint32& brighter) noexcept {
    darker = 0;
    brighter = 0;
    if (actual.Size() != reference.Size()) {
        brighter = 1;
        return;
    }

    for (rocks::usize index = 0; index < actual.Size() / 2; ++index) {
        const double value = SceneCsSkyHalf(actual, index);
        const double base = SceneCsSkyHalf(reference, index);
        const double tolerance =
            SceneCsSkyLutTolerance + SceneCsSkyLutRelativeTolerance * rocks::math::Abs(base);
        darker += value < base - tolerance ? 1u : 0u;
        brighter += value > base + tolerance ? 1u : 0u;
    }
}

// sky AO 몫 대조 허용이다: CPU 몫(sky AO 없음 − sky AO 표본)의 상대 10%에 절대 허용(LUT 절대 허용과
// fp16 두 값의 반올림 — 큰 값의 2^-10)을 더한다. 끔 run도 GPU 적분이 CPU와 1.8%까지 갈리므로(같은
// 비율로 몫도 갈린다) 몫의 상대 허용은 그보다 넉넉해야 하고, 몫 자체(하늘 휘도의 약 8%)보다는 훨씬
// 작아 표본 위치·칸 번호 오류를 잡는다.
constexpr double SceneCsSkyAoDifferenceRelative = 0.1;
constexpr double SceneCsSkyAoHalfRounding = 1.0 / 1024.0;

// sky AO run의 GPU LUT가 같은 view의 끔 run GPU LUT에서 줄어든 몫(끔 − 켬)이 CPU 몫(cpuOff − cpu,
// 하한·상한 LUT의 몫까지가 범위)과 허용 안에서 같은 rgb 채널을 센다(a는 sky AO가 바꾸지 않는다).
// 틀린 채널 수를 돌려주고 첫 틀림과 가장 나쁜 비율을 출력한다. 크기가 다르면 채널 수 + 1이다.
rocks::usize SceneCsSkyAoDifferenceMismatches(const char* label,
                                              const rocks::Array<rocks::uint8>& gpu,
                                              const rocks::Array<rocks::uint8>& gpuOff,
                                              const rocks::Array<float>& cpu,
                                              const rocks::Array<float>& cpuOff,
                                              const rocks::Array<float>& low,
                                              const rocks::Array<float>& high) noexcept {
    const rocks::usize channels = cpu.Size();
    if (gpu.Size() != channels * sizeof(rocks::uint16) || gpuOff.Size() != gpu.Size() ||
        cpuOff.Size() != channels || low.Size() != channels || high.Size() != channels) {
        printf("    scene CS sky AO %s difference: sizes differ\n", label);
        return channels + 1;
    }

    rocks::usize mismatches = 0;
    double worst = 0.0;
    for (rocks::usize index = 0; index < channels; ++index) {
        if (index % rocks::render::SkyLutChannels == SceneCsSkyTransmittanceChannel) {
            continue;
        }

        const double on = SceneCsSkyHalf(gpu, index);
        const double off = SceneCsSkyHalf(gpuOff, index);
        const double actual = off - on;
        const double base = cpuOff[index];
        const double expected = base - cpu[index];
        const double lowest = rocks::math::Min(
            expected, rocks::math::Min<double>(base - low[index], base - high[index]));
        const double highest = rocks::math::Max(
            expected, rocks::math::Max<double>(base - low[index], base - high[index]));
        const double tolerance = SceneCsSkyLutTolerance +
                                 SceneCsSkyAoDifferenceRelative * rocks::math::Abs(expected) +
                                 SceneCsSkyAoHalfRounding *
                                     rocks::math::Max(rocks::math::Abs(on), rocks::math::Abs(off));
        worst = rocks::math::Max(worst, rocks::math::Abs(actual - expected) / tolerance);
        if (actual < lowest - tolerance || actual > highest + tolerance) {
            if (mismatches == 0) {
                printf(
                    "    scene CS sky AO %s texel %u channel %u: GPU decrease %g, CPU %g (range %g "
                    "to %g)\n",
                    label, static_cast<rocks::uint32>(index / rocks::render::SkyLutChannels),
                    static_cast<rocks::uint32>(index % rocks::render::SkyLutChannels), actual,
                    expected, lowest, highest);
            }

            ++mismatches;
        }
    }

    printf("    scene CS sky AO %s decrease: %u mismatching channels, worst %g x tolerance\n",
           label, static_cast<rocks::uint32>(mismatches), worst);
    return mismatches;
}

// 구름 그림자와 sky AO를 함께 표본하는 문맥이다(대기 밖 sky AO run — 하늘 PS가 공유 slot 둘을,
// capture CS가 buffer 0–15칸을 함께 읽는다).
struct SceneCsSkyBothSampler {
    SceneCsSkySampler shadow;
    SceneCsSkyAoSampler skyAo;
};

double SceneCsSkyBothCloudShadow(rocks::uint32 light, const rocks::Vec3d& translatedCm,
                                 const void* context) noexcept {
    return SceneCsSkyCloudShadow(light, translatedCm,
                                 &static_cast<const SceneCsSkyBothSampler*>(context)->shadow);
}

double SceneCsSkyBothSkyAo(const rocks::Vec3d& translatedCm, const void* context) noexcept {
    return SceneCsSkyAo(translatedCm, &static_cast<const SceneCsSkyBothSampler*>(context)->skyAo);
}

// run의 해 구름 그림자 표본 문맥이다(카메라 기준 translated → 맵 clip). texels는 그 run의 최종
// 맵이다.
SceneCsSkySampler
SceneCsSkyShadowSamplerOf(const VolumetricCloudSceneReadback& run,
                          const rocks::Array<rocks::render::VolumetricCloudShadowTexel>& texels,
                          const rocks::Vec3d& position) noexcept {
    SceneCsSkySampler sampler;
    sampler.texels =
        rocks::Span<const rocks::render::VolumetricCloudShadowTexel>(texels.Data(), texels.Size());
    sampler.size = run.shadowMapSize;
    sampler.translatedToClip =
        rocks::render::VolumetricCloudShadowTranslatedToClip(run.shadowSpace, position);
    sampler.farDepthKm = run.shadowSpace.farDepthKm;
    sampler.light = run.shadowLight;
    sampler.strength = VolumetricCloudSceneSun(run.mode).cloudShadowOnAtmosphereStrength;
    return sampler;
}

// 대기 밖 sky AO run 둘(세기 1·컴포넌트 끔 — 둘 다 해가 구름 그림자 맵을 만든다)을 대조한다: 하늘
// PS 직접 ray march 픽셀이 CPU(구름 그림자 + sky AO 표본, 끔 run은 구름 그림자만)와 맞고, sky AO가
// 화면 휘도 합을 줄인 비율이 CPU 비율 ±25% 안이며(픽셀 하나하나의 변화는 허용보다 작을 수 있다 —
// 장면 CS 대기 밖 run과 같다), sky light capture가 두 맵을 함께 읽어 CPU 비율만큼 어두워진다.
void CheckSceneCsSkyAoSpace(const VolumetricCloudSceneReadback& run,
                            const VolumetricCloudSceneReadback& off,
                            const rocks::render::RenderSkyAtmosphereDesc& atmosphere,
                            const rocks::render::SkyAtmosphereLuts& shared,
                            rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept {
    printf("    scene CS sky AO space: sky AO map %s/%s, cloud shadow map %s/%s\n",
           run.skyAoPresent ? "yes" : "no", off.skyAoPresent ? "yes" : "no",
           run.shadowPresent ? "yes" : "no", off.shadowPresent ? "yes" : "no");
    check(run.skyAoPresent && !off.skyAoPresent && run.shadowPresent && off.shadowPresent,
          "scene CS sky AO space runs make the cloud shadow map and only the sky AO run makes the "
          "sky AO map");
    rocks::Array<rocks::render::VolumetricCloudShadowTexel> shadowTexels(allocator);
    rocks::Array<rocks::render::VolumetricCloudShadowTexel> offShadowTexels(allocator);
    rocks::Array<rocks::render::VolumetricCloudShadowTexel> skyAoTexels(allocator);
    const bool converted = run.present && off.present && run.skyAoPresent && run.shadowPresent &&
                           off.shadowPresent && VolumetricCloudSceneMapTexels(run, shadowTexels) &&
                           VolumetricCloudSceneMapTexels(off, offShadowTexels) &&
                           VolumetricCloudSceneTexels(run.skyAoMap, run.skyAoMapSize, skyAoTexels);
    check(converted, "scene CS sky AO space run maps convert to CPU texels");
    if (!converted) {
        return;
    }

    const rocks::render::RenderLightDesc sun = VolumetricCloudSceneSun(run.mode);
    rocks::render::SkyAtmosphereLight lights[rocks::render::RenderAtmosphereLightCount];
    lights[run.shadowLight] = rocks::render::MakeSkyAtmosphereLight(&sun);
    const auto bothAt = [&](const rocks::Vec3d& position) noexcept {
        SceneCsSkyBothSampler both;
        both.shadow = SceneCsSkyShadowSamplerOf(run, shadowTexels, position);
        both.skyAo.texels = rocks::Span<const rocks::render::VolumetricCloudShadowTexel>(
            skyAoTexels.Data(), skyAoTexels.Size());
        both.skyAo.size = run.skyAoMapSize;
        both.skyAo.translatedToClip =
            rocks::render::VolumetricCloudShadowTranslatedToClip(run.skyAoSpace, position);
        both.skyAo.farDepthKm = run.skyAoSpace.farDepthKm;
        return both;
    };
    const SceneCsSkyBothSampler both = bothAt(run.view.cameraLocation);
    rocks::render::SkyCloudShadowSampler sampler;
    sampler.function = &SceneCsSkyBothCloudShadow;
    sampler.skyAo = &SceneCsSkyBothSkyAo;
    sampler.context = &both;
    const SceneCsSkySampler offShadow =
        SceneCsSkyShadowSamplerOf(off, offShadowTexels, off.view.cameraLocation);
    rocks::render::SkyCloudShadowSampler offSampler;
    offSampler.function = &SceneCsSkyCloudShadow;
    offSampler.context = &offShadow;

    // 대기 밖 카메라는 sky view LUT를 읽지 않는다(직접 ray march) — 투과율·다중 산란 LUT만 쓴다.
    const SceneCsSkyPixelResult pixels =
        SceneCsSkyPixels("sky AO space", run, atmosphere, lights, shared, shared, sampler);
    check(pixels.mismatches == 0, "scene CS sky AO space pixels match the CPU ray march with the "
                                  "cloud shadow and sky AO samplers");
    const SceneCsSkyPixelResult offPixels =
        SceneCsSkyPixels("sky AO space off", off, atmosphere, lights, shared, shared, offSampler);
    check(offPixels.mismatches == 0,
          "scene CS sky AO space off-run pixels match the CPU ray march with the cloud shadow "
          "sampler");
    const double cpuDarkening =
        offPixels.expectedSum > 0.0 ? 1.0 - pixels.expectedSum / offPixels.expectedSum : 0.0;
    const double gpuDarkening =
        offPixels.actualSum > 0.0 ? 1.0 - pixels.actualSum / offPixels.actualSum : 0.0;
    printf("    scene CS sky AO space darkening: GPU %g, CPU %g\n", gpuDarkening, cpuDarkening);
    check(cpuDarkening > SceneCsSkySpaceMinimumDarkening &&
              rocks::math::Abs(gpuDarkening - cpuDarkening) <=
                  SceneCsSkySpaceDarkeningAgreement * cpuDarkening,
          "scene CS sky AO darkens the ray march from space by the CPU ratio");

    const SceneCsSkyBothSampler captureBoth =
        bothAt(VolumetricCloudSceneSkyLight(run.mode).capturePosition);
    rocks::render::SkyCloudShadowSampler captureSampler = sampler;
    captureSampler.context = &captureBoth;
    SceneCsSkyCaptureDarkening(
        "sky AO space",
        "scene CS sky light real-time capture is darkened by the cloud shadow and sky AO maps", run,
        atmosphere, lights, shared, captureSampler, check);
}

} // namespace

void CheckVolumetricCloudSkyScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudSkySceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept {
    // 세 run의 대기는 같다(장면 E) — 투과율·다중 산란 LUT는 한 번 만든다.
    const rocks::render::RenderSkyAtmosphereDesc& atmosphere = runs[0].skyAtmosphere;
    rocks::render::SkyAtmosphereLuts shared(allocator);
    const bool sharedBuilt =
        rocks::render::BuildSkyTransmittanceLut(atmosphere, shared.transmittance).IsOk() &&
        rocks::render::BuildSkyMultiScatteringLut(atmosphere, shared.transmittance.View(),
                                                  shared.multiScattering)
            .IsOk();
    check(sharedBuilt, "scene CS sky CPU transmittance and multi-scattering LUTs build");
    if (!sharedBuilt) {
        return;
    }

    const char* const labels[VolumetricCloudSkySceneRunCount] = {"light 0", "light 1", "space"};
    for (rocks::uint32 index = 0; index < VolumetricCloudSkySceneRunCount; ++index) {
        const VolumetricCloudSceneReadback& run = runs[index];
        const char* label = labels[index];
        const bool inside = run.mode != VolumetricCloudSceneMode::CloudSkySpace;
        check(run.present && run.skyPresent, "scene CS sky runs read back color and sky LUTs");
        check(run.shadowPresent && run.shadowLight == VolumetricCloudSceneSunIndex(run.mode),
              "scene CS sky runs make the cloud shadow map of the sun's atmosphere light");
        rocks::Array<rocks::render::VolumetricCloudShadowTexel> texels(allocator);
        const bool mapped = VolumetricCloudSceneMapTexels(run, texels);
        check(mapped, "scene CS sky run cloud shadow map converts to CPU texels");
        if (!(run.present && run.skyPresent && mapped)) {
            continue;
        }

        const rocks::render::RenderLightDesc sun = VolumetricCloudSceneSun(run.mode);
        rocks::render::SkyAtmosphereLight lights[rocks::render::RenderAtmosphereLightCount];
        lights[run.shadowLight] = rocks::render::MakeSkyAtmosphereLight(&sun);
        SceneCsSkySampler context;
        context.texels = rocks::Span<const rocks::render::VolumetricCloudShadowTexel>(
            texels.Data(), texels.Size());
        context.size = run.shadowMapSize;
        context.translatedToClip = rocks::render::VolumetricCloudShadowTranslatedToClip(
            run.shadowSpace, run.view.cameraLocation);
        context.farDepthKm = run.shadowSpace.farDepthKm;
        context.light = run.shadowLight;
        context.strength = sun.cloudShadowOnAtmosphereStrength;
        SceneCsSkySampler lowContext = context;
        lowContext.bounded = true;
        lowContext.bound = rocks::render::VolumetricCloudShadowBound::Lower;
        SceneCsSkySampler highContext = context;
        highContext.bounded = true;
        highContext.bound = rocks::render::VolumetricCloudShadowBound::Upper;
        rocks::render::SkyCloudShadowSampler sampler;
        sampler.function = &SceneCsSkyCloudShadow;
        sampler.context = &context;
        rocks::render::SkyCloudShadowSampler lowSampler = sampler;
        lowSampler.context = &lowContext;
        rocks::render::SkyCloudShadowSampler highSampler = sampler;
        highSampler.context = &highContext;

        // 구름 그림자 표본을 쓴 CPU LUT와 쓰지 않은 CPU LUT(비공허 기준)다.
        rocks::render::SkyAtmosphereLuts withShadow(allocator);
        rocks::render::SkyAtmosphereLuts withoutShadow(allocator);
        const bool built =
            withShadow.transmittance.TryAppend(shared.transmittance.View()).IsOk() &&
            withShadow.multiScattering.TryAppend(shared.multiScattering.View()).IsOk() &&
            withoutShadow.transmittance.TryAppend(shared.transmittance.View()).IsOk() &&
            withoutShadow.multiScattering.TryAppend(shared.multiScattering.View()).IsOk() &&
            rocks::render::BuildSkyViewLut(atmosphere, run.skyView, lights, shared,
                                           withShadow.skyView, &sampler)
                .IsOk() &&
            rocks::render::BuildSkyAerialPerspectiveVolume(atmosphere, run.skyView, lights,
                                                           run.view.clipToTranslatedWorld, shared,
                                                           withShadow.aerialPerspective, &sampler)
                .IsOk() &&
            rocks::render::BuildSkyViewLut(atmosphere, run.skyView, lights, shared,
                                           withoutShadow.skyView)
                .IsOk() &&
            rocks::render::BuildSkyAerialPerspectiveVolume(atmosphere, run.skyView, lights,
                                                           run.view.clipToTranslatedWorld, shared,
                                                           withoutShadow.aerialPerspective)
                .IsOk();
        check(built, "scene CS sky CPU sky view LUTs and aerial perspective volumes build");
        if (!built) {
            continue;
        }

        // 대기 안 run은 맵 표본의 하드웨어 정밀도 범위(fp16 보간 결과·8비트 subtexel)로 만든
        // 하한·상한 LUT도 만든다(반공간 경계에서 GPU가 정확한 CPU 값을 벗어난다).
        rocks::render::SkyAtmosphereLuts lowLuts(allocator);
        rocks::render::SkyAtmosphereLuts highLuts(allocator);
        const bool bracketBuilt =
            !inside || (rocks::render::BuildSkyViewLut(atmosphere, run.skyView, lights, shared,
                                                       lowLuts.skyView, &lowSampler)
                            .IsOk() &&
                        rocks::render::BuildSkyAerialPerspectiveVolume(
                            atmosphere, run.skyView, lights, run.view.clipToTranslatedWorld, shared,
                            lowLuts.aerialPerspective, &lowSampler)
                            .IsOk() &&
                        rocks::render::BuildSkyViewLut(atmosphere, run.skyView, lights, shared,
                                                       highLuts.skyView, &highSampler)
                            .IsOk() &&
                        rocks::render::BuildSkyAerialPerspectiveVolume(
                            atmosphere, run.skyView, lights, run.view.clipToTranslatedWorld, shared,
                            highLuts.aerialPerspective, &highSampler)
                            .IsOk());
        check(bracketBuilt, "scene CS sky CPU hardware filter range LUTs build");
        if (inside && bracketBuilt) {
            char lutLabel[64];
            snprintf(lutLabel, sizeof(lutLabel), "%s sky view LUT", label);
            check(SceneCsSkyLutMismatches(lutLabel, run.skyViewLut, withShadow.skyView,
                                          lowLuts.skyView, highLuts.skyView) == 0,
                  "scene CS sky view LUT matches the CPU LUT with the cloud shadow sampler");
            snprintf(lutLabel, sizeof(lutLabel), "%s aerial perspective volume", label);
            check(SceneCsSkyLutMismatches(lutLabel, run.skyAerialPerspective,
                                          withShadow.aerialPerspective, lowLuts.aerialPerspective,
                                          highLuts.aerialPerspective) == 0,
                  "scene CS sky aerial perspective volume matches the CPU volume with the cloud "
                  "shadow sampler");
            const rocks::usize differing =
                SceneCsSkyLutDiffering(run.skyViewLut, withoutShadow.skyView);
            printf("    scene CS sky %s sky view LUT: %u channels differ from the LUT without "
                   "cloud shadow\n",
                   label, static_cast<rocks::uint32>(differing));
            check(differing > 0, "scene CS sky view LUT is darkened by the cloud shadow");
        }

        const SceneCsSkyPixelResult pixels =
            SceneCsSkyPixels(label, run, atmosphere, lights, withShadow, withoutShadow, sampler);
        check(pixels.mismatches == 0,
              "scene CS sky pixels match the CPU sky pass with the cloud shadow sampler");
        // 대기 밖 run의 비공허: 구름 그림자가 화면 휘도 합을 분명히 줄이고(CPU) GPU 합도 그만큼
        // 줄었다(픽셀 하나하나는 허용보다 작게 바뀔 수 있다 — 낮은 층만 그림자 속이다).
        if (!inside) {
            const double cpuDarkening =
                pixels.plainSum > 0.0 ? 1.0 - pixels.expectedSum / pixels.plainSum : 0.0;
            const double gpuDarkening =
                pixels.plainSum > 0.0 ? 1.0 - pixels.actualSum / pixels.plainSum : 0.0;
            printf("    scene CS sky %s darkening: GPU %g, CPU %g\n", label, gpuDarkening,
                   cpuDarkening);
            check(cpuDarkening > SceneCsSkySpaceMinimumDarkening &&
                      rocks::math::Abs(gpuDarkening - cpuDarkening) <=
                          SceneCsSkySpaceDarkeningAgreement * cpuDarkening,
                  "scene CS sky ray march from space is darkened by the cloud shadow");
        }

        if (VolumetricCloudSceneSkyCapture(run.mode)) {
            SceneCsSkySampler captureContext = context;
            captureContext.translatedToClip = rocks::render::VolumetricCloudShadowTranslatedToClip(
                run.shadowSpace, VolumetricCloudSceneSkyLight(run.mode).capturePosition);
            rocks::render::SkyCloudShadowSampler captureSampler = sampler;
            captureSampler.context = &captureContext;
            SceneCsSkyCaptureDarkening(
                "cloud shadow",
                "scene CS sky light real-time capture is darkened by the cloud shadow", run,
                atmosphere, lights, shared, captureSampler, check);
        }
    }
}

void CheckVolumetricCloudSkyAoScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudSkyAoSceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneMode modes[VolumetricCloudSkyAoSceneRunCount] = {
        VolumetricCloudSceneMode::CloudSkyAo,      VolumetricCloudSceneMode::CloudSkyAoNoStrength,
        VolumetricCloudSceneMode::CloudSkyAoOff,   VolumetricCloudSceneMode::CloudSkyAoDisabled,
        VolumetricCloudSceneMode::CloudSkyAoSpace, VolumetricCloudSceneMode::CloudSkyAoSpaceOff};
    bool ordered = true;
    for (rocks::uint32 index = 0; index < VolumetricCloudSkyAoSceneRunCount; ++index) {
        ordered = ordered && runs[index].mode == modes[index] && runs[index].present &&
                  runs[index].skyPresent;
    }

    check(ordered, "scene CS sky AO runs read back color and sky LUTs in mode order");
    if (!ordered) {
        return;
    }

    const VolumetricCloudSceneReadback& occluded = runs[0];
    const VolumetricCloudSceneReadback& off = runs[2];

    // (1) sky light가 sky AO를 켜고 CVar가 켜진 run만 맵을 만들고, 해는 대기 밖 run에서만 구름
    // 그림자 맵을 만든다.
    for (const VolumetricCloudSceneReadback& run : runs) {
        const bool wanted = VolumetricCloudSceneSkyLight(run.mode).cloudAmbientOcclusion &&
                            run.mode != VolumetricCloudSceneMode::CloudSkyAoDisabled;
        printf("    scene CS sky AO mode %u: sky AO map %s, cloud shadow map %s\n",
               static_cast<rocks::uint32>(run.mode), run.skyAoPresent ? "yes" : "no",
               run.shadowPresent ? "yes" : "no");
        check(run.skyAoPresent == wanted &&
                  run.shadowPresent == VolumetricCloudSceneSkyAoSpace(run.mode),
              "scene CS sky AO map is made only when the sky light and the CVar want it, and the "
              "sun makes a cloud shadow map only in the space runs");
    }

    // (7) 세기 0·CVar 끔 run은 sky AO 끔 run과 byte 같다(세기 0 맵은 광학 깊이 0이라 곱이 정확히
    // 1이다).
    for (rocks::uint32 index = 1; index < SceneCsSkyAoInsideRunCount; index += 2) {
        const VolumetricCloudSceneReadback& run = runs[index];
        const bool same = SceneCsSkySameBytes(run.color, off.color) &&
                          SceneCsSkySameBytes(run.skyViewLut, off.skyViewLut) &&
                          SceneCsSkySameBytes(run.skyAerialPerspective, off.skyAerialPerspective) &&
                          SceneCsSkySameBytes(run.skyCaptureClear, off.skyCaptureClear) &&
                          SceneCsSkySameBytes(run.skyCaptureClouded, off.skyCaptureClouded);
        printf("    scene CS sky AO mode %u: same bytes as the run without sky AO %s\n",
               static_cast<rocks::uint32>(run.mode), same ? "yes" : "no");
        check(same, index == 1 ? "scene CS zero-strength sky AO run matches the run without sky "
                                 "AO byte for byte"
                               : "scene CS run with the sky AO CVar off matches the run without "
                                 "sky AO byte for byte");
    }

    const rocks::render::RenderSkyAtmosphereDesc& atmosphere = occluded.skyAtmosphere;
    const rocks::render::VolumetricCloudLayer layer =
        rocks::render::VolumetricCloudLayerOf(VolumetricCloudSceneCloud(), atmosphere);
    rocks::render::SkyAtmosphereLuts shared(allocator);
    const bool sharedBuilt =
        rocks::render::BuildSkyTransmittanceLut(atmosphere, shared.transmittance).IsOk() &&
        rocks::render::BuildSkyMultiScatteringLut(atmosphere, shared.transmittance.View(),
                                                  shared.multiScattering)
            .IsOk();
    check(sharedBuilt, "scene CS sky AO CPU transmittance and multi-scattering LUTs build");
    if (!sharedBuilt) {
        return;
    }

    const char* const labels[] = {"strength 1", "strength 0"};
    for (rocks::uint32 index = 0; index < 2; ++index) {
        const VolumetricCloudSceneReadback& run = runs[index];
        const char* label = labels[index];
        if (!run.skyAoPresent) {
            continue;
        }

        // (2) 맵 공간이 렌더러와 따로 구한 공간과 같다.
        const rocks::render::RenderSkyLightDesc skyLight = VolumetricCloudSceneSkyLight(run.mode);
        const rocks::render::VolumetricCloudShadowMap space =
            rocks::render::VolumetricCloudSkyAoMapOf(layer, skyLight, run.cloudSettings,
                                                     run.view.cameraLocation);
        check(SceneCsSkyAoSameSpace(run.skyAoSpace, space),
              "scene CS renderer sky AO map space matches the CPU map space");
        const rocks::int32 resolution = static_cast<rocks::int32>(space.resolution);
        const rocks::IntVec2 size(resolution, resolution);
        rocks::Array<rocks::render::VolumetricCloudShadowTexel> traced(allocator);
        rocks::Array<rocks::render::VolumetricCloudShadowTexel> map(allocator);
        const bool converted = run.skyAoTracedSize == size && run.skyAoMapSize == size &&
                               VolumetricCloudSceneTexels(run.skyAoTraced, size, traced) &&
                               VolumetricCloudSceneTexels(run.skyAoMap, size, map);
        printf("    scene CS sky AO %s: map %d x %d (traced %d x %d, final %d x %d)\n", label,
               resolution, resolution, run.skyAoTracedSize.x, run.skyAoTracedSize.y,
               run.skyAoMapSize.x, run.skyAoMapSize.y);
        check(converted, "scene CS sky AO maps have the map space resolution and convert to CPU "
                         "texels");
        if (!converted) {
            continue;
        }

        // (3) 추적 맵이 반공간 매질의 CPU 참조와 같다.
        char traceLabel[64];
        snprintf(traceLabel, sizeof(traceLabel), "scene CS sky AO %s", label);
        check(VolumetricCloudSceneTracedMatches(traceLabel, run.skyAoTraced, run.skyAoTracedSize,
                                                atmosphere, space, true),
              "scene CS traced sky AO texels match the CPU reference");

        // (4) 최종 맵이 추적 맵의 CPU 원뿔 필터와 같다.
        const rocks::Span<const rocks::render::VolumetricCloudShadowTexel> tracedSpan(
            traced.Data(), traced.Size());
        const rocks::Span<const rocks::render::VolumetricCloudShadowTexel> mapSpan(map.Data(),
                                                                                   map.Size());
        check(SceneCsSkyAoFilterMismatches(label, tracedSpan, mapSpan, size, layer, skyLight) == 0,
              "scene CS final sky AO map is the CPU cone filter of the traced map");

        if (run.mode == VolumetricCloudSceneMode::CloudSkyAoNoStrength) {
            bool zero = true;
            for (const rocks::render::VolumetricCloudShadowTexel& texel : map) {
                zero = zero && texel.maxOpticalDepth == 0.0;
            }

            check(zero, "scene CS zero-strength sky AO map has zero optical depth everywhere");
            continue;
        }

        // (5) GPU LUT·하늘 픽셀이 readback 최종 맵을 표본하는 CPU sky AO와 같고 sky AO 끔 run보다
        // 어둡다.
        const rocks::render::RenderLightDesc sun = VolumetricCloudSceneSun(run.mode);
        rocks::render::SkyAtmosphereLight lights[rocks::render::RenderAtmosphereLightCount];
        lights[VolumetricCloudSceneSunIndex(run.mode)] =
            rocks::render::MakeSkyAtmosphereLight(&sun);
        SceneCsSkyAoSampler context;
        context.texels = mapSpan;
        context.size = size;
        context.translatedToClip =
            rocks::render::VolumetricCloudShadowTranslatedToClip(space, run.view.cameraLocation);
        context.farDepthKm = space.farDepthKm;
        SceneCsSkyAoSampler lowContext = context;
        lowContext.bounded = true;
        lowContext.bound = rocks::render::VolumetricCloudShadowBound::Lower;
        SceneCsSkyAoSampler highContext = context;
        highContext.bounded = true;
        highContext.bound = rocks::render::VolumetricCloudShadowBound::Upper;
        const rocks::render::SkyCloudShadowSampler sampler = SceneCsSkyAoSamplerOf(context);
        const rocks::render::SkyCloudShadowSampler lowSampler = SceneCsSkyAoSamplerOf(lowContext);
        const rocks::render::SkyCloudShadowSampler highSampler = SceneCsSkyAoSamplerOf(highContext);
        rocks::render::SkyAtmosphereLuts withAo(allocator);
        rocks::render::SkyAtmosphereLuts withoutAo(allocator);
        rocks::render::SkyAtmosphereLuts lowLuts(allocator);
        rocks::render::SkyAtmosphereLuts highLuts(allocator);
        const rocks::Mat4d& clipToTranslated = run.view.clipToTranslatedWorld;
        const bool built =
            withAo.transmittance.TryAppend(shared.transmittance.View()).IsOk() &&
            withAo.multiScattering.TryAppend(shared.multiScattering.View()).IsOk() &&
            withoutAo.transmittance.TryAppend(shared.transmittance.View()).IsOk() &&
            withoutAo.multiScattering.TryAppend(shared.multiScattering.View()).IsOk() &&
            rocks::render::BuildSkyViewLut(atmosphere, run.skyView, lights, shared, withAo.skyView,
                                           &sampler)
                .IsOk() &&
            rocks::render::BuildSkyAerialPerspectiveVolume(atmosphere, run.skyView, lights,
                                                           clipToTranslated, shared,
                                                           withAo.aerialPerspective, &sampler)
                .IsOk() &&
            rocks::render::BuildSkyViewLut(atmosphere, run.skyView, lights, shared,
                                           withoutAo.skyView)
                .IsOk() &&
            rocks::render::BuildSkyAerialPerspectiveVolume(atmosphere, run.skyView, lights,
                                                           clipToTranslated, shared,
                                                           withoutAo.aerialPerspective)
                .IsOk() &&
            rocks::render::BuildSkyViewLut(atmosphere, run.skyView, lights, shared, lowLuts.skyView,
                                           &lowSampler)
                .IsOk() &&
            rocks::render::BuildSkyAerialPerspectiveVolume(atmosphere, run.skyView, lights,
                                                           clipToTranslated, shared,
                                                           lowLuts.aerialPerspective, &lowSampler)
                .IsOk() &&
            rocks::render::BuildSkyViewLut(atmosphere, run.skyView, lights, shared,
                                           highLuts.skyView, &highSampler)
                .IsOk() &&
            rocks::render::BuildSkyAerialPerspectiveVolume(atmosphere, run.skyView, lights,
                                                           clipToTranslated, shared,
                                                           highLuts.aerialPerspective, &highSampler)
                .IsOk();
        check(built, "scene CS sky AO CPU sky view LUTs and aerial perspective volumes build");
        if (!built) {
            continue;
        }

        // sky AO 끔 run의 GPU LUT가 CPU LUT(sky AO 없음)와 맞고, sky AO run의 GPU LUT는 그 끔 run
        // 기준으로 옮긴 CPU LUT(sky AO 표본, 하드웨어 정밀도 범위)와 맞는다.
        check(SceneCsSkyLutMismatches("sky AO off sky view LUT", off.skyViewLut, withoutAo.skyView,
                                      withoutAo.skyView, withoutAo.skyView) == 0 &&
                  SceneCsSkyLutMismatches("sky AO off aerial perspective volume",
                                          off.skyAerialPerspective, withoutAo.aerialPerspective,
                                          withoutAo.aerialPerspective,
                                          withoutAo.aerialPerspective) == 0,
              "scene CS sky AO off-run LUTs match the CPU LUTs without sky AO");
        check(SceneCsSkyAoDifferenceMismatches("sky view LUT", run.skyViewLut, off.skyViewLut,
                                               withAo.skyView, withoutAo.skyView, lowLuts.skyView,
                                               highLuts.skyView) == 0,
              "scene CS sky AO sky view LUT decrease matches the CPU decrease with the sky AO "
              "sampler");
        check(SceneCsSkyAoDifferenceMismatches(
                  "aerial perspective volume", run.skyAerialPerspective, off.skyAerialPerspective,
                  withAo.aerialPerspective, withoutAo.aerialPerspective, lowLuts.aerialPerspective,
                  highLuts.aerialPerspective) == 0,
              "scene CS sky AO aerial perspective volume decrease matches the CPU decrease with "
              "the sky AO sampler");
        rocks::uint32 darker = 0;
        rocks::uint32 brighter = 0;
        SceneCsSkyAoCompareLuts(run.skyViewLut, off.skyViewLut, darker, brighter);
        printf("    scene CS sky AO sky view LUT: %u channels darker and %u brighter than without "
               "sky AO\n",
               darker, brighter);
        check(darker > 0 && brighter == 0,
              "scene CS sky AO darkens the sky view LUT and brightens nothing");
        SceneCsSkyAoCompareLuts(run.skyAerialPerspective, off.skyAerialPerspective, darker,
                                brighter);
        printf("    scene CS sky AO aerial perspective volume: %u channels darker and %u brighter "
               "than without sky AO\n",
               darker, brighter);
        check(darker > 0 && brighter == 0,
              "scene CS sky AO darkens the aerial perspective volume and brightens nothing");
        const SceneCsSkyPixelResult pixels =
            SceneCsSkyPixels("sky AO", run, atmosphere, lights, withAo, withoutAo, sampler);
        check(pixels.mismatches == 0,
              "scene CS sky AO pixels match the CPU sky pass with the sky AO sampler");

        // (6) sky light capture가 CPU ray march(capture 위치 기준 같은 표본) 비율만큼 어두워진다.
        SceneCsSkyAoSampler captureContext = context;
        captureContext.translatedToClip =
            rocks::render::VolumetricCloudShadowTranslatedToClip(space, skyLight.capturePosition);
        SceneCsSkyCaptureDarkening(
            "sky AO", "scene CS sky light real-time capture is darkened by the cloud sky AO", run,
            atmosphere, lights, shared, SceneCsSkyAoSamplerOf(captureContext), check);
    }

    CheckSceneCsSkyAoSpace(runs[SceneCsSkyAoInsideRunCount], runs[SceneCsSkyAoInsideRunCount + 1],
                           atmosphere, shared, allocator, check);
}

} // namespace sandbox
