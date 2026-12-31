#pragma once

#include <AnimationGraph/Trace/AnimationPoseCaptureKey.h>
#include <AnimationGraph/Trace/AnimationPoseCaptureState.h>
#include <AnimationRuntime/CurveSet.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>

namespace rocks {

// 도는 그래프의 노드 하나가 마지막 평가에서 낸 자세다(Docs/Design/AnimationGraph 28.2절).
// AnimationGraphInstance::DebugCapturePoses로 부탁하고 DebugCapturedPose로 읽는다.
struct AnimationCapturedPose {
    explicit AnimationCapturedPose(Allocator& allocator) noexcept
        : bones(allocator), component(allocator), curves(allocator) {
    }

    AnimationPoseCaptureKey key;
    AnimationPoseCaptureState state = AnimationPoseCaptureState::Waiting;
    // 아래의 넷은 state가 Captured일 때만 뜻이 있다.
    // 남긴 평가의 번호다. 평가마다 커진다. 부탁이 모두 끝나거나 그래프를 다시 시작하면 처음부터
    // 센다.
    uint64 evaluation = 0;
    // 계산한 본의 번호다(메시의 본). 오름차순이고 부모가 모두 들어 있다.
    Array<uint16> bones;
    // 본마다 component 공간의 자리다. 메시의 본 수만큼 있고 bones의 칸만 뜻이 있다. 가산 노드면
    // 메시의 기준 자세에 더한 것이다.
    Array<Transform3f> component;
    // 노드가 낸 커브다. 가산 노드면 차이값 그대로다. 이름은 그래프의 이름 pool에 있다.
    CurveSet curves;
};

} // namespace rocks
