#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// PU4e1 쓰기 규칙·검사 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md 쓰기 규칙·이미터 이름 검사, 시험 목록 06.12.12절): 막힌 이름공간 쓰기
// Warning(PUD86)과 양성, 인스턴스 읽기·쓰기 음성, 이미터 이름·역할 검사, DuplicateOutputNode.
namespace rocks::plume_compiler_test {

namespace {

constexpr float WriteValue = 4.0f;

// from(맵 출력 fromPin) → set{name float = WriteValue} → to(Source)다.
Guid WriteSet(ScriptDoc& doc, Guid from, StringView fromPin, Guid to, StringView name) noexcept {
    const Guid set = doc.MapSet({{name, "float"}});
    doc.SetValue(set, name, FloatBytes({WriteValue}));
    doc.Connect(from, fromPin, set, "Source");
    doc.Connect(set, "Dest", to, "Source");
    return set;
}

// role 단계 틀에서 name 하나를 쓴 컴파일 결과다(혼자 컴파일하는 이미터 단계는 emitterName A).
PlumeCompiledScript WriteInStage(ScriptEnv& env, PlumeScriptRole role, StringView name) noexcept {
    ScriptDoc doc(env);
    if (role == PlumeScriptRole::EmitterSpawn || role == PlumeScriptRole::EmitterUpdate) {
        doc.emitterName = "A";
    }

    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(role);
    WriteSet(doc, map, "Output", output, name);
    return doc.Compile(output, role);
}

// 시스템 갱신의 이미터 A 틀에서 name 하나를 쓴 컴파일 결과다(viaModule이면 A가 부른 모듈 안).
PlumeCompiledScript WriteInEmitterFrame(ScriptEnv& env, StringView name, bool viaModule) noexcept {
    ScriptDoc module(env);
    const ModuleShell shell = MakeModuleShell(module);
    WriteSet(module, shell.map, "Output", shell.output, name);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), module);
    StageEmitterDoc emitterA(env);
    if (viaModule) {
        const Guid call = ModuleCall(emitterA.doc, "M", CallScriptId(1));
        emitterA.doc.Connect(emitterA.map, "Output", call, "Source");
        emitterA.doc.Connect(call, "Dest", emitterA.update, "Source");
    } else {
        WriteSet(emitterA.doc, emitterA.map, "Output", emitterA.update, name);
    }

    StageEmitterDoc emitterB(env);
    emitterB.doc.Connect(emitterB.map, "Output", emitterB.update, "Source");
    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A"), emitterB.Entry(2, "B")};
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitters = emitters;
    const Guid refA = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid refB = StageEmitterRef(doc, StageEmitterId(2), PlumeScriptRole::EmitterUpdate);
    const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {refA, refB});
    return doc.Compile(output, PlumeScriptRole::SystemUpdate);
}

// emitters만 바꾼 시스템 갱신(EmitterRef 없음) 컴파일 결과다.
PlumeCompiledScript WriteSystemWithEmitters(ScriptEnv& env,
                                            Span<const PlumeStageEmitter> emitters) noexcept {
    ScriptDoc doc(env);
    doc.emitters = emitters;
    const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {});
    return doc.Compile(output, PlumeScriptRole::SystemUpdate);
}

} // namespace

TEST(PlumeCompiler_StageWriteWarnings) {
    // 막힌 이름공간 쓰기는 InvalidWriteNamespace Warning이고 그 쓰기를 버린다(succeeded 참).
    ScriptEnv env;
    struct Case {
        PlumeScriptRole role;
        StringView name;
    };

    const Case cases[] = {{PlumeScriptRole::SystemUpdate, "Emitter.X"},
                          {PlumeScriptRole::SystemUpdate, "Particles.X"},
                          {PlumeScriptRole::SystemSpawn, "DataInstance.Alive"},
                          {PlumeScriptRole::EmitterUpdate, "System.X"},
                          {PlumeScriptRole::EmitterSpawn, "Particles.X"}};
    for (const Case& entry : cases) {
        const PlumeCompiledScript compiled = WriteInStage(env, entry.role, entry.name);
        CHECK(OnlyWarning(compiled, PlumeCompileMessageCode::InvalidWriteNamespace, entry.name));
        CHECK(compiled.attributesWritten.IsEmpty());
    }
}

TEST(PlumeCompiler_StageWriteWarningReadsAsUnwritten) {
    // 버린 쓰기 뒤 읽기는 쓰기가 없는 것처럼 읽는다(시스템 틀 Emitter.X는 layout 밖 uniform).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid write = doc.MapSet({{"Emitter.X", "float"}});
    doc.SetValue(write, "Emitter.X", FloatBytes({WriteValue}));
    doc.Connect(map, "Output", write, "Source");
    const Guid get = doc.MapGet({{"Emitter.X", "float"}});
    const Guid set = doc.MapSet({{"System.Out", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    doc.Connect(write, "Dest", get, "Source");
    doc.Connect(write, "Dest", set, "Source");
    doc.Connect(get, "Emitter.X", set, "System.Out");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(OnlyWarning(compiled, PlumeCompileMessageCode::InvalidWriteNamespace, "Emitter.X"));
    REQUIRE(StageUniform(compiled, "Emitter.X") != nullptr);
    ScriptRun run(compiled, StageRows);
    run.SetUniform("Emitter.X", 0, FloatBits(WriteValue + 1.0f));
    run.Execute();
    CHECK(run.OutFloat("System.Out", 0, 0) == WriteValue + 1.0f);
}

TEST(PlumeCompiler_StageParticleExternalWrite) {
    // 입자 단계의 별칭 전 System.·Emitter. 쓰기는 ExternalConstantWrite 오류다(UE
    // IsExternalConstantNamespace가 이름공간 검사보다 먼저 — 별칭 뒤 A.X로 바뀌어도). 이미터 이름
    // A.X를 직접 쓰는 것은 받는다.
    ScriptEnv env;
    struct Case {
        PlumeScriptRole role;
        StringView name;
        StringView emitterName;
    };

    const Case cases[] = {{PlumeScriptRole::ParticleUpdate, "System.X", {}},
                          {PlumeScriptRole::ParticleUpdate, "Emitter.X", {}},
                          {PlumeScriptRole::ParticleSpawn, "System.X", {}},
                          {PlumeScriptRole::ParticleUpdate, "Emitter.X", "A"}};
    for (const Case& entry : cases) {
        ScriptDoc doc(env);
        doc.emitterName = entry.emitterName;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(entry.role);
        WriteSet(doc, map, "Output", output, entry.name);
        const PlumeCompiledScript compiled = doc.Compile(output, entry.role);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::ExternalConstantWrite, entry.name));
    }

    ScriptDoc doc(env);
    doc.emitterName = "A";
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid write = doc.MapSet({{"A.X", "float"}});
    doc.SetValue(write, "A.X", FloatBytes({WriteValue}));
    doc.Connect(map, "Output", write, "Source");
    const Guid get = doc.MapGet({{"A.X", "float"}});
    const Guid set = doc.MapSet({{"Particles.Out", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(write, "Dest", get, "Source");
    doc.Connect(write, "Dest", set, "Source");
    doc.Connect(get, "A.X", set, "Particles.Out");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    ScriptRun run(compiled, StageRows);
    run.Execute();
    CHECK(run.OutFloat("Particles.Out", 0, 0) == WriteValue);
}

TEST(PlumeCompiler_StageWriteWarningsInEmitterFrame) {
    // 시스템 단계의 이미터 틀(그 틀이 부른 모듈 안 포함)은 이미터 규칙이다: System.·Particles.
    // 쓰기가 Warning이다.
    ScriptEnv env;
    for (const bool viaModule : {false, true}) {
        for (const StringView name : {"System.X", "Particles.X"}) {
            const PlumeCompiledScript compiled = WriteInEmitterFrame(env, name, viaModule);
            CHECK(OnlyWarning(compiled, PlumeCompileMessageCode::InvalidWriteNamespace, name));
        }
    }
}

TEST(PlumeCompiler_StageWriteAllowed) {
    // 양성: 시스템 틀 System.X, 이미터 틀 Emitter.X(→ A.X)와 다른 이미터 이름 B.X.
    ScriptEnv env;
    const PlumeCompiledScript system = WriteInStage(env, PlumeScriptRole::SystemUpdate, "System.X");
    REQUIRE(system.succeeded);
    CHECK(system.messages.IsEmpty());
    CHECK(StageWritten(env, system, "System.X"));
    const PlumeCompiledScript own = WriteInEmitterFrame(env, "Emitter.X", false);
    REQUIRE(own.succeeded);
    CHECK(own.messages.IsEmpty());
    CHECK(StageWritten(env, own, "A.X"));
    const PlumeCompiledScript other = WriteInEmitterFrame(env, "B.X", false);
    REQUIRE(other.succeeded);
    CHECK(other.messages.IsEmpty());
    CHECK(StageWritten(env, other, "B.X"));
}

TEST(PlumeCompiler_StageInstanceNegatives) {
    // 시스템 단계 Particles. 읽기는 InvalidReadNamespace, 외부 상수 쓰기는 ExternalConstantWrite,
    // 요청 속성과 다른 타입 쓰기는 TypeMismatch다.
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Particles.Age", "float"}});
        const Guid set = doc.MapSet({{"System.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, "Particles.Age", set, "System.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
        REQUIRE(
            OnlyMessage(compiled, PlumeCompileMessageCode::InvalidReadNamespace, "Particles.Age"));
        CHECK(compiled.messages[0].node == get);
    }

    for (const StringView name : {"Engine.X", "User.X"}) {
        const PlumeCompiledScript compiled = WriteInStage(env, PlumeScriptRole::SystemSpawn, name);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::ExternalConstantWrite, name));
    }

    {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid set = doc.MapSet({{"System.Count", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeScriptAttribute attributes[] = {{env.Intern("System.Count"), PlumeTypes::Int}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::SystemUpdate, attributes);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::TypeMismatch, "System.Count"));
    }
}

TEST(PlumeCompiler_StageInvalidEmitterNames) {
    // 식별자 꼴이 아니거나 예약 첫 마디(대소문자 무시)인 이미터 이름은 InvalidEmitterName이다.
    ScriptEnv env;
    for (const StringView name :
         {StringView(), StringView("A.B"), StringView("A B"), StringView("1A"),
          StringView("\xC3\xA9t\xC3\xA9"), StringView("module"), StringView("Particles"),
          StringView("stackcontext")}) {
        PlumeStageEmitter emitters[1];
        emitters[0].id = StageEmitterId(1);
        emitters[0].name = name;
        emitters[0].enabled = false;
        const PlumeCompiledScript compiled = WriteSystemWithEmitters(env, emitters);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidEmitterName, name));
    }

    // emitterName도 같고, 혼자 컴파일하는 이미터 단계는 빈 이름도 InvalidEmitterName이다.
    {
        ScriptDoc doc(env);
        doc.emitterName = "A.B";
        const Guid output = StageSystem(doc, PlumeScriptRole::ParticleUpdate, {});
        CHECK(OnlyMessage(doc.Compile(output, PlumeScriptRole::ParticleUpdate),
                          PlumeCompileMessageCode::InvalidEmitterName, "A.B"));
    }

    {
        ScriptDoc doc(env);
        const Guid output = StageSystem(doc, PlumeScriptRole::EmitterUpdate, {});
        CHECK(OnlyMessage(doc.Compile(output, PlumeScriptRole::EmitterUpdate),
                          PlumeCompileMessageCode::InvalidEmitterName, StringView()));
    }

    // 양성: 밑줄·숫자 이름.
    PlumeStageEmitter emitters[1];
    emitters[0].id = StageEmitterId(1);
    emitters[0].name = "_Fire2";
    emitters[0].enabled = false;
    const PlumeCompiledScript compiled = WriteSystemWithEmitters(env, emitters);
    CHECK(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
}

TEST(PlumeCompiler_StageDuplicateEmitters) {
    // 이름(대소문자만 다름)이나 id가 같으면 뒤 이미터가 DuplicateEmitter다.
    ScriptEnv env;
    PlumeStageEmitter sameName[2];
    sameName[0].id = StageEmitterId(1);
    sameName[0].name = "Fire";
    sameName[0].enabled = false;
    sameName[1].id = StageEmitterId(2);
    sameName[1].name = "fire";
    sameName[1].enabled = false;
    CHECK(OnlyMessage(WriteSystemWithEmitters(env, sameName),
                      PlumeCompileMessageCode::DuplicateEmitter, "fire"));

    PlumeStageEmitter sameId[2];
    sameId[0].id = StageEmitterId(1);
    sameId[0].name = "Fire";
    sameId[0].enabled = false;
    sameId[1].id = StageEmitterId(1);
    sameId[1].name = "Smoke";
    sameId[1].enabled = false;
    CHECK(OnlyMessage(WriteSystemWithEmitters(env, sameId),
                      PlumeCompileMessageCode::DuplicateEmitter, "Smoke"));
}

TEST(PlumeCompiler_StageUnsupportedRoles) {
    // 여섯 역할, 처리기(ParticleEvent — PU5g2), 시뮬레이션 단계(ParticleSimulationStage — PU10a2a,
    // CPU 대상은 UnsupportedTarget: PlumeScriptSimStageTests) 밖은 UnsupportedRole이다.
    ScriptEnv env;
    for (const PlumeScriptRole role :
         {PlumeScriptRole::ParticleSpawnInterpolated, PlumeScriptRole::ParticleGpuCompute,
          PlumeScriptRole::Module, PlumeScriptRole::Function}) {
        ScriptDoc doc(env);
        const Guid output = StageSystem(doc, role, {});
        CHECK(OnlyMessage(doc.Compile(output, role), PlumeCompileMessageCode::UnsupportedRole,
                          StringView()));
    }
}

TEST(PlumeCompiler_StageDuplicateOutputNode) {
    // 같은 역할 출력 노드 둘: 요청 출력만 컴파일하고 다른 노드에 DuplicateOutputNode Warning이다
    // (입자·시스템 단계). 비활성 출력 노드는 세지 않는다.
    ScriptEnv env;
    for (const PlumeScriptRole role :
         {PlumeScriptRole::ParticleUpdate, PlumeScriptRole::SystemUpdate}) {
        ScriptDoc doc(env);
        const Guid output = StageSystem(doc, role, {});
        const Guid other = doc.Output(role);
        const Guid disabled = doc.Output(role);
        doc.Disable(disabled);
        const PlumeCompiledScript compiled = doc.Compile(output, role);
        const StringView subject = role == PlumeScriptRole::ParticleUpdate
                                       ? StringView("ParticleUpdate")
                                       : StringView("SystemUpdate");
        REQUIRE(OnlyWarning(compiled, PlumeCompileMessageCode::DuplicateOutputNode, subject));
        CHECK(compiled.messages[0].node == other);
    }
}

} // namespace rocks::plume_compiler_test
