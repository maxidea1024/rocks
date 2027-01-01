#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Button;
class Element;

} // namespace rocks::ui

namespace rocks::editor {

struct InspectorRowUi;

// 파일 이름과 작은 단추가 있는 값 칸이다(FontFace의 Source File, Bake Settings의 Font File). 긴
// 이름은 끝을 줄인다. toolTip은 줄여 보일 때도 그대로이므로 전체 경로를 준다. 단추는 이름 오른쪽에
// 차례로 선다. 오류: 글자 만들기와 할당의 실패.
//
// 사용 예:
//   const SharedPtr<ui::Button> buttons[] = {browse.Value()};
//   return MakeFontFileCell(allocator, ui, Text::FromValue(name), Text::FromValue(path), buttons);
Result<SharedPtr<ui::Element>> MakeFontFileCell(Allocator& allocator, const InspectorRowUi& ui,
                                                const Text& name, const Text& toolTip,
                                                Span<const SharedPtr<ui::Button>> buttons) noexcept;

} // namespace rocks::editor
