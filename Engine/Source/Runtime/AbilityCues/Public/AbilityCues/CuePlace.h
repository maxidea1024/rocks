#pragma once

#include <Core/Math/Transform.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 연출 항목을 놓을 자리다(Docs/Design/Abilities 8.4절). CuePlacement와 신호에서 정해진 값이다.
struct CuePlace {
    // 월드 자리(cm)다. 붙일 때도 이 자리에서 시작한다.
    Transform transform{};
    // 따라갈 SceneComponent다. null이면 놓은 자리에 둔다.
    ObjectHandle parent{};
    // parent의 소켓이다. 비면 parent 자신이다. 내는 동안만 유효하다.
    StringView socket{};
    // 붙인 뒤에도 회전과 크기를 transform의 값으로 둔다. 그대로 SceneComponent::SetAbsolute에
    // 넘긴다.
    bool keepsRotation = false;
    bool keepsScale = false;
};

} // namespace rocks
