#pragma once

#include "../Private/AbilitySystemAccess.h"
#include "../Private/AbilitySystemState.h"

#include <AbilitiesTestFixtures/TestVitalsSet.generated.h>
#include <AbilitiesTestFixtures/TestVitalsSet.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AttributeKey.h>
#include <Base/InitializerList.h>
#include <Collision/Tests/CollisionConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <Tags/TagDictionary.h>
#include <Tags/Tag.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// Abilities 시험 공용 환경이다(Docs/Design/Abilities 11.4절): 태그 사전과 실패를 넣는 allocator가
// 있는 World, 능력 컴포넌트를 가진 Actor, 로그 기록.
namespace rocks::ability_test {

using abilities_fixture::TestVitalsSet;

// Abilities 범주의 Error와 Warning을 모은다.
class AbilityLogSink final : public RuntimeLogSink {
public:
    static constexpr usize TextBytes = 512;

    Result<void> Write(const LogEvent& event) noexcept override;

    uint32 errors = 0;
    uint32 warnings = 0;
    // 마지막 Error나 Warning의 본문이다.
    char last[TextBytes] = {};
};

struct AbilityLogs {
    AbilityLogs() noexcept;

    // 지난 확인 뒤 Error와 Warning이 정확히 이만큼이고, 있으면 마지막 것에 text가 들었는지다. 본
    // 것은 비운다.
    bool Took(uint32 errors, uint32 warnings = 0, StringView text = {}) noexcept;

    SystemAllocator allocator;
    AbilityLogSink sink;
    LogSystem logs;
    // 설치하면 앞에서 버린 기록 수를 바로 알리므로 먼저 시작한다.
    bool started;
    LogInstallScope installed;
};

// 묶음의 수치 하나에 줄 처음 값이다.
struct InitialValue {
    StringView attribute{};
    float value = 0.0f;
};

struct SetSpec {
    TypeId set{};
    Span<const InitialValue> initial{};
};

// 시작할 때 거는 효과나 받는 능력 하나다.
struct StartingSpec {
    AssetId asset{};
    float level = 1.0f;
    // 능력이 듣는 입력이다. 효과면 쓰지 않는다.
    tags::Tag inputTag{};
};

// 아직 깨어나지 않은 component에 sets를 적는다. 실패하면 Fatal이다.
void DeclareSets(World& world, ObjectHandle component, Span<const SetSpec> sets) noexcept;

// world의 actor에 sets와 effects, abilities를 적고 태그 효과 테이블 tagEffects와 능력 입력 표
// inputMap을 고른 능력 컴포넌트를 붙인다. 실패하면 Fatal이다.
ObjectHandle AddAbilities(World& world, ObjectHandle actor, Span<const SetSpec> sets,
                          Span<const StartingSpec> effects = {}, AssetId tagEffects = {},
                          Span<const StartingSpec> abilities = {}, AssetId inputMap = {}) noexcept;

// 시작한 World 하나다. 태그는 State.Stunned.Long, State.Rooted, Team, Ability.Attack.Heavy,
// Ability.Attack.Light, Ability.Dash, Input.Primary.Aimed, Input.Dash와 그 조상, 능력이 시작하지
// 않은 까닭의 태그다.
struct AbilityScene {
    static constexpr double FrameSeconds = 1.0 / 60.0;
    // 한 번에 흘릴 수 있는 시간(초)이다.
    static constexpr double LongestFrame = 30.0;
    // 난수를 되풀이하기 위한 World의 seed다.
    static constexpr uint64 Seed = 20261224;

    // 다른 모듈의 시험이 함께 둘 수 있는 World Subsystem의 수다.
    static constexpr usize MaxExtraSubsystems = 4;

    // outer는 World 바깥의 Subsystem을 찾는 길이다. withPhysics면 충돌과 겹침이 있고, 엔진이 싣는
    // 충돌 profile을 쓰는 World다. extra는 더 만들 World Subsystem이다.
    explicit AbilityScene(WorldKind kind = WorldKind::Game, bool withTags = true,
                          OuterSubsystemLookup outer = {}, bool withPhysics = false,
                          Span<const WorldSubsystemType> extra = {}) noexcept;
    ~AbilityScene();

    AbilityScene(const AbilityScene&) = delete;
    AbilityScene& operator=(const AbilityScene&) = delete;

    bool Ready() const noexcept {
        return world.Get() != nullptr;
    }

    // World를 지금 끝낸다. 다시 불러도 된다.
    void End() noexcept;

    bool Frame(double seconds = FrameSeconds) noexcept {
        return world->Tick(seconds).IsOk();
    }

    ObjectHandle Spawn() noexcept;

    // actor에 sets와 effects를 적은 능력 컴포넌트를 붙인다. 실패하면 Fatal이다.
    ObjectHandle Give(ObjectHandle actor, Span<const SetSpec> sets = {},
                      Span<const StartingSpec> effects = {}) noexcept {
        return AddAbilities(*world, actor, sets, effects);
    }

    // sets를 적은 능력 컴포넌트가 있는 새 Actor를 만들고 그 컴포넌트를 돌려준다.
    ObjectHandle Make(Span<const SetSpec> sets = {}) noexcept {
        return Give(Spawn(), sets);
    }

    // 묶음 Set 하나만 있는 능력 컴포넌트를 만든다.
    template <class Set>
    ObjectHandle MakeWith() noexcept {
        const SetSpec spec{TypeIdOf<Set>(), {}};
        return Make(Span<const SetSpec>(&spec, 1));
    }

    // 살아 있는 객체다. 없으면 Fatal이다. World가 그 객체를 치울 때까지 쓴다.
    template <class T>
    T& Get(ObjectHandle handle) noexcept {
        auto borrow = world->Resolve<T>(handle);
        if (!borrow) {
            platform::Fatal("Test object does not exist");
        }

        auto pointer = borrow.Value().Get();
        if (!pointer) {
            platform::Fatal("Test object could not be read");
        }

        return *pointer.Value();
    }

    AbilitySystemComponent& Abilities(ObjectHandle component) noexcept {
        return Get<AbilitySystemComponent>(component);
    }

    // component에 붙은 묶음 Set이다. 없으면 Fatal이다.
    template <class Set>
    Set& Attached(ObjectHandle component) noexcept {
        return Get<Set>(Abilities(component).FindAttributeSet(TypeIdOf<Set>()));
    }

    detail::AbilitySystemState& State(ObjectHandle component) noexcept;

    // component의 수치 key의 지금 값이다. 묶음이 없으면 Fatal이다.
    float Current(ObjectHandle component, const AttributeKey& key) noexcept;
    float Base(ObjectHandle component, const AttributeKey& key) noexcept;

    tags::TagId Tag(StringView name) const noexcept {
        return dictionary.Find(name);
    }

    SystemAllocator system;
    // World와 그 객체가 쓰는 allocator다.
    test::NFailAllocator memory;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    tags::TagDictionary dictionary;
    // World를 끝낸 뒤 없애기 전에 부른다. World에 묶인 것을 떼는 자리다. 비었으면 부르지 않는다.
    void (*onEnded)(void* context, World& ended) noexcept = nullptr;
    void* endedContext = nullptr;
    // 충돌 profile이 든 설정이다. withPhysics일 때만 있다.
    UniquePtr<test::collision::CollisionConfig> settings;
    UniquePtr<World> world;
};

// TestVitalsSet의 수치다.
struct VitalKeys {
    AttributeKey health = AttributeKey::Of<TestVitalsSet>("health");
    AttributeKey maxHealth = AttributeKey::Of<TestVitalsSet>("maxHealth");
    AttributeKey mana = AttributeKey::Of<TestVitalsSet>("mana");
};

} // namespace rocks::ability_test
