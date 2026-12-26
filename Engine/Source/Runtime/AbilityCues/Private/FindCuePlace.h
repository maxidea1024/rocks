#pragma once

#include <AbilityCues/CuePlace.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct CuePlacementTemplate;

namespace detail {

struct QueuedAbilityCue;

struct FoundCuePlace {
    // 비었으면 낼 자리가 없다.
    Optional<CuePlace> place{};
    // placement가 고른 소켓이 필요한데 대상에 없다.
    bool missesSocket = false;
};

// cue를 placement대로 놓을 자리를 찾는다(Docs/Design/Abilities 8.4절).
FoundCuePlace FindCuePlace(World& world, const QueuedAbilityCue& cue,
                           const CuePlacementTemplate& placement) noexcept;

// 연출이 붙을 컴포넌트의 지금 자리다. attachComponent가 없으면 target의 뿌리다. 없으면 비었다.
Optional<Transform> FindCueTargetPlace(World& world, ObjectHandle attachComponent,
                                       ObjectHandle target) noexcept;

} // namespace detail
} // namespace rocks
