#pragma once

#include "ActorKitGiver.h"

#include <AbilityFeatures/GameFeatureAbilityEntry.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <GameFeatures/GameFeatureActionRun.h>

namespace rocks::detail {

// GameFeatureActionAddAbilities의 실행 객체다(Docs/Design/Abilities 11.2.2절). World마다 항목
// 하나에 ActorKitGiver 하나를 둔다.
class AddAbilitiesRun final : public GameFeatureActionRun {
public:
    explicit AddAbilitiesRun(Allocator& allocator) noexcept
        : allocator_(allocator), feature_(allocator), entries_(allocator), givers_(allocator) {
    }

    Result<void> Prepare(StringView feature, Span<const GameFeatureAbilityEntry> entries) noexcept;

    Result<void> OnWorldAdded(GameFeatureInstance& instance, World& world) noexcept override;
    void OnWorldRemoved(GameFeatureInstance& instance, World& world) noexcept override;
    void OnActorsRegenerated(GameFeatureInstance& instance, World& world) noexcept override;

private:
    // world에서 준 것을 항목의 역순으로 거둔다.
    void CloseIn(World& world) noexcept;

    Allocator& allocator_;
    String feature_;
    Array<GameFeatureAbilityEntry> entries_;
    Array<SharedPtr<ActorKitGiver>> givers_;
};

} // namespace rocks::detail
