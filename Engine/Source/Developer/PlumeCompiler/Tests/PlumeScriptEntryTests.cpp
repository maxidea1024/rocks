#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeCompileVariable.h>
#include <PlumeCompiler/PlumeCompilerVersion.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeStaticSwitchNodeProperties.h>
#include <TestSupport/Test.h>

// PU4f2d1b 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.17-InitializeParticle.ko.md
// 규칙 5·PUD108): 호출 입구 평가 차례(몸체 seed 난수보다 먼저인 기본값 그래프 난수, 고르지 않은
// static 경우), 거르기(먼저 쓰고 읽는 변수), 첫 접촉 핀(코드가 먼저 읽은 흔한 입자 속성·알려지지
// 않은 이름, 깊이 2 호출 안 저장 값), 생성 단계 속성 Binding(죽은 코드여도 데이터셋 값·앞 쓰기),
// 막는 속성 모드, 컴파일러 판.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize EntryRows = 2;
constexpr uint64 EntryModuleScript = 1;
constexpr uint64 EntryInnerScript = 2;
// PU4f2d1b가 올린 컴파일러 판이다(호출 입구 평가·PUD108, 구현 리뷰 반영의 걷기 — 10).
constexpr uint32 EntryCompilerVersion = 10;
constexpr float EntryRandomMax = 1.0f;
constexpr int32 EntrySeeds[] = {7, 11, 13};
constexpr StringView EntrySeedPins[] = {"Seed 1", "Seed 2", "Seed 3"};
// SeededRand 숫자 핀 타입을 정하는 외부 상수 입력이다(연결 없는 숫자 핀은 타입을 풀지 못한다).
constexpr StringView EntryMaxName = "User.Max";
constexpr StringView EntrySeedNames[] = {"User.SeedA", "User.SeedB", "User.SeedC"};
constexpr float EntryStored = 8.0f;
constexpr float EntryInnerStored = 7.0f;
constexpr float EntryOther = 2.5f;
constexpr float EntryUnknownStored = 3.0f;
// Particles.Lifetime 속성 기본값이다(PlumeAttributeDefaults).
constexpr float EntryLifetimeDefault = 5.0f;
constexpr float EntryBound = 4.5f;
constexpr float EntryLinked = 6.5f;
constexpr float EntryOtherLinked = 1.25f;
constexpr int32 EntryPickedCase = 1;
constexpr int32 EntrySwitchCases = 2;
constexpr StringView EntrySwitchPins[] = {"Value if 0", "Value if 1"};
constexpr StringView EntryLinkedName = "User.Linked";
constexpr StringView EntryOtherLinkedName = "User.Other";
constexpr StringView EntryEmitter = "Fountain";
// 생성 단계 속성 Binding이 읽는 uniform이다.
constexpr StringView EntryBoundUniform = "User.Bound";
constexpr StringView EntryPickName = "Constants.Fountain.Mod.Pick";

PlumeCompileVariable EntryVariable(ScriptEnv& env, StringView name, PlumeDefaultMode mode,
                                   StringView binding = StringView(),
                                   PlumeTypeId type = PlumeTypes::Float) noexcept {
    return PlumeCompileVariable{env.Intern(name), type, mode,
                                binding.IsEmpty() ? Name() : env.Intern(binding)};
}

const PlumeCompiledUniform* EntryUniform(const PlumeCompiledScript& compiled,
                                         StringView name) noexcept {
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View() == name) {
            return &uniform;
        }
    }

    return nullptr;
}

// seed가 고정된 SeededRand Float(Max·seed는 User. 입력 — EntryRun이 EntryRandomMax·EntrySeeds로
// 채운다) 연산이다.
Guid EntryRandom(ScriptDoc& doc) noexcept {
    const Guid op = doc.Op("Numeric::SeededRand Float");
    doc.Connect(doc.Input(EntryMaxName, "float", PlumeInputUsage::SystemConstant), "Output", op,
                "Max");
    for (usize index = 0; index < 3; ++index) {
        doc.Connect(doc.Input(EntrySeedNames[index], "int", PlumeInputUsage::SystemConstant),
                    "Output", op, EntrySeedPins[index]);
    }

    return op;
}

// 맵 → (frontName이 있으면 그 속성에 EntryOther를 쓰는 MapSet) → Mod(EntryModuleScript) → 출력
// 단계를 role·statics로 컴파일한다.
PlumeCompiledScript EntryCompile(ScriptEnv& env, ScriptLibrary& scripts, PlumeScriptRole role,
                                 StringView frontName = StringView(),
                                 Span<const PlumeStaticValue> statics = {}) noexcept {
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitterName = EntryEmitter;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    Guid head = map;
    StringView headPin = "Output";
    if (!frontName.IsEmpty()) {
        const Guid front = doc.MapSet({{frontName, "float"}});
        doc.SetValue(front, frontName, FloatBytes({EntryOther}));
        doc.Connect(map, "Output", front, "Source");
        head = front;
        headPin = "Dest";
    }

    const Guid call = ModuleCall(doc, "Mod", CallScriptId(EntryModuleScript));
    const Guid output = doc.Output(role);
    doc.Connect(head, headPin, call, "Source");
    doc.Connect(call, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Age"), PlumeTypes::Float},
        {env.Intern("Particles.Mass"), PlumeTypes::Float},
        {env.Intern("Particles.Lifetime"), PlumeTypes::Float},
        {env.Intern("Particles.Foo"), PlumeTypes::Float}};
    return doc.Compile(output, role, attributes, statics);
}

// 알려진 uniform(User.Linked·User.Other·User.Bound·난수 입력)을 채우고 실행한 out 출력 행 0이다.
float EntryRun(const PlumeCompiledScript& compiled, StringView out) noexcept {
    ScriptRun run(compiled, EntryRows);
    if (EntryUniform(compiled, EntryLinkedName) != nullptr) {
        run.SetUniform(EntryLinkedName, 0, FloatBits(EntryLinked));
    }

    if (EntryUniform(compiled, EntryOtherLinkedName) != nullptr) {
        run.SetUniform(EntryOtherLinkedName, 0, FloatBits(EntryOtherLinked));
    }

    if (EntryUniform(compiled, EntryBoundUniform) != nullptr) {
        run.SetUniform(EntryBoundUniform, 0, FloatBits(EntryBound));
    }

    if (EntryUniform(compiled, EntryMaxName) != nullptr) {
        run.SetUniform(EntryMaxName, 0, FloatBits(EntryRandomMax));
        for (usize index = 0; index < 3; ++index) {
            run.SetUniform(EntrySeedNames[index], 0, static_cast<uint32>(EntrySeeds[index]));
        }
    }

    run.Execute();
    return run.OutFloat(out, 0, 0);
}

bool EntryReads(const PlumeCompiledScript& compiled, Name name) noexcept {
    for (const Name read : compiled.attributesRead) {
        if (read == name) {
            return true;
        }
    }

    return false;
}

// 정수 StaticSwitch(경우 둘, Selector 핀)다.
Guid EntrySwitch(ScriptDoc& doc) noexcept {
    PlumeStaticSwitchNodeProperties properties(doc.env.allocator);
    properties.switchType = PlumeStaticSwitchType::Integer;
    properties.caseCount = EntrySwitchCases;
    properties.exposeAsPin = true;
    doc.env.Pins(properties.outputs, {{"Value", "float"}});
    return doc.Add(PlumeNodeKind::StaticSwitch, properties);
}

// 모듈 몸통: read{name}을 읽어 Local.Z에만 옮긴다(죽은 코드 — 생성 단계 속성 값은 남는다).
void EntryDeadReadModule(ScriptDoc& callee, StringView name, StringView type) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid get = callee.MapGet({{name, type}});
    const Guid set = callee.MapSet({{"Local.Z", type}});
    callee.Connect(shell.map, "Output", get, "Source");
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(get, name, set, "Local.Z");
    callee.Connect(set, "Dest", shell.output, "Source");
}

} // namespace

TEST(PlumeCompiler_EntrySeedOrder) {
    // 몸체가 seed 난수를 먼저 부르고 Custom 입력(기본값 그래프가 같은 seed 난수)을 뒤에 읽어도,
    // 호출 입구가 기본값을 먼저 정해 기본값 그래프 난수가 호출 번호 1이다(몸체 난수 없는 모듈의 그
    // 값과 같다). 몸체 난수는 호출 번호 2라 값이 다르다.
    ScriptEnv env;
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, "Module.X", PlumeDefaultMode::Custom)};
    const auto compile = [&env, &custom](bool body) noexcept {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        Guid head = shell.map;
        StringView headPin = "Output";
        if (body) {
            const Guid early = callee.MapSet({{"Particles.Mass", "float"}});
            callee.Connect(shell.map, "Output", early, "Source");
            callee.Connect(EntryRandom(callee), "Result", early, "Particles.Mass");
            head = early;
            headPin = "Dest";
        }

        const Guid get = callee.MapGet({{"Module.X", "float"}});
        const Guid set = callee.MapSet({{"Particles.Age", "float"}});
        callee.Connect(EntryRandom(callee), "Result", get, "Module.X Default");
        callee.Connect(head, headPin, get, "Source");
        callee.Connect(head, headPin, set, "Source");
        callee.Connect(get, "Module.X", set, "Particles.Age");
        callee.Connect(set, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(EntryModuleScript), callee, custom);
        return EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    };

    const PlumeCompiledScript alone = compile(false);
    const PlumeCompiledScript both = compile(true);
    REQUIRE(alone.succeeded);
    REQUIRE(both.succeeded);
    CHECK(both.messages.IsEmpty());
    const float first = EntryRun(alone, "Particles.Age");
    CHECK(EntryRun(both, "Particles.Age") == first);
    CHECK(EntryRun(both, "Particles.Mass") != first);
}

TEST(PlumeCompiler_EntrySkipsUnchosenCase) {
    // 고르지 않은 static switch 경우 안의 읽기는 입구에서 평가하지 않는다(그 연결 그래프의
    // User.Linked uniform이 없다). 고른 경우의 Custom 연결은 평가된다.
    ScriptEnv env;
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid pick = callee.MapGet({{"Module.Pick", "int", true}});
    const Guid getA = callee.MapGet({{"Module.A", "float"}});
    const Guid getB = callee.MapGet({{"Module.B", "float"}});
    const Guid choose = EntrySwitch(callee);
    const Guid set = callee.MapSet({{"Particles.Age", "float"}});
    callee.Connect(callee.Input(EntryLinkedName, "float", PlumeInputUsage::SystemConstant),
                   "Output", getA, "Module.A Default");
    callee.Connect(callee.Input(EntryOtherLinkedName, "float", PlumeInputUsage::SystemConstant),
                   "Output", getB, "Module.B Default");
    callee.Connect(shell.map, "Output", pick, "Source");
    callee.Connect(shell.map, "Output", getA, "Source");
    callee.Connect(shell.map, "Output", getB, "Source");
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(pick, "Module.Pick", choose, "Selector");
    callee.Connect(getA, "Module.A", choose, EntrySwitchPins[0]);
    callee.Connect(getB, "Module.B", choose, EntrySwitchPins[1]);
    callee.Connect(choose, "Value", set, "Particles.Age");
    callee.Connect(set, "Dest", shell.output, "Source");
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, "Module.A", PlumeDefaultMode::Custom),
        EntryVariable(env, "Module.B", PlumeDefaultMode::Custom)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, custom);
    // 이미터 이름이 있는 입자 단계의 static 이름은 Constants.<이미터>.<별칭 이름>이다(6.12.11절).
    const PlumeStaticValue statics[] = {{env.Intern(EntryPickName), EntryPickedCase}};
    const PlumeCompiledScript compiled =
        EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate, StringView(), statics);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryUniform(compiled, EntryLinkedName) == nullptr);
    CHECK(EntryUniform(compiled, EntryOtherLinkedName) != nullptr);
    CHECK(EntryRun(compiled, "Particles.Age") == EntryOtherLinked);
}

TEST(PlumeCompiler_EntrySkipsWrittenFirst) {
    // 피호출이 먼저 쓰고 읽는 변수(Local.Module.X 쓰기 뒤 Custom 연결 읽기)는 입구에서 평가하지
    // 않는다: 연결 그래프(User.Linked)를 컴파일하지 않고 값은 쓴 값이다.
    ScriptEnv env;
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid write = callee.MapSet({{"Local.Module.X", "float"}});
    callee.SetValue(write, "Local.Module.X", FloatBytes({EntryOther}));
    const Guid get = callee.MapGet({{"Local.Module.X", "float"}});
    const Guid set = callee.MapSet({{"Particles.Age", "float"}});
    callee.Connect(callee.Input(EntryLinkedName, "float", PlumeInputUsage::SystemConstant),
                   "Output", get, "Local.Module.X Default");
    callee.Connect(shell.map, "Output", write, "Source");
    callee.Connect(write, "Dest", get, "Source");
    callee.Connect(write, "Dest", set, "Source");
    callee.Connect(get, "Local.Module.X", set, "Particles.Age");
    callee.Connect(set, "Dest", shell.output, "Source");
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, "Local.Module.X", PlumeDefaultMode::Custom)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, custom);
    const PlumeCompiledScript compiled =
        EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryUniform(compiled, EntryLinkedName) == nullptr);
    CHECK(EntryRun(compiled, "Particles.Age") == EntryOther);
}

TEST(PlumeCompiler_EntryCodeFirstNames) {
    // 생성 단계에서 코드 노드가 먼저 읽은 흔한 입자 속성(Particles.Lifetime)은 히스토리에 핀 없이
    // 등록되어 뒤 MapGet의 저장 기본값이 아니라 속성 기본값이다(두 읽기 모두). 코드가 먼저 읽은
    // 알려지지 않은 이름(Local.Module.Y)은 등록되지 않아 뒤 MapGet 저장 기본값이다.
    ScriptEnv env;
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid code =
        ScriptCodeNode(env, callee, "Out = Particles.Lifetime + Local.Module.Y;", "float", "Map");
    const Guid setMass = callee.MapSet({{"Particles.Mass", "float"}});
    const Guid get = callee.MapGet({{"Particles.Lifetime", "float"}, {"Local.Module.Y", "float"}});
    callee.SetValue(get, "Particles.Lifetime Default", FloatBytes({EntryStored}));
    callee.SetValue(get, "Local.Module.Y Default", FloatBytes({EntryUnknownStored}));
    const Guid setAge = callee.MapSet({{"Particles.Age", "float"}, {"Particles.Foo", "float"}});
    callee.Connect(shell.map, "Output", code, "Map");
    callee.Connect(shell.map, "Output", setMass, "Source");
    callee.Connect(code, "Out", setMass, "Particles.Mass");
    callee.Connect(setMass, "Dest", get, "Source");
    callee.Connect(setMass, "Dest", setAge, "Source");
    callee.Connect(get, "Particles.Lifetime", setAge, "Particles.Age");
    callee.Connect(get, "Local.Module.Y", setAge, "Particles.Foo");
    callee.Connect(setAge, "Dest", shell.output, "Source");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, Span<const PlumeCompileVariable>());
    const PlumeCompiledScript compiled = EntryCompile(env, scripts, PlumeScriptRole::ParticleSpawn);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryRun(compiled, "Particles.Age") == EntryLifetimeDefault);
    CHECK(EntryRun(compiled, "Particles.Foo") == EntryUnknownStored);
    CHECK(EntryRun(compiled, "Particles.Mass") == EntryLifetimeDefault + EntryUnknownStored);
}

TEST(PlumeCompiler_EntryDepthTwoStored) {
    // 깊이 1 입구의 별칭 없는 이름(Local.X)이 깊이 2 호출 안 MapGet 핀(저장 값
    // EntryInnerStored)으로 처음 등록되면 그 저장 값이 안쪽·바깥 뒤 읽기(저장 값 EntryStored)
    // 모두의 값이다.
    ScriptEnv env;
    ScriptDoc outer(env);
    {
        const ModuleShell shell = MakeModuleShell(outer);
        const Guid call = ModuleCall(outer, "Inner", CallScriptId(EntryInnerScript));
        const Guid get = outer.MapGet({{"Local.X", "float"}});
        outer.SetValue(get, "Local.X Default", FloatBytes({EntryStored}));
        const Guid set = outer.MapSet({{"Particles.Age", "float"}});
        outer.Connect(shell.map, "Output", call, "Source");
        outer.Connect(call, "Dest", get, "Source");
        outer.Connect(call, "Dest", set, "Source");
        outer.Connect(get, "Local.X", set, "Particles.Age");
        outer.Connect(set, "Dest", shell.output, "Source");
    }

    ScriptDoc inner(env);
    {
        const ModuleShell shell = MakeModuleShell(inner);
        const Guid get = inner.MapGet({{"Local.X", "float"}});
        inner.SetValue(get, "Local.X Default", FloatBytes({EntryInnerStored}));
        const Guid set = inner.MapSet({{"Particles.Mass", "float"}});
        inner.Connect(shell.map, "Output", get, "Source");
        inner.Connect(shell.map, "Output", set, "Source");
        inner.Connect(get, "Local.X", set, "Particles.Mass");
        inner.Connect(set, "Dest", shell.output, "Source");
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), outer, Span<const PlumeCompileVariable>());
    scripts.Add(CallScriptId(EntryInnerScript), inner, Span<const PlumeCompileVariable>());
    const PlumeCompiledScript compiled =
        EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryRun(compiled, "Particles.Mass") == EntryInnerStored);
    CHECK(EntryRun(compiled, "Particles.Age") == EntryInnerStored);
}

TEST(PlumeCompiler_EntrySpawnAttributeBinding) {
    // 생성 단계 속성 Particles.Foo의 Binding(User.Bound)은 그 uniform 값이다(PUD108). 읽은 값을
    // Local.에만 옮겨도(죽은 코드) 읽은 속성이고 데이터셋 값이 남는다. 앞 모듈(단계 앞 쓰기)이 쓰면
    // 그 값이다.
    ScriptEnv env;
    ScriptDoc callee(env);
    EntryDeadReadModule(callee, "Particles.Foo", "float");
    const PlumeCompileVariable bound[] = {
        EntryVariable(env, "Particles.Foo", PlumeDefaultMode::Binding, EntryBoundUniform)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, bound);
    for (const bool front : {false, true}) {
        const PlumeCompiledScript compiled =
            EntryCompile(env, scripts, PlumeScriptRole::ParticleSpawn,
                         front ? StringView("Particles.Foo") : StringView());
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK((EntryUniform(compiled, EntryBoundUniform) != nullptr) == !front);
        CHECK(EntryReads(compiled, env.Intern("Particles.Foo")) == !front);
        CHECK(EntryRun(compiled, "Particles.Foo") == (front ? EntryOther : EntryBound));
    }
}

TEST(PlumeCompiler_EntryAttributeModesBlocked) {
    // 갱신 단계 속성의 Binding, 생성 단계 엔진 배정 id(Particles.UniqueID)의 Binding은
    // UnsupportedFeature다(PUD108 — 그 값 길이 기본값보다 먼저다).
    ScriptEnv env;
    {
        ScriptDoc callee(env);
        EntryDeadReadModule(callee, "Particles.Mass", "float");
        const PlumeCompileVariable bound[] = {
            EntryVariable(env, "Particles.Mass", PlumeDefaultMode::Binding, EntryBoundUniform)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(EntryModuleScript), callee, bound);
        CHECK(OnlyMessage(EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate),
                          PlumeCompileMessageCode::UnsupportedFeature, "Particles.Mass"));
    }

    {
        ScriptDoc callee(env);
        EntryDeadReadModule(callee, "Particles.UniqueID", "int");
        const PlumeCompileVariable bound[] = {EntryVariable(env, "Particles.UniqueID",
                                                            PlumeDefaultMode::Binding,
                                                            EntryBoundUniform, PlumeTypes::Int)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(EntryModuleScript), callee, bound);
        CHECK(OnlyMessage(EntryCompile(env, scripts, PlumeScriptRole::ParticleSpawn),
                          PlumeCompileMessageCode::UnsupportedFeature, "Particles.UniqueID"));
    }
}

TEST(PlumeCompiler_EntryCodeUnlinkedMapSkipsInputs) {
    // 맵 핀이 연결되지 않은 코드 노드는 값 입력도 히스토리에 걷지 않는다(UE 코드 노드는 함수 호출
    // 히스토리를 물려받아 맵 핀이 비면 입력 방문 전에 돌아간다). 그래서 그 입력의 MapGet(저장 값
    // EntryUnknownStored)이 아니라 뒤 MapGet(저장 값 EntryStored)이 첫 접촉이고, 입구 값이 두
    // 읽기 모두의 값이다.
    ScriptEnv env;
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    PlumeCustomCodeNodeProperties properties(env.allocator);
    Need(properties.code.TryAssign("Out = In;").IsOk(), "code text failed");
    env.Pins(properties.inputs, {{"Map", "parameterMap"}, {"In", "float"}});
    env.Pins(properties.outputs, {{"Out", "float"}});
    const Guid code = callee.Add(PlumeNodeKind::CustomCode, properties);
    const Guid early = callee.MapGet({{"Local.Module.Y", "float"}});
    callee.SetValue(early, "Local.Module.Y Default", FloatBytes({EntryUnknownStored}));
    const Guid setMass = callee.MapSet({{"Particles.Mass", "float"}});
    const Guid late = callee.MapGet({{"Local.Module.Y", "float"}});
    callee.SetValue(late, "Local.Module.Y Default", FloatBytes({EntryStored}));
    const Guid setAge = callee.MapSet({{"Particles.Age", "float"}});
    callee.Connect(shell.map, "Output", early, "Source");
    callee.Connect(early, "Local.Module.Y", code, "In");
    callee.Connect(shell.map, "Output", setMass, "Source");
    callee.Connect(code, "Out", setMass, "Particles.Mass");
    callee.Connect(setMass, "Dest", late, "Source");
    callee.Connect(setMass, "Dest", setAge, "Source");
    callee.Connect(late, "Local.Module.Y", setAge, "Particles.Age");
    callee.Connect(setAge, "Dest", shell.output, "Source");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, Span<const PlumeCompileVariable>());
    const PlumeCompiledScript compiled =
        EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryRun(compiled, "Particles.Age") == EntryStored);
    CHECK(EntryRun(compiled, "Particles.Mass") == EntryStored);
}

TEST(PlumeCompiler_EntryDisabledCallWalksInputs) {
    // 비활성 호출도 히스토리는 값 입력을 먼저 걷고 맵을 우회한다(UE 함수 호출 히스토리 — 입력 방문
    // 뒤 RouteParameterMapAroundMe). 그래서 그 입력의 MapGet(저장 값 EntryUnknownStored)이 첫
    // 접촉이다. 비활성 호출은 낮추지 않지만, 뒤 MapGet(저장 값 EntryStored)도 입구가 정한 그
    // 값을 읽는다.
    ScriptEnv env;
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid early = callee.MapGet({{"Local.Module.Y", "float"}});
    callee.SetValue(early, "Local.Module.Y Default", FloatBytes({EntryUnknownStored}));
    const Guid off =
        ModuleCall(callee, "Off", CallScriptId(EntryInnerScript), {{"Value", "float"}});
    callee.Disable(off);
    const Guid late = callee.MapGet({{"Local.Module.Y", "float"}});
    callee.SetValue(late, "Local.Module.Y Default", FloatBytes({EntryStored}));
    const Guid setAge = callee.MapSet({{"Particles.Age", "float"}});
    callee.Connect(shell.map, "Output", early, "Source");
    callee.Connect(shell.map, "Output", off, "Source");
    callee.Connect(early, "Local.Module.Y", off, "Value");
    callee.Connect(off, "Dest", late, "Source");
    callee.Connect(off, "Dest", setAge, "Source");
    callee.Connect(late, "Local.Module.Y", setAge, "Particles.Age");
    callee.Connect(setAge, "Dest", shell.output, "Source");
    ScriptDoc inner(env);
    {
        const ModuleShell innerShell = MakeModuleShell(inner);
        inner.Connect(innerShell.map, "Output", innerShell.output, "Source");
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, Span<const PlumeCompileVariable>());
    scripts.Add(CallScriptId(EntryInnerScript), inner, Span<const PlumeCompileVariable>());
    const PlumeCompiledScript compiled =
        EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryRun(compiled, "Particles.Age") == EntryUnknownStored);
}

TEST(PlumeCompiler_CompilerVersionFollowsEntry) {
    // 호출 입구 평가로 결과가 바뀌므로 컴파일러 판을 올렸다.
    CHECK(PlumeCompilerVersion >= EntryCompilerVersion);
}

} // namespace rocks::plume_compiler_test
