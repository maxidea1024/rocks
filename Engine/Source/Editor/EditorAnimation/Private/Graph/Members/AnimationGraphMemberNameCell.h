#pragma once

#include "AnimationGraphMembersModel.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendCells;
class AnimationGraphMembersView;

// 이름을 보일 멤버다. 둘 가운데 하나만 적는다.
struct AnimationMemberNameTarget {
    // 파라미터의 키다.
    uint64 key = NoAnimationGraphMemberKey;
    // 입력 pose의 노드다. 목록이 다시 읽어 키가 달라져도 따라간다.
    Guid node{};
};

// Details에서 멤버(파라미터, 입력 pose)의 이름을 보이고 고치는 칸이다(Docs/Design/AnimationGraph
// 24.8.3절). 규칙과 물음은 Members 탭의 이름 칸과 같다. 받지 않는 이름이면 치는 동안 까닭을 보이고,
// 확정해도 이름은 그대로다. 고칠 수 없으면 읽기 전용이다. Esc는 멤버의 지금 이름으로 되돌린다.
// 이름이 밖에서 바뀌면 cells의 Refresh가 맞춘다. 고친 글은 덮지 않고, 고치지 않은 글은 초점이
// 있어도 맞춘다. 고치지 않고 초점을 잃으면 아무것도 확정하지 않는다.
//
// 사용 예(행의 makeValue):
//   return MakeAnimationMemberNameCell(allocator, rowUi, cells, members, {.key = key});
Result<SharedPtr<ui::Element>>
MakeAnimationMemberNameCell(Allocator& allocator, const InspectorRowUi& ui,
                            AnimationBlendCells& cells,
                            const SharedPtr<AnimationGraphMembersView>& members,
                            const AnimationMemberNameTarget& target) noexcept;

} // namespace rocks::editor
