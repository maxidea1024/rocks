#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Button;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 메시 Details의 테두리 없는 아이콘 단추다(UE HoverHintOnly·SimpleButton — 아이콘만). name은 접근성
// 이름이고 toolTip은 툴팁이다. onClicked는 눌릴 때마다 부른다. 오류: 할당·글 셰이핑 실패.
//
// 사용 예:
//   auto add = MakeMeshIconButton(allocator, ui.shaper, ui::icons::PlusCircle, Text(AddText),
//                                 Text(AddToolTipText), Delegate<void()>::CreateLambda(...));
Result<SharedPtr<ui::Button>> MakeMeshIconButton(Allocator& allocator,
                                                 const SharedPtr<ui::TextShaper>& shaper,
                                                 ui::VectorImageKey icon, const Text& name,
                                                 const Text& toolTip,
                                                 Delegate<void()>&& onClicked) noexcept;

} // namespace rocks::editor
