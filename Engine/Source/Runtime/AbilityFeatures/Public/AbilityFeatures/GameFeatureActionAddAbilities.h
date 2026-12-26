#pragma once

#include <AbilityFeatures/GameFeatureAbilityEntry.h>
#include <Core/Containers/Array.h>
#include <GameFeatures/GameFeatureAction.h>

namespace rocks {

// 기능이 켜진 동안 Actor에 AbilityKit을 주는 action이다(Lyra UGameFeatureAction_AddAbilities —
// Docs/Design/Abilities 11.2.2절). 이미 있는 Actor와 나중에 생기는 Actor가 모두 받고, 기능을 끄면
// 받은 것만 잃는다. 능력 컴포넌트는 FindAbilitySystem으로 찾는다. 아직 없으면 Actor가
// ExtensionActorReady를 보낼 때 다시 찾는다. 게임 규칙을 정하는 World에서만 준다.
//
// 사용 예(기능 데이터를 C++로 만들 때):
//   GameFeatureAbilityEntry entry(allocator);
//   entry.actorClass = ClassRef<Actor>::Of<HeroPawn>();
//   if (auto kit = entry.kits.TryEmplaceBack(allocator); !kit) { return kit.Error(); }
//   if (auto named = entry.kits.Last().TryAssign(snowballKit, ""); !named) { return named; }
//   if (auto added = action.abilities.TryPushBack(Move(entry)); !added) { return added; }
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Add Abilities")
class ROCKS_ABILITYFEATURES_API GameFeatureActionAddAbilities final : public GameFeatureAction {
    ROCKS_GENERATED_BODY()

public:
    explicit GameFeatureActionAddAbilities(Allocator& allocator) noexcept : abilities(allocator) {
    }

    Result<UniquePtr<GameFeatureActionRun>>
    CreateRun(const GameFeatureActionInit& init) const noexcept override;

    // 빈 클래스, Actor 자신, AbilityKit이 없는 항목, 빈 참조, 에셋 안의 객체를 가리키는 참조, 한
    // 항목에 두 번 적은 AbilityKit이 문제다.
    Result<void> Validate(ObjectRegistry& registry,
                          StringBuilderBase& problem) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Abilities") Array<GameFeatureAbilityEntry> abilities;
};

} // namespace rocks
