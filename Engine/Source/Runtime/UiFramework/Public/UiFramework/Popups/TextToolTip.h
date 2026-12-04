#pragma once

#include <Core/Text/StringView.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextShaper;

// target에 글자 툴팁을 단다(Docs/Design/UiToolkit 9.1절 UW4t — UE SToolTip 글자 툴팁, 4.4절 공용
// 도우미). 글자는 복사해 쥐고, 툴팁을 열 때 shaper로 DefaultToolTipStyle 글꼴 크기의 레이블을
// 만들어 ToolTip에 담는다. 접근성 설명도 같은 글자다. 빈 글자는 툴팁을 뗀다. allocator는 target보다
// 오래 살아야 하고 shaper는 공유로 붙잡는다. shaper가 없으면 InvalidArgument, 할당 실패는
// OutOfMemory다.
//
// 사용 예:
//   if (auto set = SetTextToolTip(*closeButton, allocator, shaper, "Close Tab"); !set) {
//       return set;
//   }
ROCKS_UIFRAMEWORK_API Result<void> SetTextToolTip(Element& target, Allocator& allocator,
                                                  const SharedPtr<TextShaper>& shaper,
                                                  StringView text) noexcept;

} // namespace rocks::ui
