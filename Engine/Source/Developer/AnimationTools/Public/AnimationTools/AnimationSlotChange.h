#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 슬롯 그룹을 고쳐서 없어지거나 그룹이 달라진 슬롯 하나다(AnimationSlotGroupDraft::Compare).
struct AnimationSlotChange {
    Name slot{};
    // 고치기 전의 그룹이다.
    Name from{};
    // 고친 뒤의 그룹이다. 슬롯이 없어졌으면 비어 있다.
    Name to{};
    bool isLost = false;
};

} // namespace rocks
