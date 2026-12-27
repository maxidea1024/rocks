#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 컴포지션이 쓰는데 대상 뼈대에 없는 애니메이션 슬롯이다(Docs/Design/PoseRetarget 6.4절).
struct RetargetSlot {
    Name slot;
    // 원본 뼈대에서 slot이 속한 그룹이다(AnimationSlotGroup::name).
    Name group;
};

} // namespace rocks
