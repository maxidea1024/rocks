#include "SmartObjectDebuggerCategories.h"

#include "SmartObjectDebuggerCategory.h"

namespace rocks::detail {

namespace {

// 모든 객체를 보고, 켜면 입구마다 trace를 하므로 매 프레임 하지 않는다.
constexpr uint32 SmartObjectCollectMilliseconds = 200;

} // namespace

Span<const GameplayDebuggerCategoryType> SmartObjectDebuggerCategories() noexcept {
    static const GameplayDebuggerCategoryType types[] = {[]() noexcept {
        auto type = MakeGameplayDebuggerCategoryType<SmartObjectDebuggerCategory>("SmartObject");
        type.enabledByDefault = false;
        type.needsTarget = false;
        type.intervalMilliseconds = SmartObjectCollectMilliseconds;
        type.keys = SmartObjectDebuggerCategory::Keys();
        return type;
    }()};
    return Span<const GameplayDebuggerCategoryType>(types);
}

} // namespace rocks::detail
