#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 목표의 이름과 그 목표가 놓인 본이다.
struct IkGoalBone {
    Name goal;
    uint32 bone = 0;
};

} // namespace rocks
