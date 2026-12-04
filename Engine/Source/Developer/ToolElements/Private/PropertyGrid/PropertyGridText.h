#pragma once

#include <Core/Text/String.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

class StackPanel;
class TextShaper;

// 격자 글자를 만든다(Regular·Bold — UE PropertyWindow.NormalFont·BoldFont 8). 누름은 행으로 넘긴다
// (HitTestInvisible). 셰이핑·할당 실패는 그 오류다.
Result<SharedPtr<TextLabel>> MakeGridLabel(Allocator& allocator, TextShaper& shaper,
                                           StringView text, Typeface typeface,
                                           ColorRef color) noexcept;

// label의 글자에서 낱말들(대소문자 무시)이 맞은 구간을 강조한다(35.4절 — Rocks 추가). 낱말이 없으면
// 강조를 지운다.
Result<void> HighlightWords(TextLabel& label, Allocator& allocator,
                            Span<const String> words) noexcept;

// target에 글자 툴팁을 단다(글자는 복사한다, 빈 글자는 툴팁을 뗀다). allocator·shaper는 target보다
// 오래 살아야 한다.
Result<void> SetGridToolTip(Element& target, Allocator& allocator,
                            const SharedPtr<TextShaper>& shaper, StringView text) noexcept;

// 쌓기의 칸을 모두 뗀다(행을 다시 묶을 때 — 뒤에서부터).
void ClearStack(StackPanel& stack) noexcept;

// text에 낱말이 들어 있는지다(대소문자 무시 — ASCII). 빈 낱말은 맞는다.
bool ContainsWord(StringView text, StringView word) noexcept;
// 여백·자리용 Frame의 투명 바탕이다(Frame 기본 brush는 흰 사각형이다).
Brush TransparentBrush() noexcept;

} // namespace rocks::ui
