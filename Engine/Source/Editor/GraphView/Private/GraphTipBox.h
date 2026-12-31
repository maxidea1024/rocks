#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 캔버스 위에 뜨는 안내 상자의 부품이다: 연결 피드백과 왼쪽 위의 알림. 모양은 툴팁과 같다(활성
// 테마의 "ToolTip"). 누름은 받지 않는다.
//
// 사용 예:
//   auto line = MakeGraphTipLine(allocator, shaper, warningBrush, text,
//   ui::ToolTipTextSize(*this)); auto box = MakeGraphTipBox(allocator, line.Value());

// 아이콘 16과 글이 있는 한 줄이다. 오류: 화면 부품의 오류.
Result<SharedPtr<ui::Element>> MakeGraphTipLine(Allocator& allocator,
                                                const SharedPtr<ui::TextShaper>& shaper,
                                                const ui::StyleBrush& icon, const Text& text,
                                                float textSize) noexcept;

// content를 담은 상자다. 오류: 화면 부품의 오류.
Result<SharedPtr<ui::Element>> MakeGraphTipBox(Allocator& allocator,
                                               const SharedPtr<ui::Element>& content) noexcept;

} // namespace rocks::editor
