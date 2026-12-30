#pragma once

#include <Core/Result.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/TextOverflow.h>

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
// 말줄임 표지("…")를 본문과 같은 셰이퍼·글꼴로 만든다(TextLabel::SetEllipsisMarker에 넘긴다
// — UE도 같은 글꼴로 표지를 셰이핑한다). 표지는 Invariant("…")에 묶인 트리 밖 레이블이라, 표지를
// 쓰는 레이블이 측정 때 다시 풀어 글꼴 언어가 바뀌면 새 글리프로 다시 셰이핑한다(Docs/Design/
// Localization 9.3절 LZ3f4). 표지 자신은 그리지 않는다(쓰는 레이블이 글리프를 빌려 그린다). 여러
// 레이블이 공유해도 된다. 오류: null shaper·잘못된 크기 InvalidArgument, 셰이핑 오류, 한 줄·폭 있는
// "…"가 아니면 InvalidArgument다. 글꼴을 아직 읽는 중이면 준비 중인 표지를 준다(오류가 아니다).
// font의 외곽선은 쓰지 않는다. allocator는 표지보다 오래 살아야 한다. fontSize만 받는 쪽은 호스트
// 기본 글꼴의 Regular다(도구 화면).
//
// 사용 예:
//   auto marker = MakeEllipsisMarker(allocator, shaper, style.font);
//   if (marker) { label->SetEllipsisMarker(marker.Value()); }
ROCKS_UIFRAMEWORK_API Result<SharedPtr<TextLabel>>
MakeEllipsisMarker(Allocator& allocator, const SharedPtr<TextShaper>& shaper,
                   const FontStyle& font) noexcept;
ROCKS_UIFRAMEWORK_API Result<SharedPtr<TextLabel>>
MakeEllipsisMarker(Allocator& allocator, const SharedPtr<TextShaper>& shaper,
                   float fontSize) noexcept;
// 레이블이 자리보다 길면 "…"로 줄이고 넘친 글자를 자르게 한다(표지·넘침 정책·자르기를 한 번에
// 건다). 줄인 동안에는 전체 글이 툴팁으로 보인다(TextLabel::SetFullTextToolTip). 콤보의 고른 값,
// 목록 칸처럼 폭이 정해진 자리의 레이블에 쓴다. 오류: MakeEllipsisMarker·SetFullTextToolTip의
// 오류다.
//
// 사용 예:
//   auto label = MakePlainLabel(allocator, shaper, name, fontSize);
//   if (label) { (void)EnableEllipsis(*label.Value(), allocator, shaper, fontSize); }
ROCKS_UIFRAMEWORK_API Result<void>
EnableEllipsis(TextLabel& label, Allocator& allocator, const SharedPtr<TextShaper>& shaper,
               const FontStyle& font, TextOverflow overflow = TextOverflow::End) noexcept;
ROCKS_UIFRAMEWORK_API Result<void>
EnableEllipsis(TextLabel& label, Allocator& allocator, const SharedPtr<TextShaper>& shaper,
               float fontSize, TextOverflow overflow = TextOverflow::End) noexcept;

} // namespace rocks::ui
