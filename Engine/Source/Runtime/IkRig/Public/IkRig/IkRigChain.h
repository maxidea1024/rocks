#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이어진 본의 묶음 하나다. 예: 왼팔 = 위팔에서 손까지(UE FBoneChain). 포즈 리타깃이 사슬끼리
// 짝지어 움직임을 옮긴다(Docs/Design/PoseRetarget 2.3절).
ROCKS_STRUCT()
struct IkRigChain {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Chain") Name name;
    ROCKS_PROPERTY(Edit, Category = "Chain") Name startBone;
    // startBone이거나 그 자손이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name endBone;
    // 끝 본을 끄는 rig의 목표다. 없으면 비운다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name goal;
};

} // namespace rocks
