#include "MaterialSceneVoxelRelight.h"

#include <stdio.h>

// 장면 VR(voxel 시간 분할 재조명 — Docs/Design/Renderer 36.6b절 BW5b) 대조다.
namespace sandbox {

namespace {

// 대조할 빛 받은 voxel 하한이다(바닥·상자 둘 — 장면 V보다 작다).
constexpr rocks::uint32 VoxelRelightSceneMinLitVoxels = 200;
// 전파로 밝아져야 하는 voxel 하한이다.
constexpr rocks::uint32 VoxelRelightSceneMinBounceVoxels = 100;

} // namespace

void CheckVoxelRelightScene(const char* label, const VoxelRelightSceneReadback& run,
                            VoxelRelightSceneCheck check) noexcept {
    check(run.present && run.pending.Size() == run.injected.Size() &&
              run.pending.Size() > VoxelRelightSceneMoveFrame,
          "scene VR frames read back");
    if (!run.present || run.pending.Size() <= VoxelRelightSceneMoveFrame ||
        run.pending.Size() != run.injected.Size()) {
        return;
    }

    const rocks::uint32 budget = run.settings.relightBudget;
    const rocks::uint32 moved = run.pending[VoxelRelightSceneMoveFrame];
    bool withinBudget = true;
    bool shrinking = true;
    for (rocks::usize frame = VoxelRelightSceneMoveFrame + 1; frame < run.pending.Size(); ++frame) {
        withinBudget = withinBudget && run.injected[frame] <= budget;
        shrinking = shrinking && run.pending[frame] < run.pending[frame - 1];
    }

    const bool bounces = run.settings.bounces > 1;
    printf("    %s scene VR: pending after the move %u (budget %u), drained at frame %u, "
           "injected per frame within budget %s, pending shrinks %s\n",
           label, moved, budget, run.drainedFrame, withinBudget ? "yes" : "NO",
           shrinking ? "yes" : "NO");
    check(bounces || moved > budget, "scene VR move queues more bricks than the relight budget");
    check(withinBudget && (bounces || shrinking),
          "scene VR relights at most the budget per frame and the queue shrinks");
    check(run.drainedFrame < VoxelRelightSceneMaxFrames, "scene VR relight queue drains");
    // 층(36.6c절 BW5c): 옮긴 상자의 층만 다시 voxel화한다. 동적 run은 정적 brick byte가 그대로다.
    rocks::uint32 staticChanged = 0;
    rocks::uint32 staticBricks = 0;
    const rocks::usize resolution = run.settings.brickPoolResolution;
    if (run.movable && run.firstAtlas.Size() == run.voxel.atlas.Size()) {
        for (const rocks::uint32 entry : run.voxel.pageTable) {
            const rocks::uint32 brick = rocks::render::VoxelStaticBrickOf(entry);
            if (brick == rocks::render::VoxelNoBrick) {
                continue;
            }

            ++staticBricks;
            const rocks::IntVec3 origin = rocks::render::VoxelBrickOrigin(run.settings, brick);
            for (rocks::uint32 index = 0; index < 4096; ++index) {
                const rocks::usize texel =
                    ((static_cast<rocks::usize>(origin.z + index / 256) * resolution +
                      (origin.y + (index / 16) % 16)) *
                         resolution +
                     (origin.x + index % 16)) *
                    4;
                staticChanged += run.firstAtlas[texel] != run.voxel.atlas[texel] ? 1u : 0u;
            }
        }
    }

    printf("    %s scene VR %s run: moved-frame updates %u (dynamic %u), static opacity texels "
           "changed %u\n",
           label, run.movable ? "dynamic" : "static", run.movedUpdates, run.movedDynamicUpdates,
           staticChanged);
    if (run.movable) {
        check(run.movedUpdates > 0 && run.movedDynamicUpdates == run.movedUpdates,
              "scene VR dynamic run re-voxelizes only the dynamic layer");
        check(run.firstAtlas.Size() == run.voxel.atlas.Size() && staticBricks > 0 &&
                  staticChanged == 0,
              "scene VR dynamic box move keeps the static bricks");
    } else {
        check(run.movedUpdates > 0 && run.movedDynamicUpdates == 0,
              "scene VR static run re-voxelizes only the static layer");
    }

    if (run.drainedFrame < VoxelRelightSceneMaxFrames) {
        CheckVoxelRelightRadiance(label, run.settings, run.voxel, VoxelRelightSceneMinLitVoxels,
                                  check);
        if (bounces) {
            CheckVoxelBounce(label, run.settings, run.voxel, VoxelRelightSceneMinBounceVoxels,
                             check);
        }
    }
}

} // namespace sandbox
