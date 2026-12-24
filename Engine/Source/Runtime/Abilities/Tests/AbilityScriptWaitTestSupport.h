#pragma once

#include "AbilityBodyTestSupport.h"
#include "AbilityScriptTestSupport.h"

#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEventData.h>
#include <Platform/Fatal.h>

// 능력 스크립트가 기다리는 시험의 환경이다(Docs/Design/Abilities 9.5절, 11.4절).
namespace rocks::ability_test {

// 기다리는 능력(Checker 파생) 하나를 도는 World다. 능력 체계가 있는 다른 Actor도 하나 있다.
struct ScriptWaitScene : ScriptAbilityScene, AbilityBodies {
    explicit ScriptWaitScene(bool withPhysics = false) noexcept;

    // className의 능력을 준다. definition을 고쳐 두었으면 그것을 쓴다.
    ObjectHandle Prepare(StringView className, ObjectHandle definition = {}) noexcept {
        ability = Give(definition.IsNull() ? ScriptDefinition(className) : definition);
        return Abilities().AbilityObject(ability);
    }

    // 준비한 능력을 시작한다. 시작하지 못하면 Fatal이다.
    void Begin() noexcept {
        if (!Started(ability)) {
            platform::Fatal("Test ability did not start");
        }
    }

    void Begin(StringView className) noexcept {
        (void)Prepare(className);
        Begin();
    }

    // 자리마다 들은 수와 끝난 까닭(1은 이룬 것, 2는 취소)이다. 다르면 값을 출력한다.
    bool Has(int64 heard, int64 ended) noexcept {
        const bool sameHeard = IntIs(ability, "Checker.Heard", heard);
        return IntIs(ability, "Checker.Ended", ended) && sameHeard;
    }

    // 능력이 checks개를 확인했고 모두 맞았는지다.
    bool Checked(int32 checks) noexcept {
        return ScriptAbilityScene::Checked(ability, checks);
    }

    // 스크립트는 지난 프레임 뒤의 일을 프레임의 처음에 듣는다.
    void Frame(double seconds = AbilityScene::FrameSeconds) noexcept {
        if (!world.Frame(seconds)) {
            platform::Fatal("Test world did not tick");
        }
    }

    // object의 필드 name이 가리키는 기다리기다.
    ObjectHandle WaitIn(ObjectHandle object, StringView name) noexcept {
        FieldValue value(allocator);
        const PathStep step{program.IdOf(name)};
        const auto read = PathRead(world.world->Objects(), world.world->Access(), object,
                                   PropertyPath{Span<const PathStep>(&step, 1)}, value);
        if (!read) {
            platform::Fatal("Test script field could not be read");
        }

        return value.reference;
    }

    void Send(ObjectHandle system, const AbilityEventData& event) noexcept {
        if (!world.Abilities(system).SendEvent(event)) {
            platform::Fatal("Test event could not be sent");
        }
    }

    void Send(ObjectHandle system, StringView tag, float magnitude = 0.0f) noexcept {
        AbilityEventData event;
        event.tag = world.Tag(tag);
        event.magnitude = magnitude;
        Send(system, event);
    }

    void RemoveOwned(StringView tag) noexcept {
        if (!Abilities().RemoveLooseTag(world.Tag(tag))) {
            platform::Fatal("Test tag could not be removed");
        }
    }

    void Set(const AttributeKey& attribute, float value) noexcept {
        if (!Abilities().SetAttributeBase(attribute, value)) {
            platform::Fatal("Test attribute could not be set");
        }
    }

    // 능력을 가진 컴포넌트가 원본인 effect를 system에 적용한다.
    AbilityEffectApplied ApplyTo(ObjectHandle system, ObjectHandle effect) noexcept;

    VitalKeys keys;
    AbilityHandle ability;
    ObjectHandle otherSystem;
    ObjectHandle other;
};

} // namespace rocks::ability_test
