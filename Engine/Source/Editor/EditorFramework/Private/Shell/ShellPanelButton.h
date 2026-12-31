#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Button;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 패널의 자리를 바꾸는 작은 단추를 만든다(서랍의 Dock in Layout, 옆 칸의 단추). 그림만 보이고
// 이름은 툴팁 첫 줄과 접근 이름이다. 초점은 받지 않는다. 오류: 할당과 양식의 오류.
Result<SharedPtr<ui::Button>> MakeShellPanelButton(Allocator& allocator,
                                                   const SharedPtr<ui::TextShaper>& shaper,
                                                   ui::VectorImageKey icon, const Text& name,
                                                   const Text& description,
                                                   Delegate<void()>&& onClicked) noexcept;

} // namespace rocks::editor
