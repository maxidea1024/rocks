#pragma once

#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

class StackPanel;
class TextShaper;
class UiHostServices;

// 격자 글자를 만든다(Regular·Bold — UE PropertyWindow.NormalFont·BoldFont 8). 글자는 text에
// 묶인다(창 언어를 따른다 — 고정 문구는 Loc, 행 이름·값 같은 모델 글자는 FromValue — Docs/Design/
// Localization 9.2c절 LZ2c3c2). 누름은 행으로 넘긴다(HitTestInvisible). 무효 Text(원본이 비워 둔
// 이름 — 기본 생성 Text)는 빈 글자로 묶는다(Docs/Design/Localization 6.2절 "LZ5a3 구현 규칙").
// 셰이핑·할당 실패는 그 오류다.
Result<SharedPtr<TextLabel>> MakeGridLabel(Allocator& allocator,
                                           const SharedPtr<TextShaper>& shaper, const Text& text,
                                           Typeface typeface, ColorRef color) noexcept;

// label의 글자에서 낱말들(대소문자 무시)이 맞은 구간을 강조한다(35.4절 — Rocks 추가). 낱말이 없으면
// 강조를 지운다.
Result<void> HighlightWords(TextLabel& label, Allocator& allocator,
                            Span<const String> words) noexcept;

// 행 이름 label에 검색 강조를 건다. 묶인 이름이면 host의 문맥으로 먼저 푼다(같은 글자면 셰이핑하지
// 않는다 — label 자신의 문맥 훅도 같은 글자라 다시 셰이핑하지 않아 강조가 남는다). host가 null이면
// 강조만 건다(붙은 뒤 행의 ApplyTextContext가 다시 부른다). 오류는 풀기·셰이핑·할당 실패다.
Result<void> HighlightNameLabel(TextLabel& label, const UiHostServices* host, Allocator& allocator,
                                Span<const String> words) noexcept;

// 쌓기의 칸을 모두 뗀다(행을 다시 묶을 때 — 뒤에서부터).
void ClearStack(StackPanel& stack) noexcept;

// text에 낱말이 들어 있는지다(대소문자 무시 — ASCII). 빈 낱말은 맞는다.
bool ContainsWord(StringView text, StringView word) noexcept;

// text를 owner가 붙은 호스트의 언어 문맥으로 푼 글자다(행 label과 같은 글자 — 검색·"Copy Display
// Name", Docs/Design/Localization 6.2절 "LZ5a3 구현 규칙"). 트리에 붙기 전에는 원문 언어로
// 푼다(label도 붙기 전에는 원문으로 잠정 셰이핑된다). 빈 Text·무효 Text는 빈 글자다. 오류: 해석
// 실패(한도 초과)·할당 실패.
Result<ResolvedText> ResolveGridText(const Element& owner, const Text& text) noexcept;

// 여백·자리용 Frame의 투명 바탕이다(Frame 기본 brush는 흰 사각형이다).
Brush TransparentBrush() noexcept;

} // namespace rocks::ui
