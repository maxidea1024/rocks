#include "AbilitiesDebuggerCategories.h"

#include "AbilitiesDebuggerCategory.h"

namespace rocks::detail {

Span<const GameplayDebuggerCategoryType> AbilitiesDebuggerCategories() noexcept {
    static const GameplayDebuggerCategoryType types[] = {[]() noexcept {
        auto type = MakeGameplayDebuggerCategoryType<AbilitiesDebuggerCategory>("Abilities");
        type.enabledByDefault = false;
        type.keys = AbilitiesDebuggerCategory::Keys();
        return type;
    }()};
    return Span<const GameplayDebuggerCategoryType>(types);
}

} // namespace rocks::detail
