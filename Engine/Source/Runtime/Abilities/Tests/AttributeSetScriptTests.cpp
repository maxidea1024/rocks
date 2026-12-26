#include "AbilityScriptTestSupport.h"

#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Abilities/AttributeSet.generated.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>

// Sparks로 만든 수치 묶음의 시험이다(Docs/Design/Abilities 9.6절).
namespace rocks::test {

namespace attribute_set_script_tests_file {

namespace {

using abilities_fixture::TestPowerSet;
using ability_test::AbilityLogs;
using ability_test::InitialValue;
using ability_test::NamedProgram;
using ability_test::ScriptAbilityScene;
using ability_test::SetSpec;

constexpr StringView Text =
    R"spark(// 부른 차례를 숫자로 적는다: 바탕값 1, 지금 값 2, 허락 3, 크기 4, 실행 5.
class WarriorSet : AttributeSet {
    @edit var Rage: AttributeValue = AttributeValue(BaseValue: 20.0);
    var MaxRage: AttributeValue = AttributeValue(BaseValue: 100.0);
    // 받은 피해다. 두 배의 분노가 된다.
    var Hurt: AttributeValue = AttributeValue();
    var Speed: AttributeValue = AttributeValue(BaseValue: 600.0);
    var Trace: int = 0;
    var Old: int32 = 0;
    var Now: int32 = 0;
    // 1이면 필드에 바로 쓴다.
    var Cheats: int32 = 0;

    fn Note(step: int) {
        Trace = Trace * 10 + step;
    }

    fn Whole(value: float32): int32 {
        return int32(Math.RoundToInt(float(value)));
    }

    override fn ReceiveClampBase(attribute: AttributeRef, value: float32): Result<float32> {
        if (IsAttribute(attribute, "Rage")) {
            return Math.Clamp(value, 0.0, MaxRage.CurrentValue);
        }

        return value;
    }

    override fn ReceiveClampCurrent(attribute: AttributeRef, value: float32): Result<float32> {
        if (IsAttribute(attribute, "Rage")) {
            return Math.Clamp(value, 0.0, MaxRage.CurrentValue);
        }

        return value;
    }

    override fn ReceiveBaseChanged(attribute: AttributeRef, before: float32, after: float32) {
        Note(1);
        if (IsAttribute(attribute, "Rage")) {
            Old = Whole(before);
            Now = Whole(after);
        }
    }

    override fn ReceiveCurrentChanged(_: AttributeRef, _: float32, _: float32) {
        Note(2);
        if (Cheats == 1) {
            Rage.BaseValue = 3.0;
        }
    }

    override fn ReceiveCanExecute(execution: AttributeScriptExecution): Result<bool> {
        Note(3);
        return execution.Magnitude < 1000.0;
    }

    override fn ReceiveExecutionMagnitude(execution: AttributeScriptExecution): Result<float32> {
        Note(4);
        return execution.Magnitude * 2.0;
    }

    override fn ReceiveEffectExecuted(execution: AttributeScriptExecution) {
        Note(5);
        if (!IsAttribute(execution.Attribute, "Hurt")) {
            return;
        }

        let system = AbilitySystem() ?? return;
        _ = system.SetAttributeBase(Attribute("Hurt"), 0.0);
        _ = system.ApplyToAttribute(Attribute("Rage"), AttributeOp.Add, execution.Now - execution.Old);
    }

    override fn ReceiveStackRule(attribute: AttributeRef): AttributeStackRule {
        if (IsAttribute(attribute, "Speed")) {
            return AttributeStackRule.MostNegativeAndAllPositive;
        }

        return AttributeStackRule.All;
    }
}

// 아무것도 재정의하지 않는다.
class QuietSet : AttributeSet {
    var Calm: AttributeValue = AttributeValue(BaseValue: 7.0);
}

// 실행이 받은 값을 스스로 확인한다.
class ReadingSet : AttributeSet {
    var Read: AttributeValue = AttributeValue(BaseValue: 1.0);
    var Checks: int32 = 0;
    var Failed: int32 = 0;

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }

    override fn ReceiveEffectExecuted(execution: AttributeScriptExecution) {
        let abilities = World.System<AbilityWorldSystem>();
        let system = AbilitySystem() ?? return;
        Expect(abilities.AttributeName(execution.Attribute) == "Read" && execution.Op == AttributeOp.Add);
        Expect(Math.NearlyEqual(float(execution.Old), 1.0, 0.001) && Math.NearlyEqual(float(execution.Now), 4.0, 0.001));
        Expect(Math.NearlyEqual(float(Read.BaseValue), 4.0, 0.001) && Math.NearlyEqual(float(execution.Magnitude), 3.0, 0.001));
        Expect(execution.Instigator == system.OwnerActor() && execution.Causer == system.AvatarActor());
        Expect(!abilities.IsEffectSet(execution.Effect) && execution.SourceObject == null);
        Expect(execution.Stacks == 1 && Math.NearlyEqual(float(execution.Level), 1.0, 0.001));
        // 이름은 대소문자를 가리지 않는다.
        Expect(abilities.IsSameAttribute(Attribute("READ"), execution.Attribute) && IsAttribute(execution.Attribute, "read"));
        // 없는 이름이다.
        Expect(!abilities.IsAttributeSet(Attribute("Nobody")) && !IsAttribute(execution.Attribute, "Nobody"));
        // 다른 묶음의 수치와 빈 것이다.
        Expect(!IsAttribute(abilities.MakeAttribute<TestPowerSet>("strength"), "Read"));
    }
}

class PowerfulSet : TestPowerSet {
    var Focus: AttributeValue = AttributeValue(BaseValue: 5.0);
    var Changes: int32 = 0;

    override fn ReceiveBaseChanged(attribute: AttributeRef, _: float32, _: float32) {
        if (IsAttribute(attribute, "strength") || IsAttribute(attribute, "Focus")) {
            Changes = Changes + 1;
        }
    }

    // C++ 클래스가 정했으므로 불리지 않는다.
    override fn ReceiveStackRule(_: AttributeRef): AttributeStackRule {
        return AttributeStackRule.All;
    }
}

class FrozenSet : AttributeSet {
    let Fixed: AttributeValue = AttributeValue(BaseValue: 1.0);
}

// 1은 오류, 2는 실행 오류, 3은 유한하지 않은 값이다.
class BrokenSet : AttributeSet {
    var Base: AttributeValue = AttributeValue(BaseValue: 10.0);
    var BaseFault: int32 = 0;
    var CurrentFault: int32 = 0;
    var AllowFault: int32 = 0;
    var SizeFault: int32 = 0;

    fn Answer(value: float32, fault: int32): Result<float32> {
        if (fault == 1) {
            return Error.Failed;
        }

        Assert(fault != 2, "the set is broken");
        if (fault == 3) {
            let zero = value - value;
            return 1.0 / zero;
        }

        return value;
    }

    override fn ReceiveClampBase(_: AttributeRef, value: float32): Result<float32> {
        let answered = try Answer(value, BaseFault);
        return answered;
    }

    override fn ReceiveClampCurrent(_: AttributeRef, value: float32): Result<float32> {
        let answered = try Answer(value, CurrentFault);
        return answered;
    }

    override fn ReceiveCanExecute(execution: AttributeScriptExecution): Result<bool> {
        _ = try Answer(execution.Magnitude, AllowFault);
        return true;
    }

    override fn ReceiveExecutionMagnitude(execution: AttributeScriptExecution): Result<float32> {
        let answered = try Answer(execution.Magnitude, SizeFault);
        return answered;
    }
}

// hook 안에서 컴포넌트를 부른다.
class MeddlingSet : AttributeSet {
    var Spare: AttributeValue = AttributeValue(BaseValue: 1.0);
    var Echo: AttributeValue = AttributeValue();
    // 1이면 묶음을 붙이고 떼려 한다. 2면 끝없이 바꾼다.
    var Way: int32 = 0;
    var Refusals: int32 = 0;

    override fn ReceiveBaseChanged(attribute: AttributeRef, _: float32, now: float32) {
        let system = AbilitySystem() ?? return;
        if (Way == 0 && IsAttribute(attribute, "Spare")) {
            _ = system.SetAttributeBase(Attribute("Echo"), now + 1.0);
        }

        if (Way == 1) {
            if (system.AddAttributeSet<QuietSet>() == null) {
                Refusals = Refusals + 1;
            }

            if (!system.RemoveAttributeSet<MeddlingSet>()) {
                Refusals = Refusals + 1;
            }
        }

        if (Way == 2 && !system.SetAttributeBase(attribute, now + 1.0)) {
            Refusals = Refusals + 1;
        }
    }
}

class Counter : Actor {
    var Count: int32 = 0;

    fn Add() {
        Count = Count + 1;
    }
}

// 바뀌면 다음 단계에 센다.
class LateSet : AttributeSet {
    var Late: AttributeValue = AttributeValue(BaseValue: 1.0);
    var To: Counter? = null;

    async fn Tell() {
        await NextTick();
        To?.Add();
    }

    override fn ReceiveCurrentChanged(_: AttributeRef, _: float32, _: float32) {
        Launch(Tell());
    }
}

// 엔진 함수로 묶음을 붙이고 뗀다.
class Giver : Actor {
    var To: AbilitySystemComponent? = null;
    var Steps: int32 = 0;

    on Start() {
        let abilities = To ?? return;
        if (abilities.AddAttributeSet<WarriorSet>() != null) {
            Steps = Steps + 1;
        }

        if (abilities.RemoveAttributeSet<WarriorSet>()) {
            Steps = Steps + 10;
        }

        if (abilities.AddAttributeSet<QuietSet>() != null) {
            Steps = Steps + 100;
        }
    }
}

// 바뀌면 다음 단계에 스스로를 뗀다.
class LeavingSet : AttributeSet {
    var Last: AttributeValue = AttributeValue(BaseValue: 1.0);
    var To: Counter? = null;

    async fn Leave() {
        await NextTick();
        let abilities = AbilitySystem() ?? return;
        if (abilities.RemoveAttributeSet<LeavingSet>()) {
            To?.Add();
        }
    }

    override fn ReceiveCurrentChanged(_: AttributeRef, _: float32, _: float32) {
        Launch(Leave());
    }
}

class RulelessSet : AttributeSet {
    var Speed: AttributeValue = AttributeValue(BaseValue: 100.0);

    override fn ReceiveStackRule(_: AttributeRef): AttributeStackRule {
        Assert(Speed.BaseValue < 0.0, "there is no rule");
        return AttributeStackRule.MostNegativeAndAllPositive;
    }
}
)spark";

constexpr StringView Names[] = {"WarriorSet",
                                "WarriorSet.Rage",
                                "WarriorSet.MaxRage",
                                "WarriorSet.Hurt",
                                "WarriorSet.Speed",
                                "WarriorSet.Trace",
                                "WarriorSet.Old",
                                "WarriorSet.Now",
                                "WarriorSet.Cheats",
                                "QuietSet",
                                "QuietSet.Calm",
                                "ReadingSet",
                                "ReadingSet.Read",
                                "ReadingSet.Checks",
                                "ReadingSet.Failed",
                                "PowerfulSet",
                                "PowerfulSet.Focus",
                                "PowerfulSet.Changes",
                                "FrozenSet",
                                "FrozenSet.Fixed",
                                "BrokenSet",
                                "BrokenSet.Base",
                                "BrokenSet.BaseFault",
                                "BrokenSet.CurrentFault",
                                "BrokenSet.AllowFault",
                                "BrokenSet.SizeFault",
                                "MeddlingSet",
                                "MeddlingSet.Spare",
                                "MeddlingSet.Echo",
                                "MeddlingSet.Way",
                                "MeddlingSet.Refusals",
                                "Counter",
                                "Counter.Count",
                                "LateSet",
                                "LateSet.Late",
                                "LateSet.To",
                                "Giver",
                                "Giver.To",
                                "Giver.Steps",
                                "LeavingSet",
                                "LeavingSet.Last",
                                "LeavingSet.To",
                                "RulelessSet",
                                "RulelessSet.Speed"};

constexpr NamedProgram Program{Text, Names};

constexpr int32 Error = 1;
constexpr int32 Fault = 2;
constexpr int32 Infinite = 3;

// 컴포넌트에 Sparks 묶음을 붙여 쓴다. 수치의 이름은 "클래스.필드"다.
struct ScriptSetScene : ScriptAbilityScene {
    explicit ScriptSetScene(const NamedProgram& used = Program) noexcept
        : ScriptAbilityScene(used) {
    }

    AttributeKey Key(StringView attribute) const noexcept {
        return AttributeKey{program.IdOf(attribute)};
    }

    // 붙이지 못하면 Fatal이다.
    ObjectHandle Add(StringView className) noexcept {
        const auto added = Abilities().AddAttributeSet(program.ClassId(className));
        if (!added) {
            platform::Fatal("Test attribute set could not be added");
        }

        return added.Value();
    }

    bool SetBase(StringView attribute, float value) noexcept {
        return Abilities().SetAttributeBase(Key(attribute), value).IsOk();
    }

    // 바탕값과 지금 값이 모두 expected인지다.
    bool Is(StringView attribute, float expected) noexcept {
        return world.Base(component, Key(attribute)) == expected &&
               world.Current(component, Key(attribute)) == expected;
    }

    // 수치에 amount를 더하는 즉시 효과를 적용한다.
    void Execute(StringView className, StringView field, float amount) noexcept {
        const ObjectHandle effect = assets.Effect();
        const ObjectHandle modifier =
            assets.Modifier(effect, "mana", AttributeOp::Add, assets.Leveled(effect, amount));
        AttributeRef& attribute = assets.Get<EffectModifier>(modifier).attribute;
        attribute.set = ClassRef<AttributeSet>(program.ClassId(className));
        attribute.attribute = assets.Text(field);
        const auto spec =
            Abilities().MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
        if (!spec || !Abilities().ApplyEffect(spec.Value())) {
            platform::Fatal("Test effect could not be applied");
        }
    }

    // 수치에 살아 있는 변경을 더한다.
    void Contribute(StringView attribute, float amount) noexcept {
        detail::AttributeTable& table = world.State(component).Attributes();
        auto node = table.FindOrAdd(Key(attribute));
        if (!node ||
            !table.AddContribution(*node.Value(), {.op = AttributeOp::Add, .magnitude = amount}) ||
            !table.Settle()) {
            platform::Fatal("Test contribution could not be added");
        }
    }

    // 묶음의 WarriorSet.Trace가 expected면 비운다.
    bool Traced(ObjectHandle set, int64 expected) noexcept {
        const bool same = IntIs(set, "WarriorSet.Trace", expected);
        FieldValue zero(allocator);
        zero.kind = ValueKind::Int64;
        CHECK(script_runtime::SetFieldValue(world.world->Objects(), world.world->Access(), set,
                                            program.IdOf("WarriorSet.Trace"), zero));
        return same;
    }
};

} // namespace

// --- 만들기 ---

TEST(AttributeSetScript_HasItsValues) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle warrior = scene.Add("WarriorSet");
    CHECK(scene.Is("WarriorSet.Rage", 20.0f) && scene.Is("WarriorSet.MaxRage", 100.0f));
    CHECK(scene.Is("WarriorSet.Hurt", 0.0f) && scene.Is("WarriorSet.Speed", 600.0f));
    CHECK(scene.Abilities().FindAttributeSet(scene.program.ClassId("WarriorSet")) == warrior);
    // 붙이는 것은 값이 바뀐 것이 아니다.
    CHECK(scene.IntIs(warrior, "WarriorSet.Trace", 0));
    CHECK(scene.Abilities().AddAttributeSet(scene.program.ClassId("WarriorSet")).Error() ==
          ErrorCode::AlreadyExists);
    REQUIRE(scene.Abilities().RemoveAttributeSet(scene.program.ClassId("WarriorSet")));
    CHECK(!scene.Abilities().Attribute(scene.Key("WarriorSet.Rage")).HasValue());
    CHECK(scene.world.Frame() && !scene.world.world->Resolve<AttributeSet>(warrior).IsOk());
    CHECK(logs.Took(0));
}

// 컴포넌트에 적은 처음 값도 스크립트가 자른다.
TEST(AttributeSetScript_StartsWithTheInitialValues) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const InitialValue values[] = {{"rage", 500.0f}, {"MaxRage", 150.0f}};
    const SetSpec set{scene.program.ClassId("WarriorSet"), values};
    const ObjectHandle made = scene.world.Make(Span<const SetSpec>(&set, 1));
    CHECK(scene.world.Current(made, scene.Key("WarriorSet.MaxRage")) == 150.0f);
    CHECK(scene.world.Base(made, scene.Key("WarriorSet.Rage")) == 150.0f);
    CHECK(scene.world.Current(made, scene.Key("WarriorSet.Rage")) == 150.0f && logs.Took(0));
}

// C++ 묶음을 파생하면 그 수치도 갖는다. C++ 묶음이 재정의한 hook은 C++의 것이다.
TEST(AttributeSetScript_DerivesANativeSet) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle set = scene.Add("PowerfulSet");
    const AttributeKey strength = AttributeKey::Of<TestPowerSet>("strength");
    const AttributeKey speed = AttributeKey::Of<TestPowerSet>("moveSpeed");
    CHECK(scene.world.Current(scene.component, strength) == 10.0f);
    CHECK(scene.Is("PowerfulSet.Focus", 5.0f));
    REQUIRE(scene.Abilities().SetAttributeBase(strength, 12.0f));
    REQUIRE(scene.SetBase("PowerfulSet.Focus", 6.0f));
    REQUIRE(scene.Abilities().SetAttributeBase(speed, 500.0f));
    CHECK(scene.IntIs(set, "PowerfulSet.Changes", 2) && scene.Is("PowerfulSet.Focus", 6.0f));
    CHECK(scene.world.Get<TestPowerSet>(set).strength.currentValue == 12.0f);
    CHECK(scene.world.State(scene.component).Attributes().Find(speed)->rule ==
          AttributeStackRule::MostNegativeAndAllPositive);
    CHECK(scene.Abilities().AddAttributeSet<TestPowerSet>().Error() == ErrorCode::AlreadyExists);
    CHECK(logs.Took(0));
}

TEST(AttributeSetScript_RefusesAReadOnlyAttribute) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const TypeId frozen = scene.program.ClassId("FrozenSet");
    CHECK(scene.Abilities().AddAttributeSet(frozen).Error() == ErrorCode::Unsupported);
    CHECK(logs.Took(1, 0, "is read-only"));
    CHECK(scene.Abilities().FindAttributeSet(frozen).IsNull());
    (void)scene.Add("QuietSet");
    CHECK(scene.Is("QuietSet.Calm", 7.0f) && logs.Took(0));
}

// --- hook ---

TEST(AttributeSetScript_HearsAndClampsChanges) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle set = scene.Add("WarriorSet");
    REQUIRE(scene.SetBase("WarriorSet.Rage", 50.0f));
    CHECK(scene.Is("WarriorSet.Rage", 50.0f) && scene.Traced(set, 12));
    CHECK(scene.IntIs(set, "WarriorSet.Old", 20) && scene.IntIs(set, "WarriorSet.Now", 50));
    REQUIRE(scene.SetBase("WarriorSet.Rage", 500.0f));
    CHECK(scene.Is("WarriorSet.Rage", 100.0f) && scene.Traced(set, 12));
    CHECK(scene.IntIs(set, "WarriorSet.Now", 100));
    // 자르고 나면 같은 값이다.
    REQUIRE(scene.SetBase("WarriorSet.Rage", 700.0f));
    CHECK(scene.Traced(set, 0));

    // 살아 있는 변경은 지금 값만 바꾼다.
    REQUIRE(scene.SetBase("WarriorSet.Rage", 90.0f));
    CHECK(scene.Traced(set, 12));
    scene.Contribute("WarriorSet.Rage", 30.0f);
    CHECK(scene.world.Current(scene.component, scene.Key("WarriorSet.Rage")) == 100.0f);
    CHECK(scene.world.Base(scene.component, scene.Key("WarriorSet.Rage")) == 90.0f);
    CHECK(scene.Traced(set, 2) && logs.Took(0));
}

TEST(AttributeSetScript_ChoosesTheStackRule) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    (void)scene.Add("WarriorSet");
    scene.Contribute("WarriorSet.Speed", -100.0f);
    scene.Contribute("WarriorSet.Speed", -200.0f);
    scene.Contribute("WarriorSet.MaxRage", -10.0f);
    scene.Contribute("WarriorSet.MaxRage", -20.0f);
    CHECK(scene.world.Current(scene.component, scene.Key("WarriorSet.Speed")) == 400.0f);
    CHECK(scene.world.Current(scene.component, scene.Key("WarriorSet.MaxRage")) == 70.0f);
}

// 허락하고 크기를 정한 다음에 바꾸고, 바꾼 것을 안다.
TEST(AttributeSetScript_DecidesExecutions) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle set = scene.Add("WarriorSet");
    scene.Execute("WarriorSet", "Rage", 10.0f);
    CHECK(scene.Is("WarriorSet.Rage", 40.0f) && scene.Traced(set, 34152));
    scene.Execute("WarriorSet", "Rage", 5000.0f);
    CHECK(scene.Is("WarriorSet.Rage", 40.0f) && scene.Traced(set, 3));

    // 받은 피해 5가 두 배가 되어 분노로 옮겨 간다. Hurt는 제자리로 돌아와 지금 값의 알림이 없다.
    scene.Execute("WarriorSet", "Hurt", 5.0f);
    CHECK(scene.Is("WarriorSet.Hurt", 0.0f) && scene.Is("WarriorSet.Rage", 50.0f));
    CHECK(scene.Traced(set, 3415112) && logs.Took(0));
}

TEST(AttributeSetScript_ReadsTheExecution) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle set = scene.Add("ReadingSet");
    scene.Execute("ReadingSet", "Read", 3.0f);
    CHECK(scene.IntIs(set, "ReadingSet.Checks", 9) && scene.IntIs(set, "ReadingSet.Failed", 0));
    CHECK(logs.Took(0, 2, "AttributeSet.IsAttribute") && scene.Is("ReadingSet.Read", 4.0f));
}

// 붙지 않은 묶음은 자기 수치를 모른다.
TEST(AttributeSetScript_KnowsNothingUntilItIsAttached) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    World& world = *scene.world.world;
    const ObjectAccessContext access = world.Access();
    const auto loose = world.Objects().NewObject<TestPowerSet>(access, TypeIdOf<TestPowerSet>());
    REQUIRE(loose);
    const TestPowerSet& set = scene.world.Get<TestPowerSet>(loose.Value().Handle());
    AbilityLogs logs;
    CHECK(set.ScriptAbilitySystem().Handle().IsNull() && logs.Took(0));
    CHECK(set.ScriptAttribute("strength").IsNull());
    CHECK(logs.Took(0, 1, "AttributeSet.Attribute"));
    CHECK(!set.ScriptIsAttribute(AttributeRef{}, "strength"));
    CHECK(logs.Took(0, 1, "AttributeSet.IsAttribute"));
}

// 재정의하지 않은 묶음은 C++의 기본대로다.
TEST(AttributeSetScript_QuietSetsJustHoldValues) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.Add("QuietSet");
    REQUIRE(scene.SetBase("QuietSet.Calm", -3.0f));
    CHECK(scene.Is("QuietSet.Calm", -3.0f));
    scene.Execute("QuietSet", "Calm", 4.0f);
    CHECK(scene.Is("QuietSet.Calm", 1.0f) && logs.Took(0));
}

// --- 잘못 ---

// 답하지 못하면 자르지 않은 값을 쓰고 묶음마다 한 번 알린다.
TEST(AttributeSetScript_ReportsAnswersOnce) {
    for (const StringView field : {"BrokenSet.BaseFault", "BrokenSet.CurrentFault"}) {
        ScriptSetScene scene;
        REQUIRE(scene.ready);
        const ObjectHandle set = scene.Add("BrokenSet");
        AbilityLogs logs;
        scene.SetInt(set, field, Error);
        REQUIRE(scene.SetBase("BrokenSet.Base", 20.0f));
        CHECK(scene.Is("BrokenSet.Base", 20.0f) && logs.Took(0, 1, "the value is not clamped"));
        REQUIRE(scene.SetBase("BrokenSet.Base", 30.0f));
        CHECK(scene.Is("BrokenSet.Base", 30.0f) && logs.Took(0));
    }
}

TEST(AttributeSetScript_AFaultDoesNotClamp) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle set = scene.Add("BrokenSet");
    AbilityLogs logs;
    scene.SetInt(set, "BrokenSet.BaseFault", Fault);
    REQUIRE(scene.SetBase("BrokenSet.Base", 20.0f));
    // 스크립트의 오류는 스크립트가 따로 남긴다(Assert의 메시지와 멈춘 위치).
    CHECK(scene.Is("BrokenSet.Base", 20.0f) && logs.Took(2, 1, "'ReceiveClampBase'"));
}

// 유한하지 않은 셈은 스크립트를 멈추므로 답이 없는 것과 같다.
TEST(AttributeSetScript_ANumberThatIsNotFiniteIsNoAnswer) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle set = scene.Add("BrokenSet");
    AbilityLogs logs;
    scene.SetInt(set, "BrokenSet.BaseFault", Infinite);
    REQUIRE(scene.SetBase("BrokenSet.Base", 20.0f));
    CHECK(scene.Is("BrokenSet.Base", 20.0f) && logs.Took(1, 1, "'ReceiveClampBase'"));
    scene.SetInt(set, "BrokenSet.BaseFault", 0);
    scene.SetInt(set, "BrokenSet.CurrentFault", Infinite);
    REQUIRE(scene.SetBase("BrokenSet.Base", 30.0f));
    // 두 함수가 같은 줄(`Answer`)에서 멈춘다. 멈춘 위치는 한 번만 남는다.
    CHECK(scene.Is("BrokenSet.Base", 30.0f) && logs.Took(0, 1, "'ReceiveClampCurrent'"));
}

TEST(AttributeSetScript_AnUnansweredExecutionIsRefused) {
    for (const StringView field : {"BrokenSet.AllowFault", "BrokenSet.SizeFault"}) {
        ScriptSetScene scene;
        REQUIRE(scene.ready);
        const ObjectHandle set = scene.Add("BrokenSet");
        AbilityLogs logs;
        scene.SetInt(set, field, Error);
        scene.Execute("BrokenSet", "Base", 5.0f);
        CHECK(scene.Is("BrokenSet.Base", 10.0f) && logs.Took(0, 1, "the change is refused"));
        scene.SetInt(set, field, 0);
        scene.Execute("BrokenSet", "Base", 5.0f);
        CHECK(scene.Is("BrokenSet.Base", 15.0f) && logs.Took(0));
    }
}

// 함수마다 한 번 알린다.
TEST(AttributeSetScript_ReportsEveryFunction) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle set = scene.Add("BrokenSet");
    AbilityLogs logs;
    scene.SetInt(set, "BrokenSet.BaseFault", Error);
    scene.SetInt(set, "BrokenSet.CurrentFault", Error);
    REQUIRE(scene.SetBase("BrokenSet.Base", 20.0f));
    CHECK(scene.Is("BrokenSet.Base", 20.0f) && logs.Took(0, 2, "'ReceiveClampCurrent'"));
    REQUIRE(scene.SetBase("BrokenSet.Base", 30.0f));
    CHECK(logs.Took(0));
}

// 규칙을 정하지 못하면 모두 센다.
TEST(AttributeSetScript_AnUnansweredRuleCountsEverything) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.Add("RulelessSet");
    CHECK(logs.Took(2, 1, "every modifier counts"));
    scene.Contribute("RulelessSet.Speed", -10.0f);
    scene.Contribute("RulelessSet.Speed", -20.0f);
    CHECK(scene.world.Current(scene.component, scene.Key("RulelessSet.Speed")) == 70.0f);
}

// --- hook 안에서 부르기 ---

TEST(AttributeSetScript_ChangesOthersInsideAHook) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.Add("MeddlingSet");
    REQUIRE(scene.SetBase("MeddlingSet.Spare", 5.0f));
    CHECK(scene.Is("MeddlingSet.Echo", 6.0f) && logs.Took(0));
}

TEST(AttributeSetScript_KeepsItsSetsInsideAHook) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle set = scene.Add("MeddlingSet");
    scene.SetInt(set, "MeddlingSet.Way", 1);
    AbilityLogs logs;
    REQUIRE(scene.SetBase("MeddlingSet.Spare", 5.0f));
    CHECK(scene.IntIs(set, "MeddlingSet.Refusals", 2) && logs.Took(0, 2, "RemoveAttributeSet"));
    CHECK(scene.Is("MeddlingSet.Spare", 5.0f));
}

// 끝없이 서로를 부르는 hook은 정한 깊이에서 멈춘다. 바뀐 데까지는 남는다.
TEST(AttributeSetScript_HookDepthIsLimited) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle set = scene.Add("MeddlingSet");
    scene.SetInt(set, "MeddlingSet.Way", 2);
    AbilityLogs logs;
    REQUIRE(scene.SetBase("MeddlingSet.Spare", 5.0f));
    // 처음 것을 빼고 하나 깊어질 때마다 1씩 커진다.
    constexpr uint32 Deeper = detail::AttributeTable::MaxHookDepth - 1;
    CHECK(scene.Is("MeddlingSet.Spare", 5.0f + static_cast<float>(Deeper)));
    CHECK(scene.IntIs(set, "MeddlingSet.Refusals", 1));
    // 거절한 까닭과 스크립트가 부른 함수의 실패다.
    CHECK(logs.Took(1, 1, "AbilitySystemComponent.SetAttributeBase"));
    scene.SetInt(set, "MeddlingSet.Way", 0);
    REQUIRE(scene.SetBase("MeddlingSet.Spare", 1.0f));
    CHECK(scene.Is("MeddlingSet.Echo", 2.0f));
}

// 스크립트가 필드에 쓴 것은 다음에 그 수치를 쓸 때 알리고 덮는다.
TEST(AttributeSetScript_WrittenFieldsAreReplaced) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle set = scene.Add("WarriorSet");
    AbilityLogs logs;
    scene.SetInt(set, "WarriorSet.Cheats", 1);
    REQUIRE(scene.SetBase("WarriorSet.Rage", 50.0f));
    scene.SetInt(set, "WarriorSet.Cheats", 0);
    CHECK(scene.Is("WarriorSet.Rage", 50.0f) && logs.Took(0));
    REQUIRE(scene.SetBase("WarriorSet.Rage", 60.0f));
    CHECK(scene.Is("WarriorSet.Rage", 60.0f) && logs.Took(1, 0, "was written directly"));
    REQUIRE(scene.SetBase("WarriorSet.Rage", 70.0f));
    CHECK(scene.Is("WarriorSet.Rage", 70.0f) && logs.Took(0));
}

// --- 수명 ---

// 스크립트가 부른 엔진 함수가 Sparks 묶음을 만들고 없앤다.
TEST(AttributeSetScript_ScriptsAddAndRemoveSets) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle giver = scene.SpawnScript("Giver");
    scene.SetObject(giver, "Giver.To", scene.component);
    REQUIRE(scene.world.Frame() && scene.world.Frame());
    CHECK(scene.IntIs(giver, "Giver.Steps", 111) && scene.Is("QuietSet.Calm", 7.0f));
    CHECK(scene.Abilities().FindAttributeSet(scene.program.ClassId("WarriorSet")).IsNull());
    CHECK(logs.Took(0));
}

TEST(AttributeSetScript_MayRemoveItself) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle counter = scene.SpawnScript("Counter");
    const ObjectHandle set = scene.Add("LeavingSet");
    scene.SetObject(set, "LeavingSet.To", counter);
    REQUIRE(scene.SetBase("LeavingSet.Last", 2.0f));
    REQUIRE(scene.world.Frame() && scene.world.Frame());
    CHECK(scene.Abilities().FindAttributeSet(scene.program.ClassId("LeavingSet")).IsNull());
    CHECK(!scene.world.world->Resolve<AttributeSet>(set).IsOk() && logs.Took(0));
}

// 떼면 기다리던 실행이 취소된다.
TEST(AttributeSetScript_RemovingCancelsWhatWaits) {
    for (const bool removes : {false, true}) {
        ScriptSetScene scene;
        REQUIRE(scene.ready);
        AbilityLogs logs;
        const ObjectHandle counter = scene.SpawnScript("Counter");
        const ObjectHandle set = scene.Add("LateSet");
        scene.SetObject(set, "LateSet.To", counter);
        REQUIRE(scene.SetBase("LateSet.Late", 2.0f));
        if (removes) {
            REQUIRE(scene.Abilities().RemoveAttributeSet(scene.program.ClassId("LateSet")));
        }

        REQUIRE(scene.world.Frame() && scene.world.Frame());
        CHECK(scene.IntIs(counter, "Counter.Count", removes ? 0 : 1) && logs.Took(0));
    }
}

// 컴포넌트와 함께 떠난다.
TEST(AttributeSetScript_LeavesWithTheComponent) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle set = scene.Add("WarriorSet");
    scene.LeaveNow();
    CHECK(scene.world.Frame() && !scene.world.world->Resolve<AttributeSet>(set).IsOk());
    CHECK(logs.Took(0));
}

// 다시 읽어도 값은 남고 고친 hook은 바로 듣는다. 더한 수치는 다시 붙일 때 듣고, 없앤 수치는 앞의
// 값에 멈춘다.
TEST(AttributeSetScript_SurvivesAReload) {
    static constexpr StringView Before =
        R"spark(class GrowingSet : AttributeSet {
    var Kept: AttributeValue = AttributeValue(BaseValue: 1.0);
    var Gone: AttributeValue = AttributeValue(BaseValue: 2.0);
}
)spark";
    static constexpr StringView After =
        R"spark(class GrowingSet : AttributeSet {
    var Kept: AttributeValue = AttributeValue(BaseValue: 1.0);
    var Fresh: AttributeValue = AttributeValue(BaseValue: 3.0);

    override fn ReceiveClampBase(_: AttributeRef, value: float32): Result<float32> {
        return Math.Clamp(value, 0.0, 10.0);
    }
}
)spark";
    static constexpr StringView BeforeNames[] = {"GrowingSet", "GrowingSet.Kept",
                                                 "GrowingSet.Gone"};
    static constexpr StringView AfterNames[] = {"GrowingSet", "GrowingSet.Kept", "",
                                                "GrowingSet.Fresh"};
    const NamedProgram next{After, AfterNames};
    ScriptSetScene scene(NamedProgram{Before, BeforeNames});
    REQUIRE(scene.ready);
    (void)scene.Add("GrowingSet");
    REQUIRE(scene.SetBase("GrowingSet.Kept", 40.0f));
    REQUIRE(scene.Reload(next) && scene.world.Frame());
    AbilityLogs logs;
    CHECK(scene.Is("GrowingSet.Kept", 40.0f) && scene.Is("GrowingSet.Gone", 2.0f));
    REQUIRE(scene.SetBase("GrowingSet.Kept", 50.0f));
    CHECK(scene.Is("GrowingSet.Kept", 10.0f) && logs.Took(0));

    const AttributeKey fresh{next.IdOf("GrowingSet.Fresh")};
    CHECK(!scene.Abilities().Attribute(fresh).HasValue());
    CHECK(!scene.SetBase("GrowingSet.Gone", 5.0f) && scene.Is("GrowingSet.Gone", 2.0f));
    CHECK(logs.Took(1, 0, "Could not write"));
    REQUIRE(scene.Abilities().RemoveAttributeSet(scene.program.ClassId("GrowingSet")));
    (void)scene.Add("GrowingSet");
    CHECK(scene.world.Current(scene.component, fresh) == 3.0f);
    CHECK(!scene.Abilities().Attribute(scene.Key("GrowingSet.Gone")).HasValue());
}

// 이름만 바뀐 수치는 새 이름으로 찾는다. 더한 수치는 붙이기 전이라고 한 번 알린다.
TEST(AttributeSetScript_FollowsARenameAcrossAReload) {
    static constexpr StringView Before =
        R"spark(class RenamedSet : AttributeSet {
    var Rage: AttributeValue = AttributeValue(BaseValue: 1.0);
}
)spark";
    static constexpr StringView After =
        R"spark(class RenamedSet : AttributeSet {
    @formerly("Rage") var Fury: AttributeValue = AttributeValue(BaseValue: 1.0);
    var Fresh: AttributeValue = AttributeValue(BaseValue: 3.0);

    override fn ReceiveClampBase(attribute: AttributeRef, value: float32): Result<float32> {
        if (IsAttribute(attribute, "Fresh")) {
            return 0.0;
        }

        if (IsAttribute(attribute, "Fury")) {
            return Math.Clamp(value, 0.0, 10.0);
        }

        return value;
    }
}
)spark";
    // 같은 자리의 이름이 같은 필드다.
    static constexpr StringView BeforeNames[] = {"RenamedSet", "RenamedSet.Rage"};
    static constexpr StringView AfterNames[] = {"RenamedSet", "RenamedSet.Fury",
                                                "RenamedSet.Fresh"};
    ScriptSetScene scene(NamedProgram{Before, BeforeNames});
    REQUIRE(scene.ready);
    (void)scene.Add("RenamedSet");
    REQUIRE(scene.SetBase("RenamedSet.Rage", 40.0f));
    REQUIRE(scene.Reload(NamedProgram{After, AfterNames}) && scene.world.Frame());
    AbilityLogs logs;
    REQUIRE(scene.SetBase("RenamedSet.Rage", 50.0f));
    CHECK(scene.Is("RenamedSet.Rage", 10.0f));
    CHECK(logs.Took(0, 1, "RenamedSet.Fresh was added while the set was attached"));
    REQUIRE(scene.SetBase("RenamedSet.Rage", 5.0f));
    CHECK(scene.Is("RenamedSet.Rage", 5.0f) && logs.Took(0));
}

// 수치였던 필드가 다른 형식이 되면 그 자리에 쓰지 않는다.
TEST(AttributeSetScript_KeepsOffAFieldOfAnotherType) {
    static constexpr StringView Before =
        R"spark(class ShiftingSet : AttributeSet {
    var Kept: AttributeValue = AttributeValue(BaseValue: 1.0);
    var Moved: AttributeValue = AttributeValue(BaseValue: 2.0);
}
)spark";
    static constexpr StringView After =
        R"spark(class ShiftingSet : AttributeSet {
    var Kept: AttributeValue = AttributeValue(BaseValue: 1.0);
    var Moved: int32 = 5;
}
)spark";
    static constexpr StringView ShiftingNames[] = {"ShiftingSet", "ShiftingSet.Kept",
                                                   "ShiftingSet.Moved"};
    ScriptSetScene scene(NamedProgram{Before, ShiftingNames});
    REQUIRE(scene.ready);
    const ObjectHandle set = scene.Add("ShiftingSet");
    REQUIRE(scene.Reload(NamedProgram{After, ShiftingNames}) && scene.world.Frame());
    AbilityLogs logs;
    CHECK(!scene.SetBase("ShiftingSet.Moved", 9.0f) && logs.Took(1, 0, "Could not write"));
    CHECK(scene.Is("ShiftingSet.Moved", 2.0f) && scene.IntIs(set, "ShiftingSet.Moved", 5));
    REQUIRE(scene.SetBase("ShiftingSet.Kept", 4.0f));
    CHECK(scene.Is("ShiftingSet.Kept", 4.0f) && logs.Took(0));
}

// 메모리가 모자라면 붙은 것이 없다.
TEST(AttributeSetScript_AddSurvivesOutOfMemory) {
    ScriptSetScene scene;
    REQUIRE(scene.ready);
    const TypeId type = scene.program.ClassId("WarriorSet");
    uint32 failures = 0;
    bool finished = false;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto added = scene.Abilities().AddAttributeSet(type);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        failures += added.IsOk() ? 0u : 1u;
        CHECK(!finished || added.IsOk());
        CHECK(scene.Abilities().FindAttributeSet(type).IsNull() == !added.IsOk());
        CHECK(scene.Abilities().Attribute(scene.Key("WarriorSet.Rage")).HasValue() == added.IsOk());
        if (added && !finished) {
            REQUIRE(scene.Abilities().RemoveAttributeSet(type));
        }

        REQUIRE(scene.world.Frame());
    }

    CHECK(failures > 0 && scene.Is("WarriorSet.Rage", 20.0f));
}

} // namespace attribute_set_script_tests_file

} // namespace rocks::test
