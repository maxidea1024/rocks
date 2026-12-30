#include <PlumeTestFixtures/PlumeScriptTestEnv.h>

#include <Base/InitializerList.h>

#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeExecutionState.h>
#include <TestSupport/Test.h>

// 분기 노드 실행 규칙 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 노드
// 규칙): Select는 첫 경우가 기본이고 뒤 경우가 selector == 값일 때 덮는다(정수·enum·bool), If는
// static 조건이어도 두 쪽을 컴파일하고 일반 수치 출력은 Largest다, StaticSwitch는 값이 없으면
// 0·static 입력 기본값을 쓰고 enum은 값으로 찾는다(PUD56), Add·Subtract·Mul은 static 입력 모두를
// 접는다.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize BranchRows = 4;
constexpr usize BranchIntegerCases = 3;
constexpr float BranchCaseBase = 10.0f;
constexpr float BranchTrueValue = 1.0f;
constexpr float BranchFalseValue = 2.0f;
constexpr float BranchDeltaTime = 0.25f;
constexpr int32 BranchSparseMiddle = 5;
constexpr int32 BranchSparseMissing = 1;
constexpr int32 BranchSparseHigh = 9;
constexpr StringView BranchSparseEnum = "PlumeCompilerTestSparse";
constexpr StringView BranchIntegerPins[] = {"Value if 0", "Value if 1", "Value if 2"};

struct BranchAgeGraph {
    Guid map;
    Guid set;
    Guid output;
};

// map → set(Particles.Age) → output. value 노드의 valuePin을 Age에 잇는다.
BranchAgeGraph BranchWriteAge(ScriptDoc& doc, Guid value, StringView valuePin) noexcept {
    BranchAgeGraph graph;
    graph.map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    graph.set = doc.MapSet({{"Particles.Age", "float"}});
    graph.output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(graph.map, "Output", graph.set, "Source");
    doc.Connect(value, valuePin, graph.set, "Particles.Age");
    doc.Connect(graph.set, "Dest", graph.output, "Source");
    return graph;
}

PlumeCompiledScript BranchCompile(ScriptDoc& doc, Guid output,
                                  Span<const PlumeScriptAttribute> attributes = {},
                                  Span<const PlumeStaticValue> statics = {}) noexcept {
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes, statics);
}

// 경우 값이 base + 번호인 정수 StaticSwitch다(선택자는 핀).
Guid BranchIntegerSwitch(ScriptEnv& env, ScriptDoc& doc) noexcept {
    PlumeStaticSwitchNodeProperties properties(env.allocator);
    properties.switchType = PlumeStaticSwitchType::Integer;
    properties.caseCount = static_cast<int32>(BranchIntegerCases);
    properties.exposeAsPin = true;
    env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
    for (usize index = 0; index < BranchIntegerCases; ++index) {
        doc.SetValue(choose, BranchIntegerPins[index],
                     FloatBytes({BranchCaseBase + static_cast<float>(index)}));
    }

    return choose;
}

float BranchAgeAt(const PlumeCompiledScript& compiled, usize row) noexcept {
    ScriptRun run(compiled, BranchRows);
    run.Execute();
    return run.OutFloat("Particles.Age", 0, row);
}

PlumeTypeId BranchSparseType() noexcept {
    const PlumeEnumValue values[] = {{"A", 0}, {"B", BranchSparseMiddle}, {"C", BranchSparseHigh}};
    auto registered = PlumeTypeRegistry::RegisterEnum(BranchSparseEnum, values);
    Need(static_cast<bool>(registered), "Plume branch test enum was not registered");
    return registered.Value();
}

} // namespace

TEST(PlumeCompiler_ScriptSelectIntegerCases) {
    // Select(Engine.ExecIndex){0, 1, 2}: 0·1·2행은 그 경우, 맞는 경우가 없는 3행은 첫 경우다(UE).
    ScriptEnv env;
    ScriptDoc doc(env);
    PlumeSelectNodeProperties properties(env.allocator);
    properties.caseCount = static_cast<int32>(BranchIntegerCases);
    env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid choose = doc.Add(PlumeNodeKind::Select, properties);
    const Guid index = doc.Input("Engine.ExecIndex", "int", PlumeInputUsage::Parameter);
    doc.Connect(index, "Output", choose, "Selector");
    for (usize entry = 0; entry < BranchIntegerCases; ++entry) {
        doc.SetValue(choose, BranchIntegerPins[entry],
                     FloatBytes({BranchCaseBase + static_cast<float>(entry)}));
    }

    const BranchAgeGraph graph = BranchWriteAge(doc, choose, "Value");
    const PlumeCompiledScript compiled = BranchCompile(doc, graph.output);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, BranchRows);
    run.Execute();
    const float expected[] = {BranchCaseBase, BranchCaseBase + 1.0f, BranchCaseBase + 2.0f,
                              BranchCaseBase};
    for (usize row = 0; row < BranchRows; ++row) {
        CHECK(run.OutFloat("Particles.Age", 0, row) == expected[row]);
    }
}

TEST(PlumeCompiler_ScriptSelectEnumCases) {
    // enum Select는 보이는 값만 경우다(숨긴 Disabled = 4는 맞는 경우가 없어 첫 경우 Active).
    ScriptEnv env;
    ScriptDoc doc(env);
    auto state = PlumeTypeRegistry::Find(PlumeExecutionStateTypeName);
    REQUIRE(state);
    PlumeSelectNodeProperties properties(env.allocator);
    properties.selectorType = env.Intern(PlumeExecutionStateTypeName);
    env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid choose = doc.Add(PlumeNodeKind::Select, properties);
    const StringView cases[] = {"Value if Active", "Value if Inactive", "Value if InactiveClear",
                                "Value if Complete"};
    for (usize entry = 0; entry < sizeof(cases) / sizeof(cases[0]); ++entry) {
        doc.SetValue(choose, cases[entry],
                     FloatBytes({BranchCaseBase + static_cast<float>(entry)}));
    }

    const BranchAgeGraph graph = BranchWriteAge(doc, choose, "Value");
    const Guid get = doc.MapGet({{"Particles.State", PlumeExecutionStateTypeName}});
    doc.Connect(graph.map, "Output", get, "Source");
    doc.Connect(get, "Particles.State", choose, "Selector");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.State"), state.Value()}};
    const PlumeCompiledScript compiled = BranchCompile(doc, graph.output, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, BranchRows);
    const PlumeExecutionState states[] = {
        PlumeExecutionState::Active, PlumeExecutionState::Complete, PlumeExecutionState::Disabled,
        PlumeExecutionState::Inactive};
    for (usize row = 0; row < BranchRows; ++row) {
        run.SetInt("Particles.State", 0, row, static_cast<int32>(states[row]));
    }

    run.Execute();
    const float expected[] = {BranchCaseBase, BranchCaseBase + 3.0f, BranchCaseBase,
                              BranchCaseBase + 1.0f};
    for (usize row = 0; row < BranchRows; ++row) {
        CHECK(run.OutFloat("Particles.Age", 0, row) == expected[row]);
    }
}

TEST(PlumeCompiler_ScriptIfStaticCondition) {
    // static 조건 If도 두 쪽을 컴파일한다(UE — 거짓 쪽의 결함도 오류다).
    ScriptEnv env;
    for (const bool broken : {true, false}) {
        ScriptDoc doc(env);
        PlumePinListProperties properties(env.allocator);
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid branch = doc.Add(PlumeNodeKind::If, properties);
        const Guid flag = doc.Input("Flag", "bool", PlumeInputUsage::Parameter, true);
        doc.Connect(flag, "Output", branch, "Condition");
        doc.SetValue(branch, "Value if True", FloatBytes({BranchTrueValue}));
        const BranchAgeGraph graph = BranchWriteAge(doc, branch, "Value");
        if (broken) {
            const Guid get = doc.MapGet({{"Particles.Missing", "float"}});
            doc.Connect(graph.map, "Output", get, "Source");
            doc.Connect(get, "Particles.Missing", branch, "Value if False");
        } else {
            doc.SetValue(branch, "Value if False", FloatBytes({BranchFalseValue}));
        }

        const PlumeStaticValue statics[] = {{env.Intern("Flag"), 1}};
        const PlumeCompiledScript compiled = BranchCompile(doc, graph.output, {}, statics);
        if (broken) {
            CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::AttributeNotWritten,
                              "Particles.Missing"));
        } else {
            REQUIRE(compiled.succeeded);
            CHECK(BranchAgeAt(compiled, 0) == BranchTrueValue);
        }
    }
}

TEST(PlumeCompiler_ScriptIfGenericOutput) {
    // If 일반 수치 출력은 두 입력 타입의 Largest(int, float → float)다(UE If ResolveNumerics).
    ScriptEnv env;
    ScriptDoc doc(env);
    PlumePinListProperties properties(env.allocator);
    env.Pins(properties.outputs, {{"Value", "genericNumeric"}});
    const Guid branch = doc.Add(PlumeNodeKind::If, properties);
    const Guid index = doc.Input("Engine.ExecIndex", "int", PlumeInputUsage::Parameter);
    const Guid step = doc.Input("Engine.DeltaTime", "float", PlumeInputUsage::Parameter);
    doc.Connect(index, "Output", branch, "Value if True");
    doc.Connect(step, "Output", branch, "Value if False");
    const BranchAgeGraph graph = BranchWriteAge(doc, branch, "Value");
    const Guid get = doc.MapGet({{"Particles.Flag", "bool"}});
    doc.Connect(graph.map, "Output", get, "Source");
    doc.Connect(get, "Particles.Flag", branch, "Condition");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Flag"), PlumeTypes::Bool}};
    const PlumeCompiledScript compiled = BranchCompile(doc, graph.output, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, BranchRows);
    run.SetUniform("Engine.DeltaTime", 0, FloatBits(BranchDeltaTime));
    for (usize row = 0; row < BranchRows; ++row) {
        run.SetInt("Particles.Flag", 0, row, row % 2 == 0 ? -1 : 0);
    }

    run.Execute();
    for (usize row = 0; row < BranchRows; ++row) {
        CHECK(run.OutFloat("Particles.Age", 0, row) ==
              (row % 2 == 0 ? static_cast<float>(row) : BranchDeltaTime));
    }
}

TEST(PlumeCompiler_ScriptSelectGenericOutput) {
    // Select에는 수치 해석이 없다(UE None) — 일반 수치 출력은 UnresolvedNumeric이다.
    ScriptEnv env;
    ScriptDoc doc(env);
    PlumeSelectNodeProperties properties(env.allocator);
    env.Pins(properties.outputs, {{"Value", "genericNumeric"}});
    const Guid choose = doc.Add(PlumeNodeKind::Select, properties);
    const Guid index = doc.Input("Engine.ExecIndex", "int", PlumeInputUsage::Parameter);
    doc.Connect(index, "Output", choose, "Selector");
    doc.Connect(index, "Output", choose, "Value if 0");
    doc.Connect(index, "Output", choose, "Value if 1");
    const BranchAgeGraph graph = BranchWriteAge(doc, choose, "Value");
    const PlumeCompiledScript compiled = BranchCompile(doc, graph.output);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::UnresolvedNumeric, ""));
    CHECK(compiled.messages[0].node == choose);
}

TEST(PlumeCompiler_ScriptStaticSwitchSelectorSources) {
    ScriptEnv env;
    {
        // 요청에 없는 inputParameter는 0이다(UE 기본).
        ScriptDoc doc(env);
        PlumeStaticSwitchNodeProperties properties(env.allocator);
        properties.switchType = PlumeStaticSwitchType::Integer;
        properties.caseCount = static_cast<int32>(BranchIntegerCases);
        properties.inputParameter = env.Intern("Mode");
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
        for (usize index = 0; index < BranchIntegerCases; ++index) {
            doc.SetValue(choose, BranchIntegerPins[index],
                         FloatBytes({BranchCaseBase + static_cast<float>(index)}));
        }

        const BranchAgeGraph graph = BranchWriteAge(doc, choose, "Value");
        const PlumeCompiledScript compiled = BranchCompile(doc, graph.output);
        REQUIRE(compiled.succeeded);
        CHECK(BranchAgeAt(compiled, 0) == BranchCaseBase);
    }

    // 요청 static 값이 없으면 static 입력 노드 기본값이다.
    ScriptDoc doc(env);
    const Guid choose = BranchIntegerSwitch(env, doc);
    const Array<uint8> one = IntBytes({1});
    const Guid selector = doc.Input("Mode", "int", PlumeInputUsage::Parameter, true, &one);
    doc.Connect(selector, "Output", choose, "Selector");
    const BranchAgeGraph graph = BranchWriteAge(doc, choose, "Value");
    const PlumeCompiledScript compiled = BranchCompile(doc, graph.output);
    REQUIRE(compiled.succeeded);
    CHECK(BranchAgeAt(compiled, 0) == BranchCaseBase + 1.0f);
}

TEST(PlumeCompiler_ScriptStaticSwitchSparseEnum) {
    // 값이 띄엄띄엄한 enum{A=0, B=5, C=9}: 값 5는 B다(PUD56 — 값으로 찾는다). 없는 값 1은 경우
    // 번호로 잘라 B이고 Warning이다. 9는 C다.
    ScriptEnv env;
    BranchSparseType();
    const int32 selectors[] = {BranchSparseMiddle, BranchSparseMissing, BranchSparseHigh};
    const float expected[] = {BranchCaseBase + 1.0f, BranchCaseBase + 1.0f, BranchCaseBase + 2.0f};
    const StringView cases[] = {"Value if A", "Value if B", "Value if C"};
    for (usize entry = 0; entry < sizeof(selectors) / sizeof(selectors[0]); ++entry) {
        ScriptDoc doc(env);
        PlumeStaticSwitchNodeProperties properties(env.allocator);
        properties.switchType = PlumeStaticSwitchType::Enum;
        properties.enumType = env.Intern(BranchSparseEnum);
        properties.inputParameter = env.Intern("Sparse");
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
        for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            doc.SetValue(choose, cases[index],
                         FloatBytes({BranchCaseBase + static_cast<float>(index)}));
        }

        const BranchAgeGraph graph = BranchWriteAge(doc, choose, "Value");
        const PlumeStaticValue statics[] = {{env.Intern("Sparse"), selectors[entry]}};
        const PlumeCompiledScript compiled = BranchCompile(doc, graph.output, {}, statics);
        REQUIRE(compiled.succeeded);
        CHECK(BranchAgeAt(compiled, 0) == expected[entry]);
        if (selectors[entry] == BranchSparseMissing) {
            CHECK(OnlyWarning(compiled, PlumeCompileMessageCode::StaticSwitchOutOfRange, "1"));
        } else {
            CHECK(compiled.messages.IsEmpty());
        }
    }
}

TEST(PlumeCompiler_ScriptStaticOpFolding) {
    // static 입력 모두인 Add·Subtract·Mul은 static 값을 낸다(UE StaticVariableResolveFunction) —
    // static 분기 선택자로 쓸 수 있다.
    struct FoldCase {
        StringView op;
        int32 a;
        int32 b;
        usize chosen;
    };

    const FoldCase cases[] = {
        {"Numeric::Add", 1, 1, 2}, {"Numeric::Subtract", 3, 2, 1}, {"Numeric::Mul", 2, 1, 2}};
    ScriptEnv env;
    for (const FoldCase& fold : cases) {
        ScriptDoc doc(env);
        const Guid choose = BranchIntegerSwitch(env, doc);
        const Guid op = doc.Op(fold.op);
        const Guid a = doc.Input("A", "int", PlumeInputUsage::Parameter, true);
        const Guid b = doc.Input("B", "int", PlumeInputUsage::Parameter, true);
        doc.Connect(a, "Output", op, "A");
        doc.Connect(b, "Output", op, "B");
        doc.Connect(op, "Result", choose, "Selector");
        const BranchAgeGraph graph = BranchWriteAge(doc, choose, "Value");
        const PlumeStaticValue statics[] = {{env.Intern("A"), fold.a}, {env.Intern("B"), fold.b}};
        const PlumeCompiledScript compiled = BranchCompile(doc, graph.output, {}, statics);
        REQUIRE(compiled.succeeded);
        CHECK(BranchAgeAt(compiled, 0) == BranchCaseBase + static_cast<float>(fold.chosen));
    }
}

} // namespace rocks::plume_compiler_test
