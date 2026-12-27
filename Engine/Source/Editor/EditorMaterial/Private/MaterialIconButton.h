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

// 줄 안에 놓는 테두리 없는 아이콘 단추를 만든다(UE SimpleButton). toolTip은 접근성 이름도 된다.
// 오류: 할당·부품 만들기 실패.
//
// 사용 예:
//   auto add = MakeMaterialIconButton(allocator, shaper, ui::icons::PlusCircle, Text(AddToolTip),
//                                     Delegate<void()>::CreateLambda([...]() noexcept { ... }));
Result<SharedPtr<ui::Button>> MakeMaterialIconButton(Allocator& allocator,
                                                     const SharedPtr<ui::TextShaper>& shaper,
                                                     ui::VectorImageKey icon, const Text& toolTip,
                                                     Delegate<void()>&& onClicked) noexcept;

} // namespace rocks::editor
