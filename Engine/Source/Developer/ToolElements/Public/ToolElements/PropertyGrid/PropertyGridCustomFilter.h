#pragma once

#include <Core/Delegate.h>
#include <Localization/Text.h>

namespace rocks::ui {

// 디테일 격자의 보기 메뉴에 더하는 거르기 하나다(Docs/Design/UiToolkit 35.4절 — UE
// IDetailsView::SetCustomFilterLabel·SetCustomFilterDelegate). 거르는 일은 준 쪽이 한다: 격자는
// 항목을 보이고, 켜져 있으면 설정 단추에 배지를 단다. 격자가 함께 쥐므로 두 delegate는 준 쪽이
// 먼저 사라져도 안전하게 약하게 잡는다.
//
// 사용 예:
//   auto filter = SharedPtr<PropertyGridCustomFilter>::TryMake(allocator, PropertyGridCustomFilter{
//       .label = Text(ShowOnlyOverriddenText),
//       .isActive = Delegate<bool()>::CreateLambda([weak]() noexcept { ... }),
//       .toggle = Delegate<void()>::CreateLambda([weak]() noexcept { ... })});
struct PropertyGridCustomFilter {
    Text label{};
    Delegate<bool()> isActive{};
    Delegate<void()> toggle{};
};

} // namespace rocks::ui
