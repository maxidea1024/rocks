#include "ActiveEffectList.h"
#include "EffectDependencyState.h"

#include <Abilities/EffectDependency.h>
#include <Core/Move.h>

namespace rocks {

EffectDependency::EffectDependency(Allocator& allocator) noexcept : allocator_(&allocator) {
}

EffectDependency::~EffectDependency() {
    if (state_) {
        state_->watches.Clear();
    }
}

void EffectDependency::Notify() noexcept {
    // 알림을 받은 쪽이 이 객체를 없앨 수 있다.
    const SharedPtr<detail::EffectDependencyState> state = state_;
    if (state) {
        state->watches.Notify([](uint64) noexcept { return true; }, {});
    }
}

Result<AbilityWatchHandle> EffectDependency::Watch(detail::ActiveEffectList& effects,
                                                   uint64 effect) noexcept {
    using Watched = Result<AbilityWatchHandle>;
    using State = detail::EffectDependencyState;
    if (!state_) {
        auto made = SharedPtr<State>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return Watched::Failure(made.Error());
        }

        state_ = Move(made.Value());
    }

    auto function = Function<void(const State::Change&)>::TryCreate(
        *allocator_,
        [&effects, effect](const State::Change&) noexcept { effects.OnDependencyChanged(effect); });
    return function ? state_->watches.Add(effect, Move(function.Value()))
                    : Watched::Failure(function.Error());
}

} // namespace rocks
