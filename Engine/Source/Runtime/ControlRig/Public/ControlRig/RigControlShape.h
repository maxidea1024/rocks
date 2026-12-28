#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>

namespace rocks {

// 편집기가 컨트롤을 그리는 모양이다. 값과 자세에는 들지 않는다. 그리지 않는 게임에서도 노드가 읽고
// 바꿀 수 있다.
struct RigControlShape {
    bool isVisible = true;
    Color color = Color::Red();
    // 모양 에셋 안의 이름이다. 비어 있으면 기본 모양이다.
    Name name;
    // 컨트롤 기준의 변환이다.
    Transform3d transform;
};

} // namespace rocks
