#pragma once

#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextShaper;

// context가 붙은 활성 앱 스타일 "ToolTip"의 글자 크기다(붙지 않았거나 없으면 DefaultToolTipStyle —
// Docs/Design/UiToolkit 42.7절 UWS2b). 툴팁 레이블을 만드는 부품이 쓴다.
ROCKS_UIFRAMEWORK_API float ToolTipTextSize(const Element& context) noexcept;

// target에 글자 툴팁을 단다(Docs/Design/UiToolkit 9.1절 UW4t — UE SToolTip 글자 툴팁, 4.4절 공용
// 도우미). 문구(Text)를 쥐고, 툴팁을 열 때 shaper로 target의 활성 "ToolTip" 글꼴
// 크기(ToolTipTextSize) 레이블에 묶어 ToolTip에 담는다 — 그 창의 언어로
// 풀린다(Localization 9.2b절). 접근성 설명도 같은 문구다. 빈 문구(Text::IsEmpty — 빈 Text나
// Text::FromValue(""))는 툴팁을 뗀다(번역 대상·Format·숫자 이력은 단다). allocator는 target보다
// 오래 살아야 하고 shaper는 공유로 붙잡는다. shaper가 없으면 InvalidArgument, 할당 실패는
// OutOfMemory다.
//
// 사용 예:
//   if (auto set = SetTextToolTip(*closeButton, allocator, shaper,
//                                 Loc("Dock.CloseTab", "Close Tab"));
//       !set) {
//       return set;
//   }
ROCKS_UIFRAMEWORK_API Result<void> SetTextToolTip(Element& target, Allocator& allocator,
                                                  const SharedPtr<TextShaper>& shaper,
                                                  const Text& text) noexcept;

// 글자 툴팁의 내용을 만든다(SetTextToolTip이 여는 것과 같은 모양). 열 때의 상태에 따라 글이
// 달라지는 툴팁이 자기 factory 안에서 부른다. owner는 툴팁을 가진 요소로, 활성 "ToolTip" 글꼴
// 크기를 정한다. 오류: shaper가 없으면 InvalidArgument, 할당 실패는 OutOfMemory다.
//
// 사용 예(이름이 잘렸을 때만 전체 이름을 보인다):
//   element.SetToolTipFactory(Element::ToolTipFactory::CreateLambda([...]() noexcept {
//       return label->IsTruncated() ? MakeTextToolTip(*label, allocator, shaper, name)
//                                   : Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
//   }));
ROCKS_UIFRAMEWORK_API Result<SharedPtr<Element>>
MakeTextToolTip(const Element& owner, Allocator& allocator, const SharedPtr<TextShaper>& shaper,
                const Text& text) noexcept;

} // namespace rocks::ui
