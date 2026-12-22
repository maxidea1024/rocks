#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Hash/Fnv1a.h>
#include <Plume/PlumeEngineTypes.h>
#include <PlumeSchema/PlumeAssignmentNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU4c2 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.7·6.12.8절): 즉시 상수
// uniform과 굽기, 즉시 상수 후보 조건, static 즉시 상수 이름, RapidIterationParameter·
// TranslatorConstant Input, Plume.Assignment.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize RapidRows = 4;
constexpr StringView RapidEmitter = "Fountain";
constexpr StringView RapidOtherEmitter = "Sparks";
constexpr float RapidDeltaTime = 0.5f;
constexpr float RapidDefault = 2.0f;
constexpr float RapidFirstValue = 3.0f;
constexpr float RapidSecondValue = 5.0f;
constexpr float RapidBakedValue = 7.0f;
constexpr float RapidLinkedValue = 11.0f;
constexpr float RapidOverrideValue = 13.0f;
constexpr float RapidCaseBase = 20.0f;
constexpr usize RapidSwitchCases = 3;
constexpr StringView RapidSwitchPins[] = {"Value if 0", "Value if 1", "Value if 2"};
// Translator.CallID 기준의 역할 간격이다(PUD63).
constexpr uint32 RapidRoleStride = 1024;
constexpr uint8 RapidShortValue[] = {1, 2};

float RapidAgeIn(usize row) noexcept {
    return static_cast<float>(row) + 0.25f;
}

const PlumeCompiledUniform* RapidUniform(const PlumeCompiledScript& compiled,
                                         StringView name) noexcept {
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View() == name) {
            return &uniform;
        }
    }

    return nullptr;
}

// "Constants."로 시작하는 uniform이 없는가(즉시 상수가 아님).
bool RapidNoConstants(const PlumeCompiledScript& compiled) noexcept {
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View().StartsWith("Constants.", StringComparison::CaseSensitive)) {
            return false;
        }
    }

    return true;
}

bool RapidSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

PlumeCompiledScript RapidCompile(ScriptDoc& doc, Guid output) noexcept {
    const PlumeScriptAttribute attributes[] = {
        {doc.env.Intern("Particles.Age"), PlumeTypes::Float}};
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
}

// Particles.Age를 넣고 uniform(있으면 value)·Engine.DeltaTime을 채워 실행한 Age 출력이다.
float RapidRunAge(const PlumeCompiledScript& compiled, StringView uniform, float value,
                  usize row) noexcept {
    ScriptRun run(compiled, RapidRows);
    for (usize index = 0; index < RapidRows; ++index) {
        run.SetFloat("Particles.Age", 0, index, RapidAgeIn(index));
    }

    if (RapidUniform(compiled, "Engine.DeltaTime") != nullptr) {
        run.SetUniform("Engine.DeltaTime", 0, FloatBits(RapidDeltaTime));
    }

    if (!uniform.IsEmpty()) {
        run.SetUniform(uniform, 0, FloatBits(value));
    }

    run.Execute();
    return run.OutFloat("Particles.Age", 0, row);
}

// Particles.Age += Module.Accel × Engine.DeltaTime 모듈이다(withDefault면 Module.Accel 기본값 핀
// 저장 값이 RapidDefault).
void RapidAccelModule(ScriptDoc& callee, bool withDefault) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid get = callee.MapGet(
        {{"Module.Accel", "float"}, {"Particles.Age", "float"}, {"Engine.DeltaTime", "float"}});
    const Guid mul = callee.Op("Numeric::Mul");
    const Guid add = callee.Op("Numeric::Add");
    const Guid set = callee.MapSet({{"Particles.Age", "float"}});
    if (withDefault) {
        callee.SetValue(get, "Module.Accel Default", FloatBytes({RapidDefault}));
    }

    callee.Connect(shell.map, "Output", get, "Source");
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(get, "Module.Accel", mul, "A");
    callee.Connect(get, "Engine.DeltaTime", mul, "B");
    callee.Connect(get, "Particles.Age", add, "A");
    callee.Connect(mul, "Result", add, "B");
    callee.Connect(add, "Result", set, "Particles.Age");
    callee.Connect(set, "Dest", shell.output, "Source");
}

// map → call(name) → output 단계다. 출력 노드 id다.
Guid RapidStage(ScriptDoc& doc, StringView name, AssetId script) noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call = ModuleCall(doc, name, script);
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", call, "Source");
    doc.Connect(call, "Dest", output, "Source");
    return output;
}

// 단계 그래프에서 읽기 하나(get의 read 핀)를 Particles.Age에 쓴다. 출력 노드 id다.
Guid RapidStageRead(ScriptDoc& doc, Guid get, StringView read) noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, read, set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    return output;
}

// 값 하나(from의 fromPin)를 Particles.Age에 쓰는 단계다. 출력 노드 id다.
Guid RapidStageWrite(ScriptDoc& doc, Guid from, StringView fromPin) noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(from, fromPin, set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    return output;
}

// 경우 값이 RapidCaseBase + 번호인 정수 StaticSwitch다(Selector 핀).
Guid RapidIntegerSwitch(ScriptDoc& doc) noexcept {
    PlumeStaticSwitchNodeProperties properties(doc.env.allocator);
    properties.switchType = PlumeStaticSwitchType::Integer;
    properties.caseCount = static_cast<int32>(RapidSwitchCases);
    properties.exposeAsPin = true;
    doc.env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
    for (usize index = 0; index < RapidSwitchCases; ++index) {
        doc.SetValue(choose, RapidSwitchPins[index],
                     FloatBytes({RapidCaseBase + static_cast<float>(index)}));
    }

    return choose;
}

// Assignment 대상 하나의 기본값이다.
struct RapidTargetDefault {
    Array<uint8> value;
    StringView binding;
};

// Plume.Assignment 노드다(targets와 같은 순서의 defaults).
Guid RapidAssignment(ScriptDoc& doc, StringView name, std::initializer_list<ScriptPin> targets,
                     std::initializer_list<const RapidTargetDefault*> defaults) noexcept {
    PlumeAssignmentNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern(name);
    doc.env.Pins(properties.targets, targets);
    for (const RapidTargetDefault* entry : defaults) {
        PlumeAssignmentDefault fallback(doc.env.allocator);
        Need(fallback.value.TryAppend(entry->value.View()).IsOk(), "assignment default failed");
        if (!entry->binding.IsEmpty()) {
            fallback.binding = doc.env.Intern(entry->binding);
        }

        Need(properties.defaults.TryPushBack(Move(fallback)).IsOk(), "assignment default failed");
    }

    return doc.Add(PlumeNodeKind::Assignment, properties);
}

// 단계 Map Input → (front) → assignment를 잇는다. front가 있으면 map → front → assignment다.
void RapidFeedAssignment(ScriptDoc& doc, Guid assignment, Guid front) noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    if (front == Guid{}) {
        doc.Connect(map, "Output", assignment, "Source");
    } else {
        doc.Connect(map, "Output", front, "Source");
        doc.Connect(front, "Dest", assignment, "Source");
    }
}

// map → (front) → assignment → output 단계다.
Guid RapidAssignmentStage(ScriptDoc& doc, Guid assignment, Guid front) noexcept {
    RapidFeedAssignment(doc, assignment, front);
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(assignment, "Dest", output, "Source");
    return output;
}

// map → (front) → assignment 뒤에 static Local.Mode를 읽어 정수 StaticSwitch로 Particles.Age를
// 고르는 단계다.
Guid RapidStaticAssignmentStage(ScriptDoc& doc, Guid assignment, Guid front) noexcept {
    RapidFeedAssignment(doc, assignment, front);
    const Guid get = doc.MapGet({{"Local.Mode", "int", true}});
    const Guid choose = RapidIntegerSwitch(doc);
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(assignment, "Dest", get, "Source");
    doc.Connect(assignment, "Dest", set, "Source");
    doc.Connect(get, "Local.Mode", choose, "Selector");
    doc.Connect(choose, "Value", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    return output;
}

// static 값 하나(name = value)로 컴파일한다.
PlumeCompiledScript RapidCompileStatic(ScriptDoc& doc, Guid output, StringView name,
                                       int32 value) noexcept {
    const PlumeStaticValue statics[] = {{doc.env.Intern(name), value}};
    const PlumeScriptAttribute attributes[] = {
        {doc.env.Intern("Particles.Age"), PlumeTypes::Float}};
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes, statics);
}

uint32 RapidCallIdBase(StringView emitter) noexcept {
    return Fnv1a32(emitter) +
           static_cast<uint32>(PlumeScriptRole::ParticleUpdate) * RapidRoleStride;
}

} // namespace

TEST(PlumeCompiler_ScriptRapidUniformGolden) {
    // 깊이 1 모듈의 쓰지 않은 Module.Accel은 즉시 상수 uniform이다. 한 컴파일 결과를 uniform 값
    // 둘로 실행하면 결과가 다르다(재컴파일 없음). 기본값 상수는 IR에 없다(uniform 기본값 byte).
    ScriptEnv env;
    ScriptDoc callee(env);
    RapidAccelModule(callee, true);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    // 번역 golden은 최적화하지 않는다(6.12.10절 PU4d1).
    doc.optimize = false;
    doc.scripts = &scripts;
    doc.emitterName = RapidEmitter;
    const PlumeCompiledScript compiled =
        RapidCompile(doc, RapidStage(doc, "Gravity", CallScriptId(1)));
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    constexpr StringView Name = "Constants.Fountain.Gravity.Accel";
    const PlumeCompiledUniform* uniform = RapidUniform(compiled, Name);
    REQUIRE(uniform != nullptr);
    CHECK(uniform->type == PlumeTypes::Float);
    CHECK(RapidSameBytes(uniform->defaultValue, FloatBytes({RapidDefault})));
    REQUIRE(RapidUniform(compiled, "Engine.DeltaTime") != nullptr);
    CHECK(RapidUniform(compiled, "Engine.DeltaTime")->defaultValue.IsEmpty());
    CHECK(RapidRunAge(compiled, Name, RapidFirstValue, 1) ==
          RapidAgeIn(1) + RapidFirstValue * RapidDeltaTime);
    CHECK(RapidRunAge(compiled, Name, RapidSecondValue, 1) ==
          RapidAgeIn(1) + RapidSecondValue * RapidDeltaTime);
    StringBuilder<> text(TestAllocator());
    IrText(compiled, text);
    constexpr StringView Expected = "dataset 0 in f1 i0 h0 out f1 i0 h0\n"
                                    "uniform 0 float\n"
                                    "uniform 1 float\n"
                                    "%0 = float uniform 0\n"
                                    "%1 = float input 0 float 0\n"
                                    "%2 = float uniform 1\n"
                                    "%3 = float mul %0 %2\n"
                                    "%4 = float add %1 %3\n"
                                    "%5 = bool const true\n"
                                    "acquireindex 0 %5\n"
                                    "output 0 float 0 %4\n";
    CHECK(text.View() == Expected);
}

TEST(PlumeCompiler_ScriptRapidSharedName) {
    // 같은 이름 두 번 읽기는 uniform 하나다.
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        doc.emitterName = RapidEmitter;
        const Guid first = doc.MapGet({{"Module.X", "float"}});
        const Guid second = doc.MapGet({{"Module.X", "float"}});
        const Guid add = doc.Op("Numeric::Add");
        doc.SetValue(first, "Module.X Default", FloatBytes({RapidDefault}));
        doc.SetValue(second, "Module.X Default", FloatBytes({RapidDefault}));
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        doc.Connect(map, "Output", first, "Source");
        doc.Connect(map, "Output", second, "Source");
        doc.Connect(first, "Module.X", add, "A");
        doc.Connect(second, "Module.X", add, "B");
        const Guid output = RapidStageWrite(doc, add, "Result");
        const PlumeCompiledScript compiled = RapidCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.uniforms.Size() == 1);
        CHECK(RapidRunAge(compiled, "Constants.Fountain.Module.X", RapidFirstValue, 0) ==
              RapidFirstValue * 2.0f);
    }

    // 다른 타입은 TypeMismatch다.
    ScriptDoc doc(env);
    doc.emitterName = RapidEmitter;
    const Guid first = doc.MapGet({{"Module.X", "float"}});
    const Guid second = doc.MapGet({{"Module.X", "int"}});
    const Guid local = doc.MapSet({{"Local.Y", "int"}});
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid age = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(map, "Output", second, "Source");
    doc.Connect(map, "Output", local, "Source");
    doc.Connect(second, "Module.X", local, "Local.Y");
    doc.Connect(local, "Dest", age, "Source");
    doc.Connect(first, "Module.X", age, "Particles.Age");
    doc.Connect(age, "Dest", output, "Source");
    CHECK(
        OnlyMessage(RapidCompile(doc, output), PlumeCompileMessageCode::TypeMismatch, "Module.X"));
}

TEST(PlumeCompiler_ScriptRapidFirstDefault) {
    // 기본값이 다른 두 읽기는 처음 읽은 값을 같이 쓴다(떨어진 값 기록): uniform 기본값은 처음
    // 읽은 곳의 byte다. 둘째 읽기는 첫 읽기 뒤 맵(Local.Y 쓰기 뒤)에서 읽어 순서가 정해진다.
    ScriptEnv env;
    ScriptDoc doc(env);
    doc.emitterName = RapidEmitter;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid first = doc.MapGet({{"Module.X", "float"}});
    const Guid local = doc.MapSet({{"Local.Y", "float"}});
    const Guid second = doc.MapGet({{"Module.X", "float"}});
    const Guid add = doc.Op("Numeric::Add");
    const Guid age = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.SetValue(first, "Module.X Default", FloatBytes({RapidDefault}));
    doc.SetValue(second, "Module.X Default", FloatBytes({RapidFirstValue}));
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(map, "Output", local, "Source");
    doc.Connect(first, "Module.X", local, "Local.Y");
    doc.Connect(local, "Dest", second, "Source");
    doc.Connect(local, "Dest", age, "Source");
    doc.Connect(first, "Module.X", add, "A");
    doc.Connect(second, "Module.X", add, "B");
    doc.Connect(add, "Result", age, "Particles.Age");
    doc.Connect(age, "Dest", output, "Source");
    const PlumeCompiledScript compiled = RapidCompile(doc, output);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.uniforms.Size() == 1);
    CHECK(RapidSameBytes(compiled.uniforms[0].defaultValue, FloatBytes({RapidDefault})));
    CHECK(RapidRunAge(compiled, "Constants.Fountain.Module.X", RapidSecondValue, 0) ==
          RapidSecondValue * 2.0f);
}

TEST(PlumeCompiler_ScriptRapidNameForms) {
    ScriptEnv env;
    ScriptDoc callee(env);
    RapidAccelModule(callee, true);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    {
        // 빈 emitterName은 별칭 뒤 이름 그대로다.
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidStage(doc, "Gravity", CallScriptId(1)));
        REQUIRE(compiled.succeeded);
        CHECK(RapidUniform(compiled, "Gravity.Accel") != nullptr);
        CHECK(RapidNoConstants(compiled));
    }

    {
        // 기본값 핀 저장 값이 없으면 uniform 기본값은 타입 0이다.
        ScriptDoc bare(env);
        RapidAccelModule(bare, false);
        ScriptLibrary bareScripts;
        bareScripts.Add(CallScriptId(1), bare);
        ScriptDoc doc(env);
        doc.scripts = &bareScripts;
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidStage(doc, "Gravity", CallScriptId(1)));
        REQUIRE(compiled.succeeded);
        const PlumeCompiledUniform* uniform = RapidUniform(compiled, "Gravity.Accel");
        REQUIRE(uniform != nullptr);
        CHECK(RapidSameBytes(uniform->defaultValue, FloatBytes({0.0f})));
    }

    // 깊이 0의 Module.X는 Constants.<이미터>.Module.X(이미터가 없으면 Module.X)다.
    for (const StringView emitter : {RapidEmitter, StringView()}) {
        ScriptDoc doc(env);
        doc.emitterName = emitter;
        const Guid get = doc.MapGet({{"Module.X", "float"}});
        doc.SetValue(get, "Module.X Default", FloatBytes({RapidDefault}));
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidStageRead(doc, get, "Module.X"));
        REQUIRE(compiled.succeeded);
        const StringView name =
            emitter.IsEmpty() ? StringView("Module.X") : StringView("Constants.Fountain.Module.X");
        const PlumeCompiledUniform* uniform = RapidUniform(compiled, name);
        REQUIRE(uniform != nullptr);
        CHECK(RapidSameBytes(uniform->defaultValue, FloatBytes({RapidDefault})));
        CHECK(RapidRunAge(compiled, name, RapidFirstValue, 0) == RapidFirstValue);
    }
}

TEST(PlumeCompiler_ScriptRapidBake) {
    // 굽기: 이름·타입이 같은 값, 이름만 같고 타입이 다르면 기본값, 크기가 다르면 InvalidPinValue,
    // 값이 없으면 기본값, 기본값도 없으면 0.
    ScriptEnv env;
    ScriptDoc withDefault(env);
    RapidAccelModule(withDefault, true);
    ScriptDoc withoutDefault(env);
    RapidAccelModule(withoutDefault, false);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), withDefault);
    scripts.Add(CallScriptId(2), withoutDefault);
    constexpr StringView Name = "Constants.Fountain.Gravity.Accel";
    const Array<uint8> baked = FloatBytes({RapidBakedValue});
    const PlumeCompileConstant exact[] = {{Name, PlumeTypes::Float, baked.View()}};
    const PlumeCompileConstant otherType[] = {{Name, PlumeTypes::Int, baked.View()}};
    const PlumeCompileConstant shortValue[] = {
        {Name, PlumeTypes::Float, Span<const uint8>(RapidShortValue)}};
    struct BakeCase {
        Span<const PlumeCompileConstant> values;
        uint64 script;
        float accel;
    };

    const BakeCase cases[] = {{Span<const PlumeCompileConstant>(exact), 1, RapidBakedValue},
                              {Span<const PlumeCompileConstant>(otherType), 1, RapidDefault},
                              {Span<const PlumeCompileConstant>(), 1, RapidDefault},
                              {Span<const PlumeCompileConstant>(), 2, 0.0f}};
    for (const BakeCase& entry : cases) {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        doc.emitterName = RapidEmitter;
        doc.rapidIteration = false;
        doc.rapidIterationValues = entry.values;
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidStage(doc, "Gravity", CallScriptId(entry.script)));
        REQUIRE(compiled.succeeded);
        CHECK(RapidNoConstants(compiled));
        CHECK(RapidRunAge(compiled, StringView(), 0.0f, 2) ==
              RapidAgeIn(2) + entry.accel * RapidDeltaTime);
    }

    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitterName = RapidEmitter;
    doc.rapidIteration = false;
    doc.rapidIterationValues = shortValue;
    const PlumeCompiledScript compiled =
        RapidCompile(doc, RapidStage(doc, "Gravity", CallScriptId(1)));
    CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidPinValue, "float"));
}

TEST(PlumeCompiler_ScriptRapidNotCandidates) {
    ScriptEnv env;
    ScriptDoc inner(env);
    RapidAccelModule(inner, true);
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
    {
        // 깊이 2 입력은 즉시 상수가 아니다(기본값).
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        doc.emitterName = RapidEmitter;
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidStage(doc, "Outer", CallScriptId(1)));
        REQUIRE(compiled.succeeded);
        CHECK(RapidNoConstants(compiled));
        CHECK(RapidRunAge(compiled, StringView(), 0.0f, 0) ==
              RapidAgeIn(0) + RapidDefault * RapidDeltaTime);
    }

    {
        // 기본값 핀이 연결된 읽기(Custom 모드)는 즉시 상수가 아니다(연결 값이 기본값).
        ScriptDoc doc(env);
        doc.emitterName = RapidEmitter;
        const PlumeCompileVariable custom[] = {
            {env.Intern("Module.X"), PlumeTypes::Float, PlumeDefaultMode::Custom, Name()}};
        doc.variables = custom;
        const Guid get = doc.MapGet({{"Module.X", "float"}});
        const Guid linked = doc.Input("User.Linked", "float", PlumeInputUsage::SystemConstant);
        doc.Connect(linked, "Output", get, "Module.X Default");
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidStageRead(doc, get, "Module.X"));
        REQUIRE(compiled.succeeded);
        CHECK(RapidNoConstants(compiled));
        CHECK(RapidRunAge(compiled, "User.Linked", RapidLinkedValue, 0) == RapidLinkedValue);
    }

    // bool·enum 입력은 즉시 상수 타입이 아니다.
    for (const StringView type : {StringView("bool"), PlumeExecutionStateTypeName}) {
        ScriptDoc module(env);
        {
            const ModuleShell shell = MakeModuleShell(module);
            const Guid get = module.MapGet({{"Module.Flag", type}});
            const Guid set = module.MapSet({{"Local.Flag", type}});
            module.Connect(shell.map, "Output", get, "Source");
            module.Connect(shell.map, "Output", set, "Source");
            module.Connect(get, "Module.Flag", set, "Local.Flag");
            module.Connect(set, "Dest", shell.output, "Source");
        }

        ScriptLibrary flags;
        flags.Add(CallScriptId(1), module);
        ScriptDoc doc(env);
        doc.scripts = &flags;
        doc.emitterName = RapidEmitter;
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidStage(doc, "Flags", CallScriptId(1)));
        REQUIRE(compiled.succeeded);
        CHECK(compiled.uniforms.IsEmpty());
        CHECK(compiled.parameters.IsEmpty());
    }
}

TEST(PlumeCompiler_ScriptRapidStaticInput) {
    // 깊이 1의 static Module.Mode는 staticValues의 즉시 상수 이름으로 정한다(그 이름이 아니면
    // 기본값).
    ScriptEnv env;
    ScriptDoc module(env);
    {
        const ModuleShell shell = MakeModuleShell(module);
        const Guid get = module.MapGet({{"Module.Mode", "int", true}});
        const Guid choose = RapidIntegerSwitch(module);
        const Guid set = module.MapSet({{"Particles.Age", "float"}});
        module.Connect(shell.map, "Output", get, "Source");
        module.Connect(shell.map, "Output", set, "Source");
        module.Connect(get, "Module.Mode", choose, "Selector");
        module.Connect(choose, "Value", set, "Particles.Age");
        module.Connect(set, "Dest", shell.output, "Source");
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), module);
    struct StaticCase {
        StringView name;
        float expected;
    };

    const StaticCase cases[] = {{"Constants.Fountain.Switch.Mode", RapidCaseBase + 2.0f},
                                {"Switch.Mode", RapidCaseBase}};
    for (const StaticCase& entry : cases) {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        doc.emitterName = RapidEmitter;
        const PlumeCompiledScript compiled =
            RapidCompileStatic(doc, RapidStage(doc, "Switch", CallScriptId(1)), entry.name, 2);
        REQUIRE(compiled.succeeded);
        CHECK(RapidRunAge(compiled, StringView(), 0.0f, 0) == entry.expected);
    }
}

TEST(PlumeCompiler_ScriptRapidInputUsage) {
    // RapidIterationParameter Input은 단계 틀에서 이름 그대로의 즉시 상수다.
    ScriptEnv env;
    const Array<uint8> scaleDefault = FloatBytes({RapidDefault});
    {
        ScriptDoc doc(env);
        doc.emitterName = RapidEmitter;
        const Guid scale = doc.Input("Scale", "float", PlumeInputUsage::RapidIterationParameter,
                                     false, &scaleDefault);
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidStageWrite(doc, scale, "Output"));
        REQUIRE(compiled.succeeded);
        const PlumeCompiledUniform* uniform = RapidUniform(compiled, "Scale");
        REQUIRE(uniform != nullptr);
        CHECK(RapidSameBytes(uniform->defaultValue, scaleDefault));
        CHECK(RapidRunAge(compiled, "Scale", RapidFirstValue, 0) == RapidFirstValue);
    }

    // 굽기: 이름·타입이 같은 값, 없으면 defaultValue, 없으면 0.
    const Array<uint8> baked = FloatBytes({RapidBakedValue});
    const PlumeCompileConstant values[] = {{"Scale", PlumeTypes::Float, baked.View()}};
    struct BakeCase {
        Span<const PlumeCompileConstant> values;
        const Array<uint8>* defaultValue;
        float expected;
    };

    const BakeCase cases[] = {
        {Span<const PlumeCompileConstant>(values), &scaleDefault, RapidBakedValue},
        {Span<const PlumeCompileConstant>(), &scaleDefault, RapidDefault},
        {Span<const PlumeCompileConstant>(), nullptr, 0.0f}};
    for (const BakeCase& entry : cases) {
        ScriptDoc doc(env);
        doc.rapidIteration = false;
        doc.rapidIterationValues = entry.values;
        const Guid scale = doc.Input("Scale", "float", PlumeInputUsage::RapidIterationParameter,
                                     false, entry.defaultValue);
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidStageWrite(doc, scale, "Output"));
        REQUIRE(compiled.succeeded);
        CHECK(compiled.uniforms.IsEmpty());
        CHECK(compiled.parameters.IsEmpty());
        CHECK(RapidRunAge(compiled, StringView(), 0.0f, 0) == entry.expected);
    }

    {
        // 호출 틀 안은 RapidIterationFunctionParameter다.
        ScriptDoc module(env);
        const ModuleShell shell = MakeModuleShell(module);
        const Guid scale = module.Input("Scale", "float", PlumeInputUsage::RapidIterationParameter,
                                        false, &scaleDefault);
        const Guid set = module.MapSet({{"Particles.Age", "float"}});
        module.Connect(shell.map, "Output", set, "Source");
        module.Connect(scale, "Output", set, "Particles.Age");
        module.Connect(set, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), module);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        CHECK(OnlyMessage(RapidCompile(doc, RapidStage(doc, "Scaled", CallScriptId(1))),
                          PlumeCompileMessageCode::RapidIterationFunctionParameter, "Scale"));
    }

    {
        // 같은 이름 다른 타입의 두 Input은 TypeMismatch다(uniform 표가 같다).
        ScriptDoc doc(env);
        const Guid scale = doc.Input("Scale", "float", PlumeInputUsage::RapidIterationParameter);
        const Guid count = doc.Input("Scale", "int", PlumeInputUsage::RapidIterationParameter);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid set = doc.MapSet({{"Local.Count", "int"}, {"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(count, "Output", set, "Local.Count");
        doc.Connect(scale, "Output", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        CHECK(
            OnlyMessage(RapidCompile(doc, output), PlumeCompileMessageCode::TypeMismatch, "Scale"));
    }

    // 즉시 상수 타입이 아니면 RapidIterationType이다.
    ScriptDoc doc(env);
    const Guid flag = doc.Input("Flag", "bool", PlumeInputUsage::RapidIterationParameter);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"Local.Flag", "bool"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(flag, "Output", set, "Local.Flag");
    doc.Connect(set, "Dest", output, "Source");
    CHECK(OnlyMessage(RapidCompile(doc, output), PlumeCompileMessageCode::RapidIterationType,
                      "Flag"));
}

TEST(PlumeCompiler_ScriptRapidStaticInputUsage) {
    // static RapidIterationParameter Input은 staticValues의 Input 이름, 없으면 defaultValue,
    // 없으면 0이다(별칭·Constants. 없음).
    ScriptEnv env;
    const Array<uint8> modeDefault = IntBytes({1});
    struct StaticCase {
        StringView name;
        const Array<uint8>* defaultValue;
        float expected;
    };

    const StaticCase cases[] = {{"Mode", &modeDefault, RapidCaseBase + 2.0f},
                                {"Constants.Fountain.Mode", &modeDefault, RapidCaseBase + 1.0f},
                                {"Other", nullptr, RapidCaseBase}};
    for (const StaticCase& entry : cases) {
        ScriptDoc doc(env);
        doc.emitterName = RapidEmitter;
        const Guid mode = doc.Input("Mode", "int", PlumeInputUsage::RapidIterationParameter, true,
                                    entry.defaultValue);
        const Guid choose = RapidIntegerSwitch(doc);
        doc.Connect(mode, "Output", choose, "Selector");
        const PlumeCompiledScript compiled =
            RapidCompileStatic(doc, RapidStageWrite(doc, choose, "Value"), entry.name, 2);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.uniforms.IsEmpty());
        CHECK(compiled.parameters.IsEmpty());
        CHECK(RapidRunAge(compiled, StringView(), 0.0f, 0) == entry.expected);
    }
}

TEST(PlumeCompiler_ScriptTranslatorCallId) {
    // Translator.CallID는 기준 + 낮춘 순서(0부터)다. 이미터 이름이 다르면 기준이 다르다.
    ScriptEnv env;
    for (const StringView emitter : {RapidEmitter, RapidOtherEmitter}) {
        for (const bool twice : {false, true}) {
            ScriptDoc doc(env);
            doc.emitterName = emitter;
            const Guid first =
                doc.Input("Translator.CallID", "int", PlumeInputUsage::TranslatorConstant);
            const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
            const Guid set = doc.MapSet({{"Particles.Tag", "int"}});
            const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
            doc.Connect(map, "Output", set, "Source");
            if (twice) {
                const Guid second =
                    doc.Input("Translator.CallID", "int", PlumeInputUsage::TranslatorConstant);
                const Guid add = doc.Op("Numeric::Add");
                doc.Connect(first, "Output", add, "A");
                doc.Connect(second, "Output", add, "B");
                doc.Connect(add, "Result", set, "Particles.Tag");
            } else {
                doc.Connect(first, "Output", set, "Particles.Tag");
            }

            doc.Connect(set, "Dest", output, "Source");
            const PlumeScriptAttribute attributes[] = {
                {env.Intern("Particles.Tag"), PlumeTypes::Int}};
            const PlumeCompiledScript compiled =
                doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
            REQUIRE(compiled.succeeded);
            ScriptRun run(compiled, RapidRows);
            run.Execute();
            const uint32 base = RapidCallIdBase(emitter);
            const uint32 expected = twice ? base + base + 1u : base;
            CHECK(static_cast<uint32>(run.OutInt("Particles.Tag", 0, 0)) == expected);
        }
    }

    CHECK(RapidCallIdBase(RapidEmitter) != RapidCallIdBase(RapidOtherEmitter));
}

TEST(PlumeCompiler_ScriptTranslatorConstantErrors) {
    // 기본값 핀 순회 밖 Begin Defaults는 BeginDefaultsOutsideDefault(06.12.17 PU4f2d1a), 모르는
    // 번역기 상수는 UnsupportedFeature, CallID가 int가 아니면 ConstantTypeMismatch다.
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const Guid begin =
            doc.Input("Begin Defaults", "parameterMap", PlumeInputUsage::TranslatorConstant);
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(begin, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
        CHECK(OnlyMessage(RapidCompile(doc, output),
                          PlumeCompileMessageCode::BeginDefaultsOutsideDefault, "Begin Defaults"));
    }

    {
        ScriptDoc doc(env);
        const Guid other =
            doc.Input("Translator.Other", "float", PlumeInputUsage::TranslatorConstant);
        CHECK(OnlyMessage(RapidCompile(doc, RapidStageWrite(doc, other, "Output")),
                          PlumeCompileMessageCode::UnsupportedFeature, "Translator.Other"));
    }

    {
        ScriptDoc doc(env);
        const Guid callId =
            doc.Input("Translator.CallID", "float", PlumeInputUsage::TranslatorConstant);
        CHECK(OnlyMessage(RapidCompile(doc, RapidStageWrite(doc, callId, "Output")),
                          PlumeCompileMessageCode::ConstantTypeMismatch, "Translator.CallID"));
    }

    // static int CallID도 ConstantTypeMismatch다(읽을 때마다 바뀌는 값이라 static이 아니다).
    ScriptDoc doc(env);
    const Guid callId =
        doc.Input("Translator.CallID", "int", PlumeInputUsage::TranslatorConstant, true);
    const Guid choose = RapidIntegerSwitch(doc);
    doc.Connect(callId, "Output", choose, "Selector");
    CHECK(OnlyMessage(RapidCompile(doc, RapidStageWrite(doc, choose, "Value")),
                      PlumeCompileMessageCode::ConstantTypeMismatch, "Translator.CallID"));
}

TEST(PlumeCompiler_ScriptAssignment) {
    ScriptEnv env;
    const RapidTargetDefault ageDefault{FloatBytes({RapidDefault}), StringView()};
    {
        // 즉시 상수 이름은 Constants.<이미터>.<name>.<대상>이다.
        ScriptDoc doc(env);
        doc.emitterName = RapidEmitter;
        const Guid set =
            RapidAssignment(doc, "SetAge", {{"Particles.Age", "float"}}, {&ageDefault});
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidAssignmentStage(doc, set, Guid{}));
        REQUIRE(compiled.succeeded);
        constexpr StringView Name = "Constants.Fountain.SetAge.Particles.Age";
        const PlumeCompiledUniform* uniform = RapidUniform(compiled, Name);
        REQUIRE(uniform != nullptr);
        CHECK(RapidSameBytes(uniform->defaultValue, ageDefault.value));
        CHECK(RapidRunAge(compiled, Name, RapidFirstValue, 0) == RapidFirstValue);
    }

    {
        // StackContext. 대상은 Particles.에 쓰고 즉시 상수 이름도 Particles.다.
        ScriptDoc doc(env);
        doc.emitterName = RapidEmitter;
        const Guid set =
            RapidAssignment(doc, "SetAge", {{"StackContext.Age", "float"}}, {&ageDefault});
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidAssignmentStage(doc, set, Guid{}));
        REQUIRE(compiled.succeeded);
        CHECK(RapidRunAge(compiled, "Constants.Fountain.SetAge.Particles.Age", RapidSecondValue,
                          0) == RapidSecondValue);
    }

    {
        // override 쓰기(<name>.<대상>)가 앞서면 그 값이다.
        ScriptDoc doc(env);
        doc.emitterName = RapidEmitter;
        const Guid front = doc.MapSet({{"SetAge.Particles.Age", "float"}});
        doc.SetValue(front, "SetAge.Particles.Age", FloatBytes({RapidOverrideValue}));
        const Guid set =
            RapidAssignment(doc, "SetAge", {{"Particles.Age", "float"}}, {&ageDefault});
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidAssignmentStage(doc, set, front));
        REQUIRE(compiled.succeeded);
        CHECK(compiled.uniforms.IsEmpty());
        CHECK(compiled.parameters.IsEmpty());
        CHECK(RapidRunAge(compiled, StringView(), 0.0f, 0) == RapidOverrideValue);
    }

    {
        // 대상 핀 연결은 그 값이다.
        ScriptDoc doc(env);
        doc.emitterName = RapidEmitter;
        const Guid set =
            RapidAssignment(doc, "SetAge", {{"Particles.Age", "float"}}, {&ageDefault});
        const Guid linked = doc.Input("User.Linked", "float", PlumeInputUsage::SystemConstant);
        doc.Connect(linked, "Output", set, "Particles.Age");
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidAssignmentStage(doc, set, Guid{}));
        REQUIRE(compiled.succeeded);
        CHECK(RapidNoConstants(compiled));
        CHECK(RapidRunAge(compiled, "User.Linked", RapidLinkedValue, 0) == RapidLinkedValue);
    }

    {
        // 엔진 상수 binding 기본값은 즉시 상수가 아니고 맵에서 그 상수를 읽는다.
        ScriptDoc doc(env);
        doc.emitterName = RapidEmitter;
        const RapidTargetDefault bound{Array<uint8>(TestAllocator()), "Engine.DeltaTime"};
        const Guid set = RapidAssignment(doc, "SetAge", {{"Particles.Age", "float"}}, {&bound});
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidAssignmentStage(doc, set, Guid{}));
        REQUIRE(compiled.succeeded);
        CHECK(RapidNoConstants(compiled));
        CHECK(RapidRunAge(compiled, StringView(), 0.0f, 0) == RapidDeltaTime);
    }

    {
        // bool 대상은 즉시 상수가 아니다.
        ScriptDoc doc(env);
        doc.emitterName = RapidEmitter;
        const RapidTargetDefault none{Array<uint8>(TestAllocator()), StringView()};
        const Guid set = RapidAssignment(doc, "SetFlag", {{"Local.Flag", "bool"}}, {&none});
        const PlumeCompiledScript compiled =
            RapidCompile(doc, RapidAssignmentStage(doc, set, Guid{}));
        REQUIRE(compiled.succeeded);
        CHECK(compiled.uniforms.IsEmpty());
        CHECK(compiled.parameters.IsEmpty());
    }

    {
        // 굽기: 이름·타입이 같은 값, 없으면 대상 기본값.
        constexpr StringView Name = "Constants.Fountain.SetAge.Particles.Age";
        const Array<uint8> baked = FloatBytes({RapidBakedValue});
        const PlumeCompileConstant values[] = {{Name, PlumeTypes::Float, baked.View()}};
        struct BakeCase {
            Span<const PlumeCompileConstant> values;
            float expected;
        };

        const BakeCase cases[] = {{Span<const PlumeCompileConstant>(values), RapidBakedValue},
                                  {Span<const PlumeCompileConstant>(), RapidDefault}};
        for (const BakeCase& entry : cases) {
            ScriptDoc doc(env);
            doc.emitterName = RapidEmitter;
            doc.rapidIteration = false;
            doc.rapidIterationValues = entry.values;
            const Guid set =
                RapidAssignment(doc, "SetAge", {{"Particles.Age", "float"}}, {&ageDefault});
            const PlumeCompiledScript compiled =
                RapidCompile(doc, RapidAssignmentStage(doc, set, Guid{}));
            REQUIRE(compiled.succeeded);
            CHECK(compiled.uniforms.IsEmpty());
            CHECK(compiled.parameters.IsEmpty());
            CHECK(RapidRunAge(compiled, StringView(), 0.0f, 0) == entry.expected);
        }
    }

    // defaults 수가 대상과 다르거나 binding 규칙(값과 함께, 표에 없음, 타입 다름, static 대상)을
    // 어기거나 대상이 Module.(대소문자 무시)이면 InvalidNodeProperties다.
    const RapidTargetDefault both{FloatBytes({RapidDefault}), "Engine.DeltaTime"};
    const RapidTargetDefault unknown{Array<uint8>(TestAllocator()), "Engine.Missing"};
    const RapidTargetDefault intBinding{Array<uint8>(TestAllocator()), "Engine.DeltaTime"};
    const RapidTargetDefault staticBinding{Array<uint8>(TestAllocator()), "Engine.QualityLevel"};
    struct BadCase {
        ScriptPin target;
        const RapidTargetDefault* fallback;
    };

    const BadCase cases[] = {{{"Local.Value", "float"}, nullptr},
                             {{"Local.Value", "float"}, &both},
                             {{"Local.Value", "float"}, &unknown},
                             {{"Local.Value", "int"}, &intBinding},
                             {{"Local.Value", "int", true}, &staticBinding},
                             {{"Module.Value", "float"}, &ageDefault},
                             {{"module.Value", "float"}, &ageDefault}};
    for (const BadCase& entry : cases) {
        ScriptDoc doc(env);
        const Guid set = entry.fallback == nullptr
                             ? RapidAssignment(doc, "SetAge", {entry.target}, {})
                             : RapidAssignment(doc, "SetAge", {entry.target}, {entry.fallback});
        CHECK(OnlyMessage(RapidCompile(doc, RapidAssignmentStage(doc, set, Guid{})),
                          PlumeCompileMessageCode::InvalidNodeProperties, "SetAge"));
    }
}

TEST(PlumeCompiler_ScriptAssignmentStatic) {
    // static 대상: staticValues의 즉시 상수 이름(Constants.<이미터>.<name>.<대상>), 다른 이름이면
    // 대상 기본값, override 쓰기가 앞서면 그 값이다(StaticSwitchSetDirectly가 아니다).
    ScriptEnv env;
    const RapidTargetDefault modeDefault{IntBytes({1}), StringView()};
    struct StaticCase {
        StringView name;
        bool overrideWrite;
        float expected;
    };

    const StaticCase cases[] = {
        {"Constants.Fountain.SetMode.Local.Mode", false, RapidCaseBase + 2.0f},
        {"SetMode.Local.Mode", false, RapidCaseBase + 1.0f},
        {"Constants.Fountain.SetMode.Local.Mode", true, RapidCaseBase}};
    for (const StaticCase& entry : cases) {
        ScriptDoc doc(env);
        doc.emitterName = RapidEmitter;
        Guid front{};
        if (entry.overrideWrite) {
            front = doc.MapSet({{"SetMode.Local.Mode", "int", true}});
            doc.SetValue(front, "SetMode.Local.Mode", IntBytes({0}));
        }

        const Guid set =
            RapidAssignment(doc, "SetMode", {{"Local.Mode", "int", true}}, {&modeDefault});
        const PlumeCompiledScript compiled =
            RapidCompileStatic(doc, RapidStaticAssignmentStage(doc, set, front), entry.name, 2);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.uniforms.IsEmpty());
        CHECK(compiled.parameters.IsEmpty());
        CHECK(RapidRunAge(compiled, StringView(), 0.0f, 0) == entry.expected);
    }
}

} // namespace rocks::plume_compiler_test
