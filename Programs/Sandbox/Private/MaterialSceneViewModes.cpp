#include "MaterialSceneViewModes.h"

#include <Core/Math/MathUtility.h>
#include <Renderer/PostVisualizeHdr.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

// 장면 VM(편집 보기 모드 — Docs/Design/Renderer 42.5a절 RN6a) 대조다.
namespace sandbox {

namespace {

constexpr rocks::uint32 SceneVmPixelBytes = 4;
// gamma만 tone map의 지수(UE PostProcessTonemap.usf bGammaOnly — 1/2.2)다.
constexpr double SceneVmGamma = 2.2;
// 기대 byte와의 허용 차(GPU pow·반올림)다.
constexpr rocks::int32 SceneVmTolerance = 1;
constexpr double SceneVmByteMax = 255.0;

const rocks::uint8* SceneVmPixel(const rocks::Array<rocks::uint8>& image, rocks::int32 width,
                                 rocks::int32 x, rocks::int32 y) noexcept {
    return image.Data() + (static_cast<rocks::usize>(y) * width + x) * SceneVmPixelBytes;
}

} // namespace

void CheckViewModeScene(const ViewModeSceneReadback& run, ViewModeSceneCheck check) noexcept {
    check(run.present, "scene VM has its readback");
    if (!run.present) {
        return;
    }

    rocks::int32 expected[3] = {};
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        expected[channel] = static_cast<rocks::int32>(
            floor(SceneVmByteMax * pow(run.unlitLinear[channel], 1.0 / SceneVmGamma) + 0.5));
    }

    const rocks::int32 width = run.size.x;
    const rocks::int32 centerX = run.size.x / 2;
    const rocks::int32 centerY = run.size.y / 2;
    const rocks::uint32 unlitViews[] = {ViewModeSceneUnlitForward, ViewModeSceneUnlitDeferred};
    for (const rocks::uint32 view : unlitViews) {
        rocks::uint32 mismatches = 0;
        rocks::int32 worst = 0;
        for (rocks::int32 y = centerY - ViewModeSceneProbeHalf;
             y < centerY + ViewModeSceneProbeHalf; ++y) {
            for (rocks::int32 x = centerX - ViewModeSceneProbeHalf;
                 x < centerX + ViewModeSceneProbeHalf; ++x) {
                const rocks::uint8* pixel = SceneVmPixel(run.images[view], width, x, y);
                bool same = true;
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    const rocks::int32 difference = rocks::math::Abs(
                        static_cast<rocks::int32>(pixel[channel]) - expected[channel]);
                    worst = rocks::math::Max(worst, difference);
                    same = same && difference <= SceneVmTolerance;
                }

                mismatches += same ? 0u : 1u;
            }
        }

        const rocks::uint8* center = SceneVmPixel(run.images[view], width, centerX, centerY);
        printf("    scene VM %s: center (%u, %u, %u), expected (%d, %d, %d), worst %d\n",
               view == ViewModeSceneUnlitForward ? "unlit forward" : "unlit deferred", center[0],
               center[1], center[2], expected[0], expected[1], expected[2], worst);
        check(mismatches == 0,
              view == ViewModeSceneUnlitForward
                  ? "scene VM unlit forward shows diffuse + 0.45 F0 + emissive with gamma only"
                  : "scene VM unlit deferred shows diffuse + 0.45 F0 + emissive with gamma only");
    }

    const rocks::uint8* lit =
        SceneVmPixel(run.images[ViewModeSceneLitForward], width, centerX, centerY);
    rocks::int32 litDifference = 0;
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        litDifference = rocks::math::Max(
            litDifference,
            rocks::math::Abs(static_cast<rocks::int32>(lit[channel]) - expected[channel]));
    }

    printf("    scene VM lit forward: center (%u, %u, %u)\n", lit[0], lit[1], lit[2]);
    check(litDifference > SceneVmTolerance, "scene VM lit view differs from the unlit color");
}

namespace {

// 정사각형 평균(byte, 채널 셋)이다.
void SceneVoMean(const ViewOverrideSceneReadback& run, rocks::uint32 view, rocks::uint32 box,
                 double (&mean)[3]) noexcept {
    double sum[3] = {};
    rocks::uint32 count = 0;
    const rocks::IntVec2 center = run.probes[box];
    for (rocks::int32 y = center.y - ViewOverrideSceneProbeHalf;
         y < center.y + ViewOverrideSceneProbeHalf; ++y) {
        for (rocks::int32 x = center.x - ViewOverrideSceneProbeHalf;
             x < center.x + ViewOverrideSceneProbeHalf; ++x) {
            const rocks::uint8* pixel = SceneVmPixel(run.images[view], run.size.x, x, y);
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                sum[channel] += pixel[channel];
            }

            ++count;
        }
    }

    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        mean[channel] = sum[channel] / rocks::math::Max(count, 1u);
    }
}

double SceneVoDifference(const double (&a)[3], const double (&b)[3]) noexcept {
    double worst = 0.0;
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        worst = rocks::math::Max(worst, rocks::math::Abs(a[channel] - b[channel]));
    }

    return worst;
}

double SceneVoBrightest(const double (&a)[3]) noexcept {
    return rocks::math::Max(a[0], rocks::math::Max(a[1], a[2]));
}

// Reflections 상자가 Lighting Only보다 이 배 이상 어두워야 한다(확산 0.3·직접광이 빠진다).
constexpr double SceneVoReflectionsDarkerRatio = 4.0;

} // namespace

void CheckViewOverrideScene(const ViewOverrideSceneReadback& run,
                            ViewModeSceneCheck check) noexcept {
    check(run.present, "scene VO has its readback");
    if (!run.present) {
        return;
    }

    double mean[ViewOverrideSceneViewCount][ViewOverrideSceneBoxCount][3] = {};
    for (rocks::uint32 view = 0; view < ViewOverrideSceneViewCount; ++view) {
        for (rocks::uint32 box = 0; box < ViewOverrideSceneBoxCount; ++box) {
            SceneVoMean(run, view, box, mean[view][box]);
        }
    }

    const auto report = [&](const char* name, rocks::uint32 view) noexcept {
        printf("    scene VO %s: box 0 (%.1f, %.1f, %.1f), box 1 (%.1f, %.1f, %.1f)\n", name,
               mean[view][0][0], mean[view][0][1], mean[view][0][2], mean[view][1][0],
               mean[view][1][1], mean[view][1][2]);
    };
    report("lit forward", ViewOverrideSceneLitForward);
    report("detail lighting forward", ViewOverrideSceneDetailForward);
    report("detail lighting deferred", ViewOverrideSceneDetailDeferred);
    report("lighting only forward", ViewOverrideSceneLightingOnlyForward);
    report("reflections forward", ViewOverrideSceneReflectionsForward);
    report("reflections deferred", ViewOverrideSceneReflectionsDeferred);
    const double tolerance = static_cast<double>(SceneVmTolerance);
    const auto& only = mean[ViewOverrideSceneLightingOnlyForward];
    check(SceneVoDifference(only[0], only[1]) <= tolerance,
          "scene VO lighting only draws both materials alike");
    bool detailAtLeastOnly = true;
    for (rocks::uint32 box = 0; box < ViewOverrideSceneBoxCount; ++box) {
        check(SceneVoDifference(mean[ViewOverrideSceneDetailForward][box],
                                mean[ViewOverrideSceneDetailDeferred][box]) <= tolerance,
              "scene VO detail lighting is the same on Forward+ and Deferred");
        for (rocks::uint32 channel = 0; channel < 3; ++channel) {
            detailAtLeastOnly =
                detailAtLeastOnly && mean[ViewOverrideSceneDetailForward][box][channel] >=
                                         only[box][channel] - tolerance;
        }
    }

    check(detailAtLeastOnly, "scene VO detail lighting adds specular over lighting only");
    const auto& lit = mean[ViewOverrideSceneLitForward];
    check(SceneVoDifference(lit[0], lit[1]) > tolerance, "scene VO lit view shows the materials");
    // Reflections는 직접광·확산이 없어 두 상자의 같은 발광(0.01)만 남는다(UE도 발광은 그대로다).
    const auto& reflectionsForward = mean[ViewOverrideSceneReflectionsForward];
    const auto& reflectionsDeferred = mean[ViewOverrideSceneReflectionsDeferred];
    check(SceneVoDifference(reflectionsForward[0], reflectionsForward[1]) <= tolerance &&
              SceneVoDifference(reflectionsForward[0], reflectionsDeferred[0]) <= tolerance &&
              SceneVoDifference(reflectionsForward[1], reflectionsDeferred[1]) <= tolerance,
          "scene VO reflections leave only the shared emissive on both paths");
    bool darker = true;
    for (rocks::uint32 box = 0; box < ViewOverrideSceneBoxCount; ++box) {
        darker =
            darker && SceneVoBrightest(reflectionsForward[box]) * SceneVoReflectionsDarkerRatio <
                          SceneVoBrightest(only[box]);
    }

    check(darker, "scene VO reflections drop direct light and diffuse (no reflection environment)");
}

namespace {

// 장면 VW 기대 값이다(42.5c절 RN6c).
// UE ApplySelectionIntensity 기본 세기 0.5^2.2다.
constexpr double SceneVwBaseIntensity = 0.21763764;
// sRGB 해독 상수(IEC 61966-2-1)다.
constexpr double SceneVwSrgbLinearLimit = 0.04045;
constexpr double SceneVwSrgbLinearSlope = 12.92;
constexpr double SceneVwSrgbOffset = 0.055;
constexpr double SceneVwSrgbScale = 1.055;
constexpr double SceneVwSrgbExponent = 2.4;
// 상자마다 최소 선 픽셀 수, 경계 넓이에 대한 선 픽셀 비율 상한(면을 채우면 넘는다), 경계 허용
// 픽셀, WPO 이동 최소 픽셀이다.
constexpr rocks::uint32 SceneVwMinWirePixels = 60;
constexpr double SceneVwMaxFillFraction = 0.6;
constexpr rocks::int32 SceneVwBoundsTolerance = 2;
constexpr rocks::int32 SceneVwMinWpoShift = 4;

bool SceneVwNear(const rocks::uint8* pixel, const rocks::int32 (&expected)[3]) noexcept {
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(static_cast<rocks::int32>(pixel[channel]) - expected[channel]) >
            SceneVmTolerance) {
            return false;
        }
    }

    return true;
}

} // namespace

rocks::int32 WireframeSceneExpectedByte(rocks::uint8 srgb) noexcept {
    const double encoded = static_cast<double>(srgb) / SceneVmByteMax;
    const double linear =
        encoded <= SceneVwSrgbLinearLimit
            ? encoded / SceneVwSrgbLinearSlope
            : pow((encoded + SceneVwSrgbOffset) / SceneVwSrgbScale, SceneVwSrgbExponent);
    return static_cast<rocks::int32>(
        floor(SceneVmByteMax * pow(linear * SceneVwBaseIntensity, 1.0 / SceneVmGamma) + 0.5));
}

void CheckWireframeScene(const WireframeSceneReadback& run, ViewModeSceneCheck check) noexcept {
    check(run.present, "scene VW has its readback");
    if (!run.present) {
        return;
    }

    const rocks::Array<rocks::uint8>& lit = run.images[WireframeSceneLitForward];
    const rocks::Array<rocks::uint8>& forward = run.images[WireframeSceneWireForward];
    const rocks::Array<rocks::uint8>& deferred = run.images[WireframeSceneWireDeferred];
    if (!run.wireframeFill) {
        printf(
            "    scene VW: the device has no wireframe fill; Wireframe views are drawn as Lit\n");
        check(forward.Size() == lit.Size() && memcmp(forward.Data(), lit.Data(), lit.Size()) == 0,
              "scene VW draws the Wireframe view as Lit without wireframe fill");
        return;
    }

    check(forward.Size() == deferred.Size() &&
              memcmp(forward.Data(), deferred.Data(), forward.Size()) == 0,
          "scene VW Forward+ and Deferred wireframe views are the same");
    const rocks::int32 background[3] = {0, 0, 0};
    rocks::uint32 counts[WireframeSceneBoxCount] = {};
    rocks::IntVec2 minimum[WireframeSceneBoxCount];
    rocks::IntVec2 maximum[WireframeSceneBoxCount];
    for (rocks::uint32 box = 0; box < WireframeSceneBoxCount; ++box) {
        minimum[box] = run.size;
        maximum[box] = rocks::IntVec2(-1, -1);
    }

    rocks::uint32 stray = 0;
    for (rocks::int32 y = 0; y < run.size.y; ++y) {
        for (rocks::int32 x = 0; x < run.size.x; ++x) {
            const rocks::uint8* pixel = SceneVmPixel(forward, run.size.x, x, y);
            if (SceneVwNear(pixel, background)) {
                continue;
            }

            bool matched = false;
            for (rocks::uint32 box = 0; !matched && box < WireframeSceneBoxCount; ++box) {
                if (!SceneVwNear(pixel, run.expectedColor[box])) {
                    continue;
                }

                matched = true;
                ++counts[box];
                minimum[box] = rocks::IntVec2(rocks::math::Min(minimum[box].x, x),
                                              rocks::math::Min(minimum[box].y, y));
                maximum[box] = rocks::IntVec2(rocks::math::Max(maximum[box].x, x),
                                              rocks::math::Max(maximum[box].y, y));
            }

            stray += matched ? 0u : 1u;
        }
    }

    for (rocks::uint32 box = 0; box < WireframeSceneBoxCount; ++box) {
        printf(
            "    scene VW wireframe box %u: %u pixels of (%d, %d, %d), bounds (%d, %d)-(%d, %d), "
            "expected (%d, %d)-(%d, %d)\n",
            box, counts[box], run.expectedColor[box][0], run.expectedColor[box][1],
            run.expectedColor[box][2], minimum[box].x, minimum[box].y, maximum[box].x,
            maximum[box].y, run.boundsMin[box].x, run.boundsMin[box].y, run.boundsMax[box].x,
            run.boundsMax[box].y);
    }

    printf("    scene VW wireframe: %u stray pixels, box 1 WPO shift %d pixels\n", stray,
           run.wpoShiftPixels);
    check(stray == 0, "scene VW draws only the background and the two wireframe colors");
    for (rocks::uint32 box = 0; box < WireframeSceneBoxCount; ++box) {
        check(counts[box] >= SceneVwMinWirePixels, "scene VW draws the wires of each box");
        const double area = static_cast<double>(maximum[box].x - minimum[box].x + 1) *
                            static_cast<double>(maximum[box].y - minimum[box].y + 1);
        check(static_cast<double>(counts[box]) < SceneVwMaxFillFraction * area,
              "scene VW draws edges, not filled faces");
        check(
            rocks::math::Abs(minimum[box].x - run.boundsMin[box].x) <= SceneVwBoundsTolerance &&
                rocks::math::Abs(minimum[box].y - run.boundsMin[box].y) <= SceneVwBoundsTolerance &&
                rocks::math::Abs(maximum[box].x - run.boundsMax[box].x) <= SceneVwBoundsTolerance &&
                rocks::math::Abs(maximum[box].y - run.boundsMax[box].y) <= SceneVwBoundsTolerance,
            "scene VW wires span the projected box (box 1 at its WPO position)");
    }

    check(run.wpoShiftPixels >= SceneVwMinWpoShift,
          "scene VW box 1 WPO moves its wires by several pixels");
}

namespace {

// stamp가 쓰는 GBuffer B·C byte다(UE DebugProbes.usf WriteOutMaterial: metallic·specular 0,
// roughness 1, DefaultLit 1 ÷ 255 / base color 1, AO 0 — C는 sRGB 형식이라 1 → 255).
constexpr rocks::uint8 SceneImStampB[4] = {0, 0, 255, 1};
constexpr rocks::uint8 SceneImStampC[4] = {255, 255, 255, 0};
constexpr rocks::uint8 SceneImStampD[4] = {0, 0, 0, 0};
// TAA view의 해상도 비(render 160 ÷ 출력 320)다.
constexpr float SceneImTemporalFraction = 0.5f;
// HDR 가시화 illuminance 계 테두리(가운데 ± (반변 − 1))다(VisualizeHdr.rsf).
constexpr rocks::int32 SceneImBorderOffset = 9;
constexpr rocks::uint8 SceneImWhite = 255;

// 두 GBuffer 행의 stamp 안·밖 대조다. 안 = expected, 밖 = 기준과 같다.
rocks::uint32 SceneImGBufferMismatches(const rocks::Array<rocks::uint8>& stamped,
                                       const rocks::Array<rocks::uint8>& base,
                                       const rocks::uint8 (&expected)[4], rocks::IntVec2 size,
                                       const rocks::render::IlluminanceMeterStamp& stamp,
                                       rocks::uint32& inside, const char* what) noexcept {
    rocks::uint32 mismatches = 0;
    inside = 0;
    for (rocks::int32 y = 0; y < size.y; ++y) {
        for (rocks::int32 x = 0; x < size.x; ++x) {
            const rocks::usize at = (static_cast<rocks::usize>(y) * size.x + x) * SceneVmPixelBytes;
            const bool covered = rocks::render::IlluminanceMeterStampCovers(stamp, x, y);
            inside += covered ? 1u : 0u;
            for (rocks::uint32 channel = 0; channel < SceneVmPixelBytes; ++channel) {
                const rocks::uint8 want = covered ? expected[channel] : base[at + channel];
                if (stamped[at + channel] != want) {
                    if (mismatches == 0) {
                        printf("    scene IM %s (%d, %d) channel %u: %u, expected %u (%s)\n", what,
                               x, y, channel, stamped[at + channel], want,
                               covered ? "stamp" : "baseline");
                    }

                    ++mismatches;
                }
            }
        }
    }

    return mismatches;
}

bool SceneImIsWhite(const rocks::Array<rocks::uint8>& image, rocks::int32 width, rocks::int32 x,
                    rocks::int32 y) noexcept {
    const rocks::uint8* pixel = SceneVmPixel(image, width, x, y);
    return pixel[0] == SceneImWhite && pixel[1] == SceneImWhite && pixel[2] == SceneImWhite;
}

} // namespace

void CheckIlluminanceMeterScene(const IlluminanceMeterSceneReadback& run,
                                ViewModeSceneCheck check) noexcept {
    char what[160];
    const char* const variant = run.prepass           ? "prepass, no GBuffer D"
                                : run.gbufferDPresent ? "no prepass, GBuffer D"
                                                      : "no prepass, no GBuffer D";
    (void)snprintf(what, sizeof(what), "scene IM (%s) has its readback", variant);
    check(run.present, what);
    if (!run.present) {
        return;
    }

    const rocks::render::IlluminanceMeterStamp stamp =
        rocks::render::ComputeIlluminanceMeterStamp(rocks::IntVec2(0, 0), run.size);
    rocks::uint32 inside = 0;
    const rocks::uint32 badB = SceneImGBufferMismatches(
        run.gbufferB[0], run.gbufferB[1], SceneImStampB, run.size, stamp, inside, "GBuffer B");
    const rocks::uint32 badC = SceneImGBufferMismatches(
        run.gbufferC[0], run.gbufferC[1], SceneImStampC, run.size, stamp, inside, "GBuffer C");
    const rocks::uint32 badD =
        run.gbufferDPresent
            ? SceneImGBufferMismatches(run.gbufferD[0], run.gbufferD[1], SceneImStampD, run.size,
                                       stamp, inside, "GBuffer D")
            : 0u;
    rocks::uint32 badA = 0;
    for (rocks::usize at = 0; at < run.gbufferA[0].Size(); ++at) {
        badA += run.gbufferA[0][at] != run.gbufferA[1][at] ? 1u : 0u;
    }

    // 기준 view의 계 자리는 상자 앞면이다(shading model byte ≠ 0, stamp 값과 다르다 — stamp가 실제
    // 기하를 덮어쓴다).
    rocks::uint32 geometry = 0;
    for (rocks::int32 y = 0; y < run.size.y; ++y) {
        for (rocks::int32 x = 0; x < run.size.x; ++x) {
            const rocks::uint8* base = SceneVmPixel(run.gbufferB[1], run.size.x, x, y);
            geometry += rocks::render::IlluminanceMeterStampCovers(stamp, x, y) && base[3] != 0 &&
                                memcmp(base, SceneImStampB, sizeof(SceneImStampB)) != 0
                            ? 1u
                            : 0u;
        }
    }

    printf("    scene IM (%s): %u baseline geometry pixels under the patch\n", variant, geometry);
    (void)snprintf(what, sizeof(what), "scene IM (%s) stamps over the box front face", variant);
    check(geometry == inside && inside > 0, what);

    printf("    scene IM (%s): %u stamped pixels, GBuffer mismatches A %u B %u C %u D %u\n",
           variant, inside, badA, badB, badC, badD);
    (void)snprintf(what, sizeof(what),
                   "scene IM (%s) stamps a white diffuse patch into the GBuffer and keeps the rest",
                   variant);
    check(inside > 0 && badB == 0 && badC == 0 && badD == 0 &&
              run.gbufferD[0].Size() == (run.gbufferDPresent ? run.gbufferB[0].Size() : 0u),
          what);
    (void)snprintf(what, sizeof(what), "scene IM (%s) keeps the scene normals under the patch",
                   variant);
    check(run.gbufferA[0].Size() == run.gbufferA[1].Size() && badA == 0, what);

    // HDR 가시화 계 가운데(VisualizeHdr.rsf — int(출력 크기 ÷ 2) − (0, 100))다.
    const rocks::int32 width = run.size.x;
    const rocks::int32 meterX = run.size.x / 2;
    const rocks::int32 meterY =
        run.size.y / 2 - static_cast<rocks::int32>(rocks::render::IlluminanceMeterOffsetY);
    const rocks::Array<rocks::uint8>& stamped = run.displays[IlluminanceMeterSceneStampDeferred];
    const rocks::Array<rocks::uint8>& forward = run.displays[IlluminanceMeterSceneHdrForward];
    const rocks::Array<rocks::uint8>& temporal = run.displays[IlluminanceMeterSceneTemporal];
    check(SceneImIsWhite(stamped, width, meterX - SceneImBorderOffset, meterY) &&
              SceneImIsWhite(stamped, width, meterX + SceneImBorderOffset, meterY),
          "scene IM deferred HDR visualization draws the illuminance meter border");
    check(!SceneImIsWhite(forward, width, meterX - SceneImBorderOffset, meterY) &&
              !SceneImIsWhite(forward, width, meterX + SceneImBorderOffset, meterY),
          "scene IM forward HDR visualization has no illuminance meter");
    check(SceneImIsWhite(temporal, width, meterX - SceneImBorderOffset, meterY) &&
              SceneImIsWhite(temporal, width, meterX + SceneImBorderOffset, meterY),
          "scene IM temporal upsampling view draws the illuminance meter border at output size");

    // TAA upsampling view: 계 자리 = 해상도 비 0.5(가운데 (80, 10), 반변 5)다.
    const rocks::IntVec2 temporalSize(IlluminanceMeterSceneTemporalWidth,
                                      IlluminanceMeterSceneTemporalHeight);
    const rocks::render::IlluminanceMeterStamp temporalStamp =
        rocks::render::ComputeIlluminanceMeterStamp(rocks::IntVec2(0, 0), temporalSize,
                                                    SceneImTemporalFraction);
    rocks::uint32 temporalInside = 0;
    rocks::uint32 temporalBad = 0;
    for (rocks::int32 y = 0; y < temporalSize.y; ++y) {
        for (rocks::int32 x = 0; x < temporalSize.x; ++x) {
            const rocks::uint8* pixel = SceneVmPixel(run.temporalGBufferB, temporalSize.x, x, y);
            const bool stampedPixel = memcmp(pixel, SceneImStampB, sizeof(SceneImStampB)) == 0;
            const bool covered = rocks::render::IlluminanceMeterStampCovers(temporalStamp, x, y);
            temporalInside += covered ? 1u : 0u;
            if (covered != stampedPixel) {
                if (temporalBad == 0) {
                    printf("    scene IM temporal GBuffer B (%d, %d): stamped %d, expected %d\n", x,
                           y, stampedPixel ? 1 : 0, covered ? 1 : 0);
                }

                ++temporalBad;
            }
        }
    }

    printf("    scene IM temporal view: %u stamped pixels, %u mismatches\n", temporalInside,
           temporalBad);
    check(temporalInside > 0 && temporalBad == 0,
          "scene IM temporal upsampling view stamps the patch scaled by the resolution fraction");
}

} // namespace sandbox
