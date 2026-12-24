#pragma once

#include "AbilityEffectTestSupport.h"

#include <AbilitiesTestFixtures/TestAbility.generated.h>
#include <AbilitiesTestFixtures/TestAbility.h>
#include <AbilitiesTestFixtures/TestAbilityProbe.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilityDefinition.h>
#include <Abilities/AbilityEvent.h>
#include <Abilities/AbilityHandle.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>

// 능력을 주고 시작하는 시험의 환경이다(Docs/Design/Abilities 11.4절).
namespace rocks::ability_test {

using abilities_fixture::TestAbility;
using abilities_fixture::TestAbilityCall;
using abilities_fixture::TestAbilityProbe;

// 능력이 받은 호출과 컴포넌트의 알림을 온 순서대로 글로 적는다. 능력은 받은 순서의 번호로 부른다.
// 호출은 "activate1 end1", 알림은 "Activated1 Ended1"이다. 취소면 뒤에 !가, 실패면 까닭이 붙는다.
class AbilityJournal {
public:
    static constexpr usize TextBytes = 1024;

    explicit AbilityJournal(Allocator& allocator) noexcept : text_(allocator) {
    }

    void Add(TestAbilityCall call, const TestAbility& ability, bool cancelled) noexcept;
    void Add(const AbilityEvent& event) noexcept;

    // 지난 확인 뒤 적은 것이 정확히 expected인지다. 다르면 적은 것을 출력한다. 본 것은 비운다.
    bool Took(StringView expected) noexcept;

    void Clear() noexcept {
        text_.Clear();
    }

private:
    void Write(StringView word, uint64 serial, StringView note) noexcept;

    StringBuilder<TextBytes> text_;
};

// 능력 컴포넌트가 있는 Actor 하나와 능력 에셋이다. 능력의 번호는 1부터 받은 순서다.
struct AbilityListScene {
    // outer와 extra는 AbilityScene의 것이다.
    explicit AbilityListScene(WorldKind kind = WorldKind::Game, bool withPhysics = false,
                              OuterSubsystemLookup outer = {},
                              Span<const WorldSubsystemType> extra = {}) noexcept;
    ~AbilityListScene();

    AbilityListScene(const AbilityListScene&) = delete;
    AbilityListScene& operator=(const AbilityListScene&) = delete;

    AbilitySystemComponent& Abilities() noexcept {
        return world.Abilities(component);
    }

    // 한 번 끝나는 능력이 아닌, 끝내 줄 때까지 도는 능력의 정의다.
    ObjectHandle Definition() noexcept {
        return assets.Definition();
    }

    AbilityDefinition& Edit(ObjectHandle definition) noexcept {
        return assets.EditDefinition(definition);
    }

    // 정의의 사본이다. 만들지 못하면 Fatal이다.
    SharedPtr<const AbilityTemplateSet> Built(ObjectHandle definition) noexcept;

    // 컴포넌트에 능력을 준다. 주지 못하면 Fatal이다.
    AbilityHandle Give(ObjectHandle definition, float level = 1.0f,
                       const AbilityGrantOptions& options = {}) noexcept;

    // 시작의 결과다. 오류면 Fatal이다.
    AbilityActivation Start(const AbilityHandle& ability) noexcept;

    // 시작한 것이 참이다.
    bool Started(const AbilityHandle& ability) noexcept {
        return Start(ability).IsStarted();
    }

    // 시작하지 않았고 까닭이 failure다.
    bool Refused(const AbilityHandle& ability, AbilityFailure failure) noexcept {
        const AbilityActivation result = Start(ability);
        return result.outcome == AbilityActivationOutcome::Refused && result.failure == failure;
    }

    // ability의 객체다. 없으면 Fatal이다.
    TestAbility& Object(const AbilityHandle& ability) noexcept {
        return world.Get<TestAbility>(Abilities().AbilityObject(ability));
    }

    tags::TagIdSet Tags(std::initializer_list<const char*> names) noexcept;

    // 소유자에게 태그를 더한다.
    void AddOwned(StringView name) noexcept {
        if (!Abilities().AddLooseTag(world.Tag(name))) {
            platform::Fatal("Test tag could not be added");
        }
    }

    // component의 알림을 journal에 적는다.
    void Record() noexcept {
        recording = Watch([this](const AbilityEvent& event) noexcept { journal.Add(event); });
    }

    // 능력을 바꾸는 함수를 건다. 능력의 함수 안에서 기록 뒤에 부른다.
    template <class Function>
    void OnCall(Function function) noexcept {
        auto made = decltype(probe.hook)::TryCreate(world.system, Move(function));
        if (!made) {
            platform::Fatal("Test function could not be made");
        }

        probe.hook = Move(made.Value());
    }

    // 알림을 받는 함수를 건다. 기록하는 함수보다 뒤에 부른다.
    template <class Function>
    AbilityWatchHandle Watch(Function function) noexcept {
        auto made = AbilitySystemComponent::AbilityWatcher::TryCreate(world.system, Move(function));
        if (!made) {
            platform::Fatal("Test watcher could not be made");
        }

        auto watch = Abilities().WatchAbilities(Move(made.Value()));
        if (!watch) {
            platform::Fatal("Test watcher could not be added");
        }

        return Move(watch.Value());
    }

    // 컴포넌트를 World에서 바로 뺀다. 뒤에는 Abilities를 쓰지 못한다.
    void LeaveNow() noexcept {
        if (!world.world->DestroyComponent(component) || !world.world->Settle()) {
            platform::Fatal("Test component did not leave the World");
        }
    }

    AbilityScene world;
    EffectScene assets;
    AbilityJournal journal;
    TestAbilityProbe probe;
    ObjectHandle component;
    AbilityWatchHandle recording;
};

} // namespace rocks::ability_test
