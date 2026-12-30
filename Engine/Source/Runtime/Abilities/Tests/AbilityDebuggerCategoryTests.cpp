#include "../../GameplayDebugger/Tests/DebuggerPanel.h"
#include "../Private/Debugger/AbilitiesDebuggerCategories.h"
#include "AbilityListTestSupport.h"

#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 게임플레이 디버거의 Abilities 항목 시험이다(Docs/Design/GameplayDebugger 4.3절).
namespace rocks::test {

namespace ability_debugger_category_tests_file {

namespace {

using ability_test::AbilityListScene;
using gameplay_debugger_test::DebuggerPanel;
using gameplay_debugger_test::NameOf;

// 부분을 켜고 끄는 키의 번호다.
constexpr usize TagsKey = 0;
constexpr usize AbilitiesKey = 1;
constexpr usize EffectsKey = 2;
constexpr usize AttributesKey = 3;
constexpr usize KeyCount = 4;
constexpr Color OffColor(128, 128, 128);

struct PanelScene : AbilityListScene {
    PanelScene() noexcept : panel(detail::AbilitiesDebuggerCategories(), "Abilities") {
    }

    ObjectHandle Actor() noexcept {
        return Abilities().OwnerActor();
    }

    void Collect() noexcept {
        panel.Collect(*world.world, Actor());
    }

    void Press(usize key) noexcept {
        panel.Press(*world.world, Actor(), key);
    }

    // key의 부분만 보이게 한다.
    void ShowOnly(usize key) noexcept {
        for (usize other = 0; other < KeyCount; ++other) {
            if (other != key) {
                Press(other);
            }
        }
    }

    // 수치 하나를 바꾸는 끝이 없는 효과다.
    ObjectHandle Change(StringView attribute, float amount) noexcept {
        const ObjectHandle effect = assets.Effect();
        (void)assets.Modifier(effect, attribute, AttributeOp::Add, assets.Leveled(effect, amount));
        assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
        return effect;
    }

    void Apply(ObjectHandle effect, float level = 1.0f, ObjectHandle instigator = {}) noexcept {
        AbilityEffectContext context = Abilities().MakeEffectContext();
        if (!instigator.IsNull()) {
            context.instigator = instigator;
        }

        const auto spec = Abilities().MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root,
                                                     level, Move(context));
        if (!spec || !Abilities().ApplyEffect(spec.Value())) {
            platform::Fatal("Test effect could not be applied");
        }
    }

    // 효과의 이름이다. 시험의 에셋은 이름이 없어 에셋 id다.
    void AppendName(ObjectHandle effect, StringBuilderBase& out) noexcept {
        out.Append(assets.Built(effect)->Effect(AbilityTemplateSet::Root).name.View());
    }

    DebuggerPanel panel;
};

} // namespace

TEST(AbilityDebugger_IsOfferedByTheModule) {
    const Span<const GameplayDebuggerCategoryType> types = detail::AbilitiesDebuggerCategories();
    REQUIRE(types.Size() == 1);
    CHECK(types[0].name == "Abilities" && types[0].slot == GameplayDebuggerAnySlot);
    CHECK(!types[0].enabledByDefault && types[0].needsTarget);
    REQUIRE(types[0].keys.Size() == KeyCount);
    for (const GameplayDebuggerKey& key : types[0].keys) {
        CHECK(key.shift && !key.control && !key.alt && !key.help.IsEmpty());
    }
}

// 능력 컴포넌트가 없는 Actor와 없어진 대상이다.
TEST(AbilityDebugger_ShowsTargetsWithoutAbilities) {
    PanelScene scene;
    const ObjectHandle plain = scene.world.Spawn();
    scene.panel.Collect(*scene.world.world, plain);
    CHECK(scene.panel.LineCount() == 1 && scene.panel.Says(0, "Ability system: none"));
    REQUIRE(scene.world.world->DestroyActor(plain) && scene.world.world->Settle());
    scene.panel.Collect(*scene.world.world, plain);
    CHECK(scene.panel.LineCount() == 1 && scene.panel.Says(0, "Ability system: none"));
}

// 키마다 부분 하나를 켜고 끈다. 끈 부분의 이름은 회색이다.
TEST(AbilityDebugger_TogglesItsParts) {
    PanelScene scene;
    const char* const titles[] = {"Owned tags: ", "Abilities: ", "Effects: ", "Attributes: "};
    const char* const names[] = {"Tags", "Abilities", "Effects", "Attributes"};
    scene.Collect();
    CHECK(scene.panel.Says(
        0, "[Shift+1] Tags  [Shift+2] Abilities  [Shift+3] Effects  [Shift+4] Attributes"));
    for (usize key = 0; key < KeyCount; ++key) {
        CHECK(scene.panel.FindLine(titles[key]) < scene.panel.LineCount());
        CHECK(scene.panel.RunColor(0, names[key]) == Color::Green());
        scene.Press(key);
        scene.Collect();
        CHECK(scene.panel.FindLine(titles[key]) == scene.panel.LineCount());
        CHECK(scene.panel.RunColor(0, names[key]) == OffColor);
    }

    CHECK(scene.panel.LineCount() == 1);
    scene.Press(EffectsKey);
    scene.Collect();
    CHECK(scene.panel.LineCount() == 2 && scene.panel.Says(1, "Effects: 0"));
}

// 여러 번 받은 태그에는 수가 붙고, 긴 목록은 줄이 바뀐다.
TEST(AbilityDebugger_ShowsTheOwnedTags) {
    PanelScene scene;
    scene.ShowOnly(TagsKey);
    scene.Collect();
    CHECK(scene.panel.LineCount() == 2 && scene.panel.Says(1, "Owned tags: 0"));
    scene.AddOwned("Team");
    scene.AddOwned("Team");
    scene.AddOwned("State.Rooted");
    scene.Collect();
    CHECK(scene.panel.LineCount() == 3 && scene.panel.Says(1, "Owned tags: 2"));
    const bool teamFirst = scene.panel.FindLine("  Team") == 2;
    CHECK(
        scene.panel.Says(2, teamFirst ? "  Team (x2), State.Rooted" : "  State.Rooted, Team (x2)"));

    for (const char* const name :
         {"State.Stunned.Long", "Ability.Attack.Heavy", "Ability.Attack.Light",
          "Event.Hit.Critical", "Ability.ActivateFail.NotReady", "Ability.ActivateFail.NoAvatar"}) {
        scene.AddOwned(name);
    }

    scene.Collect();
    CHECK(scene.panel.Says(1, "Owned tags: 8"));
    CHECK(scene.panel.LineCount() > 3);
    usize shown = 0;
    for (usize line = 2; line < scene.panel.LineCount(); ++line) {
        StringBuilder<> text(scene.world.system);
        gameplay_debugger_test::ReadLine(scene.panel.report.Texts(), line, text);
        CHECK(text.View().StartsWith("  ") && !text.View().EndsWith(", "));
        CHECK(text.ByteCount() <= 100);
        ++shown;
        for (usize at = 0; at < text.ByteCount(); ++at) {
            shown += text.View().Data()[at] == ',' ? 1u : 0u;
        }
    }

    CHECK(shown == 8);
}

// 태그 사전이 없는 World다.
TEST(AbilityDebugger_WorldWithoutTags) {
    ability_test::AbilityScene scene(WorldKind::Game, false);
    const ObjectHandle component = scene.MakeWith<ability_test::TestVitalsSet>();
    DebuggerPanel panel(detail::AbilitiesDebuggerCategories(), "Abilities");
    panel.Collect(*scene.world, scene.Abilities(component).OwnerActor());
    CHECK(panel.Says(1, "Owned tags: not available"));
}

// 메모리가 모자라 빠진 것이 있으면 다 모으지 못했다고 한다. 수는 줄지 않는다.
TEST(AbilityDebugger_TellsWhenMemoryRunsOut) {
    // 항목이 할당자보다 먼저 사라진다.
    SystemAllocator system;
    NFailAllocator failing(system);
    PanelScene scene;
    (void)scene.Give(scene.Definition());
    auto made = detail::AbilitiesDebuggerCategories()[0].create(failing);
    REQUIRE(made.IsOk());
    scene.panel.category = Move(made.Value());
    failing.FailFromAttempt(1);
    for (const usize key : {AbilitiesKey, AttributesKey}) {
        // 이 부분만 본다.
        scene.ShowOnly(key);
        scene.panel.report.Clear();
        scene.panel.category->Collect(scene.panel.ContextOf(*scene.world.world, scene.Actor(), {}),
                                      scene.panel.report);
        CHECK(scene.panel.report.IsIncomplete());
        CHECK(
            scene.panel.Says(1, key == AbilitiesKey ? "Abilities: 1  active: 0" : "Attributes: 0"));
        scene.ShowOnly(key);
    }

    failing.DisableFailure();
    scene.Collect();
    CHECK(scene.panel.FindLine("Attributes: 3") != scene.panel.LineCount());
}

// 도는 능력은 하늘색이다. 준 물건, 1이 아닌 레벨, 재사용 대기가 붙는다.
TEST(AbilityDebugger_ShowsTheAbilities) {
    PanelScene scene;
    scene.ShowOnly(AbilitiesKey);
    const ObjectHandle weapon = scene.world.Spawn();
    const AbilityHandle running = scene.Give(scene.Definition(), 2.0f, {.sourceObject = weapon});
    CHECK(scene.Started(running));
    const ObjectHandle dash = scene.Definition();
    const ObjectHandle cooldown = scene.assets.Effect();
    scene.assets.SetDuration(cooldown, 3.0f);
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(cooldown).tags,
                        "State.Stunned.Long");
    scene.assets.SetCooldown(dash, cooldown);
    const AbilityHandle cooling = scene.Give(dash);
    scene.Apply(cooldown);
    REQUIRE(scene.world.Frame(1.0));
    scene.Collect();
    CHECK(scene.panel.LineCount() == 4);
    CHECK(scene.panel.Says(1, "Abilities: 2  active: 1"));
    // 이름 순서다. 시험의 이름은 에셋 id라 어느 쪽이 앞인지 정해져 있지 않다.
    const StringView runningName = scene.Abilities().AbilityData(running)->name.View();
    const StringView coolingName = scene.Abilities().AbilityData(cooling)->name.View();
    const usize runningLine = StringView::CompareBytes(runningName, coolingName) < 0 ? 2 : 3;
    const usize coolingLine = 5 - runningLine;
    const NameOf weaponName(*scene.world.world, weapon);
    CHECK(scene.panel.Says(runningLine, "  {}  source: {}  level: 2.00", runningName,
                           weaponName.View()));
    CHECK(scene.panel.Says(coolingLine, "  {}  cooldown: 2.00 / 3.00 s", coolingName));
    CHECK(scene.panel.RunColor(runningLine, runningName) == Color::Cyan());
    CHECK(scene.panel.RunColor(coolingLine, coolingName) == Color::Yellow());

    // 코드로 건 태그에는 끝나는 때가 없다.
    scene.AddOwned("State.Stunned.Long");
    REQUIRE(scene.Abilities().SetActivationInhibited(true));
    scene.Collect();
    CHECK(scene.panel.Says(coolingLine, "  {}  cooldown: INF", coolingName));
    CHECK(scene.panel.Says(1, "Abilities: 2  active: 1  activation inhibited"));
    CHECK(scene.panel.RunColor(1, "  activation inhibited") == Color::Red());
}

// 끝이 없는 효과, 억제된 효과, 다른 Actor가 건 효과다.
TEST(AbilityDebugger_ShowsTheEffects) {
    PanelScene scene;
    scene.ShowOnly(EffectsKey);
    const ObjectHandle endless = scene.Change("health", -5.0f);
    const ObjectHandle timed = scene.Change("mana", 1.0f);
    scene.assets.SetDuration(timed, 5.0f);
    scene.assets.Edit(timed).period.value = 2.0f;
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(timed).ongoing.ignored,
                        "State.Rooted");
    const ObjectHandle enemy = scene.world.Spawn();
    scene.Apply(endless);
    scene.Apply(timed, 3.0f, enemy);
    REQUIRE(scene.world.Frame(1.0));
    StringBuilder<> endlessName(scene.world.system);
    scene.AppendName(endless, endlessName);
    StringBuilder<> timedName(scene.world.system);
    scene.AppendName(timed, timedName);
    const NameOf enemyName(*scene.world.world, enemy);
    scene.Collect();
    CHECK(scene.panel.LineCount() == 4 && scene.panel.Says(1, "Effects: 2"));
    CHECK(scene.panel.Says(2, "  {}  duration: INF", endlessName.View()));
    CHECK(scene.panel.Says(3,
                           "  {}  source: {}  duration: 4.00 / 5.00 s  period: 2.00 s  "
                           "level: 3.00",
                           timedName.View(), enemyName.View()));

    scene.AddOwned("State.Rooted");
    scene.Collect();
    CHECK(scene.panel.RunColor(3, "!! ") == Color::Red());
    CHECK(scene.panel.Says(2, "  {}  duration: INF", endlessName.View()));
}

TEST(AbilityDebugger_ShowsTheStacksOfAnEffect) {
    PanelScene scene;
    scene.ShowOnly(EffectsKey);
    const ObjectHandle stacked = scene.Change("health", -5.0f);
    scene.assets.Edit(stacked).stacking = EffectStacking::ByTarget;
    scene.assets.Edit(stacked).stackLimit = 3;
    scene.Apply(stacked);
    scene.Apply(stacked);
    StringBuilder<> name(scene.world.system);
    scene.AppendName(stacked, name);
    scene.Collect();
    CHECK(scene.panel.LineCount() == 3);
    CHECK(scene.panel.Says(2, "  {}  duration: INF  stacks: 2", name.View()));
}

// 이름 순서로 한 줄에 셋씩이다. 바뀐 수치에는 *와 바탕 값이 붙는다.
TEST(AbilityDebugger_ShowsTheAttributes) {
    PanelScene scene;
    scene.ShowOnly(AttributesKey);
    scene.Apply(scene.Change("health", -25.0f));
    scene.Collect();
    REQUIRE(scene.panel.LineCount() == 3);
    CHECK(scene.panel.Says(1, "Attributes: 3"));
    CHECK(scene.panel.Says(2, "* TestVitalsSet.health: 75.00 [100.00]  TestVitalsSet.mana: 50.00"
                              "  TestVitalsSet.maxHealth: 100.00"));
    const DebugTextBatch& texts = scene.panel.report.Texts();
    usize placed = 0;
    for (const DebugTextRun& run : texts.RunsOf(texts.Lines()[2])) {
        placed += run.x > 0.0f ? 1u : 0u;
    }

    CHECK(placed == 2);
}

} // namespace ability_debugger_category_tests_file

} // namespace rocks::test
