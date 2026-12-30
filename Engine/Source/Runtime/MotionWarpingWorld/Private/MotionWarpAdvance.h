#pragma once

#include <Animation/RootMotionMode.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSourceList.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::detail {

// 메시가 내놓은 움직임 하나를 고치는 데 드는 것의 사본이다. 게임의 처리기가 재생이나 메시를 바꿔도
// 남는다.
struct MotionWarpAdvance {
    explicit MotionWarpAdvance(Allocator& allocator) noexcept : sources(allocator) {
    }

    void Clear() noexcept {
        sources.Clear();
        shared.Reset();
        replacing = {};
    }

    ObjectHandle mesh;
    SharedPtr<const SkinnedMeshShared> shared;
    RootMotionMode mode = RootMotionMode::None;
    uint64 serial = 0;
    AnimationCompositionRootMotionSourceList sources;
    // RootMotionMode::Everything에서 전체 움직임을 대신할 재생이다. 없으면 null이다.
    AnimationCompositionHandle replacing;
};

} // namespace rocks::detail
