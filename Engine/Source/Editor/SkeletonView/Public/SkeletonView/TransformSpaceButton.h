#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <ToolElements/Inputs/TransformRow.h>

namespace rocks::ui {

class Button;
class Frame;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 변환 행의 값을 부모에서 볼지 메시 공간에서 볼지 바꾸는 단추다(UE SAdvancedTransformInputBox의
// 공간 단추). 본의 세부 창이 행의 이름 옆에 둔다.
struct TransformSpaceButton {
    SharedPtr<ui::Button> button{};
    // 지금 공간의 아이콘이다. ShowTransformSpace가 바꾼다.
    SharedPtr<ui::Frame> icon{};
};

// row의 단추를 만든다. onClicked는 단추가 사는 동안 불린다. 오류: shaper가 없거나 row가 잘못됨
// InvalidArgument, 할당 실패, 요소의 오류.
//
// 사용 예(이름 칸):
//   auto made = MakeTransformSpaceButton(allocator, shaper, row, isWorld, Move(toggle));
//   if (!made) { return made.Error(); }
//   (void)line->TryAddSlot(made.Value().button, {.alignment = ui::StackAlignment::Center});
//   icon_ = WeakPtr<ui::Frame>(made.Value().icon);
ROCKS_SKELETONVIEW_API Result<TransformSpaceButton>
MakeTransformSpaceButton(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                         ui::TransformRow row, bool isWorld, Delegate<void()>&& onClicked) noexcept;

// icon을 지금 공간의 것으로 바꾼다. 오류: 아이콘 브러시의 오류.
ROCKS_SKELETONVIEW_API Result<void> ShowTransformSpace(ui::Frame& icon, bool isWorld) noexcept;

// onClicked 안에서 묻는다: Shift, Ctrl, Alt 가운데 하나를 누른 채 눌러 세 행을 함께 바꾸는지다.
ROCKS_SKELETONVIEW_API bool IsWholeTransformClick(const ui::Button& button) noexcept;

} // namespace rocks::editor
