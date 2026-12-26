#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class ShellExtensions;

// windows의 어느 창에서든 Ctrl+Alt+Shift+K로 고른 문구를 그 창의 그림과 함께 extensions의 받을
// 쪽(TextPickerExtension)에 넘긴다(Docs/Design/Localization 7.10절 "LZ18c 구현 규칙"·"LZ18d 구현
// 규칙"). 받을 쪽이 없으면 찍지 않는다. 찍지 못하면 Warning을 남기고 그림 없이 넘긴다. 인자는 모두
// 창 집합이 넘기기를 그칠 때까지 산다. UI 스레드에서만 쓴다.
void ConnectTextPicker(Allocator& allocator, ui::UiWindowSet& windows,
                       const ShellExtensions& extensions) noexcept;

} // namespace rocks::editor
