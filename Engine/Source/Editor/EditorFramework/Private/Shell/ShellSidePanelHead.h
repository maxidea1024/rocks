#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Element;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

// 옆 칸 맨 위의 머리 줄을 만든다(Docs/Design/RocksStrata 20.13절 5): 왼쪽에 그림, 가운데에 이름,
// 오른쪽 끝에 buttons다. 이름은 줄 전체의 가운데이고 단추를 덮지 않는다. icon이 비면 그림이 없다.
// 오류: 할당과 양식의 오류.
Result<SharedPtr<ui::Element>>
MakeShellSidePanelHead(Allocator& allocator, ui::VectorImageKey icon,
                       const SharedPtr<ui::TextLabel>& name,
                       const SharedPtr<ui::Element>& buttons) noexcept;

} // namespace rocks::editor
