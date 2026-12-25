#pragma once

#include "../../GameFeatures/Tests/GameFeatureGameScene.h"
#include "../../GameFeatures/Tests/GameFeatureLogCapture.h"
#include "../../ModularGameplay/Tests/ActorExtensionTestSupport.h"

#include <Abilities/AbilityKit.h>
#include <Abilities/AbilityKitHandle.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AttributeKey.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Object/SoftObjectRef.h>

// 능력을 주는 게임 기능의 시험 장면이다(Docs/Design/Abilities 11.2.2절). AbilityKit은 쿠킹한
// 에셋에서 읽고, 게임은 진짜 Engine으로 띄운다.
namespace rocks::ability_feature_test {

using game_feature_test::GameFeatureLogs;
using State = GameFeatureState;
using namespace test::actor_extension;

// AbilitySystemComponent를 가진 HeroActor를 만들게 한다. 사는 동안만 듣는다.
struct HeroAbilities {
    HeroAbilities() noexcept;
    ~HeroAbilities();
    HeroAbilities(const HeroAbilities&) = delete;
    HeroAbilities& operator=(const HeroAbilities&) = delete;
};

// 이 모듈의 action과 능력 시험 타입까지 아는 게임이다.
class AbilityFeatureGame : public game_feature_test::FeatureGame {
public:
    // 최대 체력을 바꾸지 않는, 끝없이 붙는 효과다.
    static constexpr uint64 Calm = FirstInputContextId;
    // 힘이 PowerStrength인 TestPowerSet을 주는 AbilityKit이다.
    static constexpr uint64 Power = Calm + 1;
    // TestGuardVitalsSet을 주는 AbilityKit이다.
    static constexpr uint64 Guard = Calm + 2;
    // 효과 Calm을 거는 AbilityKit이다.
    static constexpr uint64 Blessing = Calm + 3;
    // 매니페스트에 없는 에셋이다.
    static constexpr uint64 Missing = Calm + 50;

    static constexpr float PowerStrength = 25.0f;
    // 능력을 읽고 주는 데 드는 프레임보다 넉넉하다.
    static constexpr uint32 SettleFrames = 4;

    // GameFeatureAbilityEntry 하나다. kits의 0은 비었다는 뜻이다.
    struct Entry {
        TypeId actorClass{};
        uint64 kits[2] = {};
    };

    // Receiver와 그 파생 클래스에 first와 second를 주는 항목이다. second가 0이면 하나다.
    template <class Receiver>
    static Entry For(uint64 first, uint64 second = 0) noexcept {
        return Entry{ObjectTypeIdOf<Receiver>(), {first, second}};
    }

    explicit AbilityFeatureGame(const char* tag) noexcept;

    // entries를 주는 기능을 더한다(Start 전). 매니페스트에 있는 AbilityKit은 Client와 Server
    // bundle에 넣는다.
    bool AddAbilityFeature(StringView name, Span<const Entry> entries,
                           StringView initial = "Installed") noexcept;

    bool AddAbilityFeature(StringView name, const Entry& entry,
                           StringView initial = "Installed") noexcept {
        return AddAbilityFeature(name, Span<const Entry>(&entry, 1), initial);
    }

    // 읽던 것을 다 읽고 줄 것을 다 준 때까지 프레임을 돌린다.
    bool Settle() noexcept {
        return Frame(SettleFrames);
    }

    bool Activate(StringView feature) noexcept {
        return Reach(feature, State::Active) && Settle();
    }

    // 클라이언트 World는 서버의 시작을 받아야 시작한다. 이미 시작했으면 프레임만 돌린다.
    bool BeginReplicatedPlay() noexcept;

    // --- Actor ---

    // actor에 AbilitySystemComponent를 붙인다. 실패하면 Fatal이다.
    ObjectHandle GiveAbilitySystem(ObjectHandle actor) noexcept;

    // actor가 ExtensionActorReady를 보낸다.
    bool SendReady(ObjectHandle actor) noexcept;

    ActorExtensionSubsystem& Extensions() noexcept {
        return *GetGameInstanceSubsystem<ActorExtensionSubsystem>(Current());
    }

    // object의 AbilitySystemComponent를 빌리지 않고 준다. 없으면 null이다.
    AbilitySystemComponent* FindAbilities(ObjectHandle object) noexcept;

    // object가 받은 AbilityKit의 수다. AbilitySystemComponent가 없으면 0이다.
    usize KitCount(ObjectHandle object) noexcept;

    // object가 받은 것이 kits와 같은지다. 순서도 본다. 모두 다 받은 것이어야 한다.
    bool HasKits(ObjectHandle object, Span<const uint64> kits) noexcept;

    bool HasKit(ObjectHandle object, uint64 kit) noexcept {
        return HasKits(object, Span<const uint64>(&kit, 1));
    }

    // TestPowerSet의 힘이다. 묶음이 없으면 0이다.
    float Strength(ObjectHandle object) noexcept;

private:
    // AbilityKit 에셋을 만든다.
    bool AddKits() noexcept;

    bool kitsReady_ = false;
};

} // namespace rocks::ability_feature_test
