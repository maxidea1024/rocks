#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SkyAtmosphere.h>
#include <stdio.h>
#include <string.h>

// 장면 CL 실시간 capture 대기·불투명 그림자(Docs/Design/Renderer 44.5f절 VC6d2·VC6d3) 대조다. 실시간
// sky light capture의 구름 face는 capture 위치 360 방식 AP 볼륨(위도·경도 셀)을 방향으로 읽는다.
// 렌더러가 시험 readback으로 export한 360 볼륨을 CPU 360 볼륨과 견주고, export face(수평 +X)의 구름
// 추적 텍셀에서 AP 몫을 공중 원근 끔 run의 (L, T)·앞 깊이로 예측한다(장면 CL 공중 원근 대조와 같은
// 식 — 표본만 360 방식). 불투명 그림자 run은 capture cube 위 face를 켬·끔으로 견준다.
namespace sandbox {

namespace {

// 360 볼륨 대조 허용(장면 E AP 볼륨 대조와 같다 — 절대 1e-4, 상대 2%)과 어긋나도 되는 texel 상한(지평선
// 아래 voxel 끌어올림 갈래 경계 — GPU float·CPU double)이다.
constexpr double RealTimeApVolumeAbsolute = 1.0e-4;
constexpr double RealTimeApVolumeRelative = 0.02;
constexpr rocks::uint32 RealTimeApMaximumVolumeOff = 8;
// 추적 텍셀 몫 대조 허용(장면 CL 공중 원근 대조와 같다 — 몫의 상대 10% + 큰 값의 fp16 반올림 2^-10 +
// 절대)이다.
constexpr double RealTimeApDecreaseRelative = 0.1;
constexpr double RealTimeApHalfRounding = 1.0 / 1024.0;
constexpr double RealTimeApAbsolute = 1.0e-5;
// 구름 텍셀로 볼 투과율 상한(셰이더 앞 깊이 판정 0.99)과 멈춤 문턱(구름 기본 0.005)이다.
constexpr double RealTimeApCloudTransmittance = 0.99;
constexpr double RealTimeApStopThreshold = 0.005;
// 먼 텍셀 거리·최소 수, AP가 휘도를 분명히 바꾼 텍셀의 비율, 최소 대조 수다.
constexpr double RealTimeApFarKm = 20.0;
constexpr rocks::uint32 RealTimeApMinimumFar = 8;
constexpr double RealTimeApEffectRatio = 0.05;
constexpr rocks::uint32 RealTimeApMinimumCompared = 40;
constexpr double RealTimeApKmToCm = 100000.0;
constexpr double RealTimeApNearDeviceDepth = 1.0;
// 불투명 그림자 대조(VC6d3): 그림자로 본 텍셀의 어두워진 비율, 그 최소 수, 켬이 끔보다 밝아도 되는
// 허용(half 반올림 — 상대·절대)이다.
constexpr double RealTimeOpaqueDarkening = 0.05;
constexpr rocks::uint32 RealTimeOpaqueMinShadowed = 20;
constexpr double RealTimeOpaqueBrighterRelative = 2.0e-3;
constexpr double RealTimeOpaqueBrighterAbsolute = 1.0e-6;

double RealTimeApHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

// AP 볼륨 readback(RGBA16Float)을 CPU texel(float)로 바꾼다. 크기가 다르면 거짓이다.
bool RealTimeApVolume(const rocks::Array<rocks::uint8>& bytes, rocks::Array<float>& out) noexcept {
    const rocks::usize channels =
        static_cast<rocks::usize>(rocks::render::SkyAerialPerspectiveLutSize) *
        rocks::render::SkyAerialPerspectiveLutSize * rocks::render::SkyAerialPerspectiveLutDepth *
        rocks::render::SkyLutChannels;
    if (bytes.Size() != channels * sizeof(rocks::uint16) || !out.TryResize(channels).IsOk()) {
        return false;
    }

    for (rocks::usize index = 0; index < channels; ++index) {
        out[index] = static_cast<float>(RealTimeApHalf(bytes, index));
    }

    return true;
}

// face view 픽셀 위치의 광선이다(셰이더와 같다 — 근평면 점).
rocks::Vec3d RealTimeApRay(const rocks::render::RenderView& view, double pixelX,
                           double pixelY) noexcept {
    const double ndcX = pixelX / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - pixelY / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, RealTimeApNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// (1) readback 360 볼륨과 CPU 360 볼륨의 어긋난 texel 수다(CPU 볼륨을 만들지 못하면 거짓).
bool RealTimeApVolumeOff(const VolumetricCloudSceneReadback& run, const rocks::Array<float>& gpu,
                         rocks::Allocator& allocator, rocks::uint32& off) noexcept {
    const rocks::render::RenderSkyAtmosphereDesc& atmosphere = run.skyAtmosphere;
    rocks::render::SkyAtmosphereLuts luts(allocator);
    rocks::Array<float> cpu(allocator);
    const rocks::render::RenderLightDesc sun = VolumetricCloudSceneSun(run.mode);
    rocks::render::SkyAtmosphereLight lights[rocks::render::RenderAtmosphereLightCount];
    lights[VolumetricCloudSceneSunIndex(run.mode)] = rocks::render::MakeSkyAtmosphereLight(&sun);
    const bool built =
        rocks::render::BuildSkyTransmittanceLut(atmosphere, luts.transmittance).IsOk() &&
        rocks::render::BuildSkyMultiScatteringLut(atmosphere, luts.transmittance.View(),
                                                  luts.multiScattering)
            .IsOk() &&
        rocks::render::BuildSkyAerialPerspectiveVolume360(atmosphere, run.captureSkyView, lights,
                                                          luts, cpu)
            .IsOk() &&
        cpu.Size() == gpu.Size();
    if (!built) {
        return false;
    }

    off = 0;
    double worst = 0.0;
    const rocks::usize texels = cpu.Size() / rocks::render::SkyLutChannels;
    for (rocks::usize texel = 0; texel < texels; ++texel) {
        bool texelOff = false;
        for (rocks::usize channel = 0; channel < rocks::render::SkyLutChannels; ++channel) {
            const rocks::usize index = texel * rocks::render::SkyLutChannels + channel;
            const double expected = cpu[index];
            const double tolerance =
                RealTimeApVolumeAbsolute + RealTimeApVolumeRelative * rocks::math::Abs(expected);
            const double ratio = rocks::math::Abs(gpu[index] - expected) / tolerance;
            worst = rocks::math::Max(worst, ratio);
            texelOff = texelOff || ratio > 1.0;
        }

        off += texelOff ? 1u : 0u;
    }

    printf("    scene CL real-time 360 aerial volume: %u texels off the CPU volume, worst %g x "
           "tolerance\n",
           off, worst);
    return true;
}

// capture cube(RGBA16Float, face 우선 여섯 면)의 face 텍셀 휘도 합(rgb)이다.
double RealTimeCubeLuminance(const VolumetricCloudSceneReadback& run, rocks::uint32 face,
                             rocks::usize x, rocks::usize y) noexcept {
    const rocks::usize size = run.captureSize;
    const rocks::usize texel = (face * size + y) * size + x;
    return RealTimeApHalf(run.captureFaces, texel * 4) +
           RealTimeApHalf(run.captureFaces, texel * 4 + 1) +
           RealTimeApHalf(run.captureFaces, texel * 4 + 2);
}

} // namespace

void CheckVolumetricCloudRealTimeOpaqueScene(const VolumetricCloudSceneReadback& on,
                                             const VolumetricCloudSceneReadback& off,
                                             VolumetricCloudSceneCheck check) noexcept {
    const rocks::usize size = on.captureSize;
    const bool read = on.present && off.present && size != 0 && off.captureSize == size &&
                      on.captureFaces.Size() == VolumetricCloudCaptureFaceCount * size * size * 8 &&
                      off.captureFaces.Size() == on.captureFaces.Size();
    check(read, "scene CS real-time capture opaque shadow runs read back their capture cubes");
    if (!read) {
        return;
    }

    rocks::uint32 shadowed = 0;
    rocks::uint32 brighter = 0;
    double darkest = 1.0;
    for (rocks::usize y = 0; y < size; ++y) {
        for (rocks::usize x = 0; x < size; ++x) {
            const double lit = RealTimeCubeLuminance(off, VolumetricCloudCaptureUpFace, x, y);
            const double value = RealTimeCubeLuminance(on, VolumetricCloudCaptureUpFace, x, y);
            if (value > lit * (1.0 + RealTimeOpaqueBrighterRelative) +
                            RealTimeOpaqueBrighterAbsolute) {
                ++brighter;
            }

            if (lit > 0.0 && value < lit * (1.0 - RealTimeOpaqueDarkening)) {
                ++shadowed;
                darkest = rocks::math::Min(darkest, value / lit);
            }
        }
    }

    printf("    scene CS real-time capture opaque shadow: up face %u texels shadowed (darkest "
           "ratio %.4f), %u brighter than without the shadow\n",
           shadowed, darkest, brighter);
    check(shadowed >= RealTimeOpaqueMinShadowed && brighter == 0,
          "scene CS real-time capture clouds read the main view opaque shadow when "
          "render.sky_light.real_time_capture.shadow_from_opaque is 1");
}

void CheckVolumetricCloudRealTimeAerialScene(const VolumetricCloudSceneReadback& on,
                                             const VolumetricCloudSceneReadback& off,
                                             rocks::Allocator& allocator,
                                             VolumetricCloudSceneCheck check) noexcept {
    const rocks::uint32 face = rocks::render::SkyCloudCaptureExportFace;
    const bool read = on.present && off.present &&
                      on.captureViews.Size() == VolumetricCloudCaptureFaceCount &&
                      !on.captureCloudColor.IsEmpty() &&
                      on.captureCloudColor.Size() == off.captureCloudColor.Size() &&
                      on.captureCloudDepth.Size() == off.captureCloudDepth.Size();
    check(read, "scene CL real-time capture atmosphere runs read back their cloud face traces");
    rocks::Array<float> volume(allocator);
    const bool converted = RealTimeApVolume(on.captureAerialPerspective, volume);
    check(converted, "scene CL real-time capture 360 aerial volume converts to CPU texels");
    if (!read || !converted) {
        return;
    }

    // (1) 360 볼륨: CPU 360 볼륨과 맞는다.
    rocks::uint32 volumeOff = 0;
    const bool built = RealTimeApVolumeOff(on, volume, allocator, volumeOff);
    check(built, "scene CL real-time capture CPU 360 aerial volume builds");
    check(built && volumeOff <= RealTimeApMaximumVolumeOff,
          "scene CL real-time capture 360 aerial volume matches the CPU 360 volume");

    // (2) export face 추적 텍셀: 켬 값 = AP.rgb × 노출 × (1 − T) + AP.a × L_끔(tAP 점의 360 표본).
    const rocks::render::RenderView& view = on.captureViews[face];
    const rocks::int32 size = view.renderSize.x;
    const rocks::usize texels = static_cast<rocks::usize>(size) * static_cast<rocks::usize>(size);
    if (on.captureCloudColor.Size() != texels * 8 || on.captureCloudDepth.Size() != texels * 4) {
        check(false, "scene CL real-time capture cloud face traces have the face size");
        return;
    }

    const rocks::render::SkyAtmosphereViewData& skyView = on.captureSkyView;
    const double exposure = on.captureExposure;
    const rocks::Span<const float> samples(volume.Data(), volume.Size());
    rocks::uint32 compared = 0;
    rocks::uint32 far = 0;
    rocks::uint32 effective = 0;
    rocks::uint32 mismatches = 0;
    double worst = 0.0;
    for (rocks::int32 y = 0; y < size; ++y) {
        for (rocks::int32 x = 0; x < size; ++x) {
            const rocks::usize texel = static_cast<rocks::usize>(y) * size + x;
            const double offT = RealTimeApHalf(off.captureCloudColor, texel * 4 + 3);
            if (!(offT < RealTimeApCloudTransmittance)) {
                continue;
            }

            const double depthKm = RealTimeApHalf(off.captureCloudDepth, texel * 2);
            const bool same = RealTimeApHalf(on.captureCloudColor, texel * 4 + 3) == offT &&
                              RealTimeApHalf(on.captureCloudDepth, texel * 2) == depthKm;
            const rocks::Vec3d direction = RealTimeApRay(view, x + 0.5, y + 0.5);
            const rocks::Vec4d ap = rocks::render::SampleSkyAerialPerspective360(
                skyView, samples, direction * (depthKm * RealTimeApKmToCm),
                skyView.aerialPerspectiveStartDepthKm,
                rocks::render::SkyAerialPerspectiveNearFadeInvKm);
            const double coverage = 1.0 - offT;
            const double apChannels[3] = {ap.x, ap.y, ap.z};
            bool texelMatches = same;
            bool texelEffective = false;
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                const double offValue = RealTimeApHalf(off.captureCloudColor, texel * 4 + channel);
                const double onValue = RealTimeApHalf(on.captureCloudColor, texel * 4 + channel);
                const double inscatter = apChannels[channel] * exposure;
                const double expectedChange = inscatter * coverage + ap.w * offValue - offValue;
                const double actualChange = onValue - offValue;
                // 회색 투과율이 0이면 실제 평균은 [0, 문턱)이다 — 덮개 차만큼 더 허용한다.
                const double tolerance =
                    RealTimeApDecreaseRelative * rocks::math::Abs(expectedChange) +
                    RealTimeApHalfRounding *
                        rocks::math::Max(rocks::math::Abs(onValue), rocks::math::Abs(offValue)) +
                    RealTimeApAbsolute + (offT == 0.0 ? inscatter * RealTimeApStopThreshold : 0.0);
                const double ratio = rocks::math::Abs(actualChange - expectedChange) / tolerance;
                worst = rocks::math::Max(worst, ratio);
                texelMatches = texelMatches && ratio <= 1.0;
                texelEffective =
                    texelEffective || rocks::math::Abs(expectedChange) >
                                          RealTimeApEffectRatio * rocks::math::Abs(offValue);
            }

            if (!texelMatches && mismatches == 0) {
                printf("    scene CL real-time aerial texel (%d, %d): tAP %.3f km, off (%.5f, %.5f, "
                       "%.5f, %.4f), on (%.5f, %.5f, %.5f, %.4f), AP (%.5f, %.5f, %.5f, %.4f)%s\n",
                       x, y, depthKm, RealTimeApHalf(off.captureCloudColor, texel * 4),
                       RealTimeApHalf(off.captureCloudColor, texel * 4 + 1),
                       RealTimeApHalf(off.captureCloudColor, texel * 4 + 2), offT,
                       RealTimeApHalf(on.captureCloudColor, texel * 4),
                       RealTimeApHalf(on.captureCloudColor, texel * 4 + 1),
                       RealTimeApHalf(on.captureCloudColor, texel * 4 + 2),
                       RealTimeApHalf(on.captureCloudColor, texel * 4 + 3), ap.x * exposure,
                       ap.y * exposure, ap.z * exposure, ap.w,
                       same ? "" : " (transmittance or depth changed)");
            }

            mismatches += texelMatches ? 0u : 1u;
            ++compared;
            far += depthKm >= RealTimeApFarKm ? 1u : 0u;
            effective += texelEffective ? 1u : 0u;
        }
    }

    printf("    scene CL real-time aerial face %u: %u cloud texels (%u at tAP >= %.0f km, %u "
           "changed > %.0f%%), %u mismatches, worst %g x tolerance\n",
           face, compared, far, RealTimeApFarKm, effective, RealTimeApEffectRatio * 100.0,
           mismatches, worst);
    check(mismatches == 0 && compared >= RealTimeApMinimumCompared,
          "scene CL real-time capture clouds match the CPU 360 aerial perspective at tAP");
    check(far >= RealTimeApMinimumFar && effective > 0,
          "scene CL real-time capture face has far cloud texels where the aerial perspective is "
          "visible");
}

} // namespace sandbox
