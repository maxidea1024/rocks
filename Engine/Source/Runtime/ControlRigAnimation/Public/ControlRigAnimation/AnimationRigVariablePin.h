#pragma once

#include <ControlRigAnimation/AnimationRigVariableType.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// Control Rig 노드가 핀으로 받을 변수 하나다(AnimationControlRigProperties —
// Docs/Design/ControlRig 11.7절).
//
// 핀의 키는 변수의 이름에서 나온다: Variable.Speed. Transform이면 Variable.Aim.Translation,
// Variable.Aim.Rotation, Variable.Aim.Scale이다.
ROCKS_STRUCT()
struct AnimationRigVariablePin {
    ROCKS_GENERATED_BODY()

    // rig의 변수 이름이다. 비었거나 앞의 줄과 겹치면 컴파일 오류다.
    ROCKS_PROPERTY(Edit, Category = "Variable") Name name;
    // rig의 변수와 같아야 한다. 다르면 연결할 때 경고하고 핀을 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Variable")
    AnimationRigVariableType type = AnimationRigVariableType::Float;
    // 참이면 값이 바뀔 때마다 rig를 다시 만든다. 손가락의 수처럼 만들기 이벤트가 읽는 변수에 켠다.
    // 매 프레임 바뀌는 값에 켜면 매 프레임 만든다.
    ROCKS_PROPERTY(Edit, Category = "Variable", DisplayName = "Rebuilds Rig")
    bool rebuildsRig = false;
};

} // namespace rocks
