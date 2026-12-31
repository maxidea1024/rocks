#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// Transaction을 열 때의 바닥 하나다. 칸의 바닥 표의 한 줄이다.
struct FoliageBaseStart {
    // 표의 번호다.
    uint32 row = 0;
    // 바닥 컴포넌트다. 그때 없었으면 null이고, 그런 바닥의 식생은 옮기지도 지우지도 않는다.
    ObjectHandle component;
    // component를 가진 Actor다. 지워진 뒤에 누가 지웠는지 알아보는 데 쓴다.
    ObjectHandle owner;
    // 지형의 충돌 컴포넌트면 그 지형이고, 아니면 null이다. 지형은 컴포넌트를 다시 만들 때가 있어
    // 지워진 뒤에 어느 지형의 것이었는지 알아야 한다.
    Guid terrain{};
    // component의 월드 변환이다.
    Transform place;
};

} // namespace rocks
