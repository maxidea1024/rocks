#pragma once

#include <Core/Result.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

// 표시 문구를 보통 양식(Regular·자간 0)의 fontSize 글꼴로 레이블에 묶는다(Docs/Design/UiToolkit
// 31장 부품 공용, Localization 9.2b절 — TextLabel::BindText). 언어가 바뀌면 레이블이 스스로 다시
// 푼다. 같은 shaper·크기로 다시 묶고 푼 글자가 같으면 셰이핑하지 않는다. UiFramework와
// ToolElements 부품이 함께 쓴다(Docs/Design/RocksStrata 5.4절). 오류는 BindText와 같다(빈 text·
// null shaper·잘못된 크기 InvalidArgument — Text::FromValue가 할당에 실패해 돌려준 빈 Text도
// InvalidArgument다, 셰이핑 실패면 레이블은 앞 묶음과 글자를 둔다).
//
// 사용 예:
//   auto label = MakePlainLabel(allocator, shaper, Loc("Browser.Browse", "Browse"), fontSize);
//   if (label) { (void)BindPlainLabel(*label.Value(), shaper, Text::FromValue(path), fontSize); }
ROCKS_UIFRAMEWORK_API Result<void> BindPlainLabel(TextLabel& label,
                                                  const SharedPtr<TextShaper>& shaper,
                                                  const Text& text, float fontSize) noexcept;
// 새 레이블을 만들어 묶는다. allocator는 레이블보다 오래 살아야 한다.
ROCKS_UIFRAMEWORK_API Result<SharedPtr<TextLabel>>
MakePlainLabel(Allocator& allocator, const SharedPtr<TextShaper>& shaper, const Text& text,
               float fontSize) noexcept;
// 빈 문구(Text::IsEmpty — 무효 Text와 빈 원문 Invariant)를 빈 글자 레이블로 보이게 하는 묶음
// 문구다: 비었으면 Text::FromValue(""), 아니면 text의 Clone이다. 빈 글자도 보여야 하는 레이블(지운
// 오류·빈 본문·빈 단추 글자)이 BindText에 넘긴다(무효 Text는 InvalidArgument라서). 할당에 실패하면
// 무효 Text라 묶을 때 InvalidArgument다.
//
// 사용 예:
//   auto label = MakePlainLabel(allocator, shaper, BlankIfEmpty(message), fontSize);
ROCKS_UIFRAMEWORK_API Text BlankIfEmpty(const Text& text) noexcept;
// 새 레이블을 만들어 style(글꼴·크기·자간)로 묶는다(메뉴 레이블 factory 등 양식을 받는 곳 —
// Localization 9.2b절 LZ2b3). MakePlainLabel은 보통 양식의 크기만 쓰는 꼴이다. 오류는 BindText와
// 같다. allocator는 레이블보다 오래 살아야 한다.
//
// 사용 예:
//   MenuLabelFactory::CreateLambda([&allocator, shaper](const Text& text, const FontStyle& font)
//       noexcept { return MakeStyledLabel(allocator, shaper, text, font); });
ROCKS_UIFRAMEWORK_API Result<SharedPtr<TextLabel>>
MakeStyledLabel(Allocator& allocator, const SharedPtr<TextShaper>& shaper, const Text& text,
                const FontStyle& style) noexcept;

} // namespace rocks::ui
