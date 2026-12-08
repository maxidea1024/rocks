#pragma once

#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextShaper;

// target에 글자 툴팁을 단다(Docs/Design/UiToolkit 9.1절 UW4t — UE SToolTip 글자 툴팁, 4.4절 공용
// 도우미). 문구(Text)를 쥐고, 툴팁을 열 때 shaper로 DefaultToolTipStyle 글꼴 크기의 레이블에 묶어
// ToolTip에 담는다 — 그 창의 언어로 풀린다(Localization 9.2b절). 접근성 설명도 같은 문구다. 빈
// 문구(Text::IsEmpty — 빈 Text나 Text::FromValue(""))는 툴팁을 뗀다(번역 대상·Format·숫자 이력은
// 단다).
// allocator는 target보다 오래 살아야 하고 shaper는 공유로 붙잡는다. shaper가 없으면
// InvalidArgument, 할당 실패는 OutOfMemory다.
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

} // namespace rocks::ui
