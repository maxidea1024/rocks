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

} // namespace sandbox
