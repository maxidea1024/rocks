#include "SmartObjectDebuggerCategories.h"

#include "SmartObjectDebuggerCategory.h"

namespace rocks::detail {

Span<const GameplayDebuggerCategoryType> SmartObjectDebuggerCategories() noexcept {
    static const GameplayDebuggerCategoryType types[] = {[]() noexcept {
        auto type = MakeGameplayDebuggerCategoryType<SmartObjectDebuggerCategory>("SmartObject");
        type.enabledByDefault = false;
        type.needsTarget = false;
        type.keys = SmartObjectDebuggerCategory::Keys();
        return type;
    }()};
    return Span<const GameplayDebuggerCategoryType>(types);
}

} // namespace rocks::detail
