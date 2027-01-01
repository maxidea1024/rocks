#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <WorldText/TextRenderFontState.h>

namespace rocks::editor {

class InspectorClassLayouts;
class InspectorLayoutBuilder;

// 월드 글자 배치의 등록 주인이다.
inline constexpr StringView TextRenderLayoutOwner = "EditorFont";

// 글꼴 칸 아래에 보일 글이다. 그릴 수 있거나 아직 모르면 비어 있다.
Text TextRenderFontWarning(TextRenderFontState state) noexcept;

// TextRenderComponent의 Details에서 그릴 수 없는 글꼴을 고르면 글꼴 칸 아래에 까닭을
// 보인다(Docs/Design/Font 18.9절). 글꼴은 나중에 읽히므로, 읽은 결과로 글이 달라지면 보기를 다시
// 짓는다. 여럿을 골랐으면 OnDemand가 하나라도 있을 때 그 글이 먼저다. 오류: 할당 실패, 배치
// 기록의 한계.
Result<void> LayoutTextRender(InspectorLayoutBuilder& layout) noexcept;

// 배치를 TextRenderLayoutOwner 이름으로 올린다. 오류는 InspectorClassLayouts::Register와 같다. 내릴
// 때는 UnregisterOwner(TextRenderLayoutOwner)다.
Result<void> RegisterTextRenderLayout(InspectorClassLayouts& layouts) noexcept;

} // namespace rocks::editor
