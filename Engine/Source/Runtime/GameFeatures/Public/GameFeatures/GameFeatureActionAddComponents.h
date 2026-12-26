#pragma once

#include <Core/Containers/Array.h>
#include <GameFeatures/GameFeatureAction.h>
#include <GameFeatures/GameFeatureComponentEntry.h>

namespace rocks {

// 기능이 켜진 동안 Actor에 컴포넌트를 붙이는 action이다(UE UGameFeatureAction_AddComponents —
// Docs/Design/ModularGameplay 5.6·6.8절). 이미 있는 Actor와 나중에 생기는 Actor에 모두 붙고, 기능을
// 끄면 떨어진다. 붙이는 규칙은 ActorExtensionSubsystem::AddComponentRequest와 같다.
//
// 사용 예(기능 데이터를 C++로 만들 때):
//   GameFeatureComponentEntry entry;
//   entry.actorClass = ClassRef<Actor>::Of<HeroPawn>();
//   entry.componentClass = ClassRef<Component>::Of<FishingRodComponent>();
//   entry.onServer = false;
//   if (auto added = action.components.TryPushBack(entry); !added) { return added; }
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Add Components")
class ROCKS_GAMEFEATURES_API GameFeatureActionAddComponents final : public GameFeatureAction {
    ROCKS_GENERATED_BODY()

public:
    explicit GameFeatureActionAddComponents(Allocator& allocator) noexcept : components(allocator) {
    }

    Result<UniquePtr<GameFeatureActionRun>>
    CreateRun(const GameFeatureActionInit& init) const noexcept override;

    // 빈 클래스, Actor 자신, 양쪽 모두 꺼진 항목, 같은 두 클래스에 다른 flags가 문제다.
    Result<void> Validate(ObjectRegistry& registry,
                          StringBuilderBase& problem) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Components") Array<GameFeatureComponentEntry> components;
};

} // namespace rocks
