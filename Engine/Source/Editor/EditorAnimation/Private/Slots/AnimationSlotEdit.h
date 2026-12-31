#pragma once

#include "AnimationSlotEditKind.h"

#include <AnimationTools/AnimationSlotGroupDraft.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

// 슬롯 그룹에 할 일 하나다. 물음이나 이름 칸이 열린 동안 스켈레톤이 바뀌어도 같은 일을 다시 해 볼
// 수 있게 값으로 든다. 이름과 자리를 함께 들고, 자리에 그 이름이 없으면 이름으로 찾는다.
//
// 사용 예:
//   const AnimationSlotEdit edit{.kind = AnimationSlotEditKind::RenameSlot,
//                                .place = {group, slot}, .item = oldName, .name = newName};
//   if (auto applied = edit.Apply(draft); !applied) { ... }
struct AnimationSlotEdit {
    AnimationSlotEditKind kind = AnimationSlotEditKind::AddGroup;
    // 고치거나 지우거나 옮길 것의 자리다. 그룹이면 slot은 쓰지 않는다.
    AnimationSlotGroupDraft::Place place{};
    // 그 자리에 있던 이름이다. AddGroup과 AddSlot은 쓰지 않는다.
    Name item{};
    // 새 이름이다. AddGroup, AddSlot, RenameSlot만 쓴다.
    Name name{};
    // 슬롯을 더하거나 옮길 그룹의 자리와 이름이다. AddSlot과 MoveSlot만 쓴다.
    uint32 targetPlace = 0;
    Name target{};

    // draft에 한다. 오류: 고칠 것이나 대상 그룹이 없어짐 NotFound, 초안의 오류. 실패하면 draft는
    // 그대로다.
    Result<void> Apply(AnimationSlotGroupDraft& draft) const noexcept;
};

} // namespace rocks::editor
