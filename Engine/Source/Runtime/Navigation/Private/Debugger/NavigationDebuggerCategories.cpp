#include "NavigationDebuggerCategories.h"

#include "NavMeshDebuggerCategory.h"

namespace rocks::navigation {

namespace {

// navmesh는 자주 바뀌지 않고 도형이 많다. 키를 누르거나 대상이 바뀌면 바로 모은다.
constexpr uint32 NavMeshCollectInterval = 1000;

} // namespace

Span<const GameplayDebuggerCategoryType> NavigationDebuggerCategories() noexcept {
    static const GameplayDebuggerCategoryType types[] = {[]() noexcept {
        auto type = MakeGameplayDebuggerCategoryType<NavMeshDebuggerCategory>("Navmesh");
        type.slot = 0;
        type.enabledByDefault = false;
        type.needsTarget = false;
        type.intervalMilliseconds = NavMeshCollectInterval;
        type.keys = NavMeshDebuggerCategory::Keys();
        return type;
    }()};
    return Span<const GameplayDebuggerCategoryType>(types);
}

} // namespace rocks::navigation
