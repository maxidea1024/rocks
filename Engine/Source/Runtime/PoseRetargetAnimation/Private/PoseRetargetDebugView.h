#pragma once

#include <Core/TypeKey.h>

namespace rocks {

class RetargetRunner;
struct RetargetTemplate;

// Pose Retarget 노드가 디버그 표시에 보이는 상태다(Docs/Design/PoseRetarget 5.3절,
// AnimationGraph 22.6절). 부르는 동안만 유효하다.
struct PoseRetargetDebugView {
    // 마지막 평가가 쓰려던 에셋이다. 평가한 적이 없으면 nullptr일 수 있다.
    const RetargetTemplate* retarget = nullptr;
    const RetargetRunner* runner = nullptr;
    // 마지막 평가에서 옮기지 않은 까닭이다(영어). 옮겼으면 nullptr이고, 그때만 runner의 pose가 지금
    // 것이다.
    const char* restReason = nullptr;
};

} // namespace rocks

// 시험은 다른 DLL에서 이 상태를 찾는다(EngineModular).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PoseRetargetDebugView, ROCKS_POSERETARGETANIMATION_API)
