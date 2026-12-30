#include "AbilitySystemScriptTestSupport.h"

#include <Abilities/Script/AbilityWorldSystem.generated.h>

// Sparks가 AbilityKit을 주고 빼는 시험이다(Docs/Design/Abilities 11.2.1절).
namespace rocks::test {

namespace ability_kit_script_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::NamedProgram;
using ability_test::ScriptSystemScene;

constexpr StringView Text =
    R"spark(open class Checker : Actor {
    var Subject: AbilitySystemComponent? = null;
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;

    on Start() {
        Run();
    }

    open fn Run() {
    }

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }
}

// 무기를 들고 놓는다.
class Holder : Checker {
    var Kit: Soft<AbilityKit>? = null;
    var Dash: Soft<AbilityDefinition>? = null;
    var Held: AbilityKitHandle? = null;

    override fn Run() {
        let system = Subject ?? return;
        let abilities = World.System<AbilityWorldSystem>();
        let first = system.GiveKitFrom(Kit, this) ?? return;
        Expect(abilities.IsKitSet(first) && system.HasKit(first) && system.IsKitReady(first));
        Expect(system.KitAsset(first) == Kit);
        let ability = system.FindAbility(Dash) ?? return;
        Expect(system.AbilityObject(ability)?.SourceObject() == this);
        Expect(system.ActiveEffects().Count == 1);

        let second = system.GiveKit(Kit) ?? return;
        Expect(!abilities.IsSameKit(first, second) && system.GivenKits().Count == 2);
        let found = system.FindKit(Kit) ?? return;
        Expect(abilities.IsSameKit(found, first));

        Expect(system.ActivateAbility(ability) == AbilityActivationOutcome.Started);
        Expect(system.RemoveKitWhenEnded(first) && !system.HasKit(first));
        Expect(system.IsAbilityActive(ability) && system.ActiveEffects().Count == 1);
        Expect(!system.RemoveKit(first));
        Held = second;
    }

    fn Drop() {
        let system = Subject ?? return;
        let last = Held ?? return;
        Expect(system.RemoveKit(last) && system.FindKit(Kit) == null);
        Expect(system.GiveKit(null) == null && system.GivenKits().Count == 0);
    }

    on Tick(_: float) {
        Drop();
        Held = null;
    }
}
)spark";

constexpr StringView Names[] = {"Checker", "Checker.Subject", "Checker.Checks", "Checker.Failed",
                                "Holder",  "Holder.Kit",      "Holder.Dash",    "Holder.Held"};

constexpr NamedProgram Program{Text, Names};

} // namespace

TEST(AbilityKitScript_GivesAndRemoves) {
    ScriptSystemScene scene(Program);
    REQUIRE(scene.ready);
    scene.Load();
    const ObjectHandle checker = scene.SpawnChecker("Holder");
    scene.SetAsset(checker, "Holder.Kit", ScriptSystemScene::Id(ScriptSystemScene::Kit));
    scene.SetAsset(checker, "Holder.Dash", ScriptSystemScene::Id(ScriptSystemScene::Dash));
    AbilityLogs logs;
    REQUIRE(scene.world.Frame() && scene.world.Frame());
    CHECK(scene.Checked(checker, 12));
    // 없는 것을 뺀 것과 빈 에셋이다.
    CHECK(logs.Took(0, 2, "AbilitySystemComponent.GiveKit"));
}

} // namespace ability_kit_script_tests_file
} // namespace rocks::test
