#include "../Private/AbilityWorldState.h"
#include "../Private/EffectContributionSource.h"
#include "AbilityCalculationTestSupport.h"
#include "AbilityScriptTestSupport.h"

#include <Abilities/AbilityCueNotice.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/EffectCondition.generated.h>
#include <Abilities/EffectCue.generated.h>
#include <Abilities/EffectCue.h>
#include <Abilities/EffectCustomCondition.generated.h>
#include <Abilities/EffectCustomCondition.h>
#include <Abilities/EffectDurationSet.generated.h>
#include <Abilities/EffectDurationSet.h>
#include <Abilities/IAbilityCueSink.h>
#include <Abilities/Script/EffectConditionScript.generated.h>
#include <Abilities/Script/EffectConditionScript.h>
#include <Abilities/Script/EffectExecutionScript.generated.h>
#include <Abilities/Script/EffectExecutionScript.h>
#include <Abilities/Script/EffectMagnitudeScript.generated.h>
#include <Abilities/Script/EffectMagnitudeScript.h>
#include <Abilities/Script/EffectScriptCapture.h>
#include <Abilities/Script/ScriptEffectCondition.generated.h>
#include <Abilities/Script/ScriptEffectCondition.h>
#include <Abilities/Script/ScriptEffectExecution.generated.h>
#include <Abilities/Script/ScriptEffectExecution.h>
#include <Abilities/Script/ScriptMagnitudeCalculation.generated.h>
#include <Abilities/Script/ScriptMagnitudeCalculation.h>
#include <Base/InitializerList.h>
#include <Object/PropertyBag.h>
#include <Tags/TagValues.h>
#include <World/ScriptObjectPrepare.h>

// Sparks로 쓴 효과 조건과 계산의 시험이다(Docs/Design/Abilities 9.7절).
namespace rocks::test {

namespace effect_script_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::NamedProgram;
using ability_test::ScriptAbilityScene;
using ability_test::TestVitalsSet;
using ability_test::VitalKeys;
using ValueType = PropertyBagPropertyType;

constexpr StringView Text =
    R"spark(// Fault가 1이면 오류를 돌려주고 2면 도중에 멈춘다.
class OnlyWeak : EffectConditionScript {
    var Limit: float32 = 3.0;
    var Fault: int32 = 0;

    override fn ReceiveCanApply(): Result<bool> {
        if (Fault == 1) {
            return Error.Failed;
        }

        Assert(Fault != 2, "the condition is broken");
        let chance = RandomFloat();
        return Level() <= Limit && chance >= 0.0 && chance < 1.0;
    }
}

class SilentCondition : EffectConditionScript {
}

// 기절한 대상에서 멈춘다.
class Picky : EffectConditionScript {
    override fn ReceiveCanApply(): Result<bool> {
        Assert(!TargetHasTag(Tag("State.Stunned")), "the target is stunned");
        return true;
    }
}

// 두 번까지 허락한다.
class Twice : EffectConditionScript {
    var Asked: int32 = 0;

    override fn ReceiveCanApply(): Result<bool> {
        Asked = Asked + 1;
        return Asked <= 2;
    }
}

// 잃은 마나만큼이다. Fault가 3과 4면 유한하지 않고, 5면 마나가 10보다 적을 때 오류다.
class Lost : EffectMagnitudeScript {
    var Full: float32 = 100.0;
    var Fault: int32 = 0;

    override fn ReceiveCalculate(): Result<float32> {
        if (Fault == 1) {
            return Error.Failed;
        }

        Assert(Fault != 2, "the magnitude is broken");
        if (Fault == 3) {
            let zero = Full - Full;
            return 1.0 / zero;
        }

        if (Fault == 4) {
            let zero = Full - Full;
            return zero / zero;
        }

        if (Fault == 5 && (Read("mana") ?? 0.0) < 10.0) {
            return Error.Failed;
        }

        return Full - (Read("mana") ?? Full);
    }
}

// 체력을 Damage만큼 깎고 Way에 따라 하나를 더 한다.
class Strike : EffectExecutionScript {
    var Damage: float32 = 10.0;
    var Way: int32 = 0;

    override fn ReceiveExecute(): Result<void> {
        AddCaptured("Health", AttributeOp.Add, -Damage);
        if (Way == 1) {
            return Error.Failed;
        }

        Assert(Way != 2, "the execution is broken");
        if (Way == 3) {
            let zero = Damage - Damage;
            AddCaptured("Health", AttributeOp.Add, 1.0 / zero);
        }

        if (Way == 4) {
            AddCaptured("Nobody", AttributeOp.Add, 1.0);
        }

        if (Way == 5) {
            AddChange(CapturedAttribute("Nobody"), AttributeOp.Add, 1.0);
        }

        if (Way == 6) {
            HandleStacks();
        }

        if (Way == 7) {
            HandleCues();
        }

        if (Way == 8) {
            ApplyLinks();
        }

        if (Way == 9) {
            AddChange(CapturedAttribute("Health"), AttributeOp.Add, -1.0);
        }

        return;
    }
}

// 몇 번째로 불렸는지를 마나에 적는다.
class CountsCalls : EffectExecutionScript {
    var Calls: int32 = 0;

    override fn ReceiveExecute(): Result<void> {
        Calls = Calls + 1;
        AddCaptured("Mana", AttributeOp.Override, float32(Calls));
        return;
    }
}

// 부르고 난 뒤의 일은 하지 않는다.
class Lingers : EffectExecutionScript {
    async fn Later() {
        await NextTick();
        HandleStacks();
    }

    override fn ReceiveExecute(): Result<void> {
        Launch(Later());
        AddCaptured("Mana", AttributeOp.Override, 7.0);
        return;
    }
}

// 확인한 수를 마나에, 처음 틀린 확인의 번호를 체력에 적는다.
open class Checking : EffectExecutionScript {
    var Checks: int32 = 0;
    var Failed: int32 = 0;

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }

    fn Same(value: float32?, expected: float): bool {
        return Math.NearlyEqual(float(value ?? -1000.0), expected, 0.001);
    }

    fn Report() {
        HandleStacks();
        AddCaptured("Mana", AttributeOp.Override, float32(Checks));
        AddCaptured("Health", AttributeOp.Override, float32(Failed));
    }
}

class Reads : Checking {
    override fn ReceiveExecute(): Result<void> {
        let abilities = World.System<AbilityWorldSystem>();
        let team = Tag("Team");
        let rooted = Tag("State.Rooted");
        Expect(Same(Read("Given"), 110.0) && Same(Read("GIVEN"), 110.0));
        Expect(Same(ReadAs("Given", AttributeCaptureValue.Current), 110.0));
        Expect(Same(ReadAs("Given", AttributeCaptureValue.Base), 50.0));
        Expect(Same(ReadAs("Given", AttributeCaptureValue.Bonus), 60.0));
        Expect(Same(ReadUpTo("Given", 0), 55.0) && Same(ReadUpTo("Given", 1), 110.0) && Same(ReadUpTo("Given", 9), 110.0));
        Expect(Same(ReadTagged("Given", AttributeCaptureValue.Current, team, null), 54.0));
        Expect(Same(ReadTagged("Given", AttributeCaptureValue.Current, rooted, null), 50.0));
        Expect(Same(ReadTagged("Given", AttributeCaptureValue.Current, null, team), 50.0));
        Expect(Same(ReadTagged("Given", AttributeCaptureValue.Bonus, null, null), 60.0));
        // 대상의 것은 따로다.
        Expect(Same(Read("Mana"), 50.0) && Same(Read("Health"), 100.0));
        // 원본에 없는 수치다.
        Expect(Read("Absent") == null);
        // 여기부터 하나마다 Warning 하나다.
        Expect(Read("Nobody") == null);
        Expect(ReadUpTo("Nobody", 0) == null);
        Expect(ReadAs("Given", AttributeCaptureValue.UpToChannel) == null);
        Expect(ReadTagged("Given", AttributeCaptureValue.UpToChannel, null, null) == null);
        Expect(ReadUpTo("Given", -1) == null);
        Expect(ReadUpTo("Given", 10) == null);
        Expect(!abilities.IsAttributeSet(CapturedAttribute("Nobody")));
        Expect(abilities.AttributeName(CapturedAttribute("given")) == "mana");
        Report();
        return;
    }
}

class Sees : Checking {
    override fn ReceiveExecute(): Result<void> {
        let abilities = World.System<AbilityWorldSystem>();
        let team = Tag("Team");
        let rooted = Tag("State.Rooted");
        let stunned = Tag("State.Stunned");
        Expect(Same(Level(), 3.0) && StackCount() == 2);
        Expect(Same(CallerValue(team), 8.0) && Same(CallerValueByName("Amount"), 7.0));
        Expect(CallerValue(rooted) == null && CallerValueByName("NobodyWroteThisName") == null);
        Expect(Target() != null && Source() != null && Target() != Source());
        Expect(Instigator() == Source()?.OwnerActor() && Causer() == Instigator());
        Expect(SourceObject() == Target()?.OwnerActor());
        Expect(Math.NearlyEqual(Origin() ?? vec3(0.0, 0.0, 0.0), vec3(1.0, 2.0, 3.0), 0.001));
        Expect((Hit()?.HitActor) == Target()?.OwnerActor());
        Expect(SourceHasTag(Tag("State")) && SourceHasTag(rooted) && !SourceHasTag(stunned));
        Expect(TargetHasTag(stunned) && !TargetHasTag(rooted) && !TargetHasTag(team));
        Expect(SourceTags().Has(rooted) && !SourceTags().Has(stunned));
        Expect(TargetTags().Has(stunned) && !TargetTags().Has(rooted));
        Expect(!abilities.IsEffectSet(Effect()));
        let chance = RandomFloat();
        Expect(chance >= 0.0 && chance < 1.0);
        // 빈 태그는 Warning이다.
        Expect(CallerValue(null) == null);
        Expect(!SourceHasTag(null));
        Report();
        return;
    }
}

// 주기 효과의 실행이고, 능력 체계를 바로 바꾸지 못한다.
class Burns : Checking {
    override fn ReceiveExecute(): Result<void> {
        Expect(World.System<AbilityWorldSystem>().IsEffectSet(Effect()));
        let system = Target() ?? return Error.NotFound;
        Expect(!system.SetAttributeBase(CapturedAttribute("Mana"), 1.0));
        Report();
        return;
    }
}
)spark";

constexpr StringView Names[] = {
    "OnlyWeak",      "OnlyWeak.Limit", "OnlyWeak.Fault",  "SilentCondition",
    "Lost",          "Lost.Full",      "Lost.Fault",      "Strike",
    "Strike.Damage", "Strike.Way",     "CountsCalls",     "CountsCalls.Calls",
    "Lingers",       "Checking",       "Checking.Checks", "Checking.Failed",
    "Reads",         "Sees",           "Burns",           "Picky",
    "Twice",         "Twice.Asked"};

constexpr NamedProgram Program{Text, Names};

// 스크립트의 Fault와 Way다.
constexpr int32 Error = 1;
constexpr int32 Fault = 2;
constexpr int32 Infinite = 3;
constexpr int32 NotANumber = 4;
constexpr int32 WhenLow = 5;

// 신호의 수를 센다.
class CueCounter final : public IAbilityCueSink {
public:
    void HandleCue(World&, const AbilityCueNotice&) noexcept override {
        ++count;
    }

    void PreloadCues(const tags::TagIdSet&) noexcept override {
    }

    uint32 count = 0;
};

// component가 쓰고 target이 받는 효과 하나다. 둘 다 체력 100, 마나 50이다. 효과의 사본은 처음 쓸 때
// 만들고 Refresh할 때까지 하나다.
struct EffectScriptScene : ScriptAbilityScene {
    explicit EffectScriptScene(const NamedProgram& used = Program) noexcept
        : ScriptAbilityScene(used), effect(assets.Effect()),
          target(world.MakeWith<TestVitalsSet>()) {
    }

    ScriptEffectCondition& AddCondition(TypeId script) noexcept {
        const ObjectHandle rule = assets.Sub<EffectCustomCondition>(effect);
        assets.Append<AbilityEffect>(effect, assets.Edit(effect).rules, rule);
        const ObjectHandle made = assets.Sub<ScriptEffectCondition>(rule);
        assets.Append<EffectCustomCondition>(
            rule, assets.Get<EffectCustomCondition>(rule).conditions, made);
        ScriptEffectCondition& condition = assets.Get<ScriptEffectCondition>(made);
        condition.scriptClass = ClassRef<EffectConditionScript>(script);
        return condition;
    }

    // 최대 체력에 더하는 크기다. 원본의 마나를 "Mana"로 읽는다.
    ScriptMagnitudeCalculation& AddMagnitude(TypeId script) noexcept {
        const ObjectHandle magnitude = assets.Sub<CalculatedMagnitude>(effect);
        const ObjectHandle made = assets.Sub<ScriptMagnitudeCalculation>(magnitude);
        assets.Link<CalculatedMagnitude>(
            magnitude, assets.Get<CalculatedMagnitude>(magnitude).calculation, made);
        (void)assets.Modifier(effect, "maxHealth", AttributeOp::Add, magnitude);
        ScriptMagnitudeCalculation& calculation = assets.Get<ScriptMagnitudeCalculation>(made);
        calculation.scriptClass = ClassRef<EffectMagnitudeScript>(script);
        Capture(calculation.captures, "Mana", assets.Vital("mana"), AttributeCaptureSide::Source);
        return calculation;
    }

    // 대상의 체력과 마나를 "Health"와 "Mana"로 읽는 실행이다. entry에 항목을 돌려준다.
    ScriptEffectExecution& AddExecution(TypeId script, ObjectHandle* entry = nullptr) noexcept {
        const ObjectHandle item = ability_test::AddEntry(assets, effect);
        const ObjectHandle made = assets.Sub<ScriptEffectExecution>(item);
        assets.Link<EffectExecutionEntry>(item, assets.Get<EffectExecutionEntry>(item).execution,
                                          made);
        ScriptEffectExecution& execution = assets.Get<ScriptEffectExecution>(made);
        execution.scriptClass = ClassRef<EffectExecutionScript>(script);
        Capture(execution.captures, "Health", assets.Vital("health"), AttributeCaptureSide::Target);
        Capture(execution.captures, "Mana", assets.Vital("mana"), AttributeCaptureSide::Target);
        if (entry != nullptr) {
            *entry = item;
        }

        return execution;
    }

    void Capture(Array<EffectScriptCapture>& captures, StringView name,
                 const AttributeRef& attribute, AttributeCaptureSide side) noexcept {
        EffectScriptCapture capture(assets.env.allocator);
        capture.attribute = attribute;
        capture.side = side;
        if (!capture.name.TryAssign(name) || !captures.TryPushBack(Move(capture))) {
            platform::Fatal("Test capture could not be added");
        }
    }

    // values에 이름이 name인 빈 값을 더한다.
    void AddValue(PropertyBag& values, StringView name, ValueType type,
                  TypeId valueType = {}) noexcept {
        PropertyBagPropertyDesc desc(assets.env.allocator);
        desc.valueType = type;
        desc.valueTypeId = valueType;
        if (!desc.name.TryAssign(name) ||
            !values.AddProperties(assets.assets.Types(), assets.env.allocator,
                                  Span<const PropertyBagPropertyDesc>(&desc, 1))) {
            platform::Fatal("Test script value could not be added");
        }
    }

    void SetInt(PropertyBag& values, StringView name, int64 value) noexcept {
        AddValue(values, name, ValueType::Int32);
        CHECK(values.SetInt64(name, value));
    }

    void SetFloat(PropertyBag& values, StringView name, double value) noexcept {
        AddValue(values, name, ValueType::Float32);
        CHECK(values.SetFloat64(name, value));
    }

    // 효과를 고쳤다. 다음에 새 사본을 만든다.
    void Refresh() noexcept {
        built = SharedPtr<const AbilityTemplateSet>();
    }

    AbilityEffectSpec Spec(float level = 1.0f) noexcept {
        if (!built) {
            built = assets.Built(effect);
        }

        auto made = Abilities().MakeEffectSpec(built, AbilityTemplateSet::Root, level);
        if (!made) {
            platform::Fatal("Test effect spec could not be made");
        }

        return Move(made.Value());
    }

    AbilityEffectApplied Apply(const AbilityEffectSpec& spec) noexcept {
        auto applied = Target().ApplyEffect(spec);
        if (!applied) {
            platform::Fatal("Test effect could not be applied");
        }

        return applied.Value();
    }

    AbilityEffectApplied Apply(float level = 1.0f) noexcept {
        return Apply(Spec(level));
    }

    AbilitySystemComponent& Target() noexcept {
        return world.Abilities(target);
    }

    float Now(const AttributeKey& key) noexcept {
        return world.Current(target, key);
    }

    bool SetBase(const AttributeKey& key, float value) noexcept {
        return Target().SetAttributeBase(key, value).IsOk();
    }

    // Checking에서 파생한 실행이 checks개를 모두 맞았다고 적었는지다.
    bool Checked(float checks) noexcept {
        const bool passed = Now(keys.mana) == checks && Now(keys.health) == 0.0f;
        if (!passed) {
            printf("  %g checks, the first failure is %g\n", Now(keys.mana), Now(keys.health));
        }

        return passed;
    }

    // World에 있는 Sparks 규칙 객체의 수다.
    usize Rules() noexcept {
        return world.State(component).WorldState()->effectScripts.Count();
    }

    // 효과의 잘못이 규칙이 말한 problem 하나인지다.
    bool Rejected(StringView problem) noexcept {
        const Array<AbilityEffectIssue> issues = assets.Issues(effect);
        const bool matched = issues.Size() == 1 &&
                             issues[0].kind == AbilityEffectIssue::Kind::RuleRejected &&
                             StringView(issues[0].problem) == problem;
        if (!matched) {
            printf("  %u issues\n", static_cast<uint32>(issues.Size()));
        }

        return matched;
    }

    ObjectHandle effect;
    ObjectHandle target;
    SharedPtr<const AbilityTemplateSet> built;
    VitalKeys keys;
};

// 데이터 오류가 되는 클래스 하나다.
struct ClassCase {
    StringView problem;
    TypeId script;
};

} // namespace

// --- 데이터 오류 ---

TEST(EffectScript_ConditionsCheckTheClass) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    ScriptEffectCondition& condition = scene.AddCondition(scene.program.ClassId("OnlyWeak"));
    CHECK(scene.assets.Issues(scene.effect).IsEmpty());
    const ClassCase cases[] = {
        {"it has no script class", TypeId{}},
        {"its script class is not registered", TypeId{Guid{9, 9}}},
        {"its script class does not derive from the base of this rule",
         scene.program.ClassId("Lost")},
        {"its script class is abstract", TypeIdOf<EffectConditionScript>()},
    };
    for (const ClassCase& item : cases) {
        condition.scriptClass = ClassRef<EffectConditionScript>(item.script);
        CHECK(scene.Rejected(item.problem));
    }
}

// 나머지 둘도 같은 검사를 쓴다.
TEST(EffectScript_EveryRuleChecksTheClass) {
    for (const bool executes : {false, true}) {
        EffectScriptScene scene;
        REQUIRE(scene.ready);
        if (executes) {
            (void)scene.AddExecution(scene.program.ClassId("Lost"));
        } else {
            (void)scene.AddMagnitude(scene.program.ClassId("Strike"));
        }

        CHECK(scene.Rejected("its script class does not derive from the base of this rule"));
    }
}

TEST(EffectScript_ChecksTheValues) {
    struct Case {
        StringView problem;
        StringView name;
        ValueType type;
        TypeId valueType;
    };
    const Case cases[] = {
        {"its script class has no field for one of its values", "Nobody", ValueType::Int32, {}},
        {"the type of one of its values does not match the field", "Limit", ValueType::String, {}},
        {"one of its values refers to an object", "Limit", ValueType::Object, TypeIdOf<Actor>()},
    };
    for (const Case& item : cases) {
        EffectScriptScene scene;
        REQUIRE(scene.ready);
        ScriptEffectCondition& condition = scene.AddCondition(scene.program.ClassId("OnlyWeak"));
        scene.SetFloat(condition.values, "Limit", 1.0);
        CHECK(scene.assets.Issues(scene.effect).IsEmpty());
        condition.values = PropertyBag();
        scene.AddValue(condition.values, item.name, item.type, item.valueType);
        CHECK(scene.Rejected(item.problem));
    }
}

TEST(EffectScript_ChecksTheCaptures) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    ScriptMagnitudeCalculation& calculation = scene.AddMagnitude(scene.program.ClassId("Lost"));
    CHECK(scene.assets.Issues(scene.effect).IsEmpty());
    // 이름은 대소문자를 가리지 않는다.
    scene.Capture(calculation.captures, "MANA", scene.assets.Vital("health"),
                  AttributeCaptureSide::Target);
    CHECK(scene.Rejected("two of its captures have the same name"));
    REQUIRE(calculation.captures[1].name.TryAssign(""));
    CHECK(scene.Rejected("one of its captures has no name"));
    REQUIRE(calculation.captures[1].name.TryAssign("Health"));
    CHECK(scene.assets.Issues(scene.effect).IsEmpty());
    calculation.captures[1].attribute = AttributeRef{};
    const Array<AbilityEffectIssue> issues = scene.assets.Issues(scene.effect);
    CHECK(issues.Size() == 1 && issues[0].kind == AbilityEffectIssue::Kind::MissingAttribute);
}

// --- 조건 ---

// 값 묶음은 처음 묻기 전에 들어가 있다.
TEST(EffectScript_ConditionDecides) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    ScriptEffectCondition& condition = scene.AddCondition(scene.program.ClassId("OnlyWeak"));
    CHECK(scene.Apply(3.0f).outcome == AbilityEffectOutcome::Executed);
    CHECK(scene.Apply(3.5f).refusal == AbilityEffectRefusal::Rule);
    scene.SetFloat(condition.values, "Limit", 5.0);
    scene.Refresh();
    CHECK(scene.Apply(5.0f).outcome == AbilityEffectOutcome::Executed);
    CHECK(scene.Apply(5.5f).refusal == AbilityEffectRefusal::Rule && logs.Took(0));
}

// 답하지 못하면 적용하지 않고 한 번 알린다.
TEST(EffectScript_AnUnansweredConditionRefuses) {
    struct Case {
        StringView script;
        int32 fault;
        // Assert의 메시지는 부를 때마다, 멈춘 위치는 처음 한 번만 남는다.
        uint32 asserts;
        uint32 stops;
    };
    const Case cases[] = {
        {"OnlyWeak", Error, 0, 0}, {"OnlyWeak", Fault, 1, 1}, {"SilentCondition", 0, 0, 0}};
    for (const Case& item : cases) {
        EffectScriptScene scene;
        REQUIRE(scene.ready);
        AbilityLogs logs;
        ScriptEffectCondition& condition = scene.AddCondition(scene.program.ClassId(item.script));
        if (item.fault != 0) {
            scene.SetInt(condition.values, "Fault", item.fault);
        }

        CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
        CHECK(logs.Took(item.asserts + item.stops, 1, "the effect is not applied"));
        CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule && logs.Took(item.asserts));
    }
}

// 짧은 동안 세 번 멈추면 객체가 격리된다. 다른 대상까지 거절하지 않도록 새로 만든다.
TEST(EffectScript_AnswersOthersAfterManyFaults) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddCondition(scene.program.ClassId("Picky"));
    REQUIRE(scene.Target().AddLooseTag(scene.world.Tag("State.Stunned")));
    AbilityLogs logs;
    const AbilityEffectSpec spec = scene.Spec();
    for (uint32 round = 0; round < 3; ++round) {
        CHECK(scene.Apply(spec).refusal == AbilityEffectRefusal::Rule);
    }

    // Assert의 메시지 셋과 멈춘 위치 하나다.
    CHECK(logs.Took(4, 1));
    const auto other = scene.Abilities().ApplyEffect(spec);
    CHECK(other && other.Value().outcome == AbilityEffectOutcome::Executed);
    // 새 객체여도 같은 스크립트라 다시 알리지 않는다.
    CHECK(scene.Apply(spec).refusal == AbilityEffectRefusal::Rule);
    CHECK(logs.Took(1) && scene.Rules() == 1);
}

// 쌓을 때마다 다시 묻는다.
TEST(EffectScript_AsksAgainForEachStack) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.AddCondition(scene.program.ClassId("Twice"));
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    data.durationPolicy = EffectDurationPolicy::Infinite;
    data.stacking = EffectStacking::ByTarget;
    const AbilityEffectSpec spec = scene.Spec();
    const auto first = scene.Apply(spec);
    CHECK(first.outcome == AbilityEffectOutcome::Attached);
    CHECK(scene.Apply(spec).outcome == AbilityEffectOutcome::Attached);
    CHECK(scene.Apply(spec).refusal == AbilityEffectRefusal::Rule);
    CHECK(scene.Target().EffectStackCount(first.effect) == 2 && logs.Took(0));
}

// --- 크기 ---

TEST(EffectScript_CalculatesTheMagnitude) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    ScriptMagnitudeCalculation& calculation = scene.AddMagnitude(scene.program.ClassId("Lost"));
    scene.assets.Edit(scene.effect).durationPolicy = EffectDurationPolicy::Infinite;
    scene.SetFloat(calculation.values, "Full", 80.0);
    const auto applied = scene.Apply();
    CHECK(applied.outcome == AbilityEffectOutcome::Attached);
    CHECK(scene.Now(scene.keys.maxHealth) == 130.0f);
    // 읽은 수치가 바뀌면 다시 셈한다.
    REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.mana, 20.0f));
    CHECK(scene.Now(scene.keys.maxHealth) == 160.0f && logs.Took(0));
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.Now(scene.keys.maxHealth) == 100.0f && scene.Rules() == 1);
}

// 유한하지 않은 셈은 스크립트를 멈추므로 답이 없는 것과 같다.
TEST(EffectScript_AnUnansweredMagnitudeRefuses) {
    for (const int32 fault : {Error, Fault, Infinite, NotANumber}) {
        EffectScriptScene scene;
        REQUIRE(scene.ready);
        AbilityLogs logs;
        ScriptMagnitudeCalculation& calculation = scene.AddMagnitude(scene.program.ClassId("Lost"));
        scene.SetInt(calculation.values, "Fault", fault);
        CHECK(scene.Apply().refusal == AbilityEffectRefusal::InvalidMagnitude);
        // Assert의 메시지는 부를 때마다, 스크립트가 멈춘 위치는 처음 한 번만 남는다.
        const uint32 asserted = fault == Fault ? 1 : 0;
        const uint32 stopped = fault == Error ? 0 : 1;
        const StringView reason = "its calculation failed";
        CHECK(logs.Took(1 + asserted + stopped, 1, reason));
        CHECK(scene.Apply().refusal == AbilityEffectRefusal::InvalidMagnitude);
        CHECK(logs.Took(1 + asserted, 0, reason) && scene.Now(scene.keys.maxHealth) == 100.0f);
    }
}

// 붙은 뒤에 답하지 못하면 앞의 크기를 지킨다.
TEST(EffectScript_KeepsTheLastMagnitude) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    scene.SetInt(scene.AddMagnitude(scene.program.ClassId("Lost")).values, "Fault", WhenLow);
    scene.assets.Edit(scene.effect).durationPolicy = EffectDurationPolicy::Infinite;
    CHECK(scene.Apply().outcome == AbilityEffectOutcome::Attached);
    CHECK(scene.Now(scene.keys.maxHealth) == 150.0f && logs.Took(0));
    REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.mana, 5.0f));
    CHECK(scene.Now(scene.keys.maxHealth) == 150.0f);
    CHECK(logs.Took(1, 1, "its calculation failed"));
    REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.mana, 20.0f));
    CHECK(scene.Now(scene.keys.maxHealth) == 180.0f && logs.Took(0));
}

// 대상의 수치도 읽고, 붙을 때의 값만 볼 수도 있다.
TEST(EffectScript_MagnitudeReadsWhatItCaptured) {
    for (const bool snapshot : {false, true}) {
        for (const AttributeCaptureSide side :
             {AttributeCaptureSide::Source, AttributeCaptureSide::Target}) {
            EffectScriptScene scene;
            REQUIRE(scene.ready);
            ScriptMagnitudeCalculation& calculation =
                scene.AddMagnitude(scene.program.ClassId("Lost"));
            calculation.captures[0].side = side;
            calculation.captures[0].snapshot = snapshot;
            scene.assets.Edit(scene.effect).durationPolicy = EffectDurationPolicy::Infinite;
            AbilitySystemComponent& read =
                side == AttributeCaptureSide::Source ? scene.Abilities() : scene.Target();
            REQUIRE(read.SetAttributeBase(scene.keys.mana, 40.0f));
            CHECK(scene.Apply().outcome == AbilityEffectOutcome::Attached);
            CHECK(scene.Now(scene.keys.maxHealth) == 160.0f);
            REQUIRE(read.SetAttributeBase(scene.keys.mana, 20.0f));
            CHECK(scene.Now(scene.keys.maxHealth) == (snapshot ? 160.0f : 180.0f));
        }
    }
}

// --- 실행 ---

TEST(EffectScript_ExecutionChangesAttributes) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    ScriptEffectExecution& execution = scene.AddExecution(scene.program.ClassId("Strike"));
    CHECK(scene.Apply().outcome == AbilityEffectOutcome::Executed);
    CHECK(scene.Now(scene.keys.health) == 90.0f);
    scene.SetFloat(execution.values, "Damage", 25.0);
    scene.SetInt(execution.values, "Way", 9);
    scene.Refresh();
    (void)scene.Apply();
    CHECK(scene.Now(scene.keys.health) == 64.0f && logs.Took(0));
}

// 낸 것을 모두 버린다.
TEST(EffectScript_AnUnansweredExecutionDoesNothing) {
    struct Case {
        int32 way;
        uint32 errors;
        uint32 warnings;
        // 까닭을 부를 때마다 알리는지다. 스크립트의 답이 없는 것만 한 번 알린다.
        bool repeats;
        // 스크립트가 멈춘 위치다. 처음 한 번만 남는다.
        uint32 stops = 0;
    };
    const Case cases[] = {{Error, 1, 1, false},
                          {Fault, 2, 1, false, 1},
                          {Infinite, 1, 1, false, 1},
                          {4, 1, 1, true},
                          {5, 1, 2, true}};
    for (const Case& item : cases) {
        EffectScriptScene scene;
        REQUIRE(scene.ready);
        AbilityLogs logs;
        scene.SetInt(scene.AddExecution(scene.program.ClassId("Strike")).values, "Way", item.way);
        (void)scene.Apply();
        CHECK(scene.Now(scene.keys.health) == 100.0f);
        CHECK(logs.Took(item.errors + item.stops, item.warnings, "skips its execution 0"));
        (void)scene.Apply();
        CHECK(logs.Took(item.errors, item.repeats ? item.warnings : 0, "skips its execution 0"));
    }
}

TEST(EffectScript_ExecutionHandlesStacksCuesAndLinks) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    CueCounter cues;
    AbilityWorldSubsystem& subsystem = *scene.world.world->GetSubsystem<AbilityWorldSubsystem>();
    REQUIRE(subsystem.SetCueSink(cues));
    ObjectHandle entry;
    ScriptEffectExecution& execution = scene.AddExecution(scene.program.ClassId("Strike"), &entry);
    scene.AddValue(execution.values, "Way", ValueType::Int32);
    const ObjectHandle cue = scene.assets.Sub<EffectCue>(scene.effect);
    scene.assets.AddTag(scene.assets.Get<EffectCue>(cue).tags, "Team");
    scene.assets.Append<AbilityEffect>(scene.effect, scene.assets.Edit(scene.effect).cues, cue);
    const ObjectHandle linked = scene.assets.Effect();
    (void)scene.assets.Modifier(linked, "mana", AttributeOp::Add,
                                scene.assets.Leveled(linked, 5.0f));
    (void)ability_test::AddEntryLink(scene.assets, entry, linked);
    struct Case {
        int64 way;
        float health;
        float mana;
        uint32 cues;
    };
    // 둘이 쌓여 10이 20이 된다.
    const Case cases[] = {
        {0, 80.0f, 50.0f, 1}, {6, 90.0f, 50.0f, 1}, {7, 80.0f, 50.0f, 0}, {8, 80.0f, 55.0f, 1}};
    for (const Case& item : cases) {
        REQUIRE(scene.SetBase(scene.keys.health, 100.0f) && scene.SetBase(scene.keys.mana, 50.0f));
        REQUIRE(execution.values.SetInt64("Way", item.way));
        scene.Refresh();
        cues.count = 0;
        AbilityEffectSpec spec = scene.Spec();
        REQUIRE(spec.SetStackCount(2));
        (void)scene.Apply(spec);
        CHECK(scene.Now(scene.keys.health) == item.health);
        CHECK(scene.Now(scene.keys.mana) == item.mana && cues.count == item.cues);
    }

    CHECK(logs.Took(0));
    subsystem.ClearCueSink(cues);
}

// --- 읽기 ---

TEST(EffectScript_ReadsAttributes) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    ScriptEffectExecution& execution = scene.AddExecution(scene.program.ClassId("Reads"));
    scene.Capture(execution.captures, "Given", scene.assets.Vital("mana"),
                  AttributeCaptureSide::Source);
    AttributeRef absent;
    absent.set = ClassRef<AttributeSet>::Of<EffectDurationSet>();
    absent.attribute = scene.assets.Text("outgoing");
    scene.Capture(execution.captures, "Absent", absent, AttributeCaptureSide::Source);

    // 원본의 마나는 (50 + 1 + 4) x 2다. 4는 Team 태그를 가진 효과가 주었다.
    detail::AttributeTable& table = scene.world.State(scene.component).Attributes();
    auto node = table.FindOrAdd(scene.keys.mana);
    REQUIRE(node);
    const auto contribute = [&](AttributeOp op, uint8 channel, float magnitude,
                                StringView from) noexcept {
        tags::TagIdSet owned(scene.world.dictionary, scene.world.system);
        REQUIRE(from.IsEmpty() || owned.TryAdd(scene.world.Tag(from)));
        auto source = SharedPtr<detail::EffectContributionSource>::TryMake(
            scene.world.system, SharedPtr<const AbilityTemplateSet>{}, Move(owned),
            tags::TagIdSet(scene.world.dictionary, scene.world.system));
        REQUIRE(source);
        REQUIRE(table.AddContribution(
            *node.Value(),
            {.op = op,
             .channel = channel,
             .magnitude = magnitude,
             .source = SharedPtr<const detail::EffectContributionSource>(Move(source.Value()))}));
    };
    contribute(AttributeOp::Add, 0, 1.0f, "");
    contribute(AttributeOp::Add, 0, 4.0f, "Team");
    contribute(AttributeOp::Multiply, 1, 2.0f, "");
    REQUIRE(table.Settle());

    AbilityLogs logs;
    (void)scene.Apply();
    CHECK(scene.Checked(19.0f) && logs.Took(0, 7, "EffectScript.CapturedAttribute"));
}

TEST(EffectScript_SeesTheApplication) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddExecution(scene.program.ClassId("Sees"));
    REQUIRE(scene.Abilities().AddLooseTag(scene.world.Tag("State.Rooted")));
    REQUIRE(scene.Target().AddLooseTag(scene.world.Tag("State.Stunned")));
    AbilityEffectSpec spec = scene.Spec(3.0f);
    REQUIRE(spec.SetCallerValue(scene.assets.Text("Amount"), 7.0f));
    REQUIRE(spec.SetCallerValue(scene.world.Tag("Team"), 8.0f) && spec.SetStackCount(2));
    const ObjectHandle struck = scene.Target().GetOwner();
    HitResult hit;
    hit.actor = struck;
    spec.Context().sourceObject = struck;
    spec.Context().hit = hit;
    spec.Context().origin = Vec3d(1.0, 2.0, 3.0);
    AbilityLogs logs;
    (void)scene.Apply(spec);
    CHECK(scene.Checked(16.0f) && logs.Took(0, 2, "EffectScript.SourceHasTag"));
}

// 주기마다 실행하는 효과의 handle이 있다. 능력 체계를 바로 바꾸는 함수는 Busy다.
TEST(EffectScript_PeriodicExecutionKnowsItsEffect) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddExecution(scene.program.ClassId("Burns"));
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    data.durationPolicy = EffectDurationPolicy::Infinite;
    data.period.value = 1.0f;
    AbilityLogs logs;
    CHECK(scene.Apply().outcome == AbilityEffectOutcome::Attached);
    CHECK(scene.Checked(2.0f) && logs.Took(0, 1, "Busy"));
}

// 함수가 돌지 않을 때는 아무것도 없다.
TEST(EffectScript_KnowsNothingOutsideACall) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    World& world = *scene.world.world;
    auto made =
        world.CreateScriptObject(scene.program.ClassId("Strike"), {}, ScriptObjectPrepare{});
    REQUIRE(made);
    const ObjectHandle object = made.Value().Handle();
    {
        AbilityLogs logs;
        auto& script = scene.world.Get<EffectExecutionScript>(object);
        CHECK(script.Level() == 0.0f && logs.Took(0, 1, "EffectScript.Level"));
        CHECK(script.StackCount() == 0 && logs.Took(0, 1, "EffectScript.StackCount"));
        CHECK(!script.CallerValueByName("Amount").HasValue());
        CHECK(logs.Took(0, 1, "EffectScript.CallerValueByName"));
        CHECK(script.Target().Handle().IsNull() && logs.Took(0, 1, "EffectScript.Target"));
        CHECK(script.SourceTags().tags.IsEmpty() && logs.Took(0, 1, "EffectScript.SourceTags"));
        CHECK(!script.Read("Mana").HasValue() && logs.Took(0, 1, "EffectScript.Read"));
        CHECK(script.CapturedAttribute("Mana").IsNull());
        CHECK(logs.Took(0, 1, "EffectScript.CapturedAttribute"));
        CHECK(script.Effect().IsNull() && logs.Took(0, 1, "EffectScript.Effect"));
        CHECK(script.RandomFloat() == 0.0f && logs.Took(0, 1, "EffectScript.RandomFloat"));
        script.AddCaptured("Mana", AttributeOp::Add, 1.0f);
        CHECK(logs.Took(0, 1, "EffectScript.AddCaptured"));
        script.HandleStacks();
        CHECK(logs.Took(0, 1, "EffectScript.HandleStacks"));
        const tags::Tag team = tags::FromTagId(scene.world.dictionary, scene.world.Tag("Team"));
        CHECK(!script.CallerValue(team).HasValue());
        CHECK(logs.Took(0, 1, "EffectScript.CallerValue"));
        CHECK(script.Source().Handle().IsNull() && logs.Took(0, 1, "EffectScript.Source"));
        CHECK(script.Instigator().Handle().IsNull() && logs.Took(0, 1, "EffectScript.Instigator"));
        CHECK(script.Causer().Handle().IsNull() && logs.Took(0, 1, "EffectScript.Causer"));
        CHECK(script.SourceObject().Handle().IsNull());
        CHECK(logs.Took(0, 1, "EffectScript.SourceObject"));
        CHECK(!script.Hit().HasValue() && logs.Took(0, 1, "EffectScript.Hit"));
        CHECK(!script.Origin().HasValue() && logs.Took(0, 1, "EffectScript.Origin"));
        CHECK(script.TargetTags().tags.IsEmpty() && logs.Took(0, 1, "EffectScript.TargetTags"));
        CHECK(!script.SourceHasTag(team) && logs.Took(0, 1, "EffectScript.SourceHasTag"));
        CHECK(!script.TargetHasTag(team) && logs.Took(0, 1, "EffectScript.TargetHasTag"));
        constexpr AttributeCaptureValue Current = AttributeCaptureValue::Current;
        CHECK(!script.ReadAs("Mana", Current).HasValue());
        CHECK(logs.Took(0, 1, "EffectScript.ReadAs"));
        CHECK(!script.ReadUpTo("Mana", 0).HasValue() && logs.Took(0, 1, "EffectScript.ReadUpTo"));
        CHECK(!script.ReadTagged("Mana", Current, team, team).HasValue());
        CHECK(logs.Took(0, 1, "EffectScript.ReadTagged"));
        script.AddChange(scene.assets.Vital("mana"), AttributeOp::Add, 1.0f);
        CHECK(logs.Took(0, 1, "EffectScript.AddChange"));
        script.HandleCues();
        CHECK(logs.Took(0, 1, "EffectScript.HandleCues"));
        script.ApplyLinks();
        CHECK(logs.Took(0, 1, "EffectScript.ApplyLinks"));
    }

    made.Value().Reset();
    world.DestroyScriptObject(object);
}

// --- 객체 ---

// 규칙 하나를 모든 대상이 함께 쓴다. 규칙이 다르면 객체도 다르다.
TEST(EffectScript_TargetsShareTheObject) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.AddExecution(scene.program.ClassId("CountsCalls"));
    CHECK(scene.Rules() == 0);
    (void)scene.Apply();
    const AbilityEffectSpec spec = scene.Spec();
    REQUIRE(scene.Abilities().ApplyEffect(spec));
    CHECK(scene.Now(scene.keys.mana) == 1.0f && scene.Rules() == 1);
    CHECK(scene.world.Current(scene.component, scene.keys.mana) == 2.0f);
    // 새 사본의 규칙은 새 객체다.
    scene.Refresh();
    (void)scene.Apply();
    CHECK(scene.Now(scene.keys.mana) == 1.0f && scene.Rules() == 2 && logs.Took(0));
}

// 사본을 아무도 쥐지 않으면 다음에 다른 규칙을 더할 때 치운다.
TEST(EffectScript_DropsRulesNobodyHolds) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddExecution(scene.program.ClassId("CountsCalls"));
    for (uint32 round = 0; round < 3; ++round) {
        scene.Refresh();
        (void)scene.Apply();
        CHECK(scene.Now(scene.keys.mana) == 1.0f && scene.Rules() == 1);
    }
}

TEST(EffectScript_CancelsWhatItLeavesWaiting) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.AddExecution(scene.program.ClassId("Lingers"));
    (void)scene.Apply();
    CHECK(scene.Now(scene.keys.mana) == 7.0f);
    REQUIRE(scene.world.Frame() && scene.world.Frame());
    CHECK(logs.Took(0));
}

// 붙은 효과가 남은 채 World가 끝난다.
TEST(EffectScript_WorldMayEndFirst) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddMagnitude(scene.program.ClassId("Lost"));
    scene.assets.Edit(scene.effect).durationPolicy = EffectDurationPolicy::Infinite;
    (void)scene.Apply();
    CHECK(scene.Now(scene.keys.maxHealth) == 150.0f);
    AbilityLogs logs;
    scene.world.End();
    CHECK(logs.Took(0));
}

// 다시 읽으면 값 묶음을 넣은 새 객체로 부른다. 만들지 못하면 한 번 알리고 다시 읽을 때까지
// 그대로다.
TEST(EffectScript_SurvivesAReload) {
    static constexpr StringView Before =
        R"spark(class Growing : EffectExecutionScript {
    var Bonus: float32 = 1.0;
    var Calls: int32 = 0;

    override fn ReceiveExecute(): Result<void> {
        Calls = Calls + 1;
        AddCaptured("Mana", AttributeOp.Override, Bonus + float32(Calls));
        return;
    }
}
)spark";
    static constexpr StringView After =
        R"spark(class Growing : EffectExecutionScript {
    var Bonus: float32 = 1.0;
    var Calls: int32 = 0;

    override fn ReceiveExecute(): Result<void> {
        Calls = Calls + 1;
        AddCaptured("Mana", AttributeOp.Override, Bonus * 10.0 + float32(Calls));
        return;
    }
}
)spark";
    // Bonus가 없어 값 묶음을 넣지 못한다.
    static constexpr StringView Broken =
        R"spark(class Growing : EffectExecutionScript {
    var Calls: int32 = 0;

    override fn ReceiveExecute(): Result<void> {
        Calls = Calls + 1;
        AddCaptured("Mana", AttributeOp.Override, float32(Calls));
        return;
    }
}
)spark";
    static constexpr StringView GrowingNames[] = {"Growing", "Growing.Bonus", "Growing.Calls"};
    static constexpr StringView BrokenNames[] = {"Growing", "", "Growing.Calls"};
    for (const bool breaks : {false, true}) {
        EffectScriptScene scene(NamedProgram{Before, GrowingNames});
        REQUIRE(scene.ready);
        scene.SetFloat(scene.AddExecution(scene.program.ClassId("Growing")).values, "Bonus", 5.0);
        (void)scene.Apply();
        (void)scene.Apply();
        CHECK(scene.Now(scene.keys.mana) == 7.0f);
        REQUIRE(scene.Reload(breaks ? NamedProgram{Broken, BrokenNames}
                                    : NamedProgram{After, GrowingNames}));
        REQUIRE(scene.world.Frame());
        AbilityLogs logs;
        (void)scene.Apply();
        CHECK(scene.Now(scene.keys.mana) == (breaks ? 7.0f : 51.0f) && scene.Rules() == 1);
        // 만들지 못한 까닭과 넘긴 실행이다. 다음에는 만들어 보지 않는다.
        CHECK(logs.Took(breaks ? 2 : 0, breaks ? 1 : 0));
        (void)scene.Apply();
        CHECK(scene.Now(scene.keys.mana) == (breaks ? 7.0f : 52.0f));
        CHECK(logs.Took(breaks ? 1 : 0));
    }
}

// 함수 본문만 바꿔도 다시 알린다. 본문만 바뀌면 클래스의 revision은 그대로다.
TEST(EffectScript_WarnsAgainAfterAReload) {
    static constexpr StringView Bodies[] = {
        R"spark(class Judge : EffectConditionScript {
    override fn ReceiveCanApply(): Result<bool> {
        return Error.Failed;
    }
}
)spark",
        R"spark(class Judge : EffectConditionScript {
    override fn ReceiveCanApply(): Result<bool> {
        return Error.NotFound;
    }
}
)spark",
        R"spark(class Judge : EffectConditionScript {
    override fn ReceiveCanApply(): Result<bool> {
        return true;
    }
}
)spark"};
    static constexpr StringView JudgeNames[] = {"Judge"};
    EffectScriptScene scene(NamedProgram{Bodies[0], JudgeNames});
    REQUIRE(scene.ready);
    (void)scene.AddCondition(scene.program.ClassId("Judge"));
    const World& world = *scene.world.world;
    AbilityLogs logs;
    for (usize round = 0; round < 2; ++round) {
        CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
        CHECK(logs.Took(0, 1, round == 0 ? "(DependencyFailed)" : "(NotFound)"));
        CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule && logs.Took(0));
        const uint32 revision = world.ScriptRevision();
        REQUIRE(scene.Reload(NamedProgram{Bodies[round + 1], JudgeNames}));
        REQUIRE(scene.world.Frame());
        CHECK(world.ScriptRevision() == revision + 1);
    }

    CHECK(scene.Apply().outcome == AbilityEffectOutcome::Executed && logs.Took(0));
}

// 메모리가 모자라 답하지 못한 규칙도 다음에는 답한다.
TEST(EffectScript_SurvivesOutOfMemory) {
    EffectScriptScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddCondition(scene.program.ClassId("OnlyWeak"));
    (void)scene.AddExecution(scene.program.ClassId("Strike"));
    uint32 failures = 0;
    bool finished = false;
    for (uint32 attempt = 1; !finished; ++attempt) {
        REQUIRE(scene.SetBase(scene.keys.health, 100.0f));
        scene.Refresh();
        const AbilityEffectSpec spec = scene.Spec();
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Target().ApplyEffect(spec);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        const float health = scene.Now(scene.keys.health);
        failures += health == 100.0f ? 1u : 0u;
        CHECK(health == 100.0f || health == 90.0f);
        CHECK(!finished || (applied && health == 90.0f));
        const auto again = scene.Target().ApplyEffect(spec);
        CHECK(again && again.Value().outcome == AbilityEffectOutcome::Executed);
        CHECK(scene.Now(scene.keys.health) == health - 10.0f);
        REQUIRE(scene.world.Frame());
    }

    CHECK(failures > 0);
}

} // namespace effect_script_tests_file

} // namespace rocks::test
