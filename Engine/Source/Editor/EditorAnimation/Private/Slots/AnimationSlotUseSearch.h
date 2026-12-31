#pragma once

#include "AnimationSlotUses.h"

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationSlotGroupDraft;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// skeleton의 슬롯 그룹을 before에서 after로 고치면 영향을 받는 에셋을
// 찾는다(Docs/Design/AnimationComposition 13.17.5절). UI 스레드 전용이다.
//
// 닫힌 에셋은 열지 않고 색인의 태그를 읽는다. 열린 에셋은 저장하지 않은 값을 읽고, 저장하지 않은
// 변경이 있으면 저장된 태그도 읽는다. 레벨과 prefab은 저장된 것만 본다. 게임 코드에 적은 이름은
// 찾지 못한다. 읽지 못한 열린 에셋은 Warning을 남기고 uncheckedAssets에 넣는다. out은 먼저 비운다.
//
// 오류: 색인이 없음 NotReady, 에셋이 아닌 skeleton, 할당 실패. 실패하면 out은 쓰지 않는다.
//
// 사용 예:
//   AnimationSlotUses uses(allocator);
//   if (auto found = FindAnimationSlotUses(packages, skeleton, draft, next, uses); !found) { ... }
//   if (!uses.users.IsEmpty()) { /* 막고 목록을 보인다 */ }
Result<void> FindAnimationSlotUses(EditorPackageSet& packages, ObjectHandle skeleton,
                                   const AnimationSlotGroupDraft& before,
                                   const AnimationSlotGroupDraft& after,
                                   AnimationSlotUses& out) noexcept;

} // namespace rocks::editor
