#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeCompileVariable.h>
#include <PlumeCompiler/PlumeCompilerVersion.h>
#include <PlumeSchema/PlumeStaticSwitchNodeProperties.h>
#include <TestSupport/Test.h>

// PU4f2c1 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.16-AddVelocity.ko.md —
// PUD105, 리뷰 24.39절·구현 리뷰 24.40절): 스크립트 변수 기본값 모드 Binding(즉시 상수 아님·
// override·입구 맵·떨어진 값 기록·옛 위치 고침·컴파일 상수 binding·실패·무시되는 경우·별칭·깊이·
// 둘째 마디 Module·입구 별칭 문맥·단계 틀·생성 단계 0), FailIfPreviouslyNotSet(진단 없는 경우만 —
// 숨은 기록은 앞선 쓰기가 아니고 뒤 보이는 읽기는 드러내되 코드 노드 읽기는 그대로 둠, 입구는
// 진단하지 않음, 숨음은 노드 틀 표), 속성 이름 변수 막음, 컴파일러 판.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize ModeRows = 2;
constexpr float ModeDeltaTime = 0.5f;
constexpr float ModeStored = 3.0f;
constexpr float ModeFrontAge = 5.0f;
constexpr float ModeModuleAge = 99.0f;
constexpr float ModeWritten = 7.0f;
constexpr float ModeBase = 9.0f;
constexpr float ModeCaseBase = 20.0f;
constexpr usize ModeSwitchCases = 3;
constexpr StringView ModeSwitchPins[] = {"Value if 0", "Value if 1", "Value if 2"};
constexpr int32 ModeStaticCase = 1;
constexpr uint32 ModePositionComponents = 3;
constexpr float ModeOwner[ModePositionComponents] = {1.5f, -2.0f, 4.25f};
constexpr uint64 ModeModuleScript = 1;
constexpr uint64 ModeOtherScript = 2;
constexpr uint64 ModeInnerScript = 3;
constexpr uint64 ModeThirdScript = 4;
// PU4f2c1이 올린 컴파일러 판이다(맵 읽기가 기본값 모드를 따른다).
constexpr uint32 ModeCompilerVersion = 6;

const PlumeCompiledUniform* ModeUniform(const PlumeCompiledScript& compiled,
                                        StringView name) noexcept {
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View() == name) {
            return &uniform;
        }
    }

    return nullptr;
}

// code·subject가 같은 메시지가 있는가.
bool ModeHas(const PlumeCompiledScript& compiled, PlumeCompileMessageCode code,
             StringView subject) noexcept {
    for (const PlumeCompileMessage& message : compiled.messages) {
        if (message.code == code && message.subject.View() == subject) {
            return true;
        }
    }

    return false;
}

PlumeCompileVariable ModeVariable(ScriptEnv& env, StringView name, PlumeTypeId type,
                                  PlumeDefaultMode mode,
                                  StringView binding = StringView()) noexcept {
    return PlumeCompileVariable{env.Intern(name), type, mode,
                                binding.IsEmpty() ? Name() : env.Intern(binding)};
}

// 모듈: input(type)을 읽어 target에 쓴다(stored면 input 기본값 핀 저장 값 ModeStored).
void ModeReadModule(ScriptDoc& callee, StringView input, StringView type, StringView target,
                    bool stored = false) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid get = callee.MapGet({{input, type}});
    const Guid set = callee.MapSet({{target, type}});
    if (stored) {
        StringBuilder<> pin(callee.env.allocator);
        Need(pin.TryAppend(input) && pin.TryAppend(" Default"), "default pin name failed");
        callee.SetValue(get, pin.View(), FloatBytes({ModeStored}));
    }

    callee.Connect(shell.map, "Output", get, "Source");
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(get, input, set, target);
    callee.Connect(set, "Dest", shell.output, "Source");
}

// 앞 쓰기(front — 비면 없음) → 모듈 호출들(Mod·Other·Third 차례) → 출력 단계다. 출력 노드
// id다. front는 frontName(float)에 frontValue를 쓴다.
Guid ModeStage(ScriptDoc& doc, PlumeScriptRole role, std::initializer_list<uint64> scripts,
               StringView frontName = StringView(), float frontValue = 0.0f) noexcept {
    constexpr StringView callNames[] = {"Mod", "Other", "Third"};
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    Guid last = map;
    StringView lastPin = "Output";
    if (!frontName.IsEmpty()) {
        const Guid front = doc.MapSet({{frontName, "float"}});
        doc.SetValue(front, frontName, FloatBytes({frontValue}));
        doc.Connect(last, lastPin, front, "Source");
        last = front;
        lastPin = "Dest";
    }

    usize index = 0;
    for (const uint64 script : scripts) {
        const Guid call = ModuleCall(doc, callNames[index++], CallScriptId(script));
        doc.Connect(last, lastPin, call, "Source");
        last = call;
        lastPin = "Dest";
    }

    const Guid output = doc.Output(role);
    doc.Connect(last, lastPin, output, "Source");
    return output;
}

PlumeCompiledScript ModeCompile(ScriptDoc& doc, Guid output,
                                PlumeScriptRole role = PlumeScriptRole::ParticleUpdate,
                                Span<const PlumeStaticValue> statics = {}) noexcept {
    const PlumeScriptAttribute attributes[] = {
        {doc.env.Intern("Particles.Age"), PlumeTypes::Float},
        {doc.env.Intern("Particles.Mass"), PlumeTypes::Float},
        {doc.env.Intern("Particles.Lifetime"), PlumeTypes::Float},
        {doc.env.Intern("Particles.Velocity"), PlumeTypes::Vec3},
        {doc.env.Intern("Particles.Flag"), PlumeTypes::Bool}};
    return doc.Compile(output, role, attributes, statics);
}

// Engine.DeltaTime(있으면)를 채우고 실행한 float 출력이다.
float ModeRun(const PlumeCompiledScript& compiled, StringView out, float ageIn = 0.0f) noexcept {
    ScriptRun run(compiled, ModeRows);
    if (ModeUniform(compiled, "Engine.DeltaTime") != nullptr) {
        run.SetUniform("Engine.DeltaTime", 0, FloatBits(ModeDeltaTime));
    }

    for (usize row = 0; row < ModeRows; ++row) {
        run.SetFloat("Particles.Age", 0, row, ageIn);
    }

    run.Execute();
    return run.OutFloat(out, 0, 0);
}

// Module.Speed(float, 저장 기본값 있음) → Particles.Age 모듈 하나를 Mod로 부르는 갱신 단계를
// variables로 컴파일한다.
PlumeCompiledScript ModeSpeedCompile(ScriptEnv& env, Span<const PlumeCompileVariable> variables,
                                     bool rapidIteration = true,
                                     StringView frontName = StringView(),
                                     float frontValue = 0.0f) noexcept {
    ScriptDoc callee(env);
    ModeReadModule(callee, "Module.Speed", "float", "Particles.Age", true);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(ModeModuleScript), callee, variables);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.rapidIteration = rapidIteration;
    const Guid output =
        ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript}, frontName, frontValue);
    return ModeCompile(doc, output);
}

// 바깥(깊이 1) 모듈이다: Particles.Age = ModeModuleAge를 쓴 뒤 안쪽 모듈(Inner)을 부른다.
void ModeOuterModule(ScriptDoc& outer) noexcept {
    const ModuleShell shell = MakeModuleShell(outer);
    const Guid setAge = outer.MapSet({{"Particles.Age", "float"}});
    outer.SetValue(setAge, "Particles.Age", FloatBytes({ModeModuleAge}));
    const Guid call = ModuleCall(outer, "Inner", CallScriptId(ModeInnerScript));
    outer.Connect(shell.map, "Output", setAge, "Source");
    outer.Connect(setAge, "Dest", call, "Source");
    outer.Connect(call, "Dest", shell.output, "Source");
}

// Mod(바깥 — ModeOuterModule, outerVariables) → Inner(안쪽 — float input을 읽어 Particles.Mass에
// 쓴다, stored면 저장 기본값 ModeStored, innerVariables) 갱신 단계다. 단계 앞 쓰기는 frontName =
// frontValue다(비면 없음).
PlumeCompiledScript ModeDepthCompile(ScriptEnv& env, StringView input,
                                     Span<const PlumeCompileVariable> outerVariables,
                                     Span<const PlumeCompileVariable> innerVariables,
                                     StringView frontName, float frontValue,
                                     bool stored = false) noexcept {
    ScriptDoc outer(env);
    ModeOuterModule(outer);
    ScriptDoc inner(env);
    ModeReadModule(inner, input, "float", "Particles.Mass", stored);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(ModeModuleScript), outer, outerVariables);
    scripts.Add(CallScriptId(ModeInnerScript), inner, innerVariables);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid output =
        ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript}, frontName, frontValue);
    return ModeCompile(doc, output);
}

// 경우 값이 ModeCaseBase + 번호인 정수 StaticSwitch다(Selector 핀).
Guid ModeIntegerSwitch(ScriptDoc& doc) noexcept {
    PlumeStaticSwitchNodeProperties properties(doc.env.allocator);
    properties.switchType = PlumeStaticSwitchType::Integer;
    properties.caseCount = static_cast<int32>(ModeSwitchCases);
    properties.exposeAsPin = true;
    doc.env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
    for (usize index = 0; index < ModeSwitchCases; ++index) {
        doc.SetValue(choose, ModeSwitchPins[index],
                     FloatBytes({ModeCaseBase + static_cast<float>(index)}));
    }

    return choose;
}

// static int name을 읽어 정수 StaticSwitch로 Particles.Age를 고르는 몸통(map에서 시작)을 output에
// 잇는다.
void ModeStaticBody(ScriptDoc& doc, Guid map, StringView mapPin, StringView name,
                    Guid output) noexcept {
    const Guid get = doc.MapGet({{name, "int", true}});
    const Guid choose = ModeIntegerSwitch(doc);
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    doc.Connect(map, mapPin, get, "Source");
    doc.Connect(map, mapPin, set, "Source");
    doc.Connect(get, name, choose, "Selector");
    doc.Connect(choose, "Value", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
}

} // namespace

TEST(PlumeCompiler_DefaultModeBindingReadsBoundName) {
    // Binding 모듈 입력은 bound 이름(Engine.DeltaTime uniform)을 읽고 즉시 상수가 아니다(uniform·
    // 굽기 두 길 모두 Constants 값이 없다 — 저장 기본값도 쓰지 않는다). 변수가 없으면 즉시 상수다.
    ScriptEnv env;
    const PlumeCompileVariable bound[] = {ModeVariable(
        env, "Module.Speed", PlumeTypes::Float, PlumeDefaultMode::Binding, "Engine.DeltaTime")};
    for (const bool rapidIteration : {true, false}) {
        const PlumeCompiledScript compiled = ModeSpeedCompile(env, bound, rapidIteration);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(ModeUniform(compiled, "Mod.Speed") == nullptr);
        CHECK(FindParameter(compiled, "Mod.Speed") == nullptr);
        CHECK(ModeUniform(compiled, "Engine.DeltaTime") != nullptr);
        CHECK(ModeRun(compiled, "Particles.Age") == ModeDeltaTime);
    }

    const PlumeCompiledScript plain = ModeSpeedCompile(env, Span<const PlumeCompileVariable>());
    REQUIRE(plain.succeeded);
    CHECK(ModeUniform(plain, "Mod.Speed") != nullptr);
    CHECK(ModeUniform(plain, "Engine.DeltaTime") == nullptr);
    CHECK(FindParameter(plain, "Engine.DeltaTime") == nullptr);
}

TEST(PlumeCompiler_DefaultModeBindingOverrideWins) {
    // 스택 override 쓰기(Mod.Speed)가 있으면 그 값이다(binding을 읽지 않는다).
    ScriptEnv env;
    const PlumeCompileVariable bound[] = {ModeVariable(
        env, "Module.Speed", PlumeTypes::Float, PlumeDefaultMode::Binding, "Engine.DeltaTime")};
    const PlumeCompiledScript compiled =
        ModeSpeedCompile(env, bound, true, "Mod.Speed", ModeWritten);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(ModeUniform(compiled, "Engine.DeltaTime") == nullptr);
    CHECK(FindParameter(compiled, "Engine.DeltaTime") == nullptr);
    CHECK(ModeRun(compiled, "Particles.Age") == ModeWritten);
}

TEST(PlumeCompiler_DefaultModeBindingEntryMapAndRecord) {
    // 호출 틀의 binding은 입구 맵에서 읽는다: 호출 앞 사슬이 쓴 Particles.Age는 보이고, 모듈 안에서
    // MapGet보다 먼저 쓴 값(ModeModuleAge)은 보이지 않는다. 정해진 값은 떨어진 값 기록에 남아 뒤
    // MapGet도 같은 값이다.
    ScriptEnv env;
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid setAge = callee.MapSet({{"Particles.Age", "float"}});
    callee.SetValue(setAge, "Particles.Age", FloatBytes({ModeModuleAge}));
    const Guid first = callee.MapGet({{"Module.Speed", "float"}});
    const Guid setMass = callee.MapSet({{"Particles.Mass", "float"}});
    const Guid second = callee.MapGet({{"Module.Speed", "float"}});
    const Guid setLifetime = callee.MapSet({{"Particles.Lifetime", "float"}});
    callee.Connect(shell.map, "Output", setAge, "Source");
    callee.Connect(setAge, "Dest", first, "Source");
    callee.Connect(setAge, "Dest", setMass, "Source");
    callee.Connect(first, "Module.Speed", setMass, "Particles.Mass");
    callee.Connect(setMass, "Dest", second, "Source");
    callee.Connect(setMass, "Dest", setLifetime, "Source");
    callee.Connect(second, "Module.Speed", setLifetime, "Particles.Lifetime");
    callee.Connect(setLifetime, "Dest", shell.output, "Source");
    const PlumeCompileVariable bound[] = {ModeVariable(env, "Module.Speed", PlumeTypes::Float,
                                                       PlumeDefaultMode::Binding, "Particles.Age")};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(ModeModuleScript), callee, bound);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript},
                                  "Particles.Age", ModeFrontAge);
    const PlumeCompiledScript compiled = ModeCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(ModeRun(compiled, "Particles.Mass") == ModeFrontAge);
    CHECK(ModeRun(compiled, "Particles.Lifetime") == ModeFrontAge);
    CHECK(ModeRun(compiled, "Particles.Age") == ModeModuleAge);
}

TEST(PlumeCompiler_DefaultModeBindingOldPosition) {
    // vec3 변수가 옛 위치 이름(Engine.Owner.Position)에 묶이면 position으로 읽어 vec3로 받는다(UE
    // GetOldPositionTypeVariables). 다른 타입 이름(float Engine.DeltaTime)에 묶이면 읽기 오류와
    // CannotFindBinding이다.
    ScriptEnv env;
    for (const bool matching : {true, false}) {
        ScriptDoc callee(env);
        ModeReadModule(callee, "Module.Origin", "vec3", "Particles.Velocity");
        const PlumeCompileVariable bound[] = {
            ModeVariable(env, "Module.Origin", PlumeTypes::Vec3, PlumeDefaultMode::Binding,
                         matching ? "Engine.Owner.Position" : "Engine.DeltaTime")};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(ModeModuleScript), callee, bound);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript});
        const PlumeCompiledScript compiled = ModeCompile(doc, output);
        if (!matching) {
            CHECK(!compiled.succeeded);
            CHECK(
                ModeHas(compiled, PlumeCompileMessageCode::CannotFindBinding, "Engine.DeltaTime"));
            continue;
        }

        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        const PlumeCompiledUniform* owner = ModeUniform(compiled, "Engine.Owner.Position");
        REQUIRE(owner != nullptr);
        CHECK(owner->type == PlumeTypes::Position);
        ScriptRun run(compiled, ModeRows);
        for (uint32 component = 0; component < ModePositionComponents; ++component) {
            run.SetUniform("Engine.Owner.Position", component, FloatBits(ModeOwner[component]));
        }

        run.Execute();
        for (uint32 component = 0; component < ModePositionComponents; ++component) {
            CHECK(run.OutFloat("Particles.Velocity", component, 0) == ModeOwner[component]);
        }
    }
}

TEST(PlumeCompiler_DefaultModeBindingFailure) {
    // 읽을 수 없는 bound 이름(갱신 단계의 쓰지 않은 속성 — 미루기 없음)은 원래 오류 다음에
    // CannotFindBinding(subject = binding 이름)이다.
    ScriptEnv env;
    const PlumeCompileVariable bound[] = {ModeVariable(
        env, "Module.Speed", PlumeTypes::Float, PlumeDefaultMode::Binding, "Particles.Missing")};
    const PlumeCompiledScript compiled = ModeSpeedCompile(env, bound);
    CHECK(!compiled.succeeded);
    CHECK(CountMessages(compiled, PlumeCompileMessageCode::AttributeNotWritten) == 1);
    CHECK(CountMessages(compiled, PlumeCompileMessageCode::CannotFindBinding) == 1);
    CHECK(ModeHas(compiled, PlumeCompileMessageCode::CannotFindBinding, "Particles.Missing"));
}

TEST(PlumeCompiler_DefaultModeBindingIgnored) {
    // binding을 보지 않는 경우는 Value다(즉시 상수 Mod.Speed): 빈 binding, 이름은 같고 타입이 다른
    // 항목, Value 모드에 남은 binding.
    ScriptEnv env;
    const PlumeCompileVariable empty[] = {
        ModeVariable(env, "Module.Speed", PlumeTypes::Float, PlumeDefaultMode::Binding)};
    const PlumeCompileVariable otherType[] = {ModeVariable(
        env, "Module.Speed", PlumeTypes::Int, PlumeDefaultMode::Binding, "Engine.DeltaTime")};
    const PlumeCompileVariable leftover[] = {ModeVariable(
        env, "Module.Speed", PlumeTypes::Float, PlumeDefaultMode::Value, "Engine.DeltaTime")};
    for (const Span<const PlumeCompileVariable> variables :
         {Span<const PlumeCompileVariable>(empty), Span<const PlumeCompileVariable>(otherType),
          Span<const PlumeCompileVariable>(leftover)}) {
        const PlumeCompiledScript compiled = ModeSpeedCompile(env, variables);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(ModeUniform(compiled, "Mod.Speed") != nullptr);
        CHECK(ModeUniform(compiled, "Engine.DeltaTime") == nullptr);
        CHECK(FindParameter(compiled, "Engine.DeltaTime") == nullptr);
    }

    // 외부 상수 이름(User.Rate) 변수의 Binding은 보지 않는다(UE 외부 상수 길이 먼저다).
    {
        ScriptDoc callee(env);
        ModeReadModule(callee, "User.Rate", "float", "Particles.Age");
        const PlumeCompileVariable external[] = {ModeVariable(
            env, "User.Rate", PlumeTypes::Float, PlumeDefaultMode::Binding, "Engine.DeltaTime")};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(ModeModuleScript), callee, external);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript});
        const PlumeCompiledScript compiled = ModeCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(ModeUniform(compiled, "User.Rate") != nullptr);
        CHECK(ModeUniform(compiled, "Engine.DeltaTime") == nullptr);
        CHECK(FindParameter(compiled, "Engine.DeltaTime") == nullptr);
    }

    // static 읽기는 Binding을 보지 않는다(static 값 Mod.Mode가 고른다).
    {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        ModeStaticBody(callee, shell.map, "Output", "Module.Mode", shell.output);
        const PlumeCompileVariable staticBound[] = {ModeVariable(
            env, "Module.Mode", PlumeTypes::Int, PlumeDefaultMode::Binding, "Engine.DeltaTime")};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(ModeModuleScript), callee, staticBound);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript});
        const PlumeStaticValue statics[] = {{env.Intern("Mod.Mode"), ModeStaticCase}};
        const PlumeCompiledScript compiled =
            ModeCompile(doc, output, PlumeScriptRole::ParticleUpdate, statics);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(ModeRun(compiled, "Particles.Age") ==
              ModeCaseBase + static_cast<float>(ModeStaticCase));
    }
}

TEST(PlumeCompiler_DefaultModeBindingAliases) {
    // binding 이름도 별칭을 푼다: Module.Base → Mod.Base(앞 쓰기 값).
    ScriptEnv env;
    const PlumeCompileVariable bound[] = {ModeVariable(env, "Module.Speed", PlumeTypes::Float,
                                                       PlumeDefaultMode::Binding, "Module.Base")};
    const PlumeCompiledScript compiled = ModeSpeedCompile(env, bound, true, "Mod.Base", ModeBase);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(ModeRun(compiled, "Particles.Age") == ModeBase);
}

TEST(PlumeCompiler_DefaultModeBindingDepth) {
    // 깊이 2: 안쪽 모듈의 Module. 입력은 안쪽 호출 입구에서 푼다(바깥 모듈이 호출 앞에 쓴 Age가
    // 보인다). 별칭 없는 이름(Transient.Speed)은 깊이 1 모듈의 표와 입구(단계 앞 쓰기 값)로 푼다.
    // 안쪽 함수 자기 표의 별칭 없는 이름 모드는 PU17까지 UnsupportedFeature다.
    ScriptEnv env;
    const auto run = [&](StringView input, Span<const PlumeCompileVariable> outerVariables,
                         Span<const PlumeCompileVariable> innerVariables) noexcept {
        return ModeDepthCompile(env, input, outerVariables, innerVariables, "Particles.Age",
                                ModeFrontAge);
    };

    const PlumeCompileVariable innerSpeed[] = {ModeVariable(
        env, "Module.Speed", PlumeTypes::Float, PlumeDefaultMode::Binding, "Particles.Age")};
    const PlumeCompiledScript aliased =
        run("Module.Speed", Span<const PlumeCompileVariable>(), innerSpeed);
    REQUIRE(aliased.succeeded);
    CHECK(aliased.messages.IsEmpty());
    CHECK(ModeRun(aliased, "Particles.Mass") == ModeModuleAge);

    const PlumeCompileVariable transient[] = {ModeVariable(
        env, "Transient.Speed", PlumeTypes::Float, PlumeDefaultMode::Binding, "Particles.Age")};
    const PlumeCompiledScript topLevel =
        run("Transient.Speed", transient, Span<const PlumeCompileVariable>());
    REQUIRE(topLevel.succeeded);
    CHECK(topLevel.messages.IsEmpty());
    CHECK(ModeRun(topLevel, "Particles.Mass") == ModeFrontAge);

    const PlumeCompiledScript own =
        run("Transient.Speed", Span<const PlumeCompileVariable>(), transient);
    CHECK(OnlyMessage(own, PlumeCompileMessageCode::UnsupportedFeature, "Transient.Speed"));
}

TEST(PlumeCompiler_DefaultModeBindingDepthModuleSecond) {
    // 깊이 2의 둘째 마디 Module 이름(Local.Module.Speed)은 모듈 별칭 이름이라 안쪽 표·안쪽 입구에서
    // 푼다(바깥 모듈이 호출 앞에 쓴 Age — 24.40절 리뷰 2). 바깥 표의 같은 이름 항목은 보지 않는다
    // (Value — 쓰지 않은 이름은 0).
    ScriptEnv env;
    const PlumeCompileVariable speed[] = {ModeVariable(env, "Local.Module.Speed", PlumeTypes::Float,
                                                       PlumeDefaultMode::Binding, "Particles.Age")};
    const PlumeCompiledScript inner =
        ModeDepthCompile(env, "Local.Module.Speed", Span<const PlumeCompileVariable>(), speed,
                         "Particles.Age", ModeFrontAge);
    REQUIRE(inner.succeeded);
    CHECK(inner.messages.IsEmpty());
    CHECK(ModeRun(inner, "Particles.Mass") == ModeModuleAge);

    const PlumeCompiledScript outer =
        ModeDepthCompile(env, "Local.Module.Speed", speed, Span<const PlumeCompileVariable>(),
                         "Particles.Age", ModeFrontAge);
    REQUIRE(outer.succeeded);
    CHECK(outer.messages.IsEmpty());
    CHECK(ModeRun(outer, "Particles.Mass") == 0.0f);
}

TEST(PlumeCompiler_DefaultModeBindingEntryAliasContext) {
    // 입구가 깊이 1 표로 푸는 binding 이름은 깊이 1 문맥으로 별칭을 푼다(Module.Base → Mod.Base,
    // 단계 앞 쓰기 값 — 24.40절 리뷰 5. 안쪽 문맥이면 Mod.Inner.Base라 0이다).
    ScriptEnv env;
    const PlumeCompileVariable speed[] = {ModeVariable(env, "Transient.Speed", PlumeTypes::Float,
                                                       PlumeDefaultMode::Binding, "Module.Base")};
    const PlumeCompiledScript compiled = ModeDepthCompile(
        env, "Transient.Speed", speed, Span<const PlumeCompileVariable>(), "Mod.Base", ModeBase);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(ModeRun(compiled, "Particles.Mass") == ModeBase);
}

TEST(PlumeCompiler_DefaultModeBindingCompileConstant) {
    // binding 이름이 컴파일 상수면 그 값이다(UE 안쪽 HandleParameterRead가 상수 길을 먼저 본다 —
    // 24.40절 리뷰 1): vec3 변수가 Engine.Emitter.SimulationPosition에 묶이면 로컬 공간은 0(uniform
    // 없음), 월드 공간은 소유자 위치(Engine.Owner.Position uniform)다.
    ScriptEnv env;
    for (const bool localSpace : {true, false}) {
        ScriptDoc callee(env);
        ModeReadModule(callee, "Module.Origin", "vec3", "Particles.Velocity");
        const PlumeCompileVariable bound[] = {ModeVariable(env, "Module.Origin", PlumeTypes::Vec3,
                                                           PlumeDefaultMode::Binding,
                                                           "Engine.Emitter.SimulationPosition")};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(ModeModuleScript), callee, bound);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        doc.localSpace = localSpace;
        const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript});
        const PlumeCompiledScript compiled = ModeCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(ModeUniform(compiled, "Engine.Emitter.SimulationPosition") == nullptr);
        CHECK(FindParameter(compiled, "Engine.Emitter.SimulationPosition") == nullptr);
        const PlumeCompiledUniform* owner = ModeUniform(compiled, "Engine.Owner.Position");
        CHECK((owner != nullptr) == !localSpace);
        ScriptRun run(compiled, ModeRows);
        if (owner != nullptr) {
            for (uint32 component = 0; component < ModePositionComponents; ++component) {
                run.SetUniform("Engine.Owner.Position", component, FloatBits(ModeOwner[component]));
            }
        }

        run.Execute();
        for (uint32 component = 0; component < ModePositionComponents; ++component) {
            CHECK(run.OutFloat("Particles.Velocity", component, 0) ==
                  (localSpace ? 0.0f : ModeOwner[component]));
        }
    }

    // bool 변수가 Emitter.LocalSpace에 묶이면 요청 표지 값으로 접힌다(uniform 없음).
    for (const bool localSpace : {true, false}) {
        ScriptDoc callee(env);
        ModeReadModule(callee, "Module.Local", "bool", "Particles.Flag");
        const PlumeCompileVariable bound[] = {ModeVariable(env, "Module.Local", PlumeTypes::Bool,
                                                           PlumeDefaultMode::Binding,
                                                           "Emitter.LocalSpace")};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(ModeModuleScript), callee, bound);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        doc.localSpace = localSpace;
        const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript});
        const PlumeCompiledScript compiled = ModeCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.uniforms.IsEmpty());
        CHECK(compiled.parameters.IsEmpty());
        ScriptRun run(compiled, ModeRows);
        run.Execute();
        CHECK((run.OutInt("Particles.Flag", 0, 0) != 0) == localSpace);
    }
}

TEST(PlumeCompiler_DefaultModeStageFrame) {
    // 단계 틀은 요청 variables를 쓰고 MapGet 자리에서 푼다(앞서 쓴 Age가 보인다).
    ScriptEnv env;
    ScriptDoc doc(env);
    const PlumeCompileVariable bound[] = {ModeVariable(env, "Transient.Speed", PlumeTypes::Float,
                                                       PlumeDefaultMode::Binding, "Particles.Age")};
    doc.variables = bound;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid setAge = doc.MapSet({{"Particles.Age", "float"}});
    doc.SetValue(setAge, "Particles.Age", FloatBytes({ModeFrontAge}));
    const Guid get = doc.MapGet({{"Transient.Speed", "float"}});
    const Guid setMass = doc.MapSet({{"Particles.Mass", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", setAge, "Source");
    doc.Connect(setAge, "Dest", get, "Source");
    doc.Connect(setAge, "Dest", setMass, "Source");
    doc.Connect(get, "Transient.Speed", setMass, "Particles.Mass");
    doc.Connect(setMass, "Dest", output, "Source");
    const PlumeCompiledScript compiled = ModeCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(ModeRun(compiled, "Particles.Mass") == ModeFrontAge);
}

TEST(PlumeCompiler_DefaultModeBindingSpawnZero) {
    // 생성 단계에서 아무도 쓰지 않은 속성을 binding으로 읽으면 타입 0이다(UE GetConstant — 속성
    // 기본값 표의 SimulationPosition을 쓰지 않는다).
    ScriptEnv env;
    ScriptDoc callee(env);
    ModeReadModule(callee, "Module.Origin", "vec3", "Particles.Velocity");
    const PlumeCompileVariable bound[] = {ModeVariable(
        env, "Module.Origin", PlumeTypes::Vec3, PlumeDefaultMode::Binding, "Particles.Position")};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(ModeModuleScript), callee, bound);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid output = ModeStage(doc, PlumeScriptRole::ParticleSpawn, {ModeModuleScript});
    const PlumeCompiledScript compiled = ModeCompile(doc, output, PlumeScriptRole::ParticleSpawn);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(compiled.uniforms.IsEmpty());
    CHECK(compiled.parameters.IsEmpty());
    ScriptRun run(compiled, ModeRows);
    run.Execute();
    for (uint32 component = 0; component < ModePositionComponents; ++component) {
        CHECK(run.OutFloat("Particles.Velocity", component, 0) == 0.0f);
    }
}

TEST(PlumeCompiler_DefaultModeFailIfPreviouslyNotSet) {
    // 진단이 없는 경우는 Value와 같다: 즉시 상수 후보(Module.Speed float), 앞 쓰기(Mod.Flag),
    // Engine.·User.·NPC. 이름. 쓰지 않은 bool 모듈 입력(후보 아님)은 UnsupportedFeature다.
    ScriptEnv env;
    const PlumeCompileVariable speed[] = {ModeVariable(env, "Module.Speed", PlumeTypes::Float,
                                                       PlumeDefaultMode::FailIfPreviouslyNotSet)};
    const PlumeCompiledScript candidate = ModeSpeedCompile(env, speed);
    REQUIRE(candidate.succeeded);
    CHECK(candidate.messages.IsEmpty());
    CHECK(ModeUniform(candidate, "Mod.Speed") != nullptr);

    for (const StringView name : {"Engine.DeltaTime", "User.Rate", "NPC.Rate"}) {
        ScriptDoc callee(env);
        ModeReadModule(callee, name, "float", "Particles.Age");
        const PlumeCompileVariable fail[] = {
            ModeVariable(env, name, PlumeTypes::Float, PlumeDefaultMode::FailIfPreviouslyNotSet)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(ModeModuleScript), callee, fail);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript});
        const PlumeCompiledScript compiled = ModeCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(ModeUniform(compiled, name) != nullptr);
    }

    for (const bool written : {false, true}) {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid get = callee.MapGet({{"Module.Flag", "bool"}});
        const Guid set = callee.MapSet({{"Particles.Flag", "bool"}});
        callee.Connect(shell.map, "Output", get, "Source");
        callee.Connect(shell.map, "Output", set, "Source");
        callee.Connect(get, "Module.Flag", set, "Particles.Flag");
        callee.Connect(set, "Dest", shell.output, "Source");
        const PlumeCompileVariable fail[] = {ModeVariable(
            env, "Module.Flag", PlumeTypes::Bool, PlumeDefaultMode::FailIfPreviouslyNotSet)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(ModeModuleScript), callee, fail);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid front = doc.MapSet({{"Mod.Flag", "bool"}});
        doc.SetValue(front, "Mod.Flag", IntBytes({-1}));
        const Guid call = ModuleCall(doc, "Mod", CallScriptId(ModeModuleScript));
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", front, "Source");
        doc.Connect(written ? front : map, written ? "Dest" : "Output", call, "Source");
        doc.Connect(call, "Dest", output, "Source");
        const PlumeCompiledScript compiled = ModeCompile(doc, output);
        if (written) {
            REQUIRE(compiled.succeeded);
            CHECK(compiled.messages.IsEmpty());
        } else {
            CHECK(
                OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Module.Flag"));
        }
    }
}

TEST(PlumeCompiler_DefaultModeFailIfPreviouslyNotSetHiddenRecord) {
    // 앞 모듈의 떨어진 값 기록이 보이는 기본값 핀 읽기(Value)에서 왔으면 앞선 쓰기이고(그 값을
    // 읽는다), 숨은 핀 읽기(Binding)에서 왔으면 앞선 쓰기가 아니다(UE bDefaultExplicit 거짓 —
    // UnsupportedFeature).
    ScriptEnv env;
    for (const bool hidden : {false, true}) {
        ScriptDoc first(env);
        ModeReadModule(first, "Transient.Foo", "float", "Particles.Mass", true);
        ScriptDoc second(env);
        ModeReadModule(second, "Transient.Foo", "float", "Particles.Lifetime");
        const PlumeCompileVariable bound[] = {ModeVariable(env, "Transient.Foo", PlumeTypes::Float,
                                                           PlumeDefaultMode::Binding,
                                                           "Engine.DeltaTime")};
        const PlumeCompileVariable fail[] = {ModeVariable(
            env, "Transient.Foo", PlumeTypes::Float, PlumeDefaultMode::FailIfPreviouslyNotSet)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(ModeModuleScript), first,
                    hidden ? Span<const PlumeCompileVariable>(bound)
                           : Span<const PlumeCompileVariable>());
        scripts.Add(CallScriptId(ModeOtherScript), second, fail);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid output =
            ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript, ModeOtherScript});
        const PlumeCompiledScript compiled = ModeCompile(doc, output);
        if (hidden) {
            CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature,
                              "Transient.Foo"));
            continue;
        }

        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(ModeRun(compiled, "Particles.Lifetime") == ModeStored);
    }
}

TEST(PlumeCompiler_DefaultModeVisibleReadExposesRecord) {
    // 숨은 기록을 뒤 보이는 읽기(Value)가 다시 읽으면 명시 정의가 된다(UE는 맵 읽기마다
    // RecordParamMapDefinedAttributeToNamespaceVar를 부른다 — 7896, 24.40절 2차): 세 번째 모듈의
    // FailIfPreviouslyNotSet 읽기는 받고 첫 모듈 binding 값을 읽는다.
    ScriptEnv env;
    ScriptDoc first(env);
    ModeReadModule(first, "Transient.Foo", "float", "Particles.Mass");
    ScriptDoc second(env);
    ModeReadModule(second, "Transient.Foo", "float", "Particles.Lifetime", true);
    ScriptDoc third(env);
    ModeReadModule(third, "Transient.Foo", "float", "Particles.Age");
    const PlumeCompileVariable bound[] = {ModeVariable(
        env, "Transient.Foo", PlumeTypes::Float, PlumeDefaultMode::Binding, "Engine.DeltaTime")};
    const PlumeCompileVariable fail[] = {ModeVariable(env, "Transient.Foo", PlumeTypes::Float,
                                                      PlumeDefaultMode::FailIfPreviouslyNotSet)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(ModeModuleScript), first, bound);
    scripts.Add(CallScriptId(ModeOtherScript), second, Span<const PlumeCompileVariable>());
    scripts.Add(CallScriptId(ModeThirdScript), third, fail);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate,
                                  {ModeModuleScript, ModeOtherScript, ModeThirdScript});
    const PlumeCompiledScript compiled = ModeCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(ModeRun(compiled, "Particles.Lifetime") == ModeDeltaTime);
    CHECK(ModeRun(compiled, "Particles.Age") == ModeDeltaTime);
}

TEST(PlumeCompiler_DefaultModeCodeReadKeepsHidden) {
    // 코드 노드 읽기는 숨은 기록을 명시 정의로 바꾸지 않는다(UE 코드가 읽는 이름은 기본값 핀이 없어
    // HandleExternalVariableRead가 핀 없이 기록한다 — NiagaraNodeCustomHlsl.cpp 541, 24.41절): A
    // Binding → 코드 노드가 Transient.Foo를 읽음 → C의 FailIfPreviouslyNotSet 읽기는 받지 않는다.
    ScriptEnv env;
    ScriptDoc first(env);
    ModeReadModule(first, "Transient.Foo", "float", "Particles.Mass", true);
    ScriptDoc code(env);
    const ModuleShell shell = MakeModuleShell(code);
    const Guid node = ScriptCodeNode(env, code, "Out = Transient.Foo;", "float", "Map");
    const Guid set = code.MapSet({{"Particles.Lifetime", "float"}});
    code.Connect(shell.map, "Output", node, "Map");
    code.Connect(shell.map, "Output", set, "Source");
    code.Connect(node, "Out", set, "Particles.Lifetime");
    code.Connect(set, "Dest", shell.output, "Source");
    ScriptDoc third(env);
    ModeReadModule(third, "Transient.Foo", "float", "Particles.Age");
    const PlumeCompileVariable bound[] = {ModeVariable(
        env, "Transient.Foo", PlumeTypes::Float, PlumeDefaultMode::Binding, "Engine.DeltaTime")};
    const PlumeCompileVariable fail[] = {ModeVariable(env, "Transient.Foo", PlumeTypes::Float,
                                                      PlumeDefaultMode::FailIfPreviouslyNotSet)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(ModeModuleScript), first, bound);
    scripts.Add(CallScriptId(ModeOtherScript), code, Span<const PlumeCompileVariable>());
    scripts.Add(CallScriptId(ModeThirdScript), third, fail);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate,
                                  {ModeModuleScript, ModeOtherScript, ModeThirdScript});
    const PlumeCompiledScript compiled = ModeCompile(doc, output);
    CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Transient.Foo"));
}

TEST(PlumeCompiler_DefaultModeHiddenByOriginalMode) {
    // 숨은 핀은 표 항목의 원래 모드가 정한다(UE SynchronizeDefaultInputPin): 빈 binding의 Binding
    // 항목은 Value처럼 저장 기본값을 읽지만 그 기록은 숨은 기록이라 뒤 FailIfPreviouslyNotSet이
    // 받지 않는다. 표 항목이 없으면 보이는 기록이다.
    for (const bool hidden : {false, true}) {
        ScriptEnv env;
        ScriptDoc first(env);
        ModeReadModule(first, "Transient.Foo", "float", "Particles.Mass", true);
        ScriptDoc second(env);
        ModeReadModule(second, "Transient.Foo", "float", "Particles.Lifetime");
        const PlumeCompileVariable empty[] = {
            ModeVariable(env, "Transient.Foo", PlumeTypes::Float, PlumeDefaultMode::Binding)};
        const PlumeCompileVariable fail[] = {ModeVariable(
            env, "Transient.Foo", PlumeTypes::Float, PlumeDefaultMode::FailIfPreviouslyNotSet)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(ModeModuleScript), first,
                    hidden ? Span<const PlumeCompileVariable>(empty)
                           : Span<const PlumeCompileVariable>());
        scripts.Add(CallScriptId(ModeOtherScript), second, fail);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid output =
            ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript, ModeOtherScript});
        const PlumeCompiledScript compiled = ModeCompile(doc, output);
        if (hidden) {
            CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature,
                              "Transient.Foo"));
            continue;
        }

        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(ModeRun(compiled, "Particles.Lifetime") == ModeStored);
    }
}

TEST(PlumeCompiler_DefaultModeDepthLinkedCustom) {
    // 깊이 2 함수 자기 표의 별칭 없는 이름은 기본값 핀이 연결된 Custom이어도 PU17까지
    // UnsupportedFeature다(입구가 깊이 1 표로 풀고, 연결 그래프는 컴파일하지 않는다 — 06.12.17
    // PU4f2d1a 리뷰 반영).
    ScriptEnv env;
    ScriptDoc outer(env);
    ModeOuterModule(outer);
    ScriptDoc inner(env);
    {
        const ModuleShell shell = MakeModuleShell(inner);
        const Guid get = inner.MapGet({{"Transient.Speed", "float"}});
        const Guid set = inner.MapSet({{"Particles.Mass", "float"}});
        inner.Connect(inner.Input("User.Linked", "float", PlumeInputUsage::SystemConstant),
                      "Output", get, "Transient.Speed Default");
        inner.Connect(shell.map, "Output", get, "Source");
        inner.Connect(shell.map, "Output", set, "Source");
        inner.Connect(get, "Transient.Speed", set, "Particles.Mass");
        inner.Connect(set, "Dest", shell.output, "Source");
    }

    const PlumeCompileVariable custom[] = {
        ModeVariable(env, "Transient.Speed", PlumeTypes::Float, PlumeDefaultMode::Custom)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(ModeModuleScript), outer, Span<const PlumeCompileVariable>());
    scripts.Add(CallScriptId(ModeInnerScript), inner, custom);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript});
    CHECK(OnlyMessage(ModeCompile(doc, output), PlumeCompileMessageCode::UnsupportedFeature,
                      "Transient.Speed"));
}

TEST(PlumeCompiler_DefaultModeEntryDefaultsOwnTable) {
    // 깊이 2의 별칭 없는 이름을 깊이 1 표로 푸는 입구는 FailIfPreviouslyNotSet을 진단하지 않는다(UE
    // bIgnoreDefaultSetFirst — 안쪽 저장 기본값을 읽는다, 24.40절 리뷰 3).
    ScriptEnv env;
    const PlumeCompileVariable fail[] = {ModeVariable(env, "Transient.Foo", PlumeTypes::Float,
                                                      PlumeDefaultMode::FailIfPreviouslyNotSet)};
    const PlumeCompiledScript entry = ModeDepthCompile(
        env, "Transient.Foo", fail, Span<const PlumeCompileVariable>(), StringView(), 0.0f, true);
    REQUIRE(entry.succeeded);
    CHECK(entry.messages.IsEmpty());
    CHECK(ModeRun(entry, "Particles.Mass") == ModeStored);

    // 숨은 기록인지는 안쪽 MapGet 그래프의 표다: 바깥 표 Binding이 정한 기록도 안쪽 표가 Value면
    // 보이는 기본값 핀 기록이라 뒤 모듈의 FailIfPreviouslyNotSet 읽기가 통과한다(같은 값).
    ScriptDoc outer(env);
    ModeOuterModule(outer);
    ScriptDoc inner(env);
    ModeReadModule(inner, "Transient.Foo", "float", "Particles.Mass");
    ScriptDoc other(env);
    ModeReadModule(other, "Transient.Foo", "float", "Particles.Lifetime");
    const PlumeCompileVariable bound[] = {ModeVariable(
        env, "Transient.Foo", PlumeTypes::Float, PlumeDefaultMode::Binding, "Engine.DeltaTime")};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(ModeModuleScript), outer, bound);
    scripts.Add(CallScriptId(ModeInnerScript), inner, Span<const PlumeCompileVariable>());
    scripts.Add(CallScriptId(ModeOtherScript), other, fail);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid output =
        ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript, ModeOtherScript});
    const PlumeCompiledScript compiled = ModeCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(ModeRun(compiled, "Particles.Mass") == ModeDeltaTime);
    CHECK(ModeRun(compiled, "Particles.Lifetime") == ModeDeltaTime);
}

TEST(PlumeCompiler_DefaultModeFailIfPreviouslyNotSetStatic) {
    // static 읽기는 User.·Module. 이름이면 Value와 같고(UE static 맵 읽기 검사가 건너뜀), 그 밖의
    // 이름(Local.Mode)은 UnsupportedFeature다.
    ScriptEnv env;
    for (const StringView name : {"User.Mode", "Local.Mode"}) {
        ScriptDoc doc(env);
        const PlumeCompileVariable fail[] = {
            ModeVariable(env, name, PlumeTypes::Int, PlumeDefaultMode::FailIfPreviouslyNotSet)};
        doc.variables = fail;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        ModeStaticBody(doc, map, "Output", name, output);
        const PlumeStaticValue statics[] = {{env.Intern(name), ModeStaticCase}};
        const PlumeCompiledScript compiled =
            ModeCompile(doc, output, PlumeScriptRole::ParticleUpdate, statics);
        if (name == "Local.Mode") {
            CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature, name));
            continue;
        }

        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(ModeRun(compiled, "Particles.Age") ==
              ModeCaseBase + static_cast<float>(ModeStaticCase));
    }

    // static Module. 모듈 입력(즉시 상수 이름 Mod.Mode)도 Value와 같다.
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    ModeStaticBody(callee, shell.map, "Output", "Module.Mode", shell.output);
    const PlumeCompileVariable fail[] = {ModeVariable(env, "Module.Mode", PlumeTypes::Int,
                                                      PlumeDefaultMode::FailIfPreviouslyNotSet)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(ModeModuleScript), callee, fail);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript});
    const PlumeStaticValue statics[] = {{env.Intern("Mod.Mode"), ModeStaticCase}};
    const PlumeCompiledScript compiled =
        ModeCompile(doc, output, PlumeScriptRole::ParticleUpdate, statics);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
}

TEST(PlumeCompiler_DefaultModeStaticAttribute) {
    // static 속성 이름 읽기는 static 값이다(UE bIsStaticConstant가 갱신 단계 기본값 무시보다 먼저
    // — 06.12.20 PUD116, Solve 노출 선택자 Particles.RotationalVelocityEnabled). 데이터셋 속성·
    // 미룬 원소·생성 첫 접촉이 되지 않는다.
    ScriptEnv env;
    for (const PlumeScriptRole role :
         {PlumeScriptRole::ParticleUpdate, PlumeScriptRole::ParticleSpawn}) {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = role == PlumeScriptRole::ParticleUpdate;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(role);
        ModeStaticBody(doc, map, "Output", "Particles.Mode", output);
        const PlumeStaticValue statics[] = {{env.Intern("Particles.Mode"), ModeStaticCase}};
        const PlumeCompiledScript compiled = ModeCompile(doc, output, role, statics);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.attributesMissing.IsEmpty());
        for (const Name read : compiled.attributesRead) {
            CHECK(read != env.Intern("Particles.Mode"));
        }

        CHECK(ModeRun(compiled, "Particles.Age") ==
              ModeCaseBase + static_cast<float>(ModeStaticCase));
    }
}

TEST(PlumeCompiler_DefaultModeUpdateAttribute) {
    // 입자 갱신 단계 속성 이름 변수(Particles.Age)는 모드를 보지 않고 데이터셋 입력이다(06.12.20절
    // PUD116 규칙 1 — Binding·연결 없는 Custom). FailIfPreviouslyNotSet은 앞선 쓰기(생성 사슬
    // 쓰기 이름·이 단계 사슬 쓰기)가 있어야 하고, 없으면 UnsupportedFeature다(규칙 7 — subject =
    // 변수 이름, 합성 밖은 목록이 비어 있다).
    ScriptEnv env;
    const auto compile = [&](PlumeDefaultMode mode, bool writeFirst,
                             Span<const Name> spawnWritten) noexcept {
        ScriptDoc callee(env);
        if (writeFirst) {
            const ModuleShell shell = MakeModuleShell(callee);
            const Guid setAge = callee.MapSet({{"Particles.Age", "float"}});
            callee.SetValue(setAge, "Particles.Age", FloatBytes({ModeModuleAge}));
            const Guid get = callee.MapGet({{"Particles.Age", "float"}});
            const Guid setMass = callee.MapSet({{"Particles.Mass", "float"}});
            callee.Connect(shell.map, "Output", setAge, "Source");
            callee.Connect(setAge, "Dest", get, "Source");
            callee.Connect(setAge, "Dest", setMass, "Source");
            callee.Connect(get, "Particles.Age", setMass, "Particles.Mass");
            callee.Connect(setMass, "Dest", shell.output, "Source");
        } else {
            ModeReadModule(callee, "Particles.Age", "float", "Particles.Mass");
        }

        const PlumeCompileVariable attribute[] = {
            ModeVariable(env, "Particles.Age", PlumeTypes::Float, mode,
                         mode == PlumeDefaultMode::Binding ? "Engine.DeltaTime" : "")};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(ModeModuleScript), callee, attribute);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        doc.spawnWrittenAttributes = spawnWritten;
        const Guid output = ModeStage(doc, PlumeScriptRole::ParticleUpdate, {ModeModuleScript});
        return ModeCompile(doc, output);
    };

    for (const PlumeDefaultMode mode : {PlumeDefaultMode::Binding, PlumeDefaultMode::Custom}) {
        const PlumeCompiledScript compiled = compile(mode, false, {});
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(ModeUniform(compiled, "Engine.DeltaTime") == nullptr);
        CHECK(FindParameter(compiled, "Engine.DeltaTime") == nullptr);
        CHECK(ModeRun(compiled, "Particles.Mass", ModeFrontAge) == ModeFrontAge);
    }

    CHECK(OnlyMessage(compile(PlumeDefaultMode::FailIfPreviouslyNotSet, false, {}),
                      PlumeCompileMessageCode::UnsupportedFeature, "Particles.Age"));
    const Name other[] = {env.Intern("Particles.Lifetime")};
    CHECK(OnlyMessage(compile(PlumeDefaultMode::FailIfPreviouslyNotSet, false, other),
                      PlumeCompileMessageCode::UnsupportedFeature, "Particles.Age"));
    const Name spawned[] = {env.Intern("Particles.Age")};
    const PlumeCompiledScript afterSpawn =
        compile(PlumeDefaultMode::FailIfPreviouslyNotSet, false, spawned);
    REQUIRE(afterSpawn.succeeded);
    CHECK(afterSpawn.messages.IsEmpty());
    CHECK(ModeRun(afterSpawn, "Particles.Mass", ModeFrontAge) == ModeFrontAge);
    const PlumeCompiledScript afterWrite =
        compile(PlumeDefaultMode::FailIfPreviouslyNotSet, true, {});
    REQUIRE(afterWrite.succeeded);
    CHECK(afterWrite.messages.IsEmpty());
    CHECK(ModeRun(afterWrite, "Particles.Mass", ModeFrontAge) == ModeModuleAge);
}

TEST(PlumeCompiler_CompilerVersionFollowsDefaultModes) {
    // 맵 읽기가 기본값 모드를 따르고 키에 변수 목록이 들어가 컴파일러 판을 올렸다.
    CHECK(PlumeCompilerVersion >= ModeCompilerVersion);
}

} // namespace rocks::plume_compiler_test
