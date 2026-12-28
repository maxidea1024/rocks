#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendPreview;

// set에 블렌드 편집기의 명령을 정의한다(Docs/Design/AnimationBlend 10.11.5절): 미리 보기의 재생과
// "Apply to Asset". 오류: 명령 정의의 오류.
Result<void> DefineAnimationBlendCommands(ui::CommandSet& set, Allocator& allocator) noexcept;

// 창 하나의 명령 목록이다. 창 전체가 듣는다. 목록은 창보다 오래 살 수 있어 preview를 약하게 잡고,
// set은 함께 쥔다.
//
// 사용 예:
//   auto list = MakeAnimationBlendCommandList(allocator, set, *editor.bindings, preview);
//
// 오류: set이나 preview가 null InvalidArgument, 셋에 없는 명령 NotFound, 할당 실패.
Result<SharedPtr<ui::CommandList>>
MakeAnimationBlendCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                              const ui::BindingManager& bindings,
                              const SharedPtr<AnimationBlendPreview>& preview) noexcept;

} // namespace rocks::editor
