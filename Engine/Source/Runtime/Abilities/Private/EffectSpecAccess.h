#pragma once

#include "EffectSpecState.h"

#include <Abilities/AbilityEffectSpec.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>

namespace rocks::detail {

// 이 모듈과 시험이 적용 값의 안쪽에 닿는 길이다.
struct EffectSpecAccess {
    static AbilityEffectSpec Make(SharedPtr<EffectSpecState>&& state,
                                  Allocator& allocator) noexcept {
        return AbilityEffectSpec(Move(state), allocator);
    }

    static const SharedPtr<EffectSpecState>& Shared(const AbilityEffectSpec& spec) noexcept {
        return spec.state_;
    }

    static EffectSpecState& State(AbilityEffectSpec& spec) noexcept {
        return *spec.state_;
    }

    static const EffectSpecState& State(const AbilityEffectSpec& spec) noexcept {
        return *spec.state_;
    }
};

} // namespace rocks::detail
