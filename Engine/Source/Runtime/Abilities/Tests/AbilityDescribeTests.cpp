#include "AbilityGrantPreloadTestSupport.h"
#include "AbilityKitTestSupport.h"
#include "AbilityListTestSupport.h"

#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilityFailure.h>
#include <Abilities/CallerMagnitude.generated.h>
#include <Abilities/CallerMagnitude.h>
#include <Abilities/AbilityInputStart.h>
#include <Abilities/AbilityInstancing.h>
#include <Abilities/DescribeAbilities.h>
#include <Abilities/EffectAbilityGrant.generated.h>
#include <Abilities/EffectAbilityGrant.h>
#include <Abilities/EffectGrantAbilities.generated.h>
#include <Abilities/EffectGrantAbilities.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Abilities/TagWatchKind.h>
#include <Base/InitializerList.h>
#include <Tags/TagQuery.h>

#include <cstdio>

// 상태와 시작 조건을 글로 적는 함수의 시험이다(Docs/Design/Abilities 11.1.1절).
namespace rocks::test {

namespace ability_describe_tests_file {

namespace {

using abilities_fixture::TestPowerSet;
using ability_test::AbilityListScene;
using ability_test::AbilityLogs;
using ability_test::GrantPreloadScene;
using ability_test::PreloadScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using ability_test::TestVitalsSet;

constexpr usize TextBytes = 2048;
// 실패하는 함수가 그대로 두어야 하는 앞의 글이다.
constexpr StringView Before = "before\n";

struct DescribeScene : AbilityListScene {
    DescribeScene() noexcept : text(world.system) {
    }

    ObjectHandle Change(StringView attribute, AttributeOp op, float amount) noexcept {
        const ObjectHandle effect = assets.Effect();
        (void)assets.Modifier(effect, attribute, op, assets.Leveled(effect, amount));
        return effect;
    }

    ObjectHandle Endless(ObjectHandle effect) noexcept {
        assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
        return effect;
    }

    void Grant(ObjectHandle effect, StringView tag) noexcept {
        assets.AddTag(assets.AddRule<EffectGrantedTags>(effect).tags, tag);
    }

    AbilityEffectHandle Apply(ObjectHandle effect) noexcept {
        const auto spec =
            Abilities().MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
        if (!spec) {
            platform::Fatal("Test effect spec could not be made");
        }

        const auto applied = Abilities().ApplyEffect(spec.Value());
        if (!applied || applied.Value().outcome != AbilityEffectOutcome::Attached) {
            platform::Fatal("Test effect was not attached");
        }

        return applied.Value().effect;
    }

    // 효과나 능력의 에셋 이름이다. 시험의 에셋은 이름이 없어 에셋 id다.
    void AppendName(ObjectHandle effect, StringBuilderBase& out) noexcept {
        out.Append(assets.Built(effect)->Effect(AbilityTemplateSet::Root).name.View());
    }

    // 상태를 text에 적는다.
    void Describe() noexcept {
        text.Clear();
        if (!DescribeAbilities(*world.world, component, text)) {
            platform::Fatal("Test abilities could not be described");
        }
    }

    // 조건을 text에 적는다. 답은 CanActivate와 같아야 한다.
    AbilityFailure Explain(const AbilityHandle& ability) noexcept {
        text.Clear();
        const auto asked = Abilities().CanActivate(ability);
        const auto explained = Abilities().ExplainActivation(ability, text);
        if (!asked || !explained) {
            platform::Fatal("Test ability could not be asked");
        }

        if (asked.Value() != explained.Value()) {
            printf("  CanActivate says %s but ExplainActivation says %s\n",
                   AbilityFailureName(asked.Value()), AbilityFailureName(explained.Value()));
            platform::Fatal("The two answers differ");
        }

        return explained.Value();
    }

    // text에 line이 한 줄로 있는지다. 없으면 text를 출력한다.
    bool Says(StringView line) noexcept {
        StringBuilder<TextBytes> whole(world.system);
        whole.Append("\n").Append(text.View());
        StringBuilder<> wanted(world.system);
        wanted.Append("\n").Append(line).Append("\n");
        const bool found = whole.View().Find(wanted.View()) != IndexNone;
        if (!found) {
            printf("  the text is\n%s", text.CString());
        }

        return found;
    }

    // text에 word가 있는지다. 없으면 text를 출력한다.
    bool Mentions(StringView word) noexcept {
        const bool found = !Lacks(word);
        if (!found) {
            printf("  the text is\n%s", text.CString());
        }

        return found;
    }

    // text에 word가 어디에도 없는지다.
    bool Lacks(StringView word) noexcept {
        return text.View().Find(word) == IndexNone;
    }

    // expected의 {}마다 args를 넣은 한 줄이 있는지다.
    template <class... Args>
    bool SaysFormat(StringView expected, const Args&... args) noexcept {
        StringBuilder<> line(world.system);
        line.AppendFormat(expected, args...);
        return line.Status().IsOk() && Says(line.View());
    }

    StringBuilder<TextBytes> text;
    ability_test::VitalKeys keys;
};

// 빈 함수 자리에 function을 넣는다.
template <class Slot, class Function>
void SetProbe(DescribeScene& scene, Slot& slot, Function function) noexcept {
    auto made = Slot::TryCreate(scene.world.system, Move(function));
    if (!made) {
        platform::Fatal("Test function could not be made");
    }

    slot = Move(made.Value());
}

} // namespace

TEST(AbilityDescribe_WritesTheWholeState) {
    DescribeScene scene;
    const ObjectHandle burn = scene.Endless(scene.Change("health", AttributeOp::Add, -25.0f));
    scene.Grant(burn, "State.Stunned.Long");
    const AbilityHandle ability =
        scene.Give(scene.Definition(), 2.0f, {.inputTag = scene.world.Tag("Input.Dash")});
    const AbilityEffectHandle effect = scene.Apply(burn);
    scene.AddOwned("Team");
    CHECK(scene.Started(ability));
    scene.Describe();
    StringBuilder<> name(scene.world.system);
    scene.AppendName(burn, name);
    const uint32 slot = scene.Abilities().OwnerActor().slot;
    StringBuilder<TextBytes> expected(scene.world.system);
    expected.AppendFormat("owner Actor#{}, avatar Actor#{}\n", slot, slot);
    expected.Append("attributes\n");
    expected.Append("  TestVitalsSet.health 75 (base 100)\n");
    expected.AppendFormat("    Add -25 from {} (effect {})\n", name.View(), effect.serial);
    expected.Append("  TestVitalsSet.mana 50\n");
    expected.Append("  TestVitalsSet.maxHealth 100\n");
    expected.Append("effects\n");
    expected.AppendFormat("  {} {}: level 1, endless, grants State.Stunned.Long\n", effect.serial,
                          name.View());
    expected.Append("abilities\n");
    expected.AppendFormat("  {} {}: level 2, running, input Input.Dash\n", ability.serial,
                          scene.Abilities().AbilityData(ability)->name);
    expected.Append("tags\n");
    expected.Append("  State.Stunned.Long: effects 1\n");
    expected.Append("  Team: code 1\n");
    REQUIRE(expected.Status());
    const bool matches = scene.text.View() == expected.View();
    CHECK(matches);
    if (!matches) {
        printf("  the text is\n%s", scene.text.CString());
    }

    // 적기만 한다. 두 번 적어도 같다.
    scene.Describe();
    CHECK(scene.text.View() == expected.View());
}

TEST(AbilityDescribe_EmptyComponentHasOnlyTheHeadings) {
    DescribeScene scene;
    const ObjectHandle empty = scene.world.Make();
    const uint32 slot = scene.world.Abilities(empty).OwnerActor().slot;
    REQUIRE(DescribeAbilities(*scene.world.world, empty, scene.text));
    StringBuilder<> expected(scene.world.system);
    expected.AppendFormat("owner Actor#{}, avatar Actor#{}\nattributes\neffects\nabilities\ntags\n",
                          slot, slot);
    CHECK(scene.text.View() == expected.View());
}

// 받은 AbilityKit이 있을 때만 문단이 있고, 이미 사라진 것은 적지 않는다.
TEST(AbilityDescribe_TellsTheKits) {
    DescribeScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle weapon = scene.world.Spawn();
    const ObjectHandle kit = scene.assets.Kit();
    (void)scene.assets.AddKitSet(kit, TypeIdOf<TestPowerSet>());
    scene.assets.AddKitEffect(kit, scene.Endless(scene.Change("health", AttributeOp::Add, -5.0f)));
    scene.assets.AddKitAbility(kit, scene.Definition());
    scene.assets.AddKitAbility(kit, scene.Definition());
    scene.Describe();
    CHECK(scene.Lacks("kits"));
    const auto built = scene.assets.BuildKit(kit);
    REQUIRE(built);
    const auto given = abilities.GiveKit(built.Value(), {.sourceObject = weapon});
    REQUIRE(given);
    Array<AbilityEffectHandle> effects(scene.world.system);
    Array<AbilityHandle> granted(scene.world.system);
    REQUIRE(abilities.ActiveEffects(effects) && effects.Size() == 1);
    REQUIRE(abilities.GivenAbilities(granted) && granted.Size() == 2);
    const StringView name = built.Value()->Kit()->name.View();
    scene.Describe();
    CHECK(scene.Says("kits"));
    CHECK(scene.SaysFormat("  {} {}: sets TestPowerSet, effects {}, abilities {} {}, from Actor#{}",
                           given.Value().serial, name, effects[0].serial, granted[0].serial,
                           granted[1].serial, weapon.slot));

    REQUIRE(abilities.RemoveEffect(effects[0]) && abilities.RemoveAbility(granted[0]));
    scene.Describe();
    CHECK(scene.SaysFormat("  {} {}: sets TestPowerSet, abilities {}, from Actor#{}",
                           given.Value().serial, name, granted[1].serial, weapon.slot));

    // 아무것도 주지 않는 것이다.
    REQUIRE(abilities.RemoveKit(given.Value()));
    const auto nothing = scene.assets.BuildKit(scene.assets.Kit());
    REQUIRE(nothing);
    const auto empty = abilities.GiveKit(nothing.Value());
    REQUIRE(empty);
    scene.Describe();
    CHECK(scene.SaysFormat("  {} {}", empty.Value().serial, nothing.Value()->Kit()->name.View()));
}

TEST(AbilityDescribe_TellsAKitThatIsLoading) {
    GrantPreloadScene scene;
    (void)scene.assets.Kit();
    scene.Publish();
    const ObjectHandle component = scene.world.MakeWith<TestVitalsSet>();
    SoftObjectRef<AbilityKit> ref(scene.world.system);
    REQUIRE(ref.TryAssign(PreloadScene::Id(1), StringView()));
    REQUIRE(scene.world.Abilities(component).GiveKit(ref));
    StringBuilder<TextBytes> text(scene.world.system);
    REQUIRE(DescribeAbilities(*scene.world.world, component, text));
    CHECK(text.View().Find("kits\n  1 ") != IndexNone &&
          text.View().Find(": loading\n") != IndexNone);
}

// 수치의 변경은 붙은 순서이고, 듣지 않는 것과 단계도 적는다.
TEST(AbilityDescribe_TellsEveryChangeOfAnAttribute) {
    DescribeScene scene;
    const ObjectHandle slow = scene.Endless(scene.Change("health", AttributeOp::Multiply, 0.5f));
    const ObjectHandle rooted = scene.Endless(scene.assets.Effect());
    const ObjectHandle change = scene.assets.Modifier(rooted, "health", AttributeOp::AddFinal,
                                                      scene.assets.Leveled(rooted, 7.5f));
    EffectModifier& modifier = scene.assets.Get<EffectModifier>(change);
    scene.assets.AddTag(modifier.targetTags.required, "State.Rooted");
    modifier.channel = 2;
    const AbilityEffectHandle first = scene.Apply(slow);
    const AbilityEffectHandle second = scene.Apply(rooted);
    StringBuilder<> slowName(scene.world.system);
    scene.AppendName(slow, slowName);
    StringBuilder<> rootedName(scene.world.system);
    scene.AppendName(rooted, rootedName);
    scene.Describe();
    CHECK(scene.Says("  TestVitalsSet.health 50 (base 100)"));
    CHECK(scene.SaysFormat("    Multiply 0.5 from {} (effect {})", slowName.View(), first.serial));
    CHECK(scene.SaysFormat("    AddFinal 7.5 in channel 2 from {} (effect {}) (off)",
                           rootedName.View(), second.serial));
    scene.AddOwned("State.Rooted");
    scene.Describe();
    CHECK(scene.Says("  TestVitalsSet.health 57.5 (base 100)") && scene.Lacks("(off)"));
}

// 켜져 있어도 값에 들지 않는 변경이 있다.
TEST(AbilityDescribe_MarksTheChangesThatAreNotCounted) {
    DescribeScene scene;
    REQUIRE(scene.Abilities().AddAttributeSet<TestPowerSet>());
    const auto slow = [&](float amount) noexcept {
        const ObjectHandle effect = scene.Endless(scene.assets.Effect());
        const ObjectHandle change = scene.assets.Modifier(effect, "moveSpeed", AttributeOp::Add,
                                                          scene.assets.Leveled(effect, amount));
        scene.assets.Get<EffectModifier>(change).attribute.set =
            ClassRef<AttributeSet>::Of<TestPowerSet>();
        return scene.Apply(effect).serial;
    };
    const uint64 strong = slow(-30.0f);
    const uint64 weak = slow(-20.0f);
    (void)scene.Apply(scene.Endless(scene.Change("health", AttributeOp::Add, -25.0f)));
    (void)scene.Apply(scene.Endless(scene.Change("health", AttributeOp::Override, 40.0f)));
    scene.Describe();
    CHECK(scene.Says("  TestPowerSet.moveSpeed 570 (base 600)"));
    CHECK(scene.Says("  TestVitalsSet.health 40 (base 100)"));
    const auto ends = [&](StringView start, uint64 effect, StringView end) noexcept {
        StringBuilder<> tail(scene.world.system);
        tail.AppendFormat("(effect {}){}", effect, end);
        StringView rest = scene.text.View();
        StringView line;
        StringView after;
        while (rest.Split("\n", line, after)) {
            if (line.StartsWith(start) && line.Contains(tail.View()) &&
                line.Contains("(not counted)") != end.IsEmpty()) {
                return true;
            }

            rest = after;
        }

        printf("  the text is\n%s", scene.text.CString());
        return false;
    };
    CHECK(ends("    Add -30 from ", strong, {}));
    CHECK(ends("    Add -20 from ", weak, " (not counted)"));
    CHECK(ends("    Add -25 from ", weak + 1, " (not counted)"));
    CHECK(ends("    Override 40 from ", weak + 2, {}));
}

// 빼는 가운데의 능력은 읽고 있는 것이 아니다.
TEST(AbilityDescribe_TellsAnAbilityBeingRemoved) {
    DescribeScene scene;
    const AbilityHandle ability = scene.Give(scene.Definition());
    StringBuilder<> expected(scene.world.system);
    expected.AppendFormat("  {} {}: level 1, being removed", ability.serial,
                          scene.Abilities().AbilityData(ability)->name);
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Removed) {
            scene.Describe();
        }
    });
    REQUIRE(scene.Abilities().RemoveAbility(ability));
    CHECK(scene.Says(expected.View()));
    scene.probe.hook.Reset();
}

TEST(AbilityDescribe_TellsTheTimeAndTheInhibitionOfAnEffect) {
    DescribeScene scene;
    const ObjectHandle timed = scene.Change("mana", AttributeOp::Add, 1.0f);
    scene.assets.SetDuration(timed, 5.0f);
    scene.assets.Edit(timed).period.value = 2.0f;
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(timed).ongoing.ignored,
                        "State.Rooted");
    const AbilityEffectHandle effect = scene.Apply(timed);
    StringBuilder<> name(scene.world.system);
    scene.AppendName(timed, name);
    REQUIRE(scene.world.Frame(1.0));
    scene.Describe();
    CHECK(scene.SaysFormat("  {} {}: level 1, 4.0 of 5.0 s left, next period in 1.0 s",
                           effect.serial, name.View()));
    scene.AddOwned("State.Rooted");
    scene.Describe();
    CHECK(scene.SaysFormat("  {} {}: level 1, 4.0 of 5.0 s left, next period in 1.0 s, inhibited "
                           "by its tag conditions",
                           effect.serial, name.View()));

    // 다음 주기는 6초인데 효과는 5초에 끝난다.
    REQUIRE(scene.world.Frame(3.5));
    scene.Describe();
    CHECK(scene.Lacks("next period") && scene.Mentions(" 0.5 of 5.0 s left"));
}

// 능력마다 레벨, 도는 수, 대기, 입력, 준 효과를 적는다.
TEST(AbilityDescribe_TellsTheStateOfAnAbility) {
    DescribeScene scene;
    const ObjectHandle many = scene.Definition();
    scene.Edit(many).instancing = AbilityInstancing::PerExecution;
    const ObjectHandle giver = scene.Endless(scene.assets.Effect());
    EffectGrantAbilities& rule = scene.assets.AddRule<EffectGrantAbilities>(giver);
    const ObjectHandle grant = scene.assets.Sub<EffectAbilityGrant>(rule.Handle());
    scene.assets.Link<EffectAbilityGrant>(
        grant, scene.assets.Get<EffectAbilityGrant>(grant).ability, many);
    scene.assets.Get<EffectAbilityGrant>(grant).level.value = 3.0f;
    scene.assets.Append<EffectGrantAbilities>(rule.Handle(), rule.grants, grant);
    const AbilityEffectHandle effect = scene.Apply(giver);
    const ObjectHandle dash = scene.Definition();
    const ObjectHandle cooldown = scene.assets.Effect();
    scene.assets.SetDuration(cooldown, 3.0f);
    scene.Grant(cooldown, "State.Stunned.Long");
    scene.assets.SetCooldown(dash, cooldown);
    scene.Edit(dash).inputStart = AbilityInputStart::Never;
    const tags::TagId input = scene.world.Tag("Input.Dash");
    const AbilityHandle cooling = scene.Give(dash, 1.0f, {.inputTag = input});
    (void)scene.Apply(cooldown);
    REQUIRE(scene.world.Frame(1.0));
    REQUIRE(scene.Abilities().PressInput(input));
    Array<AbilityHandle> given(scene.world.system);
    REQUIRE(scene.Abilities().GivenAbilities(given));
    REQUIRE(given.Size() == 2);
    CHECK(scene.Started(given[0]) && scene.Started(given[0]));
    scene.Describe();
    CHECK(scene.SaysFormat("  {} {}: level 3, running 2 times, from effect {}", given[0].serial,
                           scene.Abilities().AbilityData(given[0])->name, effect.serial));
    CHECK(scene.SaysFormat("  {} {}: level 1, cooldown 2.0 of 3.0 s, input Input.Dash (pressed)",
                           cooling.serial, scene.Abilities().AbilityData(cooling)->name));
}

// 태그는 준 쪽마다 세고, 막은 것도 적는다.
TEST(AbilityDescribe_TellsWhoGaveATag) {
    DescribeScene scene;
    const ObjectHandle first = scene.Endless(scene.assets.Effect());
    scene.Grant(first, "State.Rooted");
    const ObjectHandle second = scene.Endless(scene.assets.Effect());
    scene.Grant(second, "State.Rooted");
    const ObjectHandle definition = scene.Definition();
    scene.assets.AddTag(scene.Edit(definition).ownedTags, "State.Rooted");
    scene.assets.AddTag(scene.Edit(definition).blockAbilities, "Ability.Dash");
    CHECK(scene.Started(scene.Give(definition)));
    (void)scene.Apply(first);
    (void)scene.Apply(second);
    REQUIRE(scene.Abilities().AddLooseTag(scene.world.Tag("State.Rooted"), 3));
    REQUIRE(scene.Abilities().BlockAbilities(scene.Tags({"Ability.Dash", "Team"})));
    REQUIRE(scene.Abilities().BlockInput(scene.world.Tag("Input.Dash")));
    REQUIRE(scene.Abilities().SetActivationInhibited(true));
    scene.Describe();
    CHECK(scene.Says("  State.Rooted: code 3, effects 2, abilities 1"));
    CHECK(scene.Says("blocked ability tags\n  Ability.Dash: code 1, abilities 1\n  Team: code 1"));
    CHECK(scene.Says("blocked inputs\n  Input.Dash: 1"));
    const uint32 slot = scene.Abilities().OwnerActor().slot;
    CHECK(scene.SaysFormat("owner Actor#{}, avatar Actor#{}, activation inhibited", slot, slot));
}

TEST(AbilityDescribe_FailsWithoutChangingTheText) {
    DescribeScene scene;
    scene.text.Append(Before);
    CHECK(DescribeAbilities(*scene.world.world, {}, scene.text).Error() == ErrorCode::NotFound);
    const ObjectHandle gone = scene.component;
    scene.recording.Reset();
    scene.LeaveNow();
    CHECK(DescribeAbilities(*scene.world.world, gone, scene.text).Error() == ErrorCode::NotFound);
    CHECK(scene.text.View() == Before);
}

TEST(AbilityDescribe_SurvivesOutOfMemory) {
    DescribeScene scene;
    (void)scene.Apply(scene.Endless(scene.Change("health", AttributeOp::Add, -25.0f)));
    scene.Describe();
    uint32 failures = 0;
    bool finished = false;
    NFailAllocator memory(scene.world.system);
    for (uint32 attempt = 1; !finished; ++attempt) {
        StringBuilder<> out(memory);
        REQUIRE(out.TryAppend(Before));
        memory.FailOnAttempt(attempt);
        const auto described = DescribeAbilities(*scene.world.world, scene.component, out);
        finished = memory.Attempts() < attempt;
        memory.DisableFailure();
        if (described) {
            CHECK(out.View().SliceBytes(Before.ByteCount(), scene.text.ByteCount()) ==
                  scene.text.View());
        } else {
            CHECK(described.Error() == ErrorCode::OutOfMemory && out.View() == Before);
            ++failures;
        }
    }

    CHECK(failures != 0);
}

TEST(AbilityExplain_WritesEveryCondition) {
    DescribeScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.assets.SetCost(definition, scene.Change("mana", AttributeOp::Add, -20.0f));
    const AbilityHandle ability =
        scene.Give(definition, 1.0f, {.inputTag = scene.world.Tag("Input.Dash")});
    CHECK(scene.Explain(ability) == AbilityFailure::None);
    StringBuilder<> expected(scene.world.system);
    expected.AppendFormat("{} (ability {}) can start\n",
                          scene.Abilities().AbilityData(ability)->name, ability.serial);
    expected.AppendFormat("  ok      avatar: Actor#{}\n", scene.Abilities().AvatarActor().slot);
    expected.Append("  ok      activation is allowed\n"
                    "  ok      not running\n"
                    "  ok      cooldown\n"
                    "  ok      cost: needs 20 of TestVitalsSet.mana, has 50\n"
                    "  ok      extra cost\n"
                    "  ok      ability tags\n"
                    "  ok      owner tags\n"
                    "  ok      input\n"
                    "  ok      CanActivate\n");
    const bool matches = scene.text.View() == expected.View();
    CHECK(matches);
    if (!matches) {
        printf("  the text is\n%s", scene.text.CString());
    }
}

// 첫 까닭에서 멈추지 않는다.
TEST(AbilityExplain_TellsEveryReasonAtOnce) {
    DescribeScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.assets.SetCost(definition, scene.Change("mana", AttributeOp::Add, -20.0f));
    const ObjectHandle cooldown = scene.assets.Effect();
    scene.assets.SetDuration(cooldown, 3.0f);
    scene.Grant(cooldown, "State.Stunned.Long");
    scene.assets.SetCooldown(definition, cooldown);
    scene.assets.AddTag(scene.Edit(definition).abilityTags, "Ability.Dash");
    scene.assets.AddTag(scene.Edit(definition).activation.required, "Team");
    scene.assets.AddTag(scene.Edit(definition).activation.ignored, "State.Rooted");
    const AbilityHandle ability =
        scene.Give(definition, 1.0f, {.inputTag = scene.world.Tag("Input.Dash")});
    (void)scene.Apply(cooldown);
    REQUIRE(scene.world.Frame(1.0));
    REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.mana, 5.0f));
    scene.AddOwned("State.Rooted");
    REQUIRE(scene.Abilities().BlockAbilities(scene.Tags({"Ability"})));
    REQUIRE(scene.Abilities().BlockInput(scene.world.Tag("Input")));
    REQUIRE(scene.Abilities().SetActivationInhibited(true));
    SetProbe(scene, scene.probe.affordsExtra, [](const TestAbility&) noexcept { return false; });
    scene.probe.allows = false;
    scene.probe.reason = scene.world.Tag("Team");
    CHECK(scene.Explain(ability) == AbilityFailure::Inhibited);
    CHECK(scene.SaysFormat("{} (ability {}) can't start: Inhibited",
                           scene.Abilities().AbilityData(ability)->name, ability.serial));
    CHECK(scene.Says("  BLOCKED activation of all abilities is inhibited"));
    CHECK(scene.Says("  ok      not running"));
    CHECK(scene.Says("  BLOCKED cooldown: 2.0 of 3.0 s left (State.Stunned.Long)"));
    CHECK(scene.Says("  BLOCKED cost: needs 20 of TestVitalsSet.mana, has 5"));
    CHECK(scene.Says("  BLOCKED extra cost: CanPayExtraCost refused"));
    CHECK(scene.Says("  BLOCKED ability tags: blocked by Ability"));
    CHECK(scene.Says("  BLOCKED owner tags: has State.Rooted\n  BLOCKED owner tags: needs Team"));
    CHECK(scene.Says("  BLOCKED input: Input.Dash is blocked"));
    CHECK(scene.Says("  BLOCKED CanActivate refused: Ability.ActivateFail.Rejected, Team"));
}

// 막는 것들을 어떻게 겹쳐도 첫 까닭은 CanActivate의 답과 같다.
TEST(AbilityExplain_AlwaysAgreesWithCanActivate) {
    enum Block : uint32 {
        Inhibited = 1u << 0,
        Cooldown = 1u << 1,
        Cost = 1u << 2,
        ExtraCost = 1u << 3,
        AbilityTag = 1u << 4,
        OwnerTag = 1u << 5,
        MissingTag = 1u << 6,
        Input = 1u << 7,
        Refused = 1u << 8,
        Everything = (1u << 9) - 1u,
    };
    DescribeScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    scene.assets.SetCost(definition, scene.Change("mana", AttributeOp::Add, -20.0f));
    const ObjectHandle cooldown = scene.Endless(scene.assets.Effect());
    scene.Grant(cooldown, "State.Stunned.Long");
    scene.assets.SetCooldown(definition, cooldown);
    scene.assets.AddTag(scene.Edit(definition).abilityTags, "Ability.Dash");
    scene.assets.AddTag(scene.Edit(definition).activation.required, "Team");
    scene.assets.AddTag(scene.Edit(definition).activation.ignored, "State.Rooted");
    const tags::TagId input = scene.world.Tag("Input.Dash");
    const AbilityHandle ability = scene.Give(definition, 1.0f, {.inputTag = input});
    AbilitySystemComponent& abilities = scene.Abilities();
    const tags::TagIdSet blocked = scene.Tags({"Ability.Dash"});
    const tags::TagId stunned = scene.world.Tag("State.Stunned.Long");
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    const tags::TagId team = scene.world.Tag("Team");
    bool affords = true;
    SetProbe(scene, scene.probe.affordsExtra,
             [&affords](const TestAbility&) noexcept { return affords; });
    uint32 lines = 0;
    for (uint32 blocks = 0; blocks <= Everything; ++blocks) {
        const auto on = [blocks](uint32 block) noexcept { return (blocks & block) != 0; };
        REQUIRE(abilities.SetActivationInhibited(on(Inhibited)));
        REQUIRE(abilities.SetAttributeBase(scene.keys.mana, on(Cost) ? 19.0f : 20.0f));
        affords = !on(ExtraCost);
        scene.probe.allows = !on(Refused);
        if (on(Cooldown)) {
            REQUIRE(abilities.AddLooseTag(stunned));
        }

        if (on(AbilityTag)) {
            REQUIRE(abilities.BlockAbilities(blocked));
        }

        if (on(OwnerTag)) {
            REQUIRE(abilities.AddLooseTag(rooted));
        }

        if (!on(MissingTag)) {
            REQUIRE(abilities.AddLooseTag(team));
        }

        if (on(Input)) {
            REQUIRE(abilities.BlockInput(input));
        }

        // 두 답이 다르면 Explain이 Fatal이다.
        const AbilityFailure failure = scene.Explain(ability);
        CHECK((failure == AbilityFailure::None) == (blocks == 0));
        // 막는 것마다 한 줄이다.
        uint32 expected = 0;
        for (uint32 block = Inhibited; block <= Refused; block <<= 1) {
            expected += on(block) ? 1u : 0u;
        }

        uint32 found = 0;
        StringView rest = scene.text.View();
        StringView line;
        StringView after;
        while (rest.Split("\n", line, after)) {
            found += line.StartsWith("  BLOCKED ") ? 1u : 0u;
            rest = after;
        }

        CHECK(found == expected);
        lines += found;
        if (on(Cooldown)) {
            REQUIRE(abilities.RemoveLooseTag(stunned));
        }

        if (on(AbilityTag)) {
            REQUIRE(abilities.UnblockAbilities(blocked));
        }

        if (on(OwnerTag)) {
            REQUIRE(abilities.RemoveLooseTag(rooted));
        }

        if (!on(MissingTag)) {
            REQUIRE(abilities.RemoveLooseTag(team));
        }

        if (on(Input)) {
            REQUIRE(abilities.UnblockInput(input));
        }
    }

    // 조건 아홉이 조합의 절반에서 막는다.
    CHECK(lines == 9 * 256 && logs.Took(0));
}

// 몸 Actor가 없으면 능력의 코드를 부르지 않고 나머지 조건만 본다.
TEST(AbilityExplain_AsksNothingWithoutAnAvatar) {
    DescribeScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.assets.AddTag(scene.Edit(definition).activation.required, "Team");
    const AbilityHandle ability = scene.Give(definition);
    const ObjectHandle body = scene.world.Spawn();
    REQUIRE(scene.Abilities().SetActors({}, body));
    REQUIRE(scene.world.world->DestroyActor(body));
    REQUIRE(scene.world.world->Settle());
    scene.journal.Clear();
    CHECK(scene.Explain(ability) == AbilityFailure::NoAvatar && scene.journal.Took(""));
    CHECK(scene.Says("  BLOCKED there is no avatar Actor"));
    CHECK(scene.Says("  BLOCKED owner tags: needs Team"));
    CHECK(scene.Lacks("cost") && scene.Lacks("CanActivate"));
}

TEST(AbilityExplain_TellsARunningAbility) {
    DescribeScene scene;
    const AbilityHandle ability = scene.Give(scene.Definition());
    CHECK(scene.Started(ability));
    CHECK(scene.Explain(ability) == AbilityFailure::AlreadyActive);
    CHECK(scene.Says("  BLOCKED it is already running"));
    const ObjectHandle again = scene.Definition();
    scene.Edit(again).retrigger = true;
    const AbilityHandle second = scene.Give(again);
    CHECK(scene.Started(second));
    CHECK(scene.Explain(second) == AbilityFailure::None);
    CHECK(scene.Says("  ok      running, but it can start again"));
}

TEST(AbilityExplain_TellsWhyTheCostIsUnknown) {
    DescribeScene scene;
    AbilityLogs logs;
    // 쓰는 쪽이 크기를 넣지 않았다.
    const ObjectHandle unset = scene.assets.Effect();
    const ObjectHandle magnitude = scene.assets.Sub<CallerMagnitude>(unset);
    scene.assets.Get<CallerMagnitude>(magnitude).tag = scene.assets.Tag("Team");
    (void)scene.assets.Modifier(unset, "mana", AttributeOp::Add, magnitude);
    const ObjectHandle definition = scene.Definition();
    scene.assets.SetCost(definition, unset);
    const AbilityHandle ability = scene.Give(definition);
    StringBuilder<> name(scene.world.system);
    scene.AppendName(unset, name);
    CHECK(scene.Explain(ability) == AbilityFailure::Cost && logs.Took(0));
    CHECK(scene.SaysFormat("  BLOCKED cost: {} modifier 0: the caller did not set its value",
                           name.View()));

    // 소유자에게 없는 수치다.
    const ObjectHandle paid = scene.Definition();
    scene.assets.SetCost(paid, scene.Change("mana", AttributeOp::Add, -20.0f));
    const AbilityHandle other = scene.Give(paid);
    REQUIRE(scene.Abilities().RemoveAttributeSet(TypeIdOf<TestVitalsSet>()));
    CHECK(scene.Explain(other) == AbilityFailure::Cost && logs.Took(0));
    CHECK(scene.text.View().Find("changes an attribute the owner doesn't have") != IndexNone);
}

// 앞의 조건이 막았으면 뒤에서 묻지 못한 것도 줄로 적는다. 막지 않았으면 그 오류를 돌려준다.
TEST(AbilityExplain_KeepsTheErrorOfTheAbility) {
    DescribeScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.assets.SetCost(definition, scene.Change("mana", AttributeOp::Add, -20.0f));
    const AbilityHandle ability = scene.Give(definition);
    SetProbe(scene, scene.probe.prepareCost, [](const TestAbility&, AbilityEffectSpec&) noexcept {
        return Result<void>::Failure(ErrorCode::Unsupported);
    });
    scene.text.Append(Before);
    CHECK(scene.Abilities().CanActivate(ability).Error() == ErrorCode::Unsupported);
    CHECK(scene.Abilities().ExplainActivation(ability, scene.text).Error() ==
          ErrorCode::Unsupported);
    CHECK(scene.text.View() == Before);
    REQUIRE(scene.Abilities().SetActivationInhibited(true));
    CHECK(scene.Explain(ability) == AbilityFailure::Inhibited);
    CHECK(scene.Says("  BLOCKED cost: can't be checked (Unsupported)"));
}

// 묻는 동안 능력이 빠져도 CanActivate와 같은 답이다.
TEST(AbilityExplain_AnswersWhenTheAbilityLeaves) {
    enum class Asker : uint8 {
        Cost,
        ExtraCost,
        CanActivate,
    };
    for (const Asker asker : {Asker::Cost, Asker::ExtraCost, Asker::CanActivate}) {
        for (const bool inhibited : {false, true}) {
            for (const bool explains : {false, true}) {
                DescribeScene scene;
                const ObjectHandle definition = scene.Definition();
                scene.assets.SetCost(definition, scene.Change("mana", AttributeOp::Add, -20.0f));
                const AbilityHandle ability = scene.Give(definition);
                REQUIRE(scene.Abilities().SetActivationInhibited(inhibited));
                auto watcher = AbilitySystemComponent::TagWatcher::TryCreate(
                    scene.world.system, [&](const TagCountChange&) noexcept {
                        CHECK(scene.Abilities().RemoveAbility(ability));
                    });
                REQUIRE(watcher);
                const auto watch = scene.Abilities().WatchTag(
                    scene.world.Tag("Team"), TagWatchKind::Presence, Move(watcher.Value()));
                REQUIRE(watch);
                const auto leave = [&]() noexcept { scene.AddOwned("Team"); };
                SetProbe(scene, scene.probe.prepareCost,
                         [&](const TestAbility&, AbilityEffectSpec&) noexcept {
                             if (asker == Asker::Cost) {
                                 leave();
                             }

                             return Result<void>::Success();
                         });
                SetProbe(scene, scene.probe.affordsExtra, [&](const TestAbility&) noexcept {
                    if (asker == Asker::ExtraCost) {
                        leave();
                    }

                    return true;
                });
                SetProbe(scene, scene.probe.whileAsked, [&](const TestAbility&) noexcept {
                    if (asker == Asker::CanActivate) {
                        leave();
                    }
                });
                const auto answer = explains
                                        ? scene.Abilities().ExplainActivation(ability, scene.text)
                                        : scene.Abilities().CanActivate(ability);
                // 막혔으면 CanActivate는 능력에 묻지 않으므로 능력이 남는다.
                CHECK(scene.Abilities().HasAbility(ability) == (inhibited && !explains));
                if (inhibited) {
                    CHECK(answer && answer.Value() == AbilityFailure::Inhibited);
                    CHECK(!explains ||
                          scene.Mentions("the ability was removed while it was asked"));
                } else {
                    CHECK(answer.Error() == ErrorCode::NotFound && scene.text.View().IsEmpty());
                }

                scene.probe.prepareCost.Reset();
                scene.probe.affordsExtra.Reset();
                scene.probe.whileAsked.Reset();
            }
        }
    }
}

// 같은 수치의 비용은 모두 더해 한 줄이고, 수치마다 한 줄이다. 막혔으면 막은 것만 적는다.
TEST(AbilityExplain_AddsUpTheCostOfAnAttribute) {
    DescribeScene scene;
    const ObjectHandle cost = scene.Change("mana", AttributeOp::Add, -20.0f);
    (void)scene.assets.Modifier(cost, "health", AttributeOp::Add,
                                scene.assets.Leveled(cost, -5.0f));
    (void)scene.assets.Modifier(cost, "mana", AttributeOp::Add, scene.assets.Leveled(cost, -10.0f));
    const ObjectHandle definition = scene.Definition();
    scene.assets.SetCost(definition, cost);
    const AbilityHandle ability = scene.Give(definition);
    CHECK(scene.Explain(ability) == AbilityFailure::None);
    CHECK(scene.Says("  ok      cost: needs 30 of TestVitalsSet.mana, has 50\n"
                     "  ok      cost: needs 5 of TestVitalsSet.health, has 100"));
    REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.mana, 25.0f));
    CHECK(scene.Explain(ability) == AbilityFailure::Cost);
    CHECK(scene.Says("  BLOCKED cost: needs 30 of TestVitalsSet.mana, has 25"));
    CHECK(scene.Lacks("health"));

    // 여섯 자리로는 같아 보이는 수다.
    REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.mana, 29.99999f));
    CHECK(scene.Explain(ability) == AbilityFailure::Cost);
    CHECK(scene.Mentions("needs 30 of TestVitalsSet.mana, has 30 (") &&
          scene.Mentions(" too little)\n"));
}

// 태그 조건이 맞는 변경이 없으면 지금은 공짜다.
TEST(AbilityExplain_TellsACostThatIsFreeNow) {
    DescribeScene scene;
    const ObjectHandle cost = scene.assets.Effect();
    const ObjectHandle change =
        scene.assets.Modifier(cost, "mana", AttributeOp::Add, scene.assets.Leveled(cost, -20.0f));
    scene.assets.AddTag(scene.assets.Get<EffectModifier>(change).targetTags.required, "Team");
    const ObjectHandle definition = scene.Definition();
    scene.assets.SetCost(definition, cost);
    const AbilityHandle ability = scene.Give(definition);
    REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.mana, 5.0f));
    CHECK(scene.Explain(ability) == AbilityFailure::None && scene.Says("  ok      cost: free now"));
    scene.AddOwned("Team");
    CHECK(scene.Explain(ability) == AbilityFailure::Cost);
}

TEST(AbilityExplain_TellsATagQueryThatDoesNotMatch) {
    DescribeScene scene;
    const ObjectHandle definition = scene.Definition();
    const tags::Tag team = scene.assets.Tag("Team");
    REQUIRE(tags::TryMakeTagQuery(tags::TagQueryExpressionType::NoTagsMatch,
                                  Span<const tags::Tag>(&team, 1),
                                  scene.Edit(definition).activation.query));
    const AbilityHandle ability = scene.Give(definition);
    CHECK(scene.Explain(ability) == AbilityFailure::None && scene.Says("  ok      owner tags"));
    scene.AddOwned("Team");
    CHECK(scene.Explain(ability) == AbilityFailure::TagsMissing);
    CHECK(scene.Says("  BLOCKED owner tags: the tag query doesn't match"));
}

TEST(AbilityExplain_IsRefusedLikeCanActivate) {
    DescribeScene scene;
    const AbilityHandle ability = scene.Give(scene.Definition());
    scene.text.Append(Before);
    ErrorCode inside = ErrorCode::None;
    SetProbe(scene, scene.probe.whileAsked, [&](const TestAbility&) noexcept {
        inside = scene.Abilities().ExplainActivation(ability, scene.text).Error();
    });
    CHECK(scene.Abilities().CanActivate(ability) && inside == ErrorCode::Busy);
    scene.probe.whileAsked.Reset();
    REQUIRE(scene.Abilities().RemoveAbility(ability));
    CHECK(scene.Abilities().ExplainActivation(ability, scene.text).Error() == ErrorCode::NotFound);
    CHECK(scene.Abilities().ExplainActivation({}, scene.text).Error() == ErrorCode::NotFound);
    CHECK(scene.text.View() == Before);
}

// 막는 것이 없을 때와 비용이 막을 때다. 성공이면 글도 온전하다.
TEST(AbilityExplain_SurvivesOutOfMemory) {
    for (const float mana : {50.0f, 5.0f}) {
        DescribeScene scene;
        const ObjectHandle definition = scene.Definition();
        scene.assets.SetCost(definition, scene.Change("mana", AttributeOp::Add, -20.0f));
        const AbilityHandle ability = scene.Give(definition);
        REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.mana, mana));
        const AbilityFailure failure = scene.Explain(ability);
        CHECK(failure == (mana < 20.0f ? AbilityFailure::Cost : AbilityFailure::None));
        StringBuilder<TextBytes> whole(scene.world.system);
        whole.Append(Before).Append(scene.text.View());
        uint32 failures = 0;
        bool finished = false;
        for (uint32 attempt = 1; !finished; ++attempt) {
            scene.text.Clear();
            scene.text.Append(Before);
            scene.world.memory.FailOnAttempt(attempt);
            const auto explained = scene.Abilities().ExplainActivation(ability, scene.text);
            finished = scene.world.memory.Attempts() < attempt;
            scene.world.memory.DisableFailure();
            if (explained && explained.Value() == failure) {
                // 앞에서 막힌 뒤의 실패는 묻지 못했다는 줄이 된다.
                CHECK(scene.text.View() == whole.View() || scene.Mentions("(OutOfMemory)\n"));
            } else {
                CHECK(explained.Error() == ErrorCode::OutOfMemory && scene.text.View() == Before);
                ++failures;
            }
        }

        CHECK(failures != 0 && scene.text.View() == whole.View());
    }
}

TEST(AbilityExplain_WaitsForTheAsset) {
    GrantPreloadScene scene;
    (void)scene.assets.Definition();
    scene.Publish();
    const ObjectHandle component = scene.world.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.world.Abilities(component);
    const auto given = abilities.GiveAbility(scene.Ability(PreloadScene::Id(1)), 2.0f);
    REQUIRE(given);
    StringBuilder<TextBytes> text(scene.world.system);
    const auto early = abilities.ExplainActivation(given.Value(), text);
    CHECK(early && early.Value() == AbilityFailure::NotReady);
    // 읽기 전에도 경로로 부른다.
    StringBuilder<> path(scene.world.system);
    path.AppendFormat("/Game/P{}", ability_test::EffectScene::FirstPackage + 1);
    StringBuilder<> expected(scene.world.system);
    expected.AppendFormat("{} (ability 1) can't start: NotReady\n"
                          "  BLOCKED its assets aren't ready yet\n",
                          path.View());
    CHECK(text.View() == expected.View());
    text.Clear();
    REQUIRE(DescribeAbilities(*scene.world.world, component, text));
    expected.Clear();
    expected.AppendFormat("  1 {}: level 2, loading\n", path.View());
    CHECK(text.View().Find(expected.View()) != IndexNone);
    scene.Settle();
    text.Clear();
    const auto ready = abilities.ExplainActivation(given.Value(), text);
    CHECK(ready && ready.Value() == AbilityFailure::None);
    CHECK(text.View().StartsWith(path.View()));
}

} // namespace ability_describe_tests_file

} // namespace rocks::test
