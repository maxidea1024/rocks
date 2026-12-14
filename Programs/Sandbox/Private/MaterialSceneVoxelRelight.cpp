#include "MaterialSceneVoxelRelight.h"

#include <stdio.h>

// 장면 VR(voxel 시간 분할 재조명 — Docs/Design/Renderer 36.6b절 BW5b) 대조다.
namespace sandbox {

namespace {

// 대조할 빛 받은 voxel 하한이다(바닥·상자 둘 — 장면 V보다 작다).
constexpr rocks::uint32 VoxelRelightSceneMinLitVoxels = 200;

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

    printf("    %s scene VR: pending after the move %u (budget %u), drained at frame %u, "
           "injected per frame within budget %s, pending shrinks %s\n",
           label, moved, budget, run.drainedFrame, withinBudget ? "yes" : "NO",
           shrinking ? "yes" : "NO");
    check(moved > budget, "scene VR move queues more bricks than the relight budget");
    check(withinBudget && shrinking,
          "scene VR relights at most the budget per frame and the queue shrinks");
    check(run.drainedFrame < VoxelRelightSceneMaxFrames, "scene VR relight queue drains");
    if (run.drainedFrame < VoxelRelightSceneMaxFrames) {
        CheckVoxelRelightRadiance(label, run.settings, run.voxel, VoxelRelightSceneMinLitVoxels,
                                  check);
    }
}

} // namespace sandbox
