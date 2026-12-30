#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class AbilityEffectSpec;
class AbilityTargetData;
class World;

namespace detail {

// AbilitySystemComponent::ApplyEffectToTargets와 같다. 쓰는 쪽의 컴포넌트가 없어도 된다.
Result<uint32> ApplySpecToTargets(World& world, const AbilityTargetData& data,
                                  const AbilityEffectSpec& spec) noexcept;

} // namespace detail
} // namespace rocks
