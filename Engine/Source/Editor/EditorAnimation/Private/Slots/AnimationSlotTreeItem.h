#pragma once

#include <AnimationTools/AnimationSlotGroupDraft.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

// 슬롯 나무의 줄 하나가 가리키는 그룹이나 슬롯이다. 자리는 나무를 마지막으로 채운 초안의 것이다.
// 이름을 함께 들어, 그 사이 초안이 바뀌어도 이름으로 다시 찾을 수 있다.
struct AnimationSlotTreeItem {
    bool isGroup = false;
    // 그룹이면 slot은 쓰지 않는다.
    AnimationSlotGroupDraft::Place place{};
    Name name{};
    // 그룹의 이름이다. 그룹이면 name과 같다.
    Name group{};
};

} // namespace rocks::editor
