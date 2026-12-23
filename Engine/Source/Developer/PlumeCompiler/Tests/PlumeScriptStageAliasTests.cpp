#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeSchema/PlumeAssignmentNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU4e1 이미터 별칭 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md 이미터 별칭, 시험 목록 06.12.12절): 이미터 틀·혼자 컴파일하는 이미터
// 단계·emitterName 입자 단계의 Emitter·StackContext·Engine 별칭 차례, 엔진 표 타입 검사, 즉시
// 상수 이름의 이미터·모듈 마디.
namespace rocks::plume_compiler_test {

namespace {

constexpr StringView AliasEmitter = "Fountain";
constexpr float AliasDefault = 2.0f;

// get(reads, 모두 type)의 값을 set(targets)에 옮기는 사슬을 from(맵 출력 fromPin) → output에
// 잇는다.
void AliasCopy(ScriptDoc& doc, Guid from, StringView fromPin, Guid output,
               std::initializer_list<StringView> reads, std::initializer_list<StringView> targets,
               StringView type) noexcept {
    PlumePinListProperties getProperties(doc.env.allocator);
    PlumePinListProperties setProperties(doc.env.allocator);
    for (const StringView read : reads) {
        doc.env.Pins(getProperties.outputs, {{read, type}});
    }

    for (const StringView target : targets) {
        doc.env.Pins(setProperties.inputs, {{target, type}});
    }

    const Guid get = doc.Add(PlumeNodeKind::MapGet, getProperties);
    const Guid set = doc.Add(PlumeNodeKind::MapSet, setProperties);
    doc.Connect(from, fromPin, get, "Source");
    doc.Connect(from, fromPin, set, "Source");
    const StringView* target = targets.begin();
    for (const StringView read : reads) {
        doc.Connect(get, read, set, *target);
        ++target;
    }

    doc.Connect(set, "Dest", output, "Source");
}

// 이미터 A 하나(update 사슬은 build가 잇는다)인 시스템 갱신 컴파일이다.
template <class Build>
PlumeCompiledScript AliasCompileInEmitter(ScriptEnv& env, const ScriptLibrary* scripts,
                                          Build build) noexcept {
    StageEmitterDoc emitterA(env);
    build(emitterA);
    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
    ScriptDoc doc(env);
    doc.scripts = scripts;
    doc.emitters = emitters;
    const Guid ref = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {ref});
    return doc.Compile(output, PlumeScriptRole::SystemUpdate);
}

// reads를 Emitter.R<i>(float)에 옮기는 모듈 문서다.
void AliasReadModule(ScriptDoc& module, std::initializer_list<StringView> reads,
                     std::initializer_list<StringView> targets) noexcept {
    const ModuleShell shell = MakeModuleShell(module);
    AliasCopy(module, shell.map, "Output", shell.output, reads, targets, "float");
}

} // namespace

TEST(PlumeCompiler_StageAliasEmitterFrameNames) {
    // 이미터 틀: Emitter.SpawnRate → A.SpawnRate, StackContext.Rate → A.Rate, 쓰기 Emitter.X →
    // A.X, 엔진 이름은 둘째 마디 Emitter만 바뀐다(Engine.Module.X·Engine.StackContext.X 그대로).
    // 첫 마디가 이미터면 Emitter.Module.X는 A.Module.X다(모듈 별칭 없는 틀). 시스템 단계의
    // Engine.A. 읽기는 인스턴스 매개변수다(PUD130).
    ScriptEnv env;
    const PlumeCompiledScript compiled =
        AliasCompileInEmitter(env, nullptr, [](StageEmitterDoc& emitter) {
            AliasCopy(emitter.doc, emitter.map, "Output", emitter.update,
                      {"Emitter.SpawnRate", "StackContext.Rate", "Engine.Module.X",
                       "Engine.StackContext.X", "Engine.Emitter.Foo.Bar", "Emitter.Module.X"},
                      {"Emitter.R0", "Emitter.R1", "Emitter.R2", "Emitter.R3", "Emitter.R4",
                       "Emitter.R5"},
                      "float");
        });
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    for (const StringView name :
         {"A.SpawnRate", "A.Rate", "Engine.Module.X", "Engine.StackContext.X", "A.Module.X"}) {
        CHECK(StageUniform(compiled, name) != nullptr);
    }

    CHECK(FindParameter(compiled, "Engine.A.Foo.Bar") != nullptr);

    for (const StringView name : {"A.R0", "A.R1", "A.R2", "A.R3", "A.R4", "A.R5"}) {
        CHECK(StageWritten(env, compiled, name));
    }
}

TEST(PlumeCompiler_StageAliasModuleInEmitterFrame) {
    // 이미터 틀이 부른 모듈 M: Emitter.Module.X → A.M.X(첫 마디 이미터, 둘째 마디 모듈 별칭),
    // StackContext.Y → A.Y, 쓰기 Emitter.Out → A.Out.
    ScriptEnv env;
    ScriptDoc module(env);
    AliasReadModule(module, {"Emitter.Module.X", "StackContext.Y"}, {"Emitter.Out", "Emitter.Two"});
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), module);
    const PlumeCompiledScript compiled =
        AliasCompileInEmitter(env, &scripts, [](StageEmitterDoc& emitter) {
            const Guid call = ModuleCall(emitter.doc, "M", CallScriptId(1));
            emitter.doc.Connect(emitter.map, "Output", call, "Source");
            emitter.doc.Connect(call, "Dest", emitter.update, "Source");
        });
    REQUIRE(compiled.succeeded);
    CHECK(StageUniform(compiled, "A.M.X") != nullptr);
    CHECK(StageUniform(compiled, "A.Y") != nullptr);
    CHECK(StageWritten(env, compiled, "A.Out"));
    CHECK(StageWritten(env, compiled, "A.Two"));
}

TEST(PlumeCompiler_StageAliasEngineTableType) {
    // 엔진 표 타입 검사는 별칭 전 이름으로 한다: Engine.Emitter.NumParticles(int)는
    // Engine.A.NumParticles 매개변수(PUD130)이고 float로 읽으면 ConstantTypeMismatch다.
    ScriptEnv env;
    const PlumeCompiledScript good =
        AliasCompileInEmitter(env, nullptr, [](StageEmitterDoc& emitter) {
            AliasCopy(emitter.doc, emitter.map, "Output", emitter.update,
                      {"Engine.Emitter.NumParticles"}, {"Emitter.Count"}, "int");
        });
    REQUIRE(good.succeeded);
    const PlumeCompiledParameter* parameter = FindParameter(good, "Engine.A.NumParticles");
    REQUIRE(parameter != nullptr);
    CHECK(parameter->type == PlumeTypes::Int);
    CHECK(StageUniform(good, "Engine.A.NumParticles") == nullptr);

    const PlumeCompiledScript bad =
        AliasCompileInEmitter(env, nullptr, [](StageEmitterDoc& emitter) {
            AliasCopy(emitter.doc, emitter.map, "Output", emitter.update,
                      {"Engine.Emitter.NumParticles"}, {"Emitter.Count"}, "float");
        });
    REQUIRE(
        OnlyMessage(bad, PlumeCompileMessageCode::ConstantTypeMismatch, "Engine.A.NumParticles"));
}

TEST(PlumeCompiler_StageAliasRapidNames) {
    // 즉시 상수 이름: 시스템 틀 Constants.<이름>, 이미터 틀 Constants.A.<이름>(깊이 0 Module.X·깊이
    // 1 모듈 G의 Module.Accel).
    ScriptEnv env;
    ScriptDoc module(env);
    AliasReadModule(module, {"Module.Accel"}, {"StackContext.Accel"});
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), module);
    StageEmitterDoc emitterA(env);
    const Guid call = ModuleCall(emitterA.doc, "G", CallScriptId(1));
    emitterA.doc.Connect(emitterA.map, "Output", call, "Source");
    AliasCopy(emitterA.doc, call, "Dest", emitterA.update, {"Module.X"}, {"Emitter.X"}, "float");
    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitters = emitters;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid systemCall = ModuleCall(doc, "G", CallScriptId(1));
    doc.Connect(map, "Output", systemCall, "Source");
    const Guid get = doc.MapGet({{"Module.X", "float"}});
    const Guid set = doc.MapSet({{"System.X", "float"}});
    doc.Connect(systemCall, "Dest", get, "Source");
    doc.Connect(systemCall, "Dest", set, "Source");
    doc.Connect(get, "Module.X", set, "System.X");
    const Guid ref = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    StageChain(doc, set, "Dest", {ref}, output);
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    for (const StringView name : {"Constants.Module.X", "Constants.G.Accel", "Constants.A.Module.X",
                                  "Constants.A.G.Accel"}) {
        CHECK(StageUniform(compiled, name) != nullptr);
    }

    // 시스템 틀 모듈의 StackContext.Accel은 System.Accel이다.
    CHECK(StageWritten(env, compiled, "System.Accel"));
    CHECK(StageWritten(env, compiled, "A.Accel"));
}

TEST(PlumeCompiler_StageAliasAssignmentTargets) {
    // 이미터 틀 Assignment: 대상 Emitter.Rate의 읽기 이름은 SetRate.A.Rate(즉시 상수
    // Constants.A.SetRate.A.Rate), StackContext.Speed는 SetRate.A.Speed다. 쓰기는 A.Rate·A.Speed다.
    ScriptEnv env;
    const PlumeCompiledScript compiled =
        AliasCompileInEmitter(env, nullptr, [](StageEmitterDoc& emitter) {
            PlumeAssignmentNodeProperties properties(emitter.doc.env.allocator);
            properties.name = emitter.doc.env.Intern("SetRate");
            emitter.doc.env.Pins(properties.targets,
                                 {{"Emitter.Rate", "float"}, {"StackContext.Speed", "float"}});
            for (usize index = 0; index < 2; ++index) {
                PlumeAssignmentDefault fallback(emitter.doc.env.allocator);
                Need(fallback.value.TryAppend(FloatBytes({AliasDefault}).View()).IsOk() &&
                         properties.defaults.TryPushBack(Move(fallback)).IsOk(),
                     "assignment default failed");
            }

            const Guid assignment = emitter.doc.Add(PlumeNodeKind::Assignment, properties);
            emitter.doc.Connect(emitter.map, "Output", assignment, "Source");
            emitter.doc.Connect(assignment, "Dest", emitter.update, "Source");
        });
    REQUIRE(compiled.succeeded);
    CHECK(StageUniform(compiled, "Constants.A.SetRate.A.Rate") != nullptr);
    CHECK(StageUniform(compiled, "Constants.A.SetRate.A.Speed") != nullptr);
    CHECK(StageWritten(env, compiled, "A.Rate"));
    CHECK(StageWritten(env, compiled, "A.Speed"));
}

TEST(PlumeCompiler_StageAliasStandaloneEmitterStage) {
    // 혼자 컴파일하는 이미터 단계: 단계 틀이 이미터 틀이다(emitterName 별칭, 인스턴스 데이터셋).
    ScriptEnv env;
    for (const PlumeScriptRole role :
         {PlumeScriptRole::EmitterSpawn, PlumeScriptRole::EmitterUpdate}) {
        ScriptDoc doc(env);
        doc.emitterName = "A";
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(role);
        AliasCopy(doc, map, "Output", output, {"Emitter.Rate", "StackContext.Scale"},
                  {"Emitter.Out", "StackContext.Copy"}, "float");
        const PlumeCompiledScript compiled = doc.Compile(output, role);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(StageUniform(compiled, "A.Rate") != nullptr);
        CHECK(StageUniform(compiled, "A.Scale") != nullptr);
        CHECK(StageWritten(env, compiled, "A.Out"));
        CHECK(StageWritten(env, compiled, "A.Copy"));
    }
}

TEST(PlumeCompiler_StageAliasParticleEmitterName) {
    // emitterName 입자 단계: Emitter.Age → Fountain.Age uniform,
    // Engine.Emitter.TotalSpawnedParticles → Engine.Fountain.TotalSpawnedParticles. emitterName이
    // 비면 바꾸지 않는다.
    ScriptEnv env;
    for (const bool named : {true, false}) {
        ScriptDoc doc(env);
        doc.emitterName = named ? AliasEmitter : StringView();
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get =
            doc.MapGet({{"Emitter.Age", "float"}, {"Engine.Emitter.TotalSpawnedParticles", "int"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}, {"Particles.Count", "int"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, "Emitter.Age", set, "Particles.Age");
        doc.Connect(get, "Engine.Emitter.TotalSpawnedParticles", set, "Particles.Count");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(StageUniform(compiled, named ? "Fountain.Age" : "Emitter.Age") != nullptr);
        CHECK(StageUniform(compiled, named ? "Engine.Fountain.TotalSpawnedParticles"
                                           : "Engine.Emitter.TotalSpawnedParticles") != nullptr);
    }
}

} // namespace rocks::plume_compiler_test
