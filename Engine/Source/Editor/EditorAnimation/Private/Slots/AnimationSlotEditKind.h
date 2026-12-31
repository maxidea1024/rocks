#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 슬롯 그룹에 하는 일이다(AnimationSlotEdit).
enum class AnimationSlotEditKind : uint8 {
    AddGroup,
    AddSlot,
    RenameSlot,
    RemoveSlot,
    RemoveGroup,
    MoveSlot,
};

} // namespace rocks::editor
