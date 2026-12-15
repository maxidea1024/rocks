#include "MaterialSceneViewModes.h"

#include <Core/Math/MathUtility.h>

#include <math.h>
#include <stdio.h>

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

} // namespace sandbox
