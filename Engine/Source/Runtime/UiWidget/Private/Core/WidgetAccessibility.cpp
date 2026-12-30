#include <UiWidget/Core/Widget.h>

namespace rocks::ui {

// 이름·요약은 Text 그대로 요소에 넘긴다 — 요소가 질의 때 붙은 창의 언어로 푼다(Docs/Design/
// Localization 9.2c절 LZ2c4, 무효 Text는 없음).
Result<void> Widget::ApplyAccessibility(Element& element, const Text& name, const Text& summary,
                                        AccessibleBehavior behavior,
                                        AccessibleBehavior summaryBehavior,
                                        bool allowChildren) noexcept {
    return element.SetAccessibility(name, summary, behavior, summaryBehavior, allowChildren);
}

const Text& Widget::GetAccessibleText() const noexcept {
    return accessibleText_;
}

const Text& Widget::GetAccessibleSummaryText() const noexcept {
    return accessibleSummaryText_;
}

Result<void> Widget::SetAccessibleText(const Text& name, const Text& summary) noexcept {
    Text n = name.Clone();

    Text s = summary.Clone();

    if (auto live = CachedElement()) {
        auto set = ApplyAccessibility(*live, name, summary, AccessibleBehavior::Custom,
                                      AccessibleBehavior::Custom, childrenAccessible_);
        if (!set) {
            return set;
        }
    }

    accessibleText_ = Move(n);
    accessibleSummaryText_ = Move(s);
    accessibleBehavior_ = WidgetAccessibleBehavior::Custom;
    accessibleSummaryBehavior_ = accessibleBehavior_;
    return Result<void>::Success();
}

Result<void> Widget::SetAccessibleBehavior(AccessibleBehavior name, AccessibleBehavior summary,
                                           bool allowChildren) noexcept {
    if (name > AccessibleBehavior::Excluded || summary > AccessibleBehavior::Excluded) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto set = ApplyAccessibility(*live, accessibleText_, accessibleSummaryText_, name, summary,
                                      allowChildren);
        if (!set) {
            return set;
        }
    }

    accessibleBehavior_ = ToWidgetAccessibleBehavior(name);
    accessibleSummaryBehavior_ = ToWidgetAccessibleBehavior(summary);
    childrenAccessible_ = allowChildren;
    return Result<void>::Success();
}
} // namespace rocks::ui
