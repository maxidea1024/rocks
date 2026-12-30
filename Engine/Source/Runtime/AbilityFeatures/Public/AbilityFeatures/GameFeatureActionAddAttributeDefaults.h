#pragma once

#include <Abilities/AttributeSetEntry.h>
#include <Core/Containers/Array.h>
#include <GameFeatures/GameFeatureAction.h>

namespace rocks {

// 기능이 켜진 동안 새로 붙는 수치 묶음의 처음 값을 바꾸는 action이다(UE
// UGameFeatureAction_AddAttributeDefaults — Docs/Design/Abilities 11.2.2절). 파생 클래스의 묶음도
// 받는다. 이미 붙은 묶음은 켤 때도 끌 때도 바뀌지 않는다. 값을 고르는 순서는
// AbilityWorldSubsystem::AddAttributeDefaults와 같다.
//
// 사용 예(기능 데이터를 C++로 만들 때):
//   AttributeSetEntry entry(allocator);
//   entry.set = ClassRef<AttributeSet>::Of<EnemyVitals>();
//   if (auto set = entry.initial.TryPushBack({.attribute = maxHealth, .value = 200.0f}); !set) {
//       return set;
//   }
//   if (auto added = action.defaults.TryPushBack(Move(entry)); !added) { return added; }
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Add Attribute Defaults")
class ROCKS_ABILITYFEATURES_API GameFeatureActionAddAttributeDefaults final
    : public GameFeatureAction {
    ROCKS_GENERATED_BODY()

public:
    explicit GameFeatureActionAddAttributeDefaults(Allocator& allocator) noexcept
        : defaults(allocator) {
    }

    Result<UniquePtr<GameFeatureActionRun>>
    CreateRun(const GameFeatureActionInit& init) const noexcept override;

    // CheckAttributeDefaults와 같다.
    Result<void> Validate(ObjectRegistry& registry,
                          StringBuilderBase& problem) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Abilities") Array<AttributeSetEntry> defaults;
};

} // namespace rocks
