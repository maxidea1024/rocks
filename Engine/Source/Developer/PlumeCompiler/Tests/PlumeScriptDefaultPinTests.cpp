#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeCompileVariable.h>
#include <PlumeCompiler/PlumeCompilerVersion.h>
#include <TestSupport/Test.h>

// PU4f2d1a 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.17-InitializeParticle.ko.md
// PUD107 규칙 1–4·6·7): Custom 연결 없음(Value와 같음·즉시 상수), Custom 연결(기본값 그래프 값·즉시
// 상수 아님·override면 그래프 없음·두 읽기 같은 값), Begin Defaults(단계 틀은 MapGet 자리 맵, 호출
// 틀은 입구 맵), InvalidDefaultPinMapSource, DefaultPinLinkNotCustom(모드는 MapGet 그래프 표),
// DefaultPinLinkIgnored(이름마다 한 번), 속성(갱신은 데이터셋·생성은 d1b까지 막음), 컴파일러 판.
// 24.44 리뷰 반영: 항목 없음·FailIfPreviouslyNotSet 연결 컴파일(속성 이름은 Custom만), 같은 이름
// 기록을 덮는 연결 값, 중첩·출력 둘, Begin Defaults 공유, static, 알림 없는 Unused, 쓰이는 연결만
// 뿌리 검사, 시스템 단계 인스턴스 이름.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize PinRows = 2;
constexpr float PinLinked = 6.5f;
constexpr float PinStored = 3.0f;
constexpr float PinWritten = 7.0f;
constexpr float PinFront = 5.0f;
constexpr float PinModuleWrite = 11.0f;
constexpr float PinAgeIn = 2.0f;
constexpr uint64 PinModuleScript = 1;
// PU4f2d1a가 올린 컴파일러 판이다(연결된 기본값 핀을 컴파일한다).
constexpr uint32 PinCompilerVersion = 8;
constexpr StringView PinLinkedName = "User.Linked";
// 즉시 상수 이름 마디다(Constants.<이미터>.).
constexpr StringView PinEmitter = "Fountain";
constexpr usize PinComponentBytes = 4;
// static 연결 기본값 그래프의 안쪽 저장 값이다.
constexpr int32 PinStaticValue = 2;

PlumeCompileVariable PinVariable(ScriptEnv& env, StringView name, PlumeDefaultMode mode,
                                 StringView binding = StringView()) noexcept {
    return PlumeCompileVariable{env.Intern(name), PlumeTypes::Float, mode,
                                binding.IsEmpty() ? Name() : env.Intern(binding)};
}

const PlumeCompiledUniform* PinUniform(const PlumeCompiledScript& compiled,
                                       StringView name) noexcept {
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View() == name) {
            return &uniform;
        }
    }

    return nullptr;
}

bool PinHasConstants(const PlumeCompiledScript& compiled) noexcept {
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View().StartsWith("Constants.", StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

PlumeCompiledScript PinCompile(ScriptDoc& doc, Guid output,
                               PlumeScriptRole role = PlumeScriptRole::ParticleUpdate) noexcept {
    const PlumeScriptAttribute attributes[] = {
        {doc.env.Intern("Particles.Age"), PlumeTypes::Float},
        {doc.env.Intern("Particles.Mass"), PlumeTypes::Float}};
    return doc.Compile(output, role, attributes);
}

// User.Linked(있으면 PinLinked)·즉시 상수(컴파일 기본값)·Particles.Age(PinAgeIn)를 채우고 실행한
// out 출력 행 0이다.
float PinRun(const PlumeCompiledScript& compiled, StringView out) noexcept {
    ScriptRun run(compiled, PinRows);
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (!uniform.name.View().StartsWith("Constants.", StringComparison::CaseSensitive)) {
            continue;
        }

        const usize components = uniform.defaultValue.Size() / PinComponentBytes;
        for (usize component = 0; component < components; ++component) {
            uint32 bits = 0;
            for (usize byte = 0; byte < PinComponentBytes; ++byte) {
                bits |=
                    static_cast<uint32>(uniform.defaultValue[component * PinComponentBytes + byte])
                    << (byte * 8);
            }

            run.SetUniform(uniform.name.View(), static_cast<uint32>(component), bits);
        }
    }

    if (PinUniform(compiled, PinLinkedName) != nullptr) {
        run.SetUniform(PinLinkedName, 0, FloatBits(PinLinked));
    }

    for (usize row = 0; row < PinRows; ++row) {
        run.SetFloat("Particles.Age", 0, row, PinAgeIn);
    }

    run.Execute();
    return run.OutFloat(out, 0, 0);
}

// User.Linked float(외부 상수 Input) 노드다.
Guid PinLinkedInput(ScriptDoc& doc) noexcept {
    return doc.Input(PinLinkedName, "float", PlumeInputUsage::SystemConstant);
}

Guid PinBeginDefaults(ScriptDoc& doc) noexcept {
    return doc.Input("Begin Defaults", "parameterMap", PlumeInputUsage::TranslatorConstant);
}

// 단계 그래프다: map → (front가 있으면 front 이름에 PinWritten을 쓰는 MapSet) → get{name} →
// set{Particles.Age ← name} → 출력. get 노드는 get에 둔다.
struct PinStage {
    Guid map;
    Guid head;
    StringView headPin;
    Guid get;
    Guid set;
    Guid output;
};

PinStage PinStageRead(ScriptDoc& doc, StringView name, StringView front = StringView(),
                      float frontValue = PinWritten) noexcept {
    PinStage stage;
    stage.map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    stage.head = stage.map;
    stage.headPin = "Output";
    if (!front.IsEmpty()) {
        const Guid write = doc.MapSet({{front, "float"}});
        doc.SetValue(write, front, FloatBytes({frontValue}));
        doc.Connect(stage.map, "Output", write, "Source");
        stage.head = write;
        stage.headPin = "Dest";
    }

    stage.get = doc.MapGet({{name, "float"}});
    stage.set = doc.MapSet({{"Particles.Age", "float"}});
    stage.output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(stage.head, stage.headPin, stage.get, "Source");
    doc.Connect(stage.head, stage.headPin, stage.set, "Source");
    doc.Connect(stage.get, name, stage.set, "Particles.Age");
    doc.Connect(stage.set, "Dest", stage.output, "Source");
    return stage;
}

// 둘째 읽기를 끼운다: stage.set → mass{Particles.Mass ← again{name}} → 출력(출력 Source 연결을
// mass로 옮긴다 — 입력 핀 연결은 하나다). again은 stage.map에서 읽는다. again 노드 id다.
Guid PinStageSecondRead(ScriptDoc& doc, const PinStage& stage, StringView name) noexcept {
    const Guid again = doc.MapGet({{name, "float"}});
    const Guid mass = doc.MapSet({{"Particles.Mass", "float"}});
    doc.Connect(stage.map, "Output", again, "Source");
    doc.Connect(stage.set, "Dest", mass, "Source");
    doc.Connect(again, name, mass, "Particles.Mass");
    for (nodegraph::GraphEdge& edge : doc.Main().edges) {
        if (edge.toNode == stage.output) {
            edge.fromNode = mass;
        }
    }

    return again;
}

// 모듈: shell.map → set{Local.Y ← PinModuleWrite} → get{Module.X} → set{Particles.Age ← Module.X}
// → 출력. Module.X 기본값 핀은 Begin Defaults → get{Local.Y(저장 기본값 PinStored)}의 Local.Y다.
void PinBeginModule(ScriptDoc& callee) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid write = callee.MapSet({{"Local.Y", "float"}});
    callee.SetValue(write, "Local.Y", FloatBytes({PinModuleWrite}));
    const Guid get = callee.MapGet({{"Module.X", "float"}});
    const Guid inner = callee.MapGet({{"Local.Y", "float"}});
    callee.SetValue(inner, "Local.Y Default", FloatBytes({PinStored}));
    const Guid set = callee.MapSet({{"Particles.Age", "float"}});
    callee.Connect(shell.map, "Output", write, "Source");
    callee.Connect(write, "Dest", get, "Source");
    callee.Connect(PinBeginDefaults(callee), "Output", inner, "Source");
    callee.Connect(inner, "Local.Y", get, "Module.X Default");
    callee.Connect(write, "Dest", set, "Source");
    callee.Connect(get, "Module.X", set, "Particles.Age");
    callee.Connect(set, "Dest", shell.output, "Source");
}

} // namespace

TEST(PlumeCompiler_DefaultPinCustomUnlinked) {
    // 연결 없는 Custom은 Value와 같다: 깊이 1 모듈 입력은 같은 즉시 상수이고 값도 같다(규칙 1).
    ScriptEnv env;
    const auto compile = [&env](Span<const PlumeCompileVariable> variables) noexcept {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid get = callee.MapGet({{"Module.Speed", "float"}});
        callee.SetValue(get, "Module.Speed Default", FloatBytes({PinStored}));
        const Guid set = callee.MapSet({{"Particles.Age", "float"}});
        callee.Connect(shell.map, "Output", get, "Source");
        callee.Connect(shell.map, "Output", set, "Source");
        callee.Connect(get, "Module.Speed", set, "Particles.Age");
        callee.Connect(set, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(PinModuleScript), callee, variables);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        doc.emitterName = PinEmitter;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call = ModuleCall(doc, "Mod", CallScriptId(PinModuleScript));
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", call, "Source");
        doc.Connect(call, "Dest", output, "Source");
        return PinCompile(doc, output);
    };

    const PlumeCompileVariable custom[] = {
        PinVariable(env, "Module.Speed", PlumeDefaultMode::Custom)};
    const PlumeCompiledScript customCompiled = compile(custom);
    const PlumeCompiledScript valueCompiled = compile({});
    REQUIRE(customCompiled.succeeded);
    CHECK(customCompiled.messages.IsEmpty());
    CHECK(PinHasConstants(customCompiled));
    REQUIRE(customCompiled.uniforms.Size() == valueCompiled.uniforms.Size());
    for (usize index = 0; index < customCompiled.uniforms.Size(); ++index) {
        CHECK(customCompiled.uniforms[index].name.View() ==
              valueCompiled.uniforms[index].name.View());
    }

    CHECK(PinRun(customCompiled, "Particles.Age") == PinStored);
}

TEST(PlumeCompiler_DefaultPinCustomLinked) {
    // 연결된 Custom 기본값은 그 그래프 값이다(즉시 상수 아님 — 규칙 2). 같은 입력의 뒤 읽기는 같은
    // 값이다(떨어진 값 기록 — 뒤 MapGet의 저장 기본값을 쓰지 않는다).
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        doc.emitterName = PinEmitter;
        const PlumeCompileVariable custom[] = {
            PinVariable(env, "Module.X", PlumeDefaultMode::Custom)};
        doc.variables = custom;
        const PinStage stage = PinStageRead(doc, "Module.X");
        doc.Connect(PinLinkedInput(doc), "Output", stage.get, "Module.X Default");
        const PlumeCompiledScript compiled = PinCompile(doc, stage.output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(!PinHasConstants(compiled));
        CHECK(PinRun(compiled, "Particles.Age") == PinLinked);
    }

    {
        ScriptDoc doc(env);
        const PlumeCompileVariable custom[] = {
            PinVariable(env, "Local.X", PlumeDefaultMode::Custom)};
        doc.variables = custom;
        const PinStage stage = PinStageRead(doc, "Local.X");
        doc.Connect(PinLinkedInput(doc), "Output", stage.get, "Local.X Default");
        const Guid again = PinStageSecondRead(doc, stage, "Local.X");
        doc.SetValue(again, "Local.X Default", FloatBytes({PinStored}));
        const PlumeCompiledScript compiled = PinCompile(doc, stage.output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(PinRun(compiled, "Particles.Age") == PinLinked);
        CHECK(PinRun(compiled, "Particles.Mass") == PinLinked);
    }
}

TEST(PlumeCompiler_DefaultPinOverrideSkipsGraph) {
    // 앞 쓰기(스택 override)가 있으면 그 값이고 기본값 그래프는 컴파일하지 않는다(User.Linked
    // uniform이 없다). 실행 데이터가 가리는 정상 사용이라 알리지 않는다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const PlumeCompileVariable custom[] = {PinVariable(env, "Local.X", PlumeDefaultMode::Custom)};
    doc.variables = custom;
    const PinStage stage = PinStageRead(doc, "Local.X", "Local.X");
    doc.Connect(PinLinkedInput(doc), "Output", stage.get, "Local.X Default");
    const PlumeCompiledScript compiled = PinCompile(doc, stage.output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(PinUniform(compiled, PinLinkedName) == nullptr);
    CHECK(FindParameter(compiled, PinLinkedName) == nullptr);
    CHECK(PinRun(compiled, "Particles.Age") == PinWritten);
}

TEST(PlumeCompiler_DefaultPinBeginDefaultsStage) {
    // 단계 틀의 Begin Defaults는 MapGet 자리 맵이다: 앞 쓰기 Local.Y가 보인다(규칙 3).
    ScriptEnv env;
    ScriptDoc doc(env);
    const PlumeCompileVariable custom[] = {PinVariable(env, "Local.X", PlumeDefaultMode::Custom)};
    doc.variables = custom;
    const PinStage stage = PinStageRead(doc, "Local.X", "Local.Y", PinFront);
    const Guid inner = doc.MapGet({{"Local.Y", "float"}});
    doc.Connect(PinBeginDefaults(doc), "Output", inner, "Source");
    doc.Connect(inner, "Local.Y", stage.get, "Local.X Default");
    const PlumeCompiledScript compiled = PinCompile(doc, stage.output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(PinRun(compiled, "Particles.Age") == PinFront);
}

TEST(PlumeCompiler_DefaultPinBeginDefaultsCall) {
    // 호출 틀의 Begin Defaults는 호출 입구 맵이다: 모듈이 먼저 쓴 Local.Y(PinModuleWrite)는 보이지
    // 않고, 단계가 호출 앞에 쓴 값은 보인다(없으면 안쪽 읽기의 저장 기본값).
    ScriptEnv env;
    ScriptDoc callee(env);
    PinBeginModule(callee);
    const PlumeCompileVariable custom[] = {PinVariable(env, "Module.X", PlumeDefaultMode::Custom)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(PinModuleScript), callee, custom);
    for (const bool front : {false, true}) {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        Guid head = map;
        StringView headPin = "Output";
        if (front) {
            const Guid write = doc.MapSet({{"Local.Y", "float"}});
            doc.SetValue(write, "Local.Y", FloatBytes({PinFront}));
            doc.Connect(map, "Output", write, "Source");
            head = write;
            headPin = "Dest";
        }

        const Guid call = ModuleCall(doc, "Mod", CallScriptId(PinModuleScript));
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(head, headPin, call, "Source");
        doc.Connect(call, "Dest", output, "Source");
        const PlumeCompiledScript compiled = PinCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(PinRun(compiled, "Particles.Age") == (front ? PinFront : PinStored));
    }
}

TEST(PlumeCompiler_DefaultPinInvalidMapSource) {
    // 기본값 사슬의 맵 근원이 Begin Defaults가 아닌 Parameter Input이면 InvalidDefaultPinMapSource
    // 다(subject = 변수 이름 — 규칙 3).
    ScriptEnv env;
    ScriptDoc doc(env);
    const PlumeCompileVariable custom[] = {PinVariable(env, "Local.X", PlumeDefaultMode::Custom)};
    doc.variables = custom;
    const PinStage stage = PinStageRead(doc, "Local.X");
    const Guid inner = doc.MapGet({{"Local.Y", "float"}});
    doc.Connect(stage.map, "Output", inner, "Source");
    doc.Connect(inner, "Local.Y", stage.get, "Local.X Default");
    CHECK(OnlyMessage(PinCompile(doc, stage.output),
                      PlumeCompileMessageCode::InvalidDefaultPinMapSource, "Local.X"));
}

TEST(PlumeCompiler_DefaultPinBeginDefaultsOutside) {
    // 기본값 핀 순회 밖 Begin Defaults는 BeginDefaultsOutsideDefault다: 단계 맵 사슬 뿌리, 피호출
    // 몸체의 맵 사슬(호출자 기본값 자리와 틀이 다르다).
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(PinBeginDefaults(doc), "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
        CHECK(OnlyMessage(PinCompile(doc, output),
                          PlumeCompileMessageCode::BeginDefaultsOutsideDefault, "Begin Defaults"));
    }

    {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid get = callee.MapGet({{"Local.Y", "float"}});
        const Guid set = callee.MapSet({{"Particles.Age", "float"}});
        callee.Connect(PinBeginDefaults(callee), "Output", get, "Source");
        callee.Connect(shell.map, "Output", set, "Source");
        callee.Connect(get, "Local.Y", set, "Particles.Age");
        callee.Connect(set, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(PinModuleScript), callee);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const PlumeCompileVariable custom[] = {
            PinVariable(env, "Local.X", PlumeDefaultMode::Custom)};
        doc.variables = custom;
        const PinStage stage = PinStageRead(doc, "Local.X");
        const Guid call = ModuleCall(doc, "Mod", CallScriptId(PinModuleScript));
        const Guid inner = doc.MapGet({{"Particles.Age", "float"}});
        doc.Connect(PinBeginDefaults(doc), "Output", call, "Source");
        doc.Connect(call, "Dest", inner, "Source");
        doc.Connect(inner, "Particles.Age", stage.get, "Local.X Default");
        const PlumeCompiledScript compiled = PinCompile(doc, stage.output);
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::BeginDefaultsOutsideDefault) == 1);
    }
}

TEST(PlumeCompiler_DefaultPinLinkNotCustom) {
    // Value·Binding 항목의 연결은 DefaultPinLinkNotCustom이다(규칙 4). 모드는 MapGet이 있는
    // 그래프의 표다: 단계 표가 Custom이어도 모듈 표가 Value면 오류다.
    ScriptEnv env;
    for (const PlumeDefaultMode mode : {PlumeDefaultMode::Value, PlumeDefaultMode::Binding}) {
        ScriptDoc doc(env);
        const PlumeCompileVariable variables[] = {
            PinVariable(env, "Local.X", mode, "Engine.DeltaTime")};
        doc.variables = variables;
        const PinStage stage = PinStageRead(doc, "Local.X");
        doc.Connect(PinLinkedInput(doc), "Output", stage.get, "Local.X Default");
        CHECK(OnlyMessage(PinCompile(doc, stage.output),
                          PlumeCompileMessageCode::DefaultPinLinkNotCustom, "Local.X"));
    }

    const auto moduleCompile = [&env](Span<const PlumeCompileVariable> moduleVariables) noexcept {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid get = callee.MapGet({{"Module.X", "float"}});
        const Guid set = callee.MapSet({{"Particles.Age", "float"}});
        callee.Connect(shell.map, "Output", get, "Source");
        callee.Connect(shell.map, "Output", set, "Source");
        callee.Connect(PinLinkedInput(callee), "Output", get, "Module.X Default");
        callee.Connect(get, "Module.X", set, "Particles.Age");
        callee.Connect(set, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(PinModuleScript), callee, moduleVariables);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        doc.emitterName = PinEmitter;
        const PlumeCompileVariable stageCustom[] = {
            PinVariable(env, "Module.X", PlumeDefaultMode::Custom)};
        doc.variables = stageCustom;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call = ModuleCall(doc, "Mod", CallScriptId(PinModuleScript));
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", call, "Source");
        doc.Connect(call, "Dest", output, "Source");
        return PinCompile(doc, output);
    };

    const PlumeCompileVariable moduleValue[] = {
        PinVariable(env, "Module.X", PlumeDefaultMode::Value)};
    CHECK(OnlyMessage(moduleCompile(moduleValue), PlumeCompileMessageCode::DefaultPinLinkNotCustom,
                      "Module.X"));
}

TEST(PlumeCompiler_DefaultPinLinkUnlisted) {
    // 변수 항목이 없는 연결은 UE처럼 컴파일한다(ValidateDefaultPins가 건너뜀 — 규칙 4): 단계 그래프
    // (시스템 요청처럼 표가 없음)와 표 없는 모듈 모두 연결 값이다.
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const PinStage stage = PinStageRead(doc, "Local.X");
        doc.Connect(PinLinkedInput(doc), "Output", stage.get, "Local.X Default");
        const PlumeCompiledScript compiled = PinCompile(doc, stage.output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(PinRun(compiled, "Particles.Age") == PinLinked);
    }

    {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid get = callee.MapGet({{"Module.X", "float"}});
        const Guid set = callee.MapSet({{"Particles.Age", "float"}});
        callee.Connect(shell.map, "Output", get, "Source");
        callee.Connect(shell.map, "Output", set, "Source");
        callee.Connect(PinLinkedInput(callee), "Output", get, "Module.X Default");
        callee.Connect(get, "Module.X", set, "Particles.Age");
        callee.Connect(set, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(PinModuleScript), callee);
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        doc.emitterName = PinEmitter;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call = ModuleCall(doc, "Mod", CallScriptId(PinModuleScript));
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", call, "Source");
        doc.Connect(call, "Dest", output, "Source");
        const PlumeCompiledScript compiled = PinCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(!PinHasConstants(compiled));
        CHECK(PinRun(compiled, "Particles.Age") == PinLinked);
    }

    // FailIfPreviouslyNotSet 연결도 규칙 4를 지나 그 모드 판정(앞 정의 없음 — PU17까지
    // UnsupportedFeature)에 간다.
    {
        ScriptDoc doc(env);
        const PlumeCompileVariable variables[] = {
            PinVariable(env, "Local.X", PlumeDefaultMode::FailIfPreviouslyNotSet)};
        doc.variables = variables;
        const PinStage stage = PinStageRead(doc, "Local.X");
        doc.Connect(PinLinkedInput(doc), "Output", stage.get, "Local.X Default");
        CHECK(OnlyMessage(PinCompile(doc, stage.output),
                          PlumeCompileMessageCode::UnsupportedFeature, "Local.X"));
    }

    // 속성 이름은 Custom 항목만 받는다(UE 생성 기본값 순회는 Custom만 연결을 따라간다).
    for (const bool failIfNotSet : {false, true}) {
        ScriptDoc doc(env);
        const PlumeCompileVariable variables[] = {
            PinVariable(env, "Particles.Mass", PlumeDefaultMode::FailIfPreviouslyNotSet)};
        if (failIfNotSet) {
            doc.variables = variables;
        }

        const PinStage stage = PinStageRead(doc, "Particles.Mass");
        doc.Connect(PinLinkedInput(doc), "Output", stage.get, "Particles.Mass Default");
        CHECK(OnlyMessage(PinCompile(doc, stage.output),
                          PlumeCompileMessageCode::DefaultPinLinkNotCustom, "Particles.Mass"));
    }
}

TEST(PlumeCompiler_DefaultPinLinkIgnored) {
    // 외부 상수 이름(User.)의 Custom 연결은 쓰이지 않는다: DefaultPinLinkIgnored Warning이 이름마다
    // 한 번이고(두 읽기도 하나) 값은 그 외부 값이다. 연결 그래프는 컴파일하지 않는다(규칙 7).
    ScriptEnv env;
    ScriptDoc doc(env);
    const PlumeCompileVariable custom[] = {
        PinVariable(env, "User.Thing", PlumeDefaultMode::Custom)};
    doc.variables = custom;
    const PinStage stage = PinStageRead(doc, "User.Thing");
    const Guid linked = PinLinkedInput(doc);
    doc.Connect(linked, "Output", stage.get, "User.Thing Default");
    const Guid again = PinStageSecondRead(doc, stage, "User.Thing");
    doc.Connect(linked, "Output", again, "User.Thing Default");
    const PlumeCompiledScript compiled = PinCompile(doc, stage.output);
    CHECK(OnlyWarning(compiled, PlumeCompileMessageCode::DefaultPinLinkIgnored, "User.Thing"));
    CHECK(PinUniform(compiled, "User.Thing") != nullptr);
    CHECK(PinUniform(compiled, PinLinkedName) == nullptr);
    CHECK(FindParameter(compiled, PinLinkedName) == nullptr);
}

TEST(PlumeCompiler_DefaultPinAttributes) {
    // 갱신 단계 속성의 Custom 연결은 데이터셋 값이고 연결 그래프를 컴파일하지 않는다. 생성 단계
    // 속성의 Custom 연결은 연결 값이 그 속성 값이다(PUD108 — 읽은 자리와 단계 끝 생성 값).
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const PlumeCompileVariable custom[] = {
            PinVariable(env, "Particles.Age", PlumeDefaultMode::Custom)};
        doc.variables = custom;
        const PinStage stage = PinStageRead(doc, "Particles.Age");
        doc.Connect(PinLinkedInput(doc), "Output", stage.get, "Particles.Age Default");
        const PlumeCompiledScript compiled = PinCompile(doc, stage.output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(PinUniform(compiled, PinLinkedName) == nullptr);
        CHECK(FindParameter(compiled, PinLinkedName) == nullptr);
        CHECK(PinRun(compiled, "Particles.Age") == PinAgeIn);
    }

    {
        ScriptDoc doc(env);
        const PlumeCompileVariable custom[] = {
            PinVariable(env, "Particles.Mass", PlumeDefaultMode::Custom)};
        doc.variables = custom;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Particles.Mass", "float"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(PinLinkedInput(doc), "Output", get, "Particles.Mass Default");
        doc.Connect(get, "Particles.Mass", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled =
            PinCompile(doc, output, PlumeScriptRole::ParticleSpawn);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(PinUniform(compiled, PinLinkedName) != nullptr);
        CHECK(PinRun(compiled, "Particles.Age") == PinLinked);
        CHECK(PinRun(compiled, "Particles.Mass") == PinLinked);
    }
}

TEST(PlumeCompiler_CompilerVersionFollowsDefaultPins) {
    // 연결된 기본값 핀을 컴파일해 결과가 바뀌므로 컴파일러 판을 올렸다.
    CHECK(PlumeCompilerVersion >= PinCompilerVersion);
}

TEST(PlumeCompiler_DefaultPinSelfNameGraph) {
    // 기본값 그래프가 같은 이름을 읽어 기록이 먼저 생겨도 연결 값이 그 기록을 덮는다(규칙 2 — UE
    // LastSetChunkIdx = CompileInputPin 7812): 안쪽 저장 기본값 PinStored의 두 배가 두 읽기의
    // 값이다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const PlumeCompileVariable custom[] = {PinVariable(env, "Local.X", PlumeDefaultMode::Custom)};
    doc.variables = custom;
    const PinStage stage = PinStageRead(doc, "Local.X");
    const Guid inner = doc.MapGet({{"Local.X", "float"}});
    doc.SetValue(inner, "Local.X Default", FloatBytes({PinStored}));
    const Guid add = doc.Op("Numeric::Add");
    doc.Connect(PinBeginDefaults(doc), "Output", inner, "Source");
    doc.Connect(inner, "Local.X", add, "A");
    doc.Connect(inner, "Local.X", add, "B");
    doc.Connect(add, "Result", stage.get, "Local.X Default");
    PinStageSecondRead(doc, stage, "Local.X");
    const PlumeCompiledScript compiled = PinCompile(doc, stage.output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(PinRun(compiled, "Particles.Age") == PinStored * 2.0f);
    CHECK(PinRun(compiled, "Particles.Mass") == PinStored * 2.0f);
}

TEST(PlumeCompiler_DefaultPinNestedGraph) {
    // 기본값 그래프 안 MapGet에도 연결된 Custom 기본값이 있다(자리 중첩): 바깥 Local.X ← 안쪽
    // Local.Y(Begin Defaults 맵) ← User.Linked.
    ScriptEnv env;
    ScriptDoc doc(env);
    const PlumeCompileVariable custom[] = {PinVariable(env, "Local.X", PlumeDefaultMode::Custom),
                                           PinVariable(env, "Local.Y", PlumeDefaultMode::Custom)};
    doc.variables = custom;
    const PinStage stage = PinStageRead(doc, "Local.X");
    const Guid inner = doc.MapGet({{"Local.Y", "float"}});
    doc.Connect(PinBeginDefaults(doc), "Output", inner, "Source");
    doc.Connect(PinLinkedInput(doc), "Output", inner, "Local.Y Default");
    doc.Connect(inner, "Local.Y", stage.get, "Local.X Default");
    const PlumeCompiledScript compiled = PinCompile(doc, stage.output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(PinRun(compiled, "Particles.Age") == PinLinked);
}

TEST(PlumeCompiler_DefaultPinTwoLinkedOutputs) {
    // MapGet 하나의 출력 둘이 모두 연결 기본값이다(자리 한 번 — 재진입마다 다시 올리지 않는다).
    ScriptEnv env;
    ScriptDoc doc(env);
    const PlumeCompileVariable custom[] = {PinVariable(env, "Local.X", PlumeDefaultMode::Custom),
                                           PinVariable(env, "Local.Y", PlumeDefaultMode::Custom)};
    doc.variables = custom;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"Local.X", "float"}, {"Local.Y", "float"}});
    const Guid inner = doc.MapGet({{"Local.Z", "float"}});
    doc.SetValue(inner, "Local.Z Default", FloatBytes({PinStored}));
    const Guid set = doc.MapSet({{"Particles.Age", "float"}, {"Particles.Mass", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(PinLinkedInput(doc), "Output", get, "Local.X Default");
    doc.Connect(PinBeginDefaults(doc), "Output", inner, "Source");
    doc.Connect(inner, "Local.Z", get, "Local.Y Default");
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Local.X", set, "Particles.Age");
    doc.Connect(get, "Local.Y", set, "Particles.Mass");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = PinCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(PinRun(compiled, "Particles.Age") == PinLinked);
    CHECK(PinRun(compiled, "Particles.Mass") == PinStored);
}

TEST(PlumeCompiler_DefaultPinBeginDefaultsShared) {
    // Begin Defaults 노드 하나를 두 MapGet 자리의 기본값 그래프가 함께 쓴다(06.12.17 규칙 3): 단계
    // 틀에서 맵 머리가 다르면(사이에 Local.Z 쓰기) BeginDefaultsShared, 같으면 허용한다.
    ScriptEnv env;
    for (const bool between : {false, true}) {
        ScriptDoc doc(env);
        const PlumeCompileVariable custom[] = {
            PinVariable(env, "Local.X", PlumeDefaultMode::Custom),
            PinVariable(env, "Local.W", PlumeDefaultMode::Custom)};
        doc.variables = custom;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid begin = PinBeginDefaults(doc);
        const Guid getX = doc.MapGet({{"Local.X", "float"}});
        const Guid innerX = doc.MapGet({{"Local.Z", "float"}});
        doc.SetValue(innerX, "Local.Z Default", FloatBytes({PinStored}));
        const Guid write = doc.MapSet({{"Local.Z", "float"}});
        doc.SetValue(write, "Local.Z", FloatBytes({PinFront}));
        const Guid getW = doc.MapGet({{"Local.W", "float"}});
        const Guid innerW = doc.MapGet({{"Local.Z", "float"}});
        doc.SetValue(innerW, "Local.Z Default", FloatBytes({PinStored}));
        const Guid set = doc.MapSet({{"Particles.Age", "float"}, {"Particles.Mass", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(begin, "Output", innerX, "Source");
        doc.Connect(begin, "Output", innerW, "Source");
        doc.Connect(innerX, "Local.Z", getX, "Local.X Default");
        doc.Connect(innerW, "Local.Z", getW, "Local.W Default");
        doc.Connect(map, "Output", getX, "Source");
        doc.Connect(map, "Output", write, "Source");
        doc.Connect(between ? write : map, between ? "Dest" : "Output", getW, "Source");
        doc.Connect(write, "Dest", set, "Source");
        doc.Connect(getX, "Local.X", set, "Particles.Age");
        doc.Connect(getW, "Local.W", set, "Particles.Mass");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = PinCompile(doc, output);
        if (between) {
            CHECK(!compiled.succeeded);
            CHECK(CountMessages(compiled, PlumeCompileMessageCode::BeginDefaultsShared) == 1);
            CHECK(compiled.messages.Size() == 1);
            continue;
        }

        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(PinRun(compiled, "Particles.Age") == PinStored);
        CHECK(PinRun(compiled, "Particles.Mass") == PinStored);
    }

    // 호출 틀은 자리 맵이 모두 입구 맵이라 함께 써도 된다(모듈이 사이에 Local.Z를 써도).
    ScriptDoc callee(env);
    {
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid begin = PinBeginDefaults(callee);
        const Guid getX = callee.MapGet({{"Module.X", "float"}});
        const Guid innerX = callee.MapGet({{"Local.Z", "float"}});
        callee.SetValue(innerX, "Local.Z Default", FloatBytes({PinStored}));
        const Guid write = callee.MapSet({{"Local.Z", "float"}});
        callee.SetValue(write, "Local.Z", FloatBytes({PinFront}));
        const Guid getW = callee.MapGet({{"Module.W", "float"}});
        const Guid innerW = callee.MapGet({{"Local.Z", "float"}});
        callee.SetValue(innerW, "Local.Z Default", FloatBytes({PinStored}));
        const Guid set = callee.MapSet({{"Particles.Age", "float"}, {"Particles.Mass", "float"}});
        callee.Connect(begin, "Output", innerX, "Source");
        callee.Connect(begin, "Output", innerW, "Source");
        callee.Connect(innerX, "Local.Z", getX, "Module.X Default");
        callee.Connect(innerW, "Local.Z", getW, "Module.W Default");
        callee.Connect(shell.map, "Output", getX, "Source");
        callee.Connect(shell.map, "Output", write, "Source");
        callee.Connect(write, "Dest", getW, "Source");
        callee.Connect(write, "Dest", set, "Source");
        callee.Connect(getX, "Module.X", set, "Particles.Age");
        callee.Connect(getW, "Module.W", set, "Particles.Mass");
        callee.Connect(set, "Dest", shell.output, "Source");
    }

    const PlumeCompileVariable moduleCustom[] = {
        PinVariable(env, "Module.X", PlumeDefaultMode::Custom),
        PinVariable(env, "Module.W", PlumeDefaultMode::Custom)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(PinModuleScript), callee, moduleCustom);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitterName = PinEmitter;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call = ModuleCall(doc, "Mod", CallScriptId(PinModuleScript));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", call, "Source");
    doc.Connect(call, "Dest", output, "Source");
    const PlumeCompiledScript compiled = PinCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(PinRun(compiled, "Particles.Age") == PinStored);
    CHECK(PinRun(compiled, "Particles.Mass") == PinStored);
}

TEST(PlumeCompiler_DefaultPinStaticLinked) {
    // static 읽기의 연결 기본값은 static 그래프 값이다(Begin Defaults → static 저장 기본값 MapGet).
    ScriptEnv env;
    ScriptDoc doc(env);
    const PlumeCompileVariable custom[] = {PlumeCompileVariable{
        env.Intern("Local.S"), PlumeTypes::Int, PlumeDefaultMode::Custom, Name()}};
    doc.variables = custom;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"Local.S", "int", true}});
    const Guid inner = doc.MapGet({{"Local.T", "int", true}});
    doc.SetValue(inner, "Local.T Default", IntBytes({PinStaticValue}));
    const Guid write = doc.MapSet({{"Local.S", "int", true}});
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    doc.SetValue(set, "Particles.Age", FloatBytes({PinStored}));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(PinBeginDefaults(doc), "Output", inner, "Source");
    doc.Connect(inner, "Local.T", get, "Local.S Default");
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", write, "Source");
    doc.Connect(get, "Local.S", write, "Local.S");
    doc.Connect(write, "Dest", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = PinCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
}

TEST(PlumeCompiler_DefaultPinUnusedQuiet) {
    // 실행 행 번호·남김 mask 읽기는 기본값을 보지 않는다: 연결은 알림 없이 컴파일되지 않는다(연결
    // 근원 uniform이 없다).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"Engine.ExecIndex", "int"}, {"DataInstance.Alive", "bool"}});
    const Guid write = doc.MapSet({{"Local.I", "int"}, {"Local.B", "bool"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(doc.Input("User.I", "int", PlumeInputUsage::SystemConstant), "Output", get,
                "Engine.ExecIndex Default");
    doc.Connect(doc.Input("User.B", "bool", PlumeInputUsage::SystemConstant), "Output", get,
                "DataInstance.Alive Default");
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", write, "Source");
    doc.Connect(get, "Engine.ExecIndex", write, "Local.I");
    doc.Connect(get, "DataInstance.Alive", write, "Local.B");
    doc.Connect(write, "Dest", output, "Source");
    const PlumeCompiledScript compiled = PinCompile(doc, output);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(PinUniform(compiled, "User.I") == nullptr);
    CHECK(FindParameter(compiled, "User.I") == nullptr);
    CHECK(PinUniform(compiled, "User.B") == nullptr);
    CHECK(FindParameter(compiled, "User.B") == nullptr);
}

TEST(PlumeCompiler_DefaultPinMapSourceChecks) {
    // 값 연산을 거쳐 단계 맵에 닿는 사슬도 InvalidDefaultPinMapSource다. 쓰이지 않는 연결(앞 쓰기가
    // 가림)은 뿌리를 검사하지 않는다(UE 7790–7810). Begin Defaults 타입이 맵이 아니면
    // ConstantTypeMismatch다.
    ScriptEnv env;
    for (const bool written : {false, true}) {
        ScriptDoc doc(env);
        const PlumeCompileVariable custom[] = {
            PinVariable(env, "Local.X", PlumeDefaultMode::Custom)};
        doc.variables = custom;
        const PinStage stage =
            written ? PinStageRead(doc, "Local.X", "Local.X") : PinStageRead(doc, "Local.X");
        const Guid inner = doc.MapGet({{"Local.Z", "float"}});
        const Guid add = doc.Op("Numeric::Add");
        doc.Connect(stage.map, "Output", inner, "Source");
        doc.Connect(inner, "Local.Z", add, "A");
        doc.Connect(inner, "Local.Z", add, "B");
        doc.Connect(add, "Result", stage.get, "Local.X Default");
        const PlumeCompiledScript compiled = PinCompile(doc, stage.output);
        if (!written) {
            CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidDefaultPinMapSource,
                              "Local.X"));
            continue;
        }

        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(PinRun(compiled, "Particles.Age") == PinWritten);
    }

    ScriptDoc doc(env);
    const PlumeCompileVariable custom[] = {PinVariable(env, "Local.X", PlumeDefaultMode::Custom)};
    doc.variables = custom;
    const PinStage stage = PinStageRead(doc, "Local.X");
    doc.Connect(doc.Input("Begin Defaults", "float", PlumeInputUsage::TranslatorConstant), "Output",
                stage.get, "Local.X Default");
    CHECK(OnlyMessage(PinCompile(doc, stage.output), PlumeCompileMessageCode::ConstantTypeMismatch,
                      "Begin Defaults"));
}

TEST(PlumeCompiler_DefaultPinInstanceNames) {
    // 시스템 단계 인스턴스 이름은 속성 판정이 읽기 길과 같다(24.44 리뷰 반영 M1):
    // layout에 없어 uniform으로 읽으면 갱신·생성 단계 모두 DefaultPinLinkIgnored다(PUD108 —
    // 연결이 값에 닿지 않는다). 별칭 없는 Emitter. 이름도 같다.
    ScriptEnv env;
    for (const StringView name : {StringView("System.X"), StringView("Emitter.X")}) {
        for (const PlumeScriptRole role :
             {PlumeScriptRole::SystemUpdate, PlumeScriptRole::SystemSpawn}) {
            ScriptDoc doc(env);
            const PlumeCompileVariable custom[] = {
                PinVariable(env, name, PlumeDefaultMode::Custom)};
            doc.variables = custom;
            StringBuilder<> defaultPin(TestAllocator());
            Need(defaultPin.TryAppend(name).IsOk() && defaultPin.TryAppend(" Default").IsOk(),
                 "pin name failed");
            const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
            const Guid get = doc.MapGet({{name, "float"}});
            const Guid set = doc.MapSet({{"System.Y", "float"}});
            const Guid output = doc.Output(role);
            doc.Connect(PinLinkedInput(doc), "Output", get, defaultPin.View());
            doc.Connect(map, "Output", get, "Source");
            doc.Connect(map, "Output", set, "Source");
            doc.Connect(get, name, set, "System.Y");
            doc.Connect(set, "Dest", output, "Source");
            const PlumeCompiledScript compiled = doc.Compile(output, role);
            CHECK(OnlyWarning(compiled, PlumeCompileMessageCode::DefaultPinLinkIgnored, name));
            CHECK(PinUniform(compiled, name) != nullptr);
            CHECK(PinUniform(compiled, PinLinkedName) == nullptr);
            CHECK(FindParameter(compiled, PinLinkedName) == nullptr);
        }
    }
}

} // namespace rocks::plume_compiler_test
