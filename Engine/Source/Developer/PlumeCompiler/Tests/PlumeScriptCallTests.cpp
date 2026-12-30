#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>

#include <Base/InitializerList.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlumeSchema/PlumeAssignmentNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU4c1 호출 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.7·6.12.8절): 모듈·함수·
// 동적 입력 인라인, 모듈 별칭, override 쓰기, static 값 전파, 떨어진 값 기록, 호출 오류.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize CallRows = 4;
constexpr float CallDeltaTime = 0.5f;
constexpr float CallFirstAccel = 2.0f;
constexpr float CallSecondAccel = 3.0f;
constexpr float CallMass = 7.0f;
constexpr float CallLinkedValue = 11.0f;
constexpr float CallStoredValue = 100.0f;
constexpr float CallCalleeDefault = 4.0f;
constexpr float CallOptionalDefault = 9.0f;
constexpr float CallNestedValue = 3.0f;
constexpr float CallAliasValue = 6.0f;
constexpr float CallDefaultPinValue = 5.0f;
constexpr float CallOtherDefaultValue = 8.0f;
constexpr float CallCaseBase = 20.0f;
constexpr usize CallSwitchCases = 3;
constexpr StringView CallSwitchPins[] = {"Value if 0", "Value if 1", "Value if 2"};
constexpr usize CallLargeJunkNodes = 4096;
constexpr usize CallLargeCalls = 257;

float CallAgeIn(usize row) noexcept {
    return static_cast<float>(row) + 0.25f;
}

// 갱신 단계 Particles.Age 하나를 넣고 실행한 Age 출력이다.
float CallRunAge(const PlumeCompiledScript& compiled, usize row) noexcept {
    ScriptRun run(compiled, CallRows);
    for (usize index = 0; index < CallRows; ++index) {
        run.SetFloat("Particles.Age", 0, index, CallAgeIn(index));
    }

    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View() == "Engine.DeltaTime") {
            run.SetUniform("Engine.DeltaTime", 0, FloatBits(CallDeltaTime));
        }
    }

    run.Execute();
    return run.OutFloat("Particles.Age", 0, row);
}

PlumeCompiledScript CallCompile(ScriptDoc& doc, Guid output) noexcept {
    const PlumeScriptAttribute attributes[] = {
        {doc.env.Intern("Particles.Age"), PlumeTypes::Float}};
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
}

// Particles.Age += Module.Accel × Engine.DeltaTime 모듈이다.
void CallAccelModule(ScriptDoc& callee) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid get = callee.MapGet(
        {{"Module.Accel", "float"}, {"Particles.Age", "float"}, {"Engine.DeltaTime", "float"}});
    const Guid mul = callee.Op("Numeric::Mul");
    const Guid add = callee.Op("Numeric::Add");
    const Guid set = callee.MapSet({{"Particles.Age", "float"}});
    callee.Connect(shell.map, "Output", get, "Source");
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(get, "Module.Accel", mul, "A");
    callee.Connect(get, "Engine.DeltaTime", mul, "B");
    callee.Connect(get, "Particles.Age", add, "A");
    callee.Connect(mul, "Result", add, "B");
    callee.Connect(add, "Result", set, "Particles.Age");
    callee.Connect(set, "Dest", shell.output, "Source");
}

// 이름 name의 float 맵 값을 Particles.Age에 쓰는 모듈이다(별칭 시험 — 쓰기 뒤 읽기).
void CallCopyModule(ScriptDoc& callee, StringView write, StringView read) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Array<uint8> value = FloatBytes({CallAliasValue});
    const Guid set = callee.MapSet({{write, "float"}});
    callee.SetValue(set, write, value);
    callee.Connect(shell.map, "Output", set, "Source");
    if (read.IsEmpty()) {
        callee.Connect(set, "Dest", shell.output, "Source");
        return;
    }

    const Guid get = callee.MapGet({{read, "float"}});
    const Guid age = callee.MapSet({{"Particles.Age", "float"}});
    callee.Connect(set, "Dest", get, "Source");
    callee.Connect(set, "Dest", age, "Source");
    callee.Connect(get, read, age, "Particles.Age");
    callee.Connect(age, "Dest", shell.output, "Source");
}

// 단계 그래프: map → (front) → call(name) → (back) → output. 호출 노드 id다.
struct CallStage {
    Guid map;
    Guid call;
    Guid output;
};

// map → call → output 단계다.
CallStage CallSimpleStage(ScriptDoc& doc, StringView name, AssetId script,
                          std::initializer_list<ScriptPin> values = {}) noexcept {
    CallStage stage;
    stage.map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    stage.call = ModuleCall(doc, name, script, values);
    stage.output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(stage.map, "Output", stage.call, "Source");
    doc.Connect(stage.call, "Dest", stage.output, "Source");
    return stage;
}

// map → override(<name>.Accel = value) → call 사슬 하나를 head 뒤에 잇고 call Dest를 돌려준다.
Guid CallOverride(ScriptDoc& doc, Guid head, StringView headPin, StringView name,
                  StringView overrideName, float value, AssetId script) noexcept {
    const Guid set = doc.MapSet({{overrideName, "float"}});
    doc.SetValue(set, overrideName, FloatBytes({value}));
    const Guid call = ModuleCall(doc, name, script);
    doc.Connect(head, headPin, set, "Source");
    doc.Connect(set, "Dest", call, "Source");
    return call;
}

// 경우 값이 CallCaseBase + 번호인 정수 StaticSwitch다(exposeAsPin이면 Selector 핀, 아니면
// inputParameter 이름의 호출 static 핀).
Guid CallIntegerSwitch(ScriptDoc& doc, bool exposeAsPin, StringView parameter) noexcept {
    PlumeStaticSwitchNodeProperties properties(doc.env.allocator);
    properties.switchType = PlumeStaticSwitchType::Integer;
    properties.caseCount = static_cast<int32>(CallSwitchCases);
    properties.exposeAsPin = exposeAsPin;
    if (!parameter.IsEmpty()) {
        properties.inputParameter = doc.env.Intern(parameter);
    }

    doc.env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
    for (usize index = 0; index < CallSwitchCases; ++index) {
        doc.SetValue(choose, CallSwitchPins[index],
                     FloatBytes({CallCaseBase + static_cast<float>(index)}));
    }

    return choose;
}

// 호출 static 핀 Mode로 고른 값을 Particles.Age에 쓰는 모듈이다.
void CallSwitchModule(ScriptDoc& callee) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid choose = CallIntegerSwitch(callee, false, "Mode");
    const Guid set = callee.MapSet({{"Particles.Age", "float"}});
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(choose, "Value", set, "Particles.Age");
    callee.Connect(set, "Dest", shell.output, "Source");
}

uint32 CallCount(const PlumeCompiledScript& compiled, PlumeCompileMessageCode code) noexcept {
    return CountMessages(compiled, code);
}

} // namespace

TEST(PlumeCompiler_ScriptCallModuleGolden) {
    // override MapSet이 Accel1.Accel을 쓰고 모듈 안 Module.Accel 읽기가 별칭으로 그 쓰기를 찾는다.
    ScriptEnv env;
    ScriptDoc callee(env);
    CallAccelModule(callee);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    // 번역 golden은 최적화하지 않는다(6.12.10절 PU4d1).
    doc.optimize = false;
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call =
        CallOverride(doc, map, "Output", "Accel1", "Accel1.Accel", CallFirstAccel, CallScriptId(1));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(call, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CallCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(CallRunAge(compiled, 1) == CallAgeIn(1) + CallFirstAccel * CallDeltaTime);
    StringBuilder<> text(TestAllocator());
    IrText(compiled, text);
    constexpr StringView Expected = "dataset 0 in f1 i0 h0 out f1 i0 h0\n"
                                    "uniform 0 float\n"
                                    "%0 = float const 2\n"
                                    "%1 = float input 0 float 0\n"
                                    "%2 = float uniform 0\n"
                                    "%3 = float mul %0 %2\n"
                                    "%4 = float add %1 %3\n"
                                    "%5 = bool const true\n"
                                    "acquireindex 0 %5\n"
                                    "output 0 float 0 %4\n";
    CHECK(text.View() == Expected);
}

TEST(PlumeCompiler_ScriptCallSameModuleTwice) {
    // 같은 모듈을 이름 둘로 부르면 override가 따로다.
    ScriptEnv env;
    ScriptDoc callee(env);
    CallAccelModule(callee);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid first =
        CallOverride(doc, map, "Output", "Accel1", "Accel1.Accel", CallFirstAccel, CallScriptId(1));
    const Guid second = CallOverride(doc, first, "Dest", "Accel2", "Accel2.Accel", CallSecondAccel,
                                     CallScriptId(1));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(second, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CallCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(CallRunAge(compiled, 2) ==
          CallAgeIn(2) + (CallFirstAccel + CallSecondAccel) * CallDeltaTime);
}

TEST(PlumeCompiler_ScriptCallModuleWritesNewAttribute) {
    // 모듈 안에서 처음 쓴 Particles. 속성이 모으기 번역에 잡혀 layout에 든다.
    ScriptEnv env;
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid set = callee.MapSet({{"Particles.Mass", "float"}});
    callee.SetValue(set, "Particles.Mass", FloatBytes({CallMass}));
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(set, "Dest", shell.output, "Source");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const CallStage stage = CallSimpleStage(doc, "Mass", CallScriptId(1));
    const PlumeCompiledScript compiled = CallCompile(doc, stage.output);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.particleLayout.FindVariable("Particles.Mass"));
    ScriptRun run(compiled, CallRows);
    run.Execute();
    CHECK(run.OutFloat("Particles.Mass", 0, 0) == CallMass);
}

TEST(PlumeCompiler_ScriptCallFunctionInputs) {
    // Sum = X + Y + Z: X 연결 → 그 값, 연결 없는 required X → 호출 핀 저장 값, 저장 값 없는
    // required Z → 피호출 기본값, optional Y → 저장 값을 무시하고 피호출 기본값.
    ScriptEnv env;
    ScriptDoc callee(env);
    const Array<uint8> zDefault = FloatBytes({CallCalleeDefault});
    const Array<uint8> yDefault = FloatBytes({CallOptionalDefault});
    const Guid x = ExposedInput(callee, "X", "float", true);
    const Guid y = ExposedInput(callee, "Y", "float", false, &yDefault);
    const Guid z = ExposedInput(callee, "Z", "float", true, &zDefault);
    const Guid first = callee.Op("Numeric::Add");
    const Guid second = callee.Op("Numeric::Add");
    const Guid out = FunctionOutput(callee, PlumeScriptRole::Function, {{"Sum", "float"}});
    callee.Connect(x, "Output", first, "A");
    callee.Connect(y, "Output", first, "B");
    callee.Connect(first, "Result", second, "A");
    callee.Connect(z, "Output", second, "B");
    callee.Connect(second, "Result", out, "Sum");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    for (const bool linked : {true, false}) {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call =
            CallNode(doc, "Sum", CallScriptId(1), {{"X", "float"}, {"Y", "float"}, {"Z", "float"}},
                     {{"Sum", "float"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.SetValue(call, "X", FloatBytes({CallStoredValue}));
        doc.SetValue(call, "Y", FloatBytes({CallStoredValue}));
        if (linked) {
            const Guid value = doc.Input("User.Linked", "float", PlumeInputUsage::SystemConstant);
            doc.Connect(value, "Output", call, "X");
        }

        doc.Connect(map, "Output", set, "Source");
        doc.Connect(call, "Sum", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CallCompile(doc, output);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, CallRows);
        if (linked) {
            run.SetUniform("User.Linked", 0, FloatBits(CallLinkedValue));
        }

        run.Execute();
        const float expectedX = linked ? CallLinkedValue : CallStoredValue;
        CHECK(run.OutFloat("Particles.Age", 0, 0) ==
              expectedX + CallOptionalDefault + CallCalleeDefault);
    }
}

TEST(PlumeCompiler_ScriptCallDynamicInputOverride) {
    // 동적 입력의 출력을 모듈 override 핀에 잇는다.
    ScriptEnv env;
    ScriptDoc dynamic(env);
    const Array<uint8> value = FloatBytes({CallSecondAccel});
    const Guid input = ExposedInput(dynamic, "Value", "float", false, &value);
    const Guid out = FunctionOutput(dynamic, PlumeScriptRole::DynamicInput, {{"Output", "float"}});
    dynamic.Connect(input, "Output", out, "Output");
    ScriptDoc module(env);
    CallAccelModule(module);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), module);
    scripts.Add(CallScriptId(2), dynamic);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"Accel1.Accel", "float"}});
    const Guid dynamicCall =
        CallNode(doc, "Accel1Accel", CallScriptId(2), {{"Value", "float"}}, {{"Output", "float"}});
    const Guid call = ModuleCall(doc, "Accel1", CallScriptId(1));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(dynamicCall, "Output", set, "Accel1.Accel");
    doc.Connect(set, "Dest", call, "Source");
    doc.Connect(call, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CallCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(CallRunAge(compiled, 0) == CallAgeIn(0) + CallSecondAccel * CallDeltaTime);
}

TEST(PlumeCompiler_ScriptCallNestedAlias) {
    // 모듈 A 안 모듈 B의 Module.X는 A.B.X다(단계가 그 이름을 쓴다).
    ScriptEnv env;
    ScriptDoc inner(env);
    {
        const ModuleShell shell = MakeModuleShell(inner);
        const Guid get = inner.MapGet({{"Module.X", "float"}});
        const Guid set = inner.MapSet({{"Particles.Age", "float"}});
        inner.Connect(shell.map, "Output", get, "Source");
        inner.Connect(shell.map, "Output", set, "Source");
        inner.Connect(get, "Module.X", set, "Particles.Age");
        inner.Connect(set, "Dest", shell.output, "Source");
    }

    ScriptDoc outer(env);
    {
        const ModuleShell shell = MakeModuleShell(outer);
        const Guid call = ModuleCall(outer, "B", CallScriptId(2));
        outer.Connect(shell.map, "Output", call, "Source");
        outer.Connect(call, "Dest", shell.output, "Source");
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), outer);
    scripts.Add(CallScriptId(2), inner);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call =
        CallOverride(doc, map, "Output", "A", "A.B.X", CallNestedValue, CallScriptId(1));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(call, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CallCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(CallRunAge(compiled, 0) == CallNestedValue);
}

TEST(PlumeCompiler_ScriptCallAliasNamespaces) {
    // 모듈 M이 쓴 이름을 단계가 별칭 뒤 이름으로 읽는다.
    struct AliasCase {
        StringView write;
        StringView stageRead;
    };

    constexpr AliasCase cases[] = {{"Local.Module.T", "Local.M.T"},
                                   {"Output.Module.T", "Output.M.T"},
                                   {"Transient.Module.T", "Transient.M.T"},
                                   {"module.T", "M.T"},
                                   {"Module.T", "M.T"}};
    ScriptEnv env;
    for (const AliasCase& entry : cases) {
        ScriptDoc callee(env);
        CallCopyModule(callee, entry.write, StringView());
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call = ModuleCall(doc, "M", CallScriptId(1));
        const Guid get = doc.MapGet({{entry.stageRead, "float"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", call, "Source");
        doc.Connect(call, "Dest", get, "Source");
        doc.Connect(call, "Dest", set, "Source");
        doc.Connect(get, entry.stageRead, set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CallCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(CallRunAge(compiled, 0) == CallAliasValue);
    }

    {
        // Particles.Module.T는 입자 속성 Particles.M.T다.
        ScriptDoc callee(env);
        CallCopyModule(callee, "Particles.Module.T", StringView());
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage = CallSimpleStage(doc, "M", CallScriptId(1));
        const PlumeCompiledScript compiled = CallCompile(doc, stage.output);
        REQUIRE(compiled.succeeded);
        CHECK(static_cast<bool>(compiled.particleLayout.FindVariable("Particles.M.T")));
    }

    {
        // StackContext.Age는 입자 단계 Particles.Age다.
        ScriptDoc callee(env);
        CallCopyModule(callee, "StackContext.Age", StringView());
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage = CallSimpleStage(doc, "M", CallScriptId(1));
        const PlumeCompiledScript compiled = CallCompile(doc, stage.output);
        REQUIRE(compiled.succeeded);
        CHECK(CallRunAge(compiled, 0) == CallAliasValue);
    }

    // StackContext.Previous.Age는 수식 속성 Particles.Previous.Age다(PU4d2): 모듈이 앞서 Age를
    // 써도 읽는 값은 시작 값이다.
    ScriptDoc callee(env);
    CallCopyModule(callee, "StackContext.Age", "StackContext.Previous.Age");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const CallStage stage = CallSimpleStage(doc, "M", CallScriptId(1));
    const PlumeCompiledScript compiled = CallCompile(doc, stage.output);
    REQUIRE(compiled.succeeded);
    CHECK(static_cast<bool>(compiled.particleLayout.FindVariable("Particles.Previous.Age")));
    CHECK(CallRunAge(compiled, 1) == CallAgeIn(1));
}

TEST(PlumeCompiler_ScriptCallStageModuleNameIsDefault) {
    // 단계 틀의 Module.X는 별칭이 없다. 즉시 상수 후보라(PU4c2) 굽기에서 값이 없으면 기본값 핀
    // 값이다(uniform이면 PlumeScriptRapidTests).
    ScriptEnv env;
    ScriptDoc doc(env);
    doc.rapidIteration = false;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"Module.X", "float"}});
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.SetValue(get, "Module.X Default", FloatBytes({CallDefaultPinValue}));
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Module.X", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CallCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(CallRunAge(compiled, 0) == CallDefaultPinValue);
}

TEST(PlumeCompiler_ScriptCallImplicitDefaultIsShared) {
    // 기본값 핀이 다른 두 MapGet은 처음 읽은 값을 같이 쓴다(떨어진 값 기록 — PUD62).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid first = doc.MapGet({{"Local.X", "float"}});
    const Guid second = doc.MapGet({{"Local.X", "float"}});
    const Guid add = doc.Op("Numeric::Add");
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.SetValue(first, "Local.X Default", FloatBytes({CallDefaultPinValue}));
    doc.SetValue(second, "Local.X Default", FloatBytes({CallOtherDefaultValue}));
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(map, "Output", second, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(first, "Local.X", add, "A");
    doc.Connect(second, "Local.X", add, "B");
    doc.Connect(add, "Result", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CallCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(CallRunAge(compiled, 0) == CallDefaultPinValue * 2.0f);
}

TEST(PlumeCompiler_ScriptCallStaticPropagation) {
    // 모듈 S1이 static Local.Mode를 쓰고 모듈 S2의 StaticSwitch가 그 값으로 고른다.
    ScriptEnv env;
    ScriptDoc writer(env);
    {
        const ModuleShell shell = MakeModuleShell(writer);
        const Guid set = writer.MapSet({{"Local.Mode", "int", true}});
        writer.SetValue(set, "Local.Mode", IntBytes({2}));
        writer.Connect(shell.map, "Output", set, "Source");
        writer.Connect(set, "Dest", shell.output, "Source");
    }

    ScriptDoc reader(env);
    {
        const ModuleShell shell = MakeModuleShell(reader);
        const Guid get = reader.MapGet({{"Local.Mode", "int", true}});
        const Guid choose = CallIntegerSwitch(reader, true, StringView());
        const Guid set = reader.MapSet({{"Particles.Age", "float"}});
        reader.Connect(shell.map, "Output", get, "Source");
        reader.Connect(shell.map, "Output", set, "Source");
        reader.Connect(get, "Local.Mode", choose, "Selector");
        reader.Connect(choose, "Value", set, "Particles.Age");
        reader.Connect(set, "Dest", shell.output, "Source");
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), writer);
    scripts.Add(CallScriptId(2), reader);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid first = ModuleCall(doc, "S1", CallScriptId(1));
    const Guid second = ModuleCall(doc, "S2", CallScriptId(2));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(first, "Dest", second, "Source");
    doc.Connect(second, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CallCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(CallRunAge(compiled, 0) == CallCaseBase + 2.0f);

    // 호출 틀의 쓰지 않은 static 읽기는 staticValues가 아니라 기본값(없으면 0)이다.
    ScriptDoc alone(env);
    alone.scripts = &scripts;
    const CallStage stage = CallSimpleStage(alone, "S2", CallScriptId(2));
    const PlumeStaticValue statics[] = {{env.Intern("Local.Mode"), 2}};
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript unread =
        alone.Compile(stage.output, PlumeScriptRole::ParticleUpdate, attributes, statics);
    REQUIRE(unread.succeeded);
    CHECK(CallRunAge(unread, 0) == CallCaseBase);
}

TEST(PlumeCompiler_ScriptCallStaticPins) {
    // 호출 static 핀 Mode(저장 값·static 연결)가 피호출 StaticSwitch를 고른다.
    ScriptEnv env;
    ScriptDoc callee(env);
    CallSwitchModule(callee);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage =
            CallSimpleStage(doc, "Switch", CallScriptId(1), {{"Mode", "int", true}});
        doc.SetValue(stage.call, "Mode", IntBytes({1}));
        const PlumeCompiledScript compiled = CallCompile(doc, stage.output);
        REQUIRE(compiled.succeeded);
        CHECK(CallRunAge(compiled, 0) == CallCaseBase + 1.0f);
    }

    {
        // 단계 static 입력을 static 핀에 잇는다(staticValues가 정한다).
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage =
            CallSimpleStage(doc, "Switch", CallScriptId(1), {{"Mode", "int", true}});
        const Guid mode = doc.Input("Mode", "int", PlumeInputUsage::Parameter, true);
        doc.Connect(mode, "Output", stage.call, "Mode");
        const PlumeStaticValue statics[] = {{env.Intern("Mode"), 2}};
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.Age"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(stage.output, PlumeScriptRole::ParticleUpdate, attributes, statics);
        REQUIRE(compiled.succeeded);
        CHECK(CallRunAge(compiled, 0) == CallCaseBase + 2.0f);
    }

    {
        // 핀이 없으면 0이다.
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage = CallSimpleStage(doc, "Switch", CallScriptId(1));
        const PlumeCompiledScript compiled = CallCompile(doc, stage.output);
        REQUIRE(compiled.succeeded);
        CHECK(CallRunAge(compiled, 0) == CallCaseBase);
    }

    {
        // 타입이 다른 static 핀(bool 참)은 0이다.
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage =
            CallSimpleStage(doc, "Switch", CallScriptId(1), {{"Mode", "bool", true}});
        const Guid flag = doc.Input("Flag", "bool", PlumeInputUsage::Parameter, true);
        doc.Connect(flag, "Output", stage.call, "Mode");
        const PlumeStaticValue statics[] = {{env.Intern("Flag"), 1}};
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.Age"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(stage.output, PlumeScriptRole::ParticleUpdate, attributes, statics);
        REQUIRE(compiled.succeeded);
        CHECK(CallRunAge(compiled, 0) == CallCaseBase);
    }

    // 바깥 모듈 static 입력 핀을 안쪽 호출 static 핀에 이으면 그 값이 안쪽까지 간다.
    ScriptDoc outer(env);
    {
        const ModuleShell shell = MakeModuleShell(outer);
        const Guid mode = ExposedInput(outer, "Mode", "int", true, nullptr, true);
        const Guid call = ModuleCall(outer, "Inner", CallScriptId(1), {{"Mode", "int", true}});
        outer.Connect(mode, "Output", call, "Mode");
        outer.Connect(shell.map, "Output", call, "Source");
        outer.Connect(call, "Dest", shell.output, "Source");
    }

    scripts.Add(CallScriptId(2), outer);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const CallStage stage = CallSimpleStage(doc, "Outer", CallScriptId(2), {{"Mode", "int", true}});
    doc.SetValue(stage.call, "Mode", IntBytes({2}));
    const PlumeCompiledScript compiled = CallCompile(doc, stage.output);
    REQUIRE(compiled.succeeded);
    CHECK(CallRunAge(compiled, 0) == CallCaseBase + 2.0f);
}

TEST(PlumeCompiler_ScriptCallDisabledPassesMap) {
    // 비활성 호출은 대상을 해석하지 않고 맵만 넘긴다(해석기 없어도 메시지 없음).
    ScriptEnv env;
    ScriptDoc doc(env);
    const CallStage stage = CallSimpleStage(doc, "Missing", CallScriptId(9));
    doc.Disable(stage.call);
    const PlumeCompiledScript compiled = CallCompile(doc, stage.output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
}

TEST(PlumeCompiler_ScriptCallSameInputSameBytes) {
    // 같은 입력은 같은 byte다.
    ScriptEnv env;
    ScriptDoc callee(env);
    CallAccelModule(callee);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call =
        CallOverride(doc, map, "Output", "Accel1", "Accel1.Accel", CallFirstAccel, CallScriptId(1));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(call, "Dest", output, "Source");
    const PlumeCompiledScript first = CallCompile(doc, output);
    const PlumeCompiledScript second = CallCompile(doc, output);
    REQUIRE(first.succeeded);
    REQUIRE(second.succeeded);
    REQUIRE(first.vm.bytecode.Size() == second.vm.bytecode.Size());
    bool same = true;
    for (usize index = 0; index < first.vm.bytecode.Size(); ++index) {
        same = same && first.vm.bytecode[index] == second.vm.bytecode[index];
    }

    CHECK(same);
    // 상수 테이블과 입자 layout도 같다.
    REQUIRE(first.uniforms.Size() == second.uniforms.Size());
    for (usize index = 0; index < first.uniforms.Size(); ++index) {
        const PlumeCompiledUniform& left = first.uniforms[index];
        const PlumeCompiledUniform& right = second.uniforms[index];
        CHECK(left.name.View() == right.name.View());
        CHECK(left.type == right.type);
        CHECK(left.firstSlot == right.firstSlot);
        CHECK(left.slotCount == right.slotCount);
    }

    REQUIRE(first.particleLayout.VariableCount() == second.particleLayout.VariableCount());
    for (int32 index = 0; index < first.particleLayout.VariableCount(); ++index) {
        const PlumeDataSetVariable left = first.particleLayout.Variable(index);
        const PlumeDataSetVariable right = second.particleLayout.Variable(index);
        CHECK(left.name == right.name);
        CHECK(left.type == right.type);
        CHECK(left.floatStart == right.floatStart);
        CHECK(left.int32Start == right.int32Start);
        CHECK(left.halfStart == right.halfStart);
    }
}

TEST(PlumeCompiler_ScriptCallResolveErrors) {
    ScriptEnv env;
    ScriptDoc callee(env);
    CallAccelModule(callee);
    {
        // 해석기 없음.
        ScriptDoc doc(env);
        const CallStage stage = CallSimpleStage(doc, "Accel1", CallScriptId(1));
        CHECK(OnlyMessage(CallCompile(doc, stage.output), PlumeCompileMessageCode::ScriptNotFound,
                          "Accel1"));
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    {
        // 못 찾음.
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage = CallSimpleStage(doc, "Accel1", CallScriptId(9));
        CHECK(OnlyMessage(CallCompile(doc, stage.output), PlumeCompileMessageCode::ScriptNotFound,
                          "Accel1"));
    }

    {
        // 해석기가 성공과 함께 null 문서를 돌려줌.
        ScriptLibrary nulls;
        nulls.nullDocument = true;
        ScriptDoc doc(env);
        doc.scripts = &nulls;
        const CallStage stage = CallSimpleStage(doc, "Accel1", CallScriptId(1));
        CHECK(OnlyMessage(CallCompile(doc, stage.output), PlumeCompileMessageCode::ScriptNotFound,
                          "Accel1"));
    }

    // 해석기 OutOfMemory는 컴파일 함수 실패다.
    ScriptLibrary failing;
    failing.outOfMemory = true;
    ScriptDoc doc(env);
    doc.scripts = &failing;
    const CallStage stage = CallSimpleStage(doc, "Accel1", CallScriptId(1));
    Need(static_cast<bool>(
             nodegraph::CanonicalizeGraphDocument(doc.document, nullptr, env.names, env.allocator)),
         "document was not canonicalized");
    PlumeScriptCompileRequest request{doc.document, env.registry};
    request.outputNode = stage.output;
    request.role = PlumeScriptRole::ParticleUpdate;
    request.scripts = &failing;
    auto compiled = CompilePlumeScript(request);
    REQUIRE(!compiled);
    CHECK(compiled.Error() == ErrorCode::OutOfMemory);
}

TEST(PlumeCompiler_ScriptCallCycles) {
    ScriptEnv env;
    {
        // 자기 호출.
        ScriptDoc self(env);
        const ModuleShell shell = MakeModuleShell(self);
        const Guid call = ModuleCall(self, "Self", CallScriptId(1));
        self.Connect(shell.map, "Output", call, "Source");
        self.Connect(call, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), self);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage = CallSimpleStage(doc, "Top", CallScriptId(1));
        CHECK(OnlyMessage(CallCompile(doc, stage.output), PlumeCompileMessageCode::CallCycle,
                          "Self"));
    }

    // A → B → A.
    ScriptDoc first(env);
    ScriptDoc second(env);
    for (ScriptDoc* entry : {&first, &second}) {
        const ModuleShell shell = MakeModuleShell(*entry);
        const Guid call = ModuleCall(*entry, "Next", CallScriptId(entry == &first ? 2 : 1));
        entry->Connect(shell.map, "Output", call, "Source");
        entry->Connect(call, "Dest", shell.output, "Source");
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), first);
    scripts.Add(CallScriptId(2), second);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const CallStage stage = CallSimpleStage(doc, "Top", CallScriptId(1));
    CHECK(OnlyMessage(CallCompile(doc, stage.output), PlumeCompileMessageCode::CallCycle, "Next"));
}

TEST(PlumeCompiler_ScriptCallTooLarge) {
    // 인라인 노드 상태 수 합이 2^20을 넘으면 ScriptTooLarge다(4097 노드 모듈을 257번 부름).
    ScriptEnv env;
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    callee.Connect(shell.map, "Output", shell.output, "Source");
    for (usize index = 0; index < CallLargeJunkNodes; ++index) {
        callee.AddReroute();
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    Guid head = map;
    StringView headPin = "Output";
    StringBuilder<> name(TestAllocator());
    for (usize index = 0; index < CallLargeCalls; ++index) {
        name.Clear();
        Need(static_cast<bool>(name.TryAppendFormat("C{}", index)), "call name failed");
        const Guid call = ModuleCall(doc, name.View(), CallScriptId(1));
        doc.Connect(head, headPin, call, "Source");
        head = call;
        headPin = "Dest";
    }

    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(head, headPin, output, "Source");
    const PlumeCompiledScript compiled = CallCompile(doc, output);
    CHECK(!compiled.succeeded);
    CHECK(CallCount(compiled, PlumeCompileMessageCode::ScriptTooLarge) == 1);
}

TEST(PlumeCompiler_ScriptCallInterfaceErrors) {
    ScriptEnv env;
    {
        // 출력 노드 없음.
        ScriptDoc empty(env);
        empty.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), empty);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage = CallSimpleStage(doc, "Empty", CallScriptId(1));
        CHECK(OnlyMessage(CallCompile(doc, stage.output),
                          PlumeCompileMessageCode::OutputNodeMissing, "Empty"));
    }

    ScriptDoc function(env);
    const Guid x = ExposedInput(function, "X", "float", true);
    const Guid out = FunctionOutput(function, PlumeScriptRole::Function, {{"Sum", "float"}});
    function.Connect(x, "Output", out, "Sum");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), function);
    {
        // 함수 출력인데 모듈 꼴로 부름(맵 출력 Dest가 피호출에 없다).
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage = CallSimpleStage(doc, "Fn", CallScriptId(1), {{"X", "float"}});
        const PlumeCompiledScript compiled = CallCompile(doc, stage.output);
        CHECK(!compiled.succeeded);
        CHECK(CallCount(compiled, PlumeCompileMessageCode::CallInterfaceMismatch) == 1);
    }

    for (const StringView pinType : {StringView("int"), StringView()}) {
        // 노출 입력 X에 맞는 핀이 없거나 타입이 다르다.
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call =
            pinType.IsEmpty()
                ? CallNode(doc, "Fn", CallScriptId(1), {}, {{"Sum", "float"}})
                : CallNode(doc, "Fn", CallScriptId(1), {{"X", pinType}}, {{"Sum", "float"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(call, "Sum", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        CHECK(OnlyMessage(CallCompile(doc, output), PlumeCompileMessageCode::CallInterfaceMismatch,
                          "X"));
    }

    // 호출 출력 타입이 피호출 출력과 다르다.
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call = CallNode(doc, "Fn", CallScriptId(1), {{"X", "float"}}, {{"Sum", "int"}});
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(call, "Sum", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CallCompile(doc, output);
    CHECK(!compiled.succeeded);
    CHECK(CallCount(compiled, PlumeCompileMessageCode::CallInterfaceMismatch) == 1);
}

TEST(PlumeCompiler_ScriptCallStaticSetDirectly) {
    // 들어온 맵이 <별칭>.Mode를 쓰고 Mode가 호출 static 핀이면 오류다.
    ScriptEnv env;
    ScriptDoc callee(env);
    CallSwitchModule(callee);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"Switch.Mode", "int", true}});
    doc.SetValue(set, "Switch.Mode", IntBytes({1}));
    const Guid call = ModuleCall(doc, "Switch", CallScriptId(1), {{"Mode", "int", true}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", call, "Source");
    doc.Connect(call, "Dest", output, "Source");
    CHECK(OnlyMessage(CallCompile(doc, output), PlumeCompileMessageCode::StaticSwitchSetDirectly,
                      "Switch.Mode"));
}

// 막힌 포트 마커(06.12.19절 PUD112): PU8 전 dataPort 값은 메시지 없이 만들어지고, 포트 호출이 아닌
// 소비 자리에서만 UnsupportedFeature 하나다.
TEST(PlumeCompiler_ScriptCallBlockedPort) {
    ScriptEnv env;
    {
        // 같은 MapGet의 dataPort 출력을 아무도 받지 않으면 메시지가 없다(Lathe를 끈 Cylinder 꼴).
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Local.Info", "dataPort"}, {"Particles.Age", "float"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, "Particles.Age", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CallCompile(doc, output);
        CHECK(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
    }

    {
        // StaticSwitch는 고른 경우의 마커를 그대로 넘기고, 받는 MapSet만 메시지를 낸다.
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Local.Info", "dataPort"}});
        PlumeStaticSwitchNodeProperties properties(env.allocator);
        properties.switchType = PlumeStaticSwitchType::Integer;
        properties.caseCount = static_cast<int32>(CallSwitchCases);
        env.Pins(properties.outputs, {{"Value", "dataPort"}});
        const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
        const Guid set = doc.MapSet({{"Local.Copy", "dataPort"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, "Local.Info", choose, CallSwitchPins[0]);
        doc.Connect(choose, "Value", set, "Local.Copy");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CallCompile(doc, output);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Local.Info"));
    }

    {
        // 맨 위 dataPort Input도 마커이고, 스크립트 호출 핀이 소비 자리다(subject 입력 이름 —
        // 피호출 안 MapSet은 오류 값을 받아 메시지를 더하지 않는다).
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid curve = ExposedInput(callee, "Curve", "dataPort", true);
        const Guid copy = callee.MapSet({{"Local.Copy", "dataPort"}});
        callee.Connect(shell.map, "Output", copy, "Source");
        callee.Connect(curve, "Output", copy, "Local.Copy");
        callee.Connect(copy, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid info = doc.Input("Info", "dataPort", PlumeInputUsage::Parameter);
        const CallStage stage =
            CallSimpleStage(doc, "Copy", CallScriptId(1), {{"Curve", "dataPort"}});
        doc.Connect(info, "Output", stage.call, "Curve");
        const PlumeCompiledScript compiled = CallCompile(doc, stage.output);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Info"));

        // 호출 핀에 연결이 없으면 피호출 매개변수가 마커다(포트 기본값은 PU8 — PUD114). 피호출
        // 안 MapSet이 소비 자리라 메시지가 하나다(subject 매개변수 이름).
        ScriptDoc unlinked(env);
        unlinked.scripts = &scripts;
        const CallStage bare =
            CallSimpleStage(unlinked, "Copy", CallScriptId(1), {{"Curve", "dataPort"}});
        const PlumeCompiledScript bareCompiled = CallCompile(unlinked, bare.output);
        CHECK(OnlyMessage(bareCompiled, PlumeCompileMessageCode::UnsupportedFeature, "Curve"));
    }

    {
        // Reroute도 넘기는 자리다: Reroute→StaticSwitch→MapSet은 MapSet 메시지 하나다.
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Local.Info", "dataPort"}});
        const Guid reroute = doc.AddReroute();
        PlumeStaticSwitchNodeProperties properties(env.allocator);
        properties.switchType = PlumeStaticSwitchType::Integer;
        properties.caseCount = static_cast<int32>(CallSwitchCases);
        env.Pins(properties.outputs, {{"Value", "dataPort"}});
        const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
        const Guid set = doc.MapSet({{"Local.Copy", "dataPort"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, "Local.Info", reroute, nodegraph::ReroutePinIn);
        doc.Connect(reroute, nodegraph::ReroutePinOut, choose, CallSwitchPins[0]);
        doc.Connect(choose, "Value", set, "Local.Copy");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CallCompile(doc, output);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Local.Info"));
    }

    {
        // 쓰지 않는 dataPort 출력의 Custom 기본값 연결은 컴파일하지 않는다(Blocked — 메시지 없음).
        ScriptDoc doc(env);
        const PlumeCompileVariable custom[] = {PlumeCompileVariable{
            env.Intern("Local.Info"), PlumeTypes::DataPort, PlumeDefaultMode::Custom, Name()}};
        doc.variables = custom;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid curve = doc.Input("Curve", "dataPort", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Local.Info", "dataPort"}, {"Particles.Age", "float"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(curve, "Output", get, "Local.Info Default");
        doc.Connect(get, "Particles.Age", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CallCompile(doc, output);
        CHECK(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
    }

    {
        // 그래프 결함 검사는 남는다: Value 항목에 연결하면 DefaultPinLinkNotCustom 하나이고, 출력은
        // 오류 값이라 받는 MapSet이 메시지를 더하지 않는다.
        ScriptDoc doc(env);
        const PlumeCompileVariable value[] = {PlumeCompileVariable{
            env.Intern("Local.Info"), PlumeTypes::DataPort, PlumeDefaultMode::Value, Name()}};
        doc.variables = value;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid curve = doc.Input("Curve", "dataPort", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Local.Info", "dataPort"}});
        const Guid set = doc.MapSet({{"Local.Copy", "dataPort"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(curve, "Output", get, "Local.Info Default");
        doc.Connect(get, "Local.Info", set, "Local.Copy");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CallCompile(doc, output);
        CHECK(
            OnlyMessage(compiled, PlumeCompileMessageCode::DefaultPinLinkNotCustom, "Local.Info"));
    }
}

TEST(PlumeCompiler_ScriptCallPropertyErrors) {
    ScriptEnv env;
    ScriptDoc callee(env);
    CallAccelModule(callee);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    {
        // 내장 dataPort 포트 함수 호출은 UnsupportedFeature다(PUD112 — 구체 포트 타입 호출은
        // PlumeScriptPortCallTests, 09.8.5절 검사 2).
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        PlumeCallNodeProperties properties(env.allocator);
        properties.name = env.Intern("Port");
        properties.function = env.Intern("SampleCurve");
        properties.portType = env.Intern("dataPort");
        env.Pins(properties.inputs, {{"Source", "parameterMap"}});
        env.Pins(properties.outputs, {{"Dest", "parameterMap"}});
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call = doc.Add(PlumeNodeKind::Call, properties);
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", call, "Source");
        doc.Connect(call, "Dest", output, "Source");
        CHECK(OnlyMessage(CallCompile(doc, output), PlumeCompileMessageCode::UnsupportedFeature,
                          "SampleCurve"));
    }

    {
        // 데이터 포트 맵 읽기는 막힌 포트 마커이고, 받는 MapSet이 소비 자리라 UnsupportedFeature다
        // (subject 변수 이름 — 06.12.19절 PUD112).
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Local.Info", "dataPort"}});
        const Guid set = doc.MapSet({{"Local.Copy", "dataPort"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, "Local.Info", set, "Local.Copy");
        doc.Connect(set, "Dest", output, "Source");
        CHECK(OnlyMessage(CallCompile(doc, output), PlumeCompileMessageCode::UnsupportedFeature,
                          "Local.Info"));
    }

    {
        // 대상 스크립트가 빈 Guid.
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage = CallSimpleStage(doc, "Accel", AssetId{});
        CHECK(OnlyMessage(CallCompile(doc, stage.output),
                          PlumeCompileMessageCode::InvalidNodeProperties, "Accel"));
    }

    {
        // 같은 틀의 Assignment와 이름이 겹친다(대소문자 무시).
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage = CallSimpleStage(doc, "Accel", CallScriptId(1));
        PlumeAssignmentNodeProperties assignment(env.allocator);
        assignment.name = env.Intern("ACCEL");
        doc.Add(PlumeNodeKind::Assignment, assignment);
        CHECK(OnlyMessage(CallCompile(doc, stage.output),
                          PlumeCompileMessageCode::InvalidNodeProperties, "Accel"));
    }

    // 이름: 빈 값·. 포함·예약 이름공간(대소문자 무시).
    for (const StringView name : {StringView(), StringView("A.B"), StringView("Particles"),
                                  StringView("module"), StringView("StackContext")}) {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage = CallSimpleStage(doc, name, CallScriptId(1));
        CHECK(OnlyMessage(CallCompile(doc, stage.output),
                          PlumeCompileMessageCode::InvalidNodeProperties, name));
    }

    // 같은 틀의 다른 호출과 이름이 겹친다(출력에서 먼저 닿는 호출이 오류이고 그 입력은 낮추지
    // 않는다).
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid first = ModuleCall(doc, "Accel", CallScriptId(1));
    const Guid second = ModuleCall(doc, "accel", CallScriptId(1));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(first, "Dest", second, "Source");
    doc.Connect(second, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CallCompile(doc, output);
    CHECK(!compiled.succeeded);
    REQUIRE(CallCount(compiled, PlumeCompileMessageCode::InvalidNodeProperties) == 1);
    CHECK(compiled.messages[0].node == second);
    CHECK(compiled.messages[0].subject.View() == "accel");
}

TEST(PlumeCompiler_ScriptCallStaticValueErrors) {
    ScriptEnv env;
    {
        // static 쓰기에 static 아닌 값.
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid value = doc.Input("User.Mode", "int", PlumeInputUsage::SystemConstant);
        const Guid set = doc.MapSet({{"Local.Mode", "int", true}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(value, "Output", set, "Local.Mode");
        doc.Connect(set, "Dest", output, "Source");
        CHECK(OnlyMessage(CallCompile(doc, output), PlumeCompileMessageCode::StaticNotResolved,
                          StringView()));
    }

    {
        // static 읽기가 static 아닌 쓰기를 만남.
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid set = doc.MapSet({{"Local.Mode", "int"}});
        const Guid get = doc.MapGet({{"Local.Mode", "int", true}});
        const Guid choose = CallIntegerSwitch(doc, true, StringView());
        const Guid age = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", get, "Source");
        doc.Connect(set, "Dest", age, "Source");
        doc.Connect(get, "Local.Mode", choose, "Selector");
        doc.Connect(choose, "Value", age, "Particles.Age");
        doc.Connect(age, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CallCompile(doc, output);
        CHECK(!compiled.succeeded);
        CHECK(CallCount(compiled, PlumeCompileMessageCode::StaticNotResolved) >= 1);
    }

    // 호출 static 핀에 static 아닌 연결.
    ScriptDoc callee(env);
    CallSwitchModule(callee);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const CallStage stage =
        CallSimpleStage(doc, "Switch", CallScriptId(1), {{"Mode", "int", true}});
    const Guid value = doc.Input("User.Mode", "int", PlumeInputUsage::SystemConstant);
    doc.Connect(value, "Output", stage.call, "Mode");
    const PlumeCompiledScript compiled = CallCompile(doc, stage.output);
    CHECK(!compiled.succeeded);
    CHECK(CallCount(compiled, PlumeCompileMessageCode::StaticNotResolved) >= 1);
}

TEST(PlumeCompiler_ScriptCallFunctionDefaultPin) {
    // optional 입력 Y의 피호출 Default 핀이 저장 값이나 연결이면 그 값이 defaultValue보다 앞선다.
    ScriptEnv env;
    for (const bool linked : {false, true}) {
        ScriptDoc callee(env);
        const Array<uint8> yDefault = FloatBytes({CallOptionalDefault});
        const Guid y = ExposedInput(callee, "Y", "float", false, &yDefault);
        const Guid out = FunctionOutput(callee, PlumeScriptRole::Function, {{"Sum", "float"}});
        callee.Connect(y, "Output", out, "Sum");
        if (linked) {
            const Guid value =
                callee.Input("User.Linked", "float", PlumeInputUsage::SystemConstant);
            callee.Connect(value, "Output", y, "Default");
        } else {
            callee.SetValue(y, "Default", FloatBytes({CallDefaultPinValue}));
        }

        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call =
            CallNode(doc, "Fn", CallScriptId(1), {{"Y", "float"}}, {{"Sum", "float"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.SetValue(call, "Y", FloatBytes({CallStoredValue}));
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(call, "Sum", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CallCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        ScriptRun run(compiled, CallRows);
        if (linked) {
            run.SetUniform("User.Linked", 0, FloatBits(CallLinkedValue));
        }

        run.Execute();
        CHECK(run.OutFloat("Particles.Age", 0, 0) ==
              (linked ? CallLinkedValue : CallDefaultPinValue));
    }
}

TEST(PlumeCompiler_ScriptCallDeepStaticReadIsDefault) {
    // 호출 틀(깊이 1·2)의 쓰지 않은 static 읽기는 staticValues가 아니라 기본값 핀 값이다.
    ScriptEnv env;
    ScriptDoc inner(env);
    {
        const ModuleShell shell = MakeModuleShell(inner);
        const Guid get = inner.MapGet({{"Local.Mode", "int", true}});
        const Guid choose = CallIntegerSwitch(inner, true, StringView());
        const Guid set = inner.MapSet({{"Particles.Age", "float"}});
        inner.SetValue(get, "Local.Mode Default", IntBytes({1}));
        inner.Connect(shell.map, "Output", get, "Source");
        inner.Connect(shell.map, "Output", set, "Source");
        inner.Connect(get, "Local.Mode", choose, "Selector");
        inner.Connect(choose, "Value", set, "Particles.Age");
        inner.Connect(set, "Dest", shell.output, "Source");
    }

    ScriptDoc outer(env);
    {
        const ModuleShell shell = MakeModuleShell(outer);
        const Guid call = ModuleCall(outer, "Inner", CallScriptId(2));
        outer.Connect(shell.map, "Output", call, "Source");
        outer.Connect(call, "Dest", shell.output, "Source");
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), outer);
    scripts.Add(CallScriptId(2), inner);
    for (const AssetId script : {CallScriptId(2), CallScriptId(1)}) {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const CallStage stage = CallSimpleStage(doc, "Top", script);
        const PlumeStaticValue statics[] = {{env.Intern("Local.Mode"), 2}};
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.Age"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(stage.output, PlumeScriptRole::ParticleUpdate, attributes, statics);
        REQUIRE(compiled.succeeded);
        CHECK(CallRunAge(compiled, 0) == CallCaseBase + 1.0f);
    }
}

TEST(PlumeCompiler_ScriptCallSpawnCommitsImplicit) {
    // 생성 단계에서 기본값 핀으로 읽기만 한 속성은 그 값으로 출력된다(기본값 테이블 값이 아니다 —
    // 떨어진 값 기록, PUD62).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"Particles.Lifetime", "float"}});
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    doc.SetValue(get, "Particles.Lifetime Default", FloatBytes({CallNestedValue}));
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Particles.Lifetime", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Age"), PlumeTypes::Float},
        {env.Intern("Particles.Lifetime"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, CallRows);
    run.Execute();
    CHECK(run.OutFloat("Particles.Age", 0, 0) == CallNestedValue);
    CHECK(run.OutFloat("Particles.Lifetime", 0, 0) == CallNestedValue);
}

TEST(PlumeCompiler_ScriptCallStaticMarkMismatch) {
    // static 마커만 다른 입력·출력 핀도 낡은 호출이다.
    ScriptEnv env;
    ScriptDoc function(env);
    const Guid x = ExposedInput(function, "X", "int", true);
    const Guid out = FunctionOutput(function, PlumeScriptRole::Function, {{"Sum", "int"}});
    function.Connect(x, "Output", out, "Sum");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), function);
    for (const bool staticInput : {true, false}) {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call =
            staticInput
                ? CallNode(doc, "Fn", CallScriptId(1), {{"X", "int", true}}, {{"Sum", "int"}})
                : CallNode(doc, "Fn", CallScriptId(1), {{"X", "int"}}, {{"Sum", "int", true}});
        const Guid set = doc.MapSet({{"Local.Y", "int"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(call, "Sum", set, "Local.Y");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CallCompile(doc, output);
        CHECK(!compiled.succeeded);
        REQUIRE(CallCount(compiled, PlumeCompileMessageCode::CallInterfaceMismatch) == 1);
        for (const PlumeCompileMessage& message : compiled.messages) {
            if (message.code == PlumeCompileMessageCode::CallInterfaceMismatch) {
                CHECK(message.subject.View() == (staticInput ? StringView("X") : "Sum"));
            }
        }
    }
}

TEST(PlumeCompiler_ScriptCallModuleNonMapOutput) {
    // 모듈 피호출인데 호출 출력이 맵이 아니다.
    ScriptEnv env;
    ScriptDoc callee(env);
    CallAccelModule(callee);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call =
        CallNode(doc, "Accel1", CallScriptId(1), {{"Source", "parameterMap"}}, {{"Dest", "float"}});
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", call, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(call, "Dest", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    CHECK(OnlyMessage(CallCompile(doc, output), PlumeCompileMessageCode::CallInterfaceMismatch,
                      "Dest"));
}

TEST(PlumeCompiler_ScriptCallMapInputWithoutMapPin) {
    // 맵 입력을 받는 피호출을 맵 핀 없이(또는 맵이 아닌 Source 핀으로) 부르면 빈 맵으로 대신하지
    // 않고 낡은 호출이다.
    ScriptEnv env;
    ScriptDoc callee(env);
    const Guid calleeMap = callee.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = callee.MapGet({{"Local.X", "float"}});
    const Guid out = FunctionOutput(callee, PlumeScriptRole::Function, {{"Sum", "float"}});
    callee.SetValue(get, "Local.X Default", FloatBytes({CallDefaultPinValue}));
    callee.Connect(calleeMap, "Output", get, "Source");
    callee.Connect(get, "Local.X", out, "Sum");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    for (const bool wrongType : {false, true}) {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call = wrongType ? CallNode(doc, "Fn", CallScriptId(1), {{"Source", "float"}},
                                               {{"Sum", "float"}})
                                    : CallNode(doc, "Fn", CallScriptId(1), {}, {{"Sum", "float"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(call, "Sum", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        CHECK(OnlyMessage(CallCompile(doc, output), PlumeCompileMessageCode::CallInterfaceMismatch,
                          "Source"));
    }
}

TEST(PlumeCompiler_ScriptCallImplicitTypeMismatch) {
    // 떨어진 값 기록과 타입이 다른 같은 이름 읽기는 TypeMismatch다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid first = doc.MapGet({{"Local.X", "float"}});
    const Guid second = doc.MapGet({{"Local.X", "int"}});
    const Guid local = doc.MapSet({{"Local.Y", "int"}});
    const Guid age = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(map, "Output", second, "Source");
    doc.Connect(map, "Output", local, "Source");
    doc.Connect(second, "Local.X", local, "Local.Y");
    doc.Connect(local, "Dest", age, "Source");
    doc.Connect(first, "Local.X", age, "Particles.Age");
    doc.Connect(age, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CallCompile(doc, output);
    CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::TypeMismatch, "Local.X"));
}

} // namespace rocks::plume_compiler_test
