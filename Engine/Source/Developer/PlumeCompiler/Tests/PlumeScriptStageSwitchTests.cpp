#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineTypes.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU4e1 컴파일 상수 static 분기·코드 노드 읽기 시험이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile/06.12.11-Composition.ko.md 컴파일 상수, 시험 목록 06.12.12절 — UE
// UNiagaraNodeStaticSwitch IsSetByCompiler·GetLiteralConstantVariable): switchConstant가
// Script.Usage·Script.Context·Emitter.LocalSpace 값으로 고름(단계 틀·이미터 틀·모듈 안), 목록 밖
// 이름 오류, 코드 노드 맵 읽기, 시스템 단계 Particles. 읽기(Input Attribute·코드 노드), 시스템 단계
// emitterName 거부.
namespace rocks::plume_compiler_test {

namespace {

constexpr float SwitchCaseBase = 10.0f;
constexpr float SwitchTrueValue = 1.0f;
constexpr float SwitchFalseValue = 2.0f;
constexpr StringView SwitchUsageCases[] = {"Value if Spawn", "Value if Update", "Value if Event",
                                           "Value if SimulationStage", "Value if Default"};
constexpr StringView SwitchContextCases[] = {"Value if System", "Value if Emitter",
                                             "Value if Particle"};

// 경우 값이 SwitchCaseBase * (번호 + 1)인 enum switch(컴파일러가 constant로 고름)다.
Guid SwitchEnum(ScriptDoc& doc, StringView enumType, StringView constant,
                Span<const StringView> cases) noexcept {
    PlumeStaticSwitchNodeProperties properties(doc.env.allocator);
    properties.switchType = PlumeStaticSwitchType::Enum;
    properties.enumType = doc.env.Intern(enumType);
    properties.switchConstant = doc.env.Intern(constant);
    properties.exposeAsPin = true;
    doc.env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
    for (usize index = 0; index < cases.Size(); ++index) {
        doc.SetValue(choose, cases[index],
                     FloatBytes({SwitchCaseBase * static_cast<float>(index + 1)}));
    }

    return choose;
}

// 참 SwitchTrueValue·거짓 SwitchFalseValue인 bool switch(컴파일러가 constant로 고름)다.
Guid SwitchBool(ScriptDoc& doc, StringView constant) noexcept {
    PlumeStaticSwitchNodeProperties properties(doc.env.allocator);
    properties.switchType = PlumeStaticSwitchType::Bool;
    properties.switchConstant = doc.env.Intern(constant);
    doc.env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
    doc.SetValue(choose, "Value if true", FloatBytes({SwitchTrueValue}));
    doc.SetValue(choose, "Value if false", FloatBytes({SwitchFalseValue}));
    return choose;
}

// from(맵 fromPin) → set{target ← choose.Value} → to(Source)다.
void SwitchWrite(ScriptDoc& doc, Guid from, StringView fromPin, Guid choose, StringView target,
                 Guid to) noexcept {
    const Guid set = doc.MapSet({{target, "float"}});
    doc.Connect(from, fromPin, set, "Source");
    doc.Connect(choose, "Value", set, target);
    doc.Connect(set, "Dest", to, "Source");
}

// 입자 단계 role에서 Script.Usage switch 값을 Particles.Out에 쓴 결과다.
float SwitchParticleUsage(ScriptEnv& env, PlumeScriptRole role) noexcept {
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(role);
    const Guid choose = SwitchEnum(doc, PlumeCompileUsageTypeName, "Script.Usage",
                                   Span<const StringView>(SwitchUsageCases));
    SwitchWrite(doc, map, "Output", choose, "Particles.Out", output);
    const PlumeCompiledScript compiled = doc.Compile(output, role);
    Need(compiled.succeeded && compiled.messages.IsEmpty(), "usage switch failed");
    ScriptRun run(compiled, StageRows);
    run.Execute();
    return run.OutFloat("Particles.Out", 0, 0);
}

// 코드 노드(맵 입력 Map, 출력 Out float)다.
Guid SwitchCodeNode(ScriptDoc& doc, StringView code) noexcept {
    PlumeCustomCodeNodeProperties properties(doc.env.allocator);
    Need(properties.code.TryAssign(code).IsOk(), "code text failed");
    doc.env.Pins(properties.inputs, {{"Map", "parameterMap"}});
    doc.env.Pins(properties.outputs, {{"Out", "float"}});
    return doc.Add(PlumeNodeKind::CustomCode, properties);
}

// role 단계에서 코드 code의 Out을 target에 쓴 컴파일 결과다(withGet이면 같은 맵에 MapGet
// {Emitter.LocalSpace bool}도 둔다).
PlumeCompiledScript SwitchCodeCompile(ScriptDoc& doc, PlumeScriptRole role, StringView code,
                                      StringView target, bool withGet) noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(role);
    const Guid node = SwitchCodeNode(doc, code);
    doc.Connect(map, "Output", node, "Map");
    const Guid set = doc.MapSet({{target, "float"}});
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(node, "Out", set, target);
    if (withGet) {
        const Guid get = doc.MapGet({{"Emitter.LocalSpace", "bool"}});
        const Guid keep = doc.MapSet({{"Particles.Flag", "bool"}});
        doc.Connect(set, "Dest", get, "Source");
        doc.Connect(set, "Dest", keep, "Source");
        doc.Connect(get, "Emitter.LocalSpace", keep, "Particles.Flag");
        doc.Connect(keep, "Dest", output, "Source");
    } else {
        doc.Connect(set, "Dest", output, "Source");
    }

    return doc.Compile(output, role);
}

} // namespace

TEST(PlumeCompiler_StageSwitchConstantUsage) {
    // Script.Usage switch는 단계 역할 값으로 고른다(생성 Spawn·갱신 Update — exposeAsPin이어도
    // 선택자 핀 없이 컴파일러가 고른다).
    ScriptEnv env;
    CHECK(SwitchParticleUsage(env, PlumeScriptRole::ParticleSpawn) == SwitchCaseBase);
    CHECK(SwitchParticleUsage(env, PlumeScriptRole::ParticleUpdate) == 2.0f * SwitchCaseBase);
}

TEST(PlumeCompiler_StageSwitchConstantInFrames) {
    // 시스템 틀 Script.Context는 System, 이미터 틀은 Emitter이고 Emitter.LocalSpace는 이미터마다
    // 그 값이다(A 참·B 거짓). 이미터 틀이 부른 모듈 안 switch도 그 틀 값이다.
    ScriptEnv env;
    ScriptDoc module(env);
    const ModuleShell shell = MakeModuleShell(module);
    SwitchWrite(module, shell.map, "Output", SwitchBool(module, "Emitter.LocalSpace"),
                "Emitter.Deep", shell.output);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), module);
    StageEmitterDoc emitters[] = {StageEmitterDoc(env), StageEmitterDoc(env)};
    for (StageEmitterDoc& emitter : emitters) {
        const Guid call = ModuleCall(emitter.doc, "M", CallScriptId(1));
        emitter.doc.Connect(emitter.map, "Output", call, "Source");
        const Guid local = emitter.doc.MapSet({{"Emitter.Local", "float"}});
        emitter.doc.Connect(call, "Dest", local, "Source");
        emitter.doc.Connect(SwitchBool(emitter.doc, "Emitter.LocalSpace"), "Value", local,
                            "Emitter.Local");
        SwitchWrite(emitter.doc, local, "Dest",
                    SwitchEnum(emitter.doc, PlumeScriptContextTypeName, "Script.Context",
                               Span<const StringView>(SwitchContextCases)),
                    "Emitter.Context", emitter.update);
    }

    PlumeStageEmitter entries[] = {emitters[0].Entry(1, "A"), emitters[1].Entry(2, "B")};
    entries[0].localSpace = true;
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitters = entries;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"System.Context", "float"}});
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(SwitchEnum(doc, PlumeScriptContextTypeName, "Script.Context",
                           Span<const StringView>(SwitchContextCases)),
                "Value", set, "System.Context");
    const Guid refA = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid refB = StageEmitterRef(doc, StageEmitterId(2), PlumeScriptRole::EmitterUpdate);
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    StageChain(doc, set, "Dest", {refA, refB}, output);
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    ScriptRun run(compiled, StageRows);
    run.Execute();
    CHECK(run.OutFloat("System.Context", 0, 0) == SwitchCaseBase);
    CHECK(run.OutFloat("A.Context", 0, 0) == 2.0f * SwitchCaseBase);
    CHECK(run.OutFloat("B.Context", 0, 0) == 2.0f * SwitchCaseBase);
    CHECK(run.OutFloat("A.Local", 0, 0) == SwitchTrueValue);
    CHECK(run.OutFloat("B.Local", 0, 0) == SwitchFalseValue);
    CHECK(run.OutFloat("A.Deep", 0, 0) == SwitchTrueValue);
    CHECK(run.OutFloat("B.Deep", 0, 0) == SwitchFalseValue);
}

TEST(PlumeCompiler_StageSwitchConstantUnresolved) {
    // UE static switch 상수 목록 밖 이름(위치 기본값 근원·모르는 이름)은
    // StaticSwitchConstantUnresolved다.
    ScriptEnv env;
    for (const StringView name : {"Emitter.Nope", "Engine.Emitter.SimulationPosition"}) {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        SwitchWrite(doc, map, "Output", SwitchBool(doc, name), "Particles.Out", output);
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::StaticSwitchConstantUnresolved, name));
    }
}

TEST(PlumeCompiler_StageCodeReadsCompileConstant) {
    // 코드 노드 맵 읽기 Map.Emitter.LocalSpace는 컴파일 상수다(uniform 없음). 같은 맵에서
    // MapGet으로 같은 이름을 읽어도 같다.
    ScriptEnv env;
    for (const bool localSpace : {true, false}) {
        for (const bool withGet : {false, true}) {
            ScriptDoc doc(env);
            doc.localSpace = localSpace;
            doc.emitterName = "A";
            const PlumeCompiledScript compiled = SwitchCodeCompile(
                doc, PlumeScriptRole::ParticleUpdate, "Out = Map.Emitter.LocalSpace ? 1 : 2;",
                "Particles.Out", withGet);
            REQUIRE(compiled.succeeded);
            CHECK(compiled.messages.IsEmpty());
            CHECK(compiled.uniforms.IsEmpty());
            CHECK(compiled.parameters.IsEmpty());
            ScriptRun run(compiled, StageRows);
            run.Execute();
            CHECK(run.OutFloat("Particles.Out", 0, 0) ==
                  (localSpace ? SwitchTrueValue : SwitchFalseValue));
        }
    }
}

TEST(PlumeCompiler_StageInstanceParticleReads) {
    // 시스템 단계의 Particles. 읽기는 Attribute 용도 Input 노드와 코드 노드도
    // InvalidReadNamespace다.
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const Guid input = doc.Input("Particles.Age", "float", PlumeInputUsage::Attribute);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid set = doc.MapSet({{"System.Out", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(input, "Output", set, "System.Out");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
        CHECK(
            OnlyMessage(compiled, PlumeCompileMessageCode::InvalidReadNamespace, "Particles.Age"));
    }

    ScriptDoc doc(env);
    const PlumeCompiledScript compiled = SwitchCodeCompile(
        doc, PlumeScriptRole::SystemUpdate, "Out = Map.Particles.Age;", "System.Out", false);
    CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidReadNamespace, "Particles.Age"));
}

TEST(PlumeCompiler_StageSystemRejectsEmitterName) {
    // 시스템 단계 요청의 emitterName은 InvalidEmitterName이다(시스템 틀에 이미터 별칭이 걸리지
    // 않게).
    ScriptEnv env;
    for (const PlumeScriptRole role :
         {PlumeScriptRole::SystemSpawn, PlumeScriptRole::SystemUpdate}) {
        ScriptDoc doc(env);
        doc.emitterName = "A";
        const Guid output = StageSystem(doc, role, {});
        const PlumeCompiledScript compiled = doc.Compile(output, role);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidEmitterName, "A"));
    }
}

} // namespace rocks::plume_compiler_test
