#pragma once

#include "AnimationGraphPoseWatchState.h"

#include <AnimationGraph/Trace/AnimationPoseCaptureKey.h>
#include <AnimationRuntime/CurveSet.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 지켜보는 노드 하나의 자세를 캐릭터에서 옮겨 적은 것이다(Docs/Design/AnimationGraph 28.3절).
// state가 Captured일 때만 나머지에 뜻이 있다.
struct AnimationGraphWatchedPose {
    explicit AnimationGraphWatchedPose(Allocator& allocator) noexcept
        : bones(allocator), component(allocator), curves(allocator) {
    }

    Guid node{};
    AnimationGraphPoseWatchState state = AnimationGraphPoseWatchState::Waiting;
    // 자세를 남긴 노드와 평가다(AnimationCapturedPose).
    AnimationPoseCaptureKey key{};
    uint64 evaluation = 0;
    // 자세를 낸 메시다. 같은 에셋이라도 다시 읽었으면 세대가 다르다.
    AssetId mesh{};
    uint64 meshGeneration = 0;
    // 계산한 본의 번호(오름차순)와, 본마다 component 공간의 자리다. component는 메시의 본 수만큼
    // 있고 bones의 칸만 뜻이 있다.
    Array<uint16> bones;
    Array<Transform3f> component;
    // 노드가 낸 커브다. 이름은 문서의 pool에 있다.
    CurveSet curves;
};

} // namespace rocks::editor
