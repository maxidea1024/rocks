#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 스켈레톤의 슬롯 하나와 그것이 속한 슬롯 그룹이다(Docs/Design/AnimationComposition 6.10절).
struct AnimationSlotGroupMember {
    Name slot;
    Name group;
};

} // namespace rocks
