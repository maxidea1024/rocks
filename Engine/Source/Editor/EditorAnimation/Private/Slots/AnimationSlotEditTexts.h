#pragma once

#include "AnimationSlotEdit.h"
#include "AnimationSlotUses.h"

#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Localization/Text.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

// 슬롯을 고치기 전과 고치지 못했을 때 보일 글이다(Docs/Design/AnimationComposition 13.17.7절).
namespace rocks::editor {

// 고칠 수 없는 까닭이다(AnimationSlotEdits::Check와 Edit의 오류).
Text AnimationSlotEditProblem(ErrorCode error) noexcept;

// 막힌 편집을 알리는 제목이다. 없앨 슬롯을 쓰는 에셋이 있을 때만 쓴다.
Text AnimationSlotBlockedText(EditorPackageSet& packages, const AnimationSlotEdit& edit) noexcept;

// 하기 전에 물을 글이다. uses는 edit를 확인한 결과다. 묻지 않아도 되면 빈 Text다.
Text AnimationSlotEditQuestion(EditorPackageSet& packages, const AnimationSlotEdit& edit,
                               const AnimationSlotUses& uses, Allocator& allocator) noexcept;

// 두 번 확인한 결과가 같은지다. 에셋의 순서는 보지 않는다. 물음에 답하는 동안 달라졌으면 다시
// 물어야 한다.
bool AreSameAnimationSlotUses(const AnimationSlotUses& left,
                              const AnimationSlotUses& right) noexcept;

} // namespace rocks::editor
