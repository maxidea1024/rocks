#pragma once

#include <Base/Types.h>

namespace rocks {

// 리타깃 pose를 저절로 맞추는 방식이다(Docs/Design/PoseRetarget 7.4절 — UE
// ERetargetAutoAlignMethod).
enum class RetargetAlignMethod : uint8 {
    // 사슬이 본에서 앞으로 가는 방향이다(UE ChainToChain).
    Direction,
    // 본의, 부모에서 본 회전이다(UE LocalRotationAxes).
    LocalAxes,
    // 본의 component 회전이다(UE GlobalRotationAxes).
    GlobalAxes,
    // 본에서, 본에 묶인 정점들의 무게중심으로 가는 방향이다(UE MeshToMesh).
    Mesh,
};

} // namespace rocks
