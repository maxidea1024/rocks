#pragma once

#include <Base/Types.h>
#include <Core/TypeKey.h>

namespace rocks {

class ControlRigDebugRecorder;
struct ControlRigData;

// Control Rig 노드가 디버그 표시에 보이는 상태다(Docs/Design/ControlRig 11.9절, AnimationGraph
// 22.6절). 부르는 동안만 유효하다.
struct ControlRigDebugView {
    // 실행할 수 없는 rig면 nullptr이다.
    const ControlRigData* rig = nullptr;
    // 마지막 평가가 그린 것이다. animation.control_rig.draw가 꺼져 있으면 비어 있다.
    const ControlRigDebugRecorder* recorder = nullptr;
    // 마지막 평가에서 입력을 그대로 낸 까닭이다(영어). 결과를 냈으면 nullptr이다.
    const char* restReason = nullptr;
    // 마지막 평가의 결과다. 쉬었으면 0이다.
    uint32 failureCount = 0;
    uint32 changedBoneCount = 0;
};

} // namespace rocks

// 시험은 다른 DLL에서 이 상태를 찾는다(EngineModular).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ControlRigDebugView, ROCKS_CONTROLRIGANIMATION_API)
