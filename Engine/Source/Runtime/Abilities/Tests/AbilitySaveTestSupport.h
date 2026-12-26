#pragma once

#include "AbilityGrantPreloadTestSupport.h"

#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Abilities/Save/AbilityRestoreReport.h>
#include <Abilities/Save/AbilitySaveOptions.h>
#include <Abilities/Save/AbilitySaveState.h>
#include <Abilities/Save/AbilityStateLease.h>
#include <AbilitiesTestFixtures/TestRuleProbe.h>

// 능력 체계의 상태를 저장하고 복구하는 시험의 환경이다(Docs/Design/Abilities 10장).
namespace rocks::ability_test {

using abilities_fixture::TestRuleCall;
using abilities_fixture::TestRuleProbe;

// 저장한 상태가 같은지다. 시각은 아주 작은 차이를 같게 본다. 다르면 어디가 다른지 출력한다.
bool Same(const AbilitySaveState& left, const AbilitySaveState& right) noexcept;

// 저장한 attribute의 바탕값이다. 없으면 Fatal이다.
float& SavedBase(AbilitySaveState& state, const AttributeKey& attribute) noexcept;

// 효과와 능력을 쿠킹해 두고, 컴포넌트에 걸고, 저장하고 복구한다. 게임 규칙의 호출은 rules에 적는다.
struct SaveScene : GrantPreloadScene {
    // 효과를 만드는 함수가 쓰는 태그다.
    static constexpr StringView Rooted = "State.Rooted";
    static constexpr StringView Team = "Team";
    static constexpr StringView AmountName = "Amount";

    // extra는 AbilityScene의 것이다.
    explicit SaveScene(Span<const WorldSubsystemType> extra = {}) noexcept;
    ~SaveScene();

    // --- 에셋. Start 전에 만든다 ---

    // attribute에 amount를 더하는, 끝없이 붙는 효과다.
    ObjectHandle Buff(StringView attribute, float amount) noexcept;

    // 붙어 있는 동안 effect가 대상에게 tag를 준다.
    void Grants(ObjectHandle effect, StringView tag) noexcept {
        assets.AddTag(assets.AddRule<EffectGrantedTags>(effect).tags, tag);
    }

    // 대상이 tag를 가진 동안만 effect가 듣는다.
    void Needs(ObjectHandle effect, StringView tag) noexcept {
        assets.AddTag(assets.AddRule<EffectTagConditions>(effect).ongoing.required, tag);
    }

    // 10초 동안 2초마다 마나를 1 깎는 효과다. 붙을 때는 깎지 않는다.
    ObjectHandle Poison() noexcept;

    // --- World ---

    // 지금까지 만든 에셋을 내고 컴포넌트 owner를 시작한다.
    void Start() noexcept {
        Publish();
        owner = Fresh();
    }

    // 시작한 새 컴포넌트다.
    ObjectHandle Fresh() noexcept {
        const ObjectHandle made = world.MakeWith<TestVitalsSet>();
        Advance(AbilityScene::FrameSeconds);
        return made;
    }

    void Advance(double seconds) noexcept {
        if (!world.Frame(seconds)) {
            platform::Fatal("Test world did not tick");
        }
    }

    // from이 쓰는 effect의 적용 값이다. 에셋을 읽어 둔다.
    AbilityEffectSpec SpecFrom(ObjectHandle from, ObjectHandle effect, float level = 1.0f) noexcept;

    // to에 붙인다. 붙지 않으면 Fatal이다.
    AbilityEffectHandle Attach(ObjectHandle to, const AbilityEffectSpec& spec) noexcept;

    AbilityEffectHandle Attach(ObjectHandle to, ObjectHandle effect, float level = 1.0f) noexcept {
        return Attach(to, SpecFrom(to, effect, level));
    }

    // 능력을 읽어서 준다. 주지 못하면 Fatal이다.
    AbilityHandle Grant(ObjectHandle to, ObjectHandle definition, float level = 1.0f,
                        const AbilityGrantOptions& options = {}) noexcept;

    void AddLoose(ObjectHandle to, StringView tag, uint32 count = 1) noexcept;
    void RemoveLoose(ObjectHandle to, StringView tag, uint32 count = 1) noexcept;

    float Health(ObjectHandle of) noexcept {
        return world.Current(of, keys.health);
    }

    float MaxHealth(ObjectHandle of) noexcept {
        return world.Current(of, keys.maxHealth);
    }

    float Mana(ObjectHandle of) noexcept {
        return world.Current(of, keys.mana);
    }

    // 붙은 순서의 효과다.
    Array<AbilityEffectHandle> Effects(ObjectHandle of) noexcept;

    // 받은 순서의 능력이다.
    Array<AbilityHandle> Given(ObjectHandle of) noexcept;

    // --- 저장 ---

    // 저장하지 못하면 Fatal이다.
    AbilitySaveState Save(ObjectHandle of, const AbilitySaveOptions& options = {}) noexcept;

    // 상태의 에셋을 모두 읽은 lease다.
    AbilityStateLease Load(const AbilitySaveState& state) noexcept;

    // 에셋을 읽고 복구한다. 오류면 Fatal이다.
    AbilityRestoreReport Restore(ObjectHandle to, const AbilitySaveState& state) noexcept;

    TestRuleProbe rules;
    ObjectHandle owner;
};

} // namespace rocks::ability_test
