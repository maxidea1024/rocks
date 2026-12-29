#include "MaterialSceneViewportTarget.h"

#include <Base/Compiler.h>
#include <stdio.h>
#include <string.h>

// 장면 Z(view 출력 대상 — Docs/Design/Renderer 41.6a절 RS14a) 대조다.
namespace sandbox {

namespace {

constexpr rocks::uint32 SceneZPixelBytes = 4;
// 지우기 색 빨강의 RGBA8 sRGB byte다.
constexpr rocks::uint8 SceneZRedBytes[SceneZPixelBytes] = {255, 0, 0, 255};

const rocks::uint8* SceneZPixel(const rocks::Array<rocks::uint8>& image, rocks::int32 width,
                                rocks::int32 x, rocks::int32 y) noexcept {
    return image.Data() + (static_cast<rocks::usize>(y) * width + x) * SceneZPixelBytes;
}

// target의 [x0, x1) 열이 reference(폭 referenceWidth, 열 offset referenceX)와 byte가 같은 수다.
rocks::uint32 SceneZMismatches(const rocks::Array<rocks::uint8>& target, rocks::int32 width,
                               rocks::int32 height, rocks::int32 x0, rocks::int32 x1,
                               const rocks::Array<rocks::uint8>& reference,
                               rocks::int32 referenceWidth, rocks::int32 referenceX) noexcept {
    rocks::uint32 mismatches = 0;
    for (rocks::int32 y = 0; y < height; ++y) {
        for (rocks::int32 x = x0; x < x1; ++x) {
            if (memcmp(SceneZPixel(target, width, x, y),
                       SceneZPixel(reference, referenceWidth, x - x0 + referenceX, y),
                       SceneZPixelBytes) != 0) {
                ++mismatches;
            }
        }
    }

    return mismatches;
}

} // namespace

void CheckViewportTargetScene(const ViewportTargetReadback& run,
                              ViewportTargetCheck check) noexcept {
    check(run.present, "scene Z outputs read back");
    if (!run.present) {
        return;
    }

    const rocks::int32 width = run.size.x;
    const rocks::int32 height = run.size.y;
    const rocks::uint32 fullMismatches =
        SceneZMismatches(run.targetA, width, height, 0, width, run.referenceFull, width, 0);
    const rocks::uint32 leftMismatches =
        SceneZMismatches(run.targetB, width, height, 0, ViewportTargetHalf, run.referenceLeft,
                         ViewportTargetHalf, 0);
    const rocks::uint32 rightMismatches =
        SceneZMismatches(run.targetB, width, height, ViewportTargetHalf, width, run.referenceRight,
                         width, ViewportTargetHalf);
    rocks::uint32 outsideNotClear = 0;
    rocks::uint32 insideClear = 0;
    const rocks::int32 centerMax = ViewportTargetCenterMin + ViewportTargetHalf;
    for (rocks::int32 y = 0; y < height; ++y) {
        for (rocks::int32 x = 0; x < width; ++x) {
            const bool inside = x >= ViewportTargetCenterMin && x < centerMax &&
                                y >= ViewportTargetCenterMin && y < centerMax;
            const bool red = memcmp(SceneZPixel(run.targetC, width, x, y), SceneZRedBytes,
                                    SceneZPixelBytes) == 0;
            outsideNotClear += !inside && !red ? 1u : 0u;
            insideClear += inside && red ? 1u : 0u;
        }
    }

    const rocks::uint32 selfReadMismatches =
        SceneZMismatches(run.targetD, width, height, 0, width, run.referenceFull, width, 0);
    const rocks::uint32 otherReadMismatches =
        SceneZMismatches(run.targetE, width, height, 0, width, run.referenceFull, width, 0);
    printf("    scene Z: full mismatches %u, split left %u right %u, clear outside missing %u, "
           "inside red %u, self-read sprite %u, other sprite %u\n",
           fullMismatches, leftMismatches, rightMismatches, outsideNotClear, insideClear,
           selfReadMismatches, otherReadMismatches);
    check(fullMismatches == 0, "scene Z target A equals the reference display color");
    check(leftMismatches == 0 && rightMismatches == 0,
          "scene Z split target B halves equal the reference half views");
    check(outsideNotClear == 0 && insideClear == 0,
          "scene Z target C is cleared outside the view rectangle and drawn inside");
    check(selfReadMismatches == 0,
          "scene Z target D keeps its view and skips the sprite that reads target D");
    check(!ROCKS_DEBUG_DRAWING || otherReadMismatches > 0,
          "scene Z target E shows the sprite that reads target A");
}

} // namespace sandbox
