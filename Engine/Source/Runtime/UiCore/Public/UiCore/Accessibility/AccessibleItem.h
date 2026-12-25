#pragma once

#include <UiCore/Accessibility/AccessibleActions.h>
#include <UiCore/Accessibility/AccessibleRole.h>
#include <UiCore/Accessibility/AccessibleState.h>

namespace rocks::ui {

// 묶음이 자식 항목에 덧붙이는 것이다(Element::DescribeAccessibleChild). 자식이 스스로 답한 값으로
// 채워져 오고, 묶음은 아는 것만 고친다.
struct AccessibleItem {
    AccessibleRole role = AccessibleRole::Group;
    AccessibleState state{};
    // 묶음이 대신 하는 동작이다(PerformAccessibleChildAction). 자식 자신의 동작은 들어 있지 않다.
    AccessibleActions actions{};
};

} // namespace rocks::ui
