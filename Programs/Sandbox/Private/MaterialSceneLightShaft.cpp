#include "MaterialSceneLightShaft.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <stdio.h>
#include <string.h>

// 장면 LS(광선 축 — Docs/Design/Renderer 40.5g절 LS1b) 값·CPU 참조다.
namespace sandbox {

namespace {

// 해(광원 쪽 단위 벡터 (1, 0, 0.3) — 상자 중심을 지난다)와 색이다.
const rocks::Vec3d SceneLsToLight(1.0, 0.0, 0.3);
constexpr double SceneLsLightLevel = 3.0;
// 덮어쓰기 run의 광선 축 방향(카메라 뒤)이다.
const rocks::Vec3d SceneLsBehindToLight(-1.0, 0.0, 0.3);
// 균일 안개(1/cm)와 색이다(해 쪽 방향성 내산란이 bloom이 될 만큼 밝다).
constexpr float SceneLsFogDensity = 2.0e-4f;
const rocks::Vec3d SceneLsFogInscattering(0.02, 0.03, 0.04);
const rocks::Vec3d SceneLsDirectionalInscattering(0.5, 0.4, 0.3);
// 카메라 위치·전방과 reversed-Z 근평면 장치 깊이다.
const rocks::Vec3d SceneLsCamera(100.0, 0.0, 0.0);
const rocks::Vec3d SceneLsForward(1.0, 0.0, 0.0);
constexpr double SceneLsNearDeviceDepth = 1.0;
// 하늘 픽셀의 view 깊이다(셰이더 ConvertFromDeviceZ(0) — 무한, 가림·bloom mask가 모두 1이 되는 값).
constexpr double SceneLsSkyDepth = 1.0e30;
// 대조 허용 오차(절대·상대 — RGBA16Float 장면 색과 RGBA16Float 광선 축 텍스처, GPU bilinear 고정
// 소수점)와 허용 불일치 비율(상자 윤곽의 점 표본 차이)이다.
constexpr double SceneLsAbsoluteTolerance = 3.0e-3;
constexpr double SceneLsRelativeTolerance = 0.03;
constexpr double SceneLsMismatchRatio = 0.01;
// 가림이 보였다고 볼 가장 어두운 가림 값 상한과 bloom이 보였다고 볼 최대 가산 하한이다.
constexpr double SceneLsVisibleOcclusion = 0.5;
constexpr double SceneLsVisibleBloom = 0.1;
// bloom 배율이다. 기본값(0.2)이면 bloom 전체가 절대 허용 오차의 몇 배뿐이라 미리 흐림이 빠져도
// 드러나지 않는다(40.5g절). 20배면 빠지거나 축이 틀릴 때 불일치가 한도의 네 배를 넘는다.
constexpr float SceneLsBloomScale = 4.0f;
// TAA run 대조 허용 오차(상대 — jitter·Gaussian 필터 차이)와 허용 불일치 비율이다(40.5h절 LS1c).
constexpr double SceneLsTemporalRelativeTolerance = 0.05;
constexpr double SceneLsTemporalMismatchRatio = 0.02;
// 지역 안개 run(44.5f절 VC6c1 리뷰 반영): 볼륨 중심(카메라와 상자 사이)·반지름·발광, LFV가 보인다고
// 볼 파랑 하한과 LFV가 보이고 가림이 분명한 최소 픽셀 수다.
const rocks::Vec3d SceneLsLocalFogCenter(1300.0, 0.0, 450.0);
constexpr double SceneLsLocalFogRadius = 600.0;
const rocks::Vec3 SceneLsLocalFogEmissive(0.02f, 0.04f, 0.08f);
constexpr double SceneLsLocalFogVisible = 0.01;
constexpr rocks::uint32 SceneLsLocalFogMinPixels = 200;

double SceneLsHalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec3d SceneLsPixel(const LightShaftSceneReadback& run, rocks::int32 x,
                          rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
    return rocks::Vec3d(SceneLsHalfAt(run.color, pixel * 4),
                        SceneLsHalfAt(run.color, pixel * 4 + 1),
                        SceneLsHalfAt(run.color, pixel * 4 + 2));
}

// 픽셀 중심 광선 방향이다(근평면 점 — 셰이더와 같다).
rocks::Vec3d SceneLsRay(const rocks::render::RenderView& view, rocks::int32 x,
                        rocks::int32 y) noexcept {
    const double ndcX = (x + 0.5) / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - (y + 0.5) / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, SceneLsNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// 카메라 광선이 상자에 닿는 view 깊이(cm)다. 닿지 않으면 하늘(무한 — 셰이더
// ConvertFromDeviceZ(0))이다.
double SceneLsDepth(const rocks::Vec3d& ray) noexcept {
    const rocks::Vec3d origin = SceneLsCamera - LightShaftSceneBoxCenter;
    const double o[3] = {origin.x, origin.y, origin.z};
    const double d[3] = {ray.x, ray.y, ray.z};
    double nearHit = 0.0;
    double farHit = SceneLsSkyDepth;
    bool hit = true;
    for (rocks::uint32 axis = 0; axis < 3 && hit; ++axis) {
        if (rocks::math::Abs(d[axis]) < 1.0e-12) {
            hit = rocks::math::Abs(o[axis]) <= LightShaftSceneBoxHalf;
            continue;
        }

        double t0 = (-LightShaftSceneBoxHalf - o[axis]) / d[axis];
        double t1 = (LightShaftSceneBoxHalf - o[axis]) / d[axis];
        if (t0 > t1) {
            const double swap = t0;
            t0 = t1;
            t1 = swap;
        }

        nearHit = rocks::math::Max(nearHit, t0);
        farHit = rocks::math::Min(farHit, t1);
        hit = nearHit <= farHit;
    }

    return hit ? nearHit * rocks::Dot(ray, SceneLsForward) : SceneLsSkyDepth;
}

bool SceneLsNear(double actual, double expected) noexcept {
    return rocks::math::Abs(actual - expected) <=
           SceneLsAbsoluteTolerance + SceneLsRelativeTolerance * rocks::math::Abs(expected);
}

bool SceneLsSameBytes(const rocks::Array<rocks::uint8>& left,
                      const rocks::Array<rocks::uint8>& right) noexcept {
    return !left.IsEmpty() && left.Size() == right.Size() &&
           memcmp(left.Data(), right.Data(), left.Size()) == 0;
}

// 흐림 pass를 차례로 돌린다(CPU 참조).
bool SceneLsBlur(const rocks::render::LightShaftParameters& parameters, rocks::uint32 passes,
                 double firstPassDistance, rocks::render::LightShaftImage& image,
                 rocks::Allocator& allocator) noexcept {
    rocks::render::LightShaftImage next(allocator);
    for (rocks::uint32 pass = 0; pass < passes; ++pass) {
        if (!rocks::render::LightShaftRadialBlur(parameters, pass, firstPassDistance, image,
                                                 next)) {
            return false;
        }

        image.size = next.size;
        image.texels.Clear();
        if (!image.texels.TryAppend(next.texels.View())) {
            return false;
        }
    }

    return true;
}

// bloom 미리 흐림을 가로·세로로 돌린다(CPU 참조).
bool SceneLsPrefilter(rocks::render::LightShaftImage& image, rocks::Allocator& allocator) noexcept {
    rocks::render::LightShaftImage wide(allocator);
    return rocks::render::LightShaftPrefilter(image, false, wide).IsOk() &&
           rocks::render::LightShaftPrefilter(wide, true, image).IsOk();
}

// view UV(픽셀 중심)를 다운샘플 결과의 bilinear 안전 범위로 잘라 읽는다.
rocks::Vec3d SceneLsSample(const rocks::render::LightShaftParameters& parameters,
                           const rocks::render::LightShaftImage& image, rocks::int32 x,
                           rocks::int32 y, const rocks::IntVec2& size) noexcept {
    const rocks::Vec2d uv(
        rocks::math::Clamp((x + 0.5) / size.x, parameters.uvMinMax.x, parameters.uvMinMax.z),
        rocks::math::Clamp((y + 0.5) / size.y, parameters.uvMinMax.y, parameters.uvMinMax.w));
    return rocks::render::SampleLightShaftImage(image, uv);
}

} // namespace

bool LightShaftSceneTemporal(LightShaftSceneMode mode) noexcept {
    return mode == LightShaftSceneMode::TemporalOn ||
           mode == LightShaftSceneMode::TemporalOcclusion ||
           mode == LightShaftSceneMode::TemporalOff || mode == LightShaftSceneMode::TemporalCut;
}

rocks::render::RenderLightDesc LightShaftSceneSun(LightShaftSceneMode mode) noexcept {
    rocks::render::RenderLightDesc light;
    light.kind = rocks::render::RenderLightKind::Directional;
    light.direction = SceneLsToLight.TryNormalize().Value();
    light.tangent = rocks::Vec3d(0.0, 0.0, 1.0) -
                    light.direction * rocks::Dot(rocks::Vec3d(0.0, 0.0, 1.0), light.direction);
    light.tangent = light.tangent.TryNormalize().Value();
    light.color = rocks::Vec3d(SceneLsLightLevel, SceneLsLightLevel, SceneLsLightLevel);
    light.castShadows = false;
    const bool both =
        mode == LightShaftSceneMode::Behind || mode == LightShaftSceneMode::QualityOff ||
        mode == LightShaftSceneMode::Unlit || mode == LightShaftSceneMode::TemporalOn ||
        mode == LightShaftSceneMode::TemporalCut;
    light.lightShaftOcclusion = both || mode == LightShaftSceneMode::Occlusion ||
                                mode == LightShaftSceneMode::TemporalOcclusion ||
                                mode == LightShaftSceneMode::TemporalOff ||
                                mode == LightShaftSceneMode::LocalFogOcclusion;
    light.lightShaftBloom = both || mode == LightShaftSceneMode::Bloom;
    light.bloomScale = mode == LightShaftSceneMode::Bloom ? SceneLsBloomScale : light.bloomScale;
    if (mode == LightShaftSceneMode::Behind) {
        light.lightShaftOverrideToLight = SceneLsBehindToLight.TryNormalize().Value();
    }

    return light;
}

bool LightShaftSceneLocalFog(LightShaftSceneMode mode) noexcept {
    return mode == LightShaftSceneMode::LocalFogOcclusion || mode == LightShaftSceneMode::LocalFog;
}

rocks::render::RenderLocalFogVolumeDesc LightShaftSceneLocalFogVolume() noexcept {
    rocks::render::RenderLocalFogVolumeDesc volume;
    volume.location = SceneLsLocalFogCenter;
    volume.radius = SceneLsLocalFogRadius;
    volume.fogEmissive = SceneLsLocalFogEmissive;
    return volume;
}

rocks::render::RenderHeightFogDesc LightShaftSceneFog() noexcept {
    rocks::render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.density[0] = SceneLsFogDensity;
    fog.heightFalloff[0] = 0.0f;
    fog.inscatteringColor = SceneLsFogInscattering;
    fog.directionalInscatteringColor = SceneLsDirectionalInscattering;
    fog.volumetricFog = false;
    return fog;
}

void CheckLightShaftScene(const LightShaftSceneReadback (&runs)[LightShaftSceneRunCount],
                          rocks::Allocator& allocator, LightShaftSceneCheck check) noexcept {
    const LightShaftSceneReadback& off = runs[0];
    const LightShaftSceneReadback& occluded = runs[1];
    const LightShaftSceneReadback& bloomed = runs[2];
    bool present = true;
    for (const LightShaftSceneReadback& run : runs) {
        present = present && run.present;
    }

    check(present, "scene LS runs read back");
    if (!present) {
        return;
    }

    // 렌더러 값: 끔 run은 없음, 가림 run은 가림만, bloom run은 bloom 하나다.
    check(!off.occlusion.visible && off.blooms.IsEmpty() && occluded.occlusion.visible &&
              occluded.blooms.IsEmpty() && !bloomed.occlusion.visible && bloomed.blooms.Size() == 1,
          "scene LS picks the occluding and blooming lights in front of the camera");
    const LightShaftSceneReadback& unlit = runs[5];
    const LightShaftSceneReadback& behind = runs[3];
    const LightShaftSceneReadback& qualityOff = runs[4];
    check(!unlit.occlusion.visible && unlit.blooms.IsEmpty() && !behind.occlusion.visible &&
              behind.blooms.IsEmpty() && !qualityOff.occlusion.visible &&
              qualityOff.blooms.IsEmpty(),
          "scene LS has no light shafts behind the camera, when off or without lighting");
    check(SceneLsSameBytes(behind.color, off.color) &&
              SceneLsSameBytes(qualityOff.color, off.color),
          "scene LS draws nothing when the shaft light is behind the camera or the setting is off");

    // 해석 깊이(view 사각형 = 장면 크기)다.
    const rocks::IntVec2 size = off.size;
    const rocks::usize count =
        static_cast<rocks::usize>(size.x) * static_cast<rocks::usize>(size.y);
    rocks::Array<double> depths(allocator);
    rocks::Array<rocks::Vec3d> offColors(allocator);
    if (!depths.TryResize(count) || !offColors.TryResize(count)) {
        check(false, "scene LS CPU reference allocates");
        return;
    }

    for (rocks::int32 y = 0; y < size.y; ++y) {
        for (rocks::int32 x = 0; x < size.x; ++x) {
            const rocks::usize index = static_cast<rocks::usize>(y) * size.x + x;
            depths[index] = SceneLsDepth(SceneLsRay(off.view, x, y));
            offColors[index] = SceneLsPixel(off, x, y);
        }
    }

    // (2) 가림: 하늘 픽셀 = 끔 run × CPU 가림.
    rocks::render::LightShaftImage occlusion(allocator);
    rocks::render::LightShaftImage finished(allocator);
    const bool occlusionReady =
        rocks::render::LightShaftDownsampleOcclusion(occluded.occlusion, depths.View(), size,
                                                     occlusion)
            .IsOk() &&
        SceneLsBlur(occluded.occlusion, occluded.blurPasses, occluded.firstPassDistance, occlusion,
                    allocator) &&
        rocks::render::LightShaftFinishOcclusion(occluded.occlusion, occlusion, finished).IsOk();
    rocks::uint32 skyPixels = 0;
    rocks::uint32 occlusionMismatches = 0;
    double darkest = 1.0;
    for (rocks::int32 y = 0; occlusionReady && y < size.y; ++y) {
        for (rocks::int32 x = 0; x < size.x; ++x) {
            const rocks::usize index = static_cast<rocks::usize>(y) * size.x + x;
            if (depths[index] != SceneLsSkyDepth) {
                continue;
            }

            const double factor = SceneLsSample(occluded.occlusion, finished, x, y, size).x;
            darkest = rocks::math::Min(darkest, factor);
            ++skyPixels;
            const rocks::Vec3d actual = SceneLsPixel(occluded, x, y);
            const rocks::Vec3d expected = offColors[index] * factor;
            occlusionMismatches +=
                SceneLsNear(actual.x, expected.x) && SceneLsNear(actual.z, expected.z) ? 0u : 1u;
        }
    }

    check(occlusionReady && skyPixels > 0 && darkest < SceneLsVisibleOcclusion &&
              occlusionMismatches <= static_cast<rocks::uint32>(skyPixels * SceneLsMismatchRatio),
          "scene LS occlusion darkens the fog inscattering like the CPU reference");

    // (3) bloom: bloom run − 끔 run = CPU bloom.
    const rocks::render::LightShaftParameters bloomParameters =
        bloomed.blooms.IsEmpty() ? rocks::render::LightShaftParameters{} : bloomed.blooms[0];
    const auto referenceBloom = [&](bool prefilter, rocks::render::LightShaftImage& out) noexcept {
        return bloomParameters.visible &&
               rocks::render::LightShaftDownsampleBloom(bloomParameters, offColors.View(),
                                                        depths.View(), size, out)
                   .IsOk() &&
               (!prefilter || SceneLsPrefilter(out, allocator)) &&
               SceneLsBlur(bloomParameters, bloomed.blurPasses, bloomed.firstPassDistance, out,
                           allocator);
    };
    rocks::render::LightShaftImage bloom(allocator);
    rocks::render::LightShaftImage rawBloom(allocator);
    const bool bloomReady = referenceBloom(true, bloom) && referenceBloom(false, rawBloom);
    rocks::uint32 bloomMismatches = 0;
    rocks::uint32 rawBloomMismatches = 0;
    double brightest = 0.0;
    for (rocks::int32 y = 0; bloomReady && y < size.y; ++y) {
        for (rocks::int32 x = 0; x < size.x; ++x) {
            const rocks::Vec3d added =
                SceneLsPixel(bloomed, x, y) - offColors[static_cast<rocks::usize>(y) * size.x + x];
            const rocks::Vec3d expected = SceneLsSample(bloomParameters, bloom, x, y, size);
            brightest = rocks::math::Max(brightest, expected.x);
            bloomMismatches +=
                SceneLsNear(added.x, expected.x) && SceneLsNear(added.z, expected.z) ? 0u : 1u;
            const rocks::Vec3d raw = SceneLsSample(bloomParameters, rawBloom, x, y, size);
            rawBloomMismatches +=
                SceneLsNear(added.x, raw.x) && SceneLsNear(added.z, raw.z) ? 0u : 1u;
        }
    }

    const auto bloomLimit = static_cast<rocks::uint32>(count * SceneLsMismatchRatio);
    check(bloomReady && brightest > SceneLsVisibleBloom && bloomMismatches <= bloomLimit,
          "scene LS bloom adds the blurred scene color like the CPU reference");
    // 미리 흐림이 없는 참조와는 달라야 한다. 같으면 이 장면이 미리 흐림을 시험하지 못한다.
    check(bloomReady && rawBloomMismatches > bloomLimit,
          "scene LS bloom differs from the CPU reference without the prefilter");
    // TAA run(40.5h절 LS1c): 프레임마다 쓴 history 수와 가림 run 셋째 프레임 하늘 픽셀(정지 장면 —
    // jitter 필터 값이 TAA 없는 CPU 참조와 넓은 허용 오차 안)이다.
    const LightShaftSceneReadback& temporalOn = runs[6];
    const LightShaftSceneReadback& temporalOcclusion = runs[7];
    const LightShaftSceneReadback& temporalOff = runs[8];
    const LightShaftSceneReadback& temporalCut = runs[9];
    const auto histories = [](const LightShaftSceneReadback& run, rocks::uint32 a, rocks::uint32 b,
                              rocks::uint32 c) noexcept {
        return run.histories[0] == a && run.histories[1] == b && run.histories[2] == c;
    };
    check(histories(temporalOn, 0, 2, 2) && histories(temporalOcclusion, 0, 1, 1) &&
              histories(temporalOff, 0, 0, 0) && histories(temporalCut, 0, 0, 2),
          "scene LS temporal AA keeps one history per occluding and blooming light");
    const auto temporalMismatches = [&](const LightShaftSceneReadback& run) noexcept {
        rocks::uint32 mismatches = 0;
        for (rocks::int32 y = 0; occlusionReady && y < size.y; ++y) {
            for (rocks::int32 x = 0; x < size.x; ++x) {
                const rocks::usize index = static_cast<rocks::usize>(y) * size.x + x;
                if (depths[index] != SceneLsSkyDepth) {
                    continue;
                }

                const double factor = SceneLsSample(occluded.occlusion, finished, x, y, size).x;
                const double expected = offColors[index].x * factor;
                const double actual = SceneLsPixel(run, x, y).x;
                mismatches += rocks::math::Abs(actual - expected) <=
                                      SceneLsAbsoluteTolerance + SceneLsTemporalRelativeTolerance *
                                                                     rocks::math::Abs(expected)
                                  ? 0u
                                  : 1u;
            }
        }

        return mismatches;
    };
    const rocks::uint32 temporalOcclusionMismatches = temporalMismatches(temporalOcclusion);
    const rocks::uint32 temporalOffMismatches = temporalMismatches(temporalOff);
    const auto allowed = static_cast<rocks::uint32>(skyPixels * SceneLsTemporalMismatchRatio);
    check(temporalOcclusionMismatches <= allowed && temporalOffMismatches <= allowed,
          "scene LS temporal occlusion converges to the CPU reference in a still scene");
    printf("    scene LS temporal: histories %u/%u/%u, cut %u/%u/%u, mismatches %u (taa off %u)\n",
           temporalOn.histories[0], temporalOn.histories[1], temporalOn.histories[2],
           temporalCut.histories[0], temporalCut.histories[1], temporalCut.histories[2],
           temporalOcclusionMismatches, temporalOffMismatches);
    printf(
        "    scene LS: sky pixels %u, darkest occlusion %.4f, occlusion mismatches %u, brightest "
        "bloom %.4f, bloom mismatches %u (without the prefilter %u)\n",
        skyPixels, darkest, occlusionMismatches, brightest, bloomMismatches, rawBloomMismatches);
    // (6) 지역 안개 run(개정 451): 비주입 LFV는 광선 축 가림 뒤에 얹어 가림 켬·끔이 byte 같다.
    const LightShaftSceneReadback& localOccluded = runs[10];
    const LightShaftSceneReadback& localFog = runs[11];
    check(localOccluded.occlusion.visible && localOccluded.blooms.IsEmpty() &&
              !localFog.occlusion.visible && localFog.blooms.IsEmpty(),
          "scene LS local fog runs pick the occluding light only when occlusion is on");
    const bool localSame = SceneLsSameBytes(localOccluded.color, localFog.color);
    check(localSame, "scene LS light shaft occlusion leaves the local fog volume composed after it "
                     "unchanged");
    // LFV가 보이고 CPU 가림이 분명한 픽셀(옛 순서면 LFV 내산란이 가림만큼 어두워진다)이다.
    rocks::render::LightShaftImage localOcclusion(allocator);
    rocks::render::LightShaftImage localFinished(allocator);
    const bool localReady =
        rocks::render::LightShaftDownsampleOcclusion(localOccluded.occlusion, depths.View(), size,
                                                     localOcclusion)
            .IsOk() &&
        SceneLsBlur(localOccluded.occlusion, localOccluded.blurPasses,
                    localOccluded.firstPassDistance, localOcclusion, allocator) &&
        rocks::render::LightShaftFinishOcclusion(localOccluded.occlusion, localOcclusion,
                                                 localFinished)
            .IsOk();
    rocks::uint32 fogPixels = 0;
    rocks::uint32 maskedFogPixels = 0;
    for (rocks::int32 y = 0; localReady && y < size.y; ++y) {
        for (rocks::int32 x = 0; x < size.x; ++x) {
            if (!(SceneLsPixel(localFog, x, y).z > SceneLsLocalFogVisible)) {
                continue;
            }

            ++fogPixels;
            const double factor =
                SceneLsSample(localOccluded.occlusion, localFinished, x, y, size).x;
            maskedFogPixels += factor < SceneLsVisibleOcclusion ? 1u : 0u;
        }
    }

    check(localReady && maskedFogPixels >= SceneLsLocalFogMinPixels,
          "scene LS local fog volume covers pixels the light shaft occlusion darkens");
    printf("    scene LS local fog: occlusion on and off same bytes %s, fog pixels %u, under "
           "occlusion %u\n",
           localSame ? "yes" : "no", fogPixels, maskedFogPixels);
}

} // namespace sandbox
