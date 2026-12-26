#include "AnimationDebuggerCategories.h"

#include "AnimationDebuggerCategory.h"

namespace rocks::animation_debug {

namespace {

// 시간과 가중을 눈으로 따라갈 만한 간격이다. 노드가 많은 그래프를 매 프레임 글로 쓰지 않는다.
constexpr uint32 AnimationCollectInterval = 100;

} // namespace

Span<const GameplayDebuggerCategoryType> AnimationDebuggerCategories() noexcept {
    static const GameplayDebuggerCategoryType types[] = {[]() noexcept {
        auto type = MakeGameplayDebuggerCategoryType<AnimationDebuggerCategory>("Animation");
        type.enabledByDefault = false;
        type.intervalMilliseconds = AnimationCollectInterval;
        type.keys = AnimationDebuggerCategory::Keys();
        return type;
    }()};
    return Span<const GameplayDebuggerCategoryType>(types);
}

} // namespace rocks::animation_debug
