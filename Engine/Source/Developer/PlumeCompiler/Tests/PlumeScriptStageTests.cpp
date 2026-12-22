#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Guid.h>
#include <TestSupport/Test.h>

// PU4e1 시스템·이미터 단계 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md, 시험 목록 06.12.12절): 인스턴스 데이터셋 실행, Plume.EmitterRef
// 펼치기 순서·통과, 이미터 경계 가리기, EmitterRef 음성.
namespace rocks::plume_compiler_test {

namespace {

constexpr float StageDeltaTime = 0.5f;
constexpr float StageMassDefault = 7.0f;
constexpr float StageWrittenA = 2.0f;
constexpr float StageOldValue = 9.0f;
constexpr float StageModuleValue = 5.0f;
constexpr float StageWriterValue = 6.0f;
constexpr float StageTransientValue = 3.0f;
constexpr float StageSeenValue = 8.0f;
constexpr float StageReadDefault = 4.0f;
constexpr float StageSystemValue = 1.5f;

float StageAgeIn(usize row) noexcept {
    return static_cast<float>(row) + 0.25f;
}

// Module.Out = StageWriterValue를 쓰는 모듈 문서다.
void StageWriterModule(ScriptDoc& callee) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid set = callee.MapSet({{"Module.Out", "float"}});
    callee.SetValue(set, "Module.Out", FloatBytes({StageWriterValue}));
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(set, "Dest", shell.output, "Source");
}

// B 이미터 갱신: reads(기본값 StageReadDefault)를 Emitter.Got<i>에 옮긴다.
void StageCopyReads(StageEmitterDoc& emitter, std::initializer_list<StringView> reads,
                    std::initializer_list<StringView> targets) noexcept {
    PlumePinListProperties getProperties(emitter.doc.env.allocator);
    PlumePinListProperties setProperties(emitter.doc.env.allocator);
    for (const StringView read : reads) {
        emitter.doc.env.Pins(getProperties.outputs, {{read, "float"}});
    }

    for (const StringView target : targets) {
        emitter.doc.env.Pins(setProperties.inputs, {{target, "float"}});
    }

    const Guid get = emitter.doc.Add(PlumeNodeKind::MapGet, getProperties);
    const Guid set = emitter.doc.Add(PlumeNodeKind::MapSet, setProperties);
    emitter.doc.Connect(emitter.map, "Output", get, "Source");
    emitter.doc.Connect(emitter.map, "Output", set, "Source");
    const StringView* target = targets.begin();
    for (const StringView read : reads) {
        StringBuilder<> defaultPin(TestAllocator());
        Need(static_cast<bool>(defaultPin.TryAppend(read)) &&
                 static_cast<bool>(defaultPin.TryAppend(" Default")),
             "default pin name failed");
        emitter.doc.SetValue(get, defaultPin.View(), FloatBytes({StageReadDefault}));
        emitter.doc.Connect(get, read, set, *target);
        ++target;
    }

    emitter.doc.Connect(set, "Dest", emitter.update, "Source");
}

} // namespace

TEST(PlumeCompiler_StageSystemUpdateAge) {
    // 시스템 갱신: 인스턴스 행마다 System.Age = 앞 프레임 값 + Engine.DeltaTime.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"System.Age", "float"}, {"Engine.DeltaTime", "float"}});
    const Guid add = doc.Op("Numeric::Add");
    const Guid set = doc.MapSet({{"System.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "System.Age", add, "A");
    doc.Connect(get, "Engine.DeltaTime", add, "B");
    doc.Connect(add, "Result", set, "System.Age");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {{env.Intern("System.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::SystemUpdate, attributes);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    REQUIRE(compiled.particleLayout.VariableCount() == 1);
    CHECK(compiled.particleLayout.Variable(0).name == "System.Age");
    ScriptRun run(compiled, StageRows);
    for (usize row = 0; row < StageRows; ++row) {
        run.SetFloat("System.Age", 0, row, StageAgeIn(row));
    }

    run.SetUniform("Engine.DeltaTime", 0, FloatBits(StageDeltaTime));
    const PlumeVmExecutionReport report = run.Execute();
    // 인스턴스 데이터셋에는 남김 mask가 없다(모든 행이 남는다).
    CHECK(report.outputCount[0] == static_cast<int32>(StageRows));
    for (usize row = 0; row < StageRows; ++row) {
        CHECK(run.OutFloat("System.Age", 0, row) == StageAgeIn(row) + StageDeltaTime);
    }
}

TEST(PlumeCompiler_StageSystemSpawnDefaults) {
    // 시스템 생성: layout에 있고 아직 쓰지 않은 인스턴스 읽기는 기본값 핀 값이고 떨어진 값
    // 기록이 남는다(같은 이름 두 번째 읽기·커밋도 그 값). 읽지 않은 요청 속성은 0이다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid first = doc.MapGet({{"System.Mass", "float"}});
    const Guid second = doc.MapGet({{"System.Mass", "float"}});
    const Guid setOut = doc.MapSet({{"System.Out", "float"}});
    const Guid setCopy = doc.MapSet({{"System.Copy", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::SystemSpawn);
    doc.SetValue(first, "System.Mass Default", FloatBytes({StageMassDefault}));
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(map, "Output", setOut, "Source");
    doc.Connect(first, "System.Mass", setOut, "System.Out");
    doc.Connect(setOut, "Dest", second, "Source");
    doc.Connect(setOut, "Dest", setCopy, "Source");
    doc.Connect(second, "System.Mass", setCopy, "System.Copy");
    doc.Connect(setCopy, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {{env.Intern("System.Mass"), PlumeTypes::Float},
                                               {env.Intern("System.Other"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::SystemSpawn, attributes);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(compiled.uniforms.IsEmpty());
    CHECK(compiled.parameters.IsEmpty());
    ScriptRun run(compiled, StageRows);
    run.Execute();
    for (usize row = 0; row < StageRows; ++row) {
        CHECK(run.OutFloat("System.Out", 0, row) == StageMassDefault);
        CHECK(run.OutFloat("System.Copy", 0, row) == StageMassDefault);
        CHECK(run.OutFloat("System.Mass", 0, row) == StageMassDefault);
        CHECK(run.OutFloat("System.Other", 0, row) == 0.0f);
    }
}

TEST(PlumeCompiler_StageSystemReadsOutsideLayoutAreUniforms) {
    // layout에 없는 인스턴스 이름 읽기는 uniform이다(근원은 합성이 정한다 — PU4e2).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"System.Scale", "float"}, {"Emitter.Rate", "float"}});
    const Guid add = doc.Op("Numeric::Add");
    const Guid set = doc.MapSet({{"System.Out", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "System.Scale", add, "A");
    doc.Connect(get, "Emitter.Rate", add, "B");
    doc.Connect(add, "Result", set, "System.Out");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(StageUniform(compiled, "System.Scale") != nullptr);
    // 이미터 이름이 없는 시스템 틀의 Emitter.X는 그대로다.
    CHECK(StageUniform(compiled, "Emitter.Rate") != nullptr);
    CHECK(StageWritten(env, compiled, "System.Out"));
}

TEST(PlumeCompiler_StageEmitterRefOrder) {
    // EmitterRef는 slot 순서가 아니라 사슬 순서로 펼친다: B 틀이 A 틀이 이 프레임에 쓴 A.Value를
    // 읽는다(앞 프레임 값이 아니다). 이미터 틀의 맵 뿌리는 InputMap, OutputMap은 이미터 출력
    // 맵이다.
    ScriptEnv env;
    StageEmitterDoc emitterA(env);
    emitterA.WriteFloat(emitterA.update, "Emitter.Value", StageWrittenA);
    StageEmitterDoc emitterB(env);
    StageCopyReads(emitterB, {"A.Value"}, {"Emitter.Value"});
    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A"), emitterB.Entry(2, "B")};
    ScriptDoc doc(env);
    doc.emitters = emitters;
    const Guid refA = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid refB = StageEmitterRef(doc, StageEmitterId(2), PlumeScriptRole::EmitterUpdate);
    const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {refA, refB});
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(StageWritten(env, compiled, "A.Value"));
    CHECK(StageWritten(env, compiled, "B.Value"));
    ScriptRun run(compiled, StageRows);
    for (usize row = 0; row < StageRows; ++row) {
        run.SetFloat("A.Value", 0, row, StageOldValue);
        run.SetFloat("B.Value", 0, row, StageOldValue);
    }

    run.Execute();
    for (usize row = 0; row < StageRows; ++row) {
        CHECK(run.OutFloat("A.Value", 0, row) == StageWrittenA);
        CHECK(run.OutFloat("B.Value", 0, row) == StageWrittenA);
    }
}

TEST(PlumeCompiler_StageEmitterRefSpawnUsesSpawnChain) {
    // SystemSpawn은 이미터의 EmitterSpawn 출력 사슬을 펼친다.
    ScriptEnv env;
    StageEmitterDoc emitterA(env);
    emitterA.WriteFloat(emitterA.spawn, "Emitter.Born", StageWrittenA);
    emitterA.WriteFloat(emitterA.update, "Emitter.Updated", StageWrittenA);
    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
    ScriptDoc doc(env);
    doc.emitters = emitters;
    const Guid ref = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterSpawn);
    const Guid output = StageSystem(doc, PlumeScriptRole::SystemSpawn, {ref});
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemSpawn);
    REQUIRE(compiled.succeeded);
    CHECK(StageWritten(env, compiled, "A.Born"));
    CHECK(!StageWritten(env, compiled, "A.Updated"));
}

TEST(PlumeCompiler_StageEmitterRefPassThrough) {
    // 비활성 EmitterRef 노드와 비활성 이미터는 통과 쌍이다(노드가 없어도 EmitterRefMissing 없음).
    ScriptEnv env;
    StageEmitterDoc emitterA(env);
    emitterA.WriteFloat(emitterA.update, "Emitter.Value", StageWrittenA);
    StageEmitterDoc emitterB(env);
    emitterB.WriteFloat(emitterB.update, "Emitter.Value", StageWrittenA);
    PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A"), emitterB.Entry(2, "B"),
                                    PlumeStageEmitter{}};
    emitters[1].enabled = false;
    emitters[2].id = StageEmitterId(3);
    emitters[2].name = "C";
    emitters[2].enabled = false;
    ScriptDoc doc(env);
    doc.emitters = emitters;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"System.X", "float"}});
    doc.SetValue(set, "System.X", FloatBytes({StageSystemValue}));
    doc.Connect(map, "Output", set, "Source");
    const Guid refA = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid refB = StageEmitterRef(doc, StageEmitterId(2), PlumeScriptRole::EmitterUpdate);
    doc.Disable(refA);
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    StageChain(doc, set, "Dest", {refA, refB}, output);
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(StageWritten(env, compiled, "System.X"));
    CHECK(!StageWritten(env, compiled, "A.Value"));
    CHECK(!StageWritten(env, compiled, "B.Value"));
    ScriptRun run(compiled, StageRows);
    run.Execute();
    CHECK(run.OutFloat("System.X", 0, 0) == StageSystemValue);
}

TEST(PlumeCompiler_StageEmitterBoundaryMasking) {
    // 시스템 틀 Module.X 쓰기는 이미터 틀이 못 읽고(즉시 상수 uniform이 된다), A 틀 안 모듈
    // 출력 Writer.Out·Transient.T는 B가 못 읽는다(기본값). A가 쓴 A.Seen은 B가 읽는다.
    ScriptEnv env;
    ScriptDoc writer(env);
    StageWriterModule(writer);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), writer);
    StageEmitterDoc emitterA(env);
    const Guid call = ModuleCall(emitterA.doc, "Writer", CallScriptId(1));
    const Guid getA = emitterA.doc.MapGet({{"Module.X", "float"}});
    const Guid setA = emitterA.doc.MapSet(
        {{"Emitter.SawModule", "float"}, {"Transient.T", "float"}, {"Emitter.Seen", "float"}});
    emitterA.doc.SetValue(setA, "Transient.T", FloatBytes({StageTransientValue}));
    emitterA.doc.SetValue(setA, "Emitter.Seen", FloatBytes({StageSeenValue}));
    emitterA.doc.Connect(emitterA.map, "Output", call, "Source");
    emitterA.doc.Connect(emitterA.map, "Output", getA, "Source");
    emitterA.doc.Connect(call, "Dest", setA, "Source");
    emitterA.doc.Connect(getA, "Module.X", setA, "Emitter.SawModule");
    emitterA.doc.Connect(setA, "Dest", emitterA.update, "Source");
    StageEmitterDoc emitterB(env);
    StageCopyReads(emitterB, {"Writer.Out", "Transient.T", "A.Seen"},
                   {"Emitter.GotWriter", "Emitter.GotTransient", "Emitter.GotSeen"});
    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A"), emitterB.Entry(2, "B")};
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitters = emitters;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"Module.X", "float"}});
    doc.SetValue(set, "Module.X", FloatBytes({StageModuleValue}));
    doc.Connect(map, "Output", set, "Source");
    const Guid refA = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid refB = StageEmitterRef(doc, StageEmitterId(2), PlumeScriptRole::EmitterUpdate);
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    StageChain(doc, set, "Dest", {refA, refB}, output);
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    // 가린 쓰기는 없는 것처럼 읽는다: 깊이 0 Module.X는 이미터 틀 즉시 상수다.
    REQUIRE(StageUniform(compiled, "Constants.A.Module.X") != nullptr);
    ScriptRun run(compiled, StageRows);
    run.Execute();
    CHECK(run.OutFloat("A.SawModule", 0, 0) == 0.0f);
    CHECK(run.OutFloat("B.GotWriter", 0, 0) == StageReadDefault);
    CHECK(run.OutFloat("B.GotTransient", 0, 0) == StageReadDefault);
    CHECK(run.OutFloat("B.GotSeen", 0, 0) == StageSeenValue);
}

TEST(PlumeCompiler_StageEmitterMasksSameModuleName) {
    // 시스템 틀 Writer 호출이 쓴 Writer.Out(Module.Out의 별칭)은 모듈 매개변수라 이미터 틀 입구에서
    // 늘 가려진다(UE IsAliasedModuleParameter). 시스템 틀이 Writer.Out을 직접 쓰면 A 틀이 같은 이름
    // 모듈을 부를 때만 함께 가려진다(UE도 이름공간만 본다 — 주의), 부르지 않으면 B가 읽는다.
    ScriptEnv env;
    ScriptDoc writer(env);
    StageWriterModule(writer);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), writer);
    for (const bool emitterCalls : {true, false}) {
        for (const bool systemCalls : {true, false}) {
            StageEmitterDoc emitterA(env);
            if (emitterCalls) {
                const Guid call = ModuleCall(emitterA.doc, "Writer", CallScriptId(1));
                emitterA.doc.Connect(emitterA.map, "Output", call, "Source");
                emitterA.doc.Connect(call, "Dest", emitterA.update, "Source");
            } else {
                emitterA.doc.Connect(emitterA.map, "Output", emitterA.update, "Source");
            }

            StageEmitterDoc emitterB(env);
            StageCopyReads(emitterB, {"Writer.Out"}, {"Emitter.Got"});
            const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A"), emitterB.Entry(2, "B")};
            ScriptDoc doc(env);
            doc.scripts = &scripts;
            doc.emitters = emitters;
            const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
            Guid front;
            if (systemCalls) {
                front = ModuleCall(doc, "Writer", CallScriptId(1));
            } else {
                front = doc.MapSet({{"Writer.Out", "float"}});
                doc.SetValue(front, "Writer.Out", FloatBytes({StageWriterValue}));
            }

            doc.Connect(map, "Output", front, "Source");
            const Guid refA =
                StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
            const Guid refB =
                StageEmitterRef(doc, StageEmitterId(2), PlumeScriptRole::EmitterUpdate);
            const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
            StageChain(doc, front, "Dest", {refA, refB}, output);
            const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
            REQUIRE(compiled.succeeded);
            ScriptRun run(compiled, StageRows);
            run.Execute();
            const bool masked = systemCalls || emitterCalls;
            CHECK(run.OutFloat("B.Got", 0, 0) == (masked ? StageReadDefault : StageWriterValue));
        }
    }
}

TEST(PlumeCompiler_StageEmitterRefRoleMismatch) {
    // SystemUpdate 단계의 EmitterSpawn 역할 노드는 InvalidNodeProperties다.
    ScriptEnv env;
    StageEmitterDoc emitterA(env);
    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
    ScriptDoc doc(env);
    doc.emitters = emitters;
    const Guid ref = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterSpawn);
    const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {ref});
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    // 속성 오류 하나뿐이다(같은 원인의 EmitterRefMissing을 겹쳐 내지 않는다).
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidNodeProperties, StringView()));
    CHECK(compiled.messages[0].node == ref);
}

TEST(PlumeCompiler_StageEmitterRefOutsideSystemStage) {
    // 입자 단계와 이미터 틀 안의 EmitterRef는 UnsupportedNode다.
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const Guid ref = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        StageChain(doc, map, "Output", {ref}, output);
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(
            OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedNode, "Plume.EmitterRef"));
        CHECK(compiled.messages[0].node == ref);
    }

    {
        StageEmitterDoc emitterA(env);
        const Guid inner =
            StageEmitterRef(emitterA.doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
        StageChain(emitterA.doc, emitterA.map, "Output", {inner}, emitterA.update);
        const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
        ScriptDoc doc(env);
        doc.emitters = emitters;
        const Guid ref = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
        const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {ref});
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
        REQUIRE(
            OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedNode, "Plume.EmitterRef"));
        CHECK(compiled.messages[0].node == inner);
    }
}

TEST(PlumeCompiler_StageEmitterNotFound) {
    // emitters에 없는 id는 EmitterNotFound(subject id 글)다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid ref = StageEmitterRef(doc, StageEmitterId(9), PlumeScriptRole::EmitterUpdate);
    const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {ref});
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.messages.Size() == 1);
    CHECK(!compiled.succeeded);
    CHECK(compiled.messages[0].code == PlumeCompileMessageCode::EmitterNotFound);
    CHECK(compiled.messages[0].node == ref);
    StringBuilder<> idText(TestAllocator());
    REQUIRE(static_cast<bool>(Formatter<Guid>::Format(idText, StageEmitterId(9), StringView())));
    CHECK(compiled.messages[0].subject.View() == idText.View());
}

TEST(PlumeCompiler_StageDuplicateEmitterRef) {
    // 같은 이미터를 두 번 낮추면 뒤(사슬 아래쪽) 노드가 DuplicateEmitterRef다.
    ScriptEnv env;
    StageEmitterDoc emitterA(env);
    emitterA.WriteFloat(emitterA.update, "Emitter.Value", StageWrittenA);
    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
    ScriptDoc doc(env);
    doc.emitters = emitters;
    const Guid first = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid second = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {first, second});
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::DuplicateEmitterRef, "A"));
    CHECK(compiled.messages[0].node == second);
}

TEST(PlumeCompiler_StageEmitterRefMissing) {
    // 노드가 없는 활성 이미터는 EmitterRefMissing(노드 자리 없음)이다.
    ScriptEnv env;
    StageEmitterDoc emitterA(env);
    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
    ScriptDoc doc(env);
    doc.emitters = emitters;
    const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {});
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::EmitterRefMissing, "A"));
    CHECK(compiled.messages[0].node == Guid{});
}

TEST(PlumeCompiler_StageEmitterOutputMissing) {
    // 이미터 출력 노드가 없거나 역할이 다르면 OutputNodeMissing(자리 EmitterRef, subject 이름)이다.
    ScriptEnv env;
    for (const bool wrongRole : {false, true}) {
        StageEmitterDoc emitterA(env);
        PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
        emitters[0].updateOutput = wrongRole ? emitterA.spawn : Guid{};
        ScriptDoc doc(env);
        doc.emitters = emitters;
        const Guid ref = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
        const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {ref});
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::OutputNodeMissing, "A"));
        CHECK(compiled.messages[0].node == ref);
    }
}

TEST(PlumeCompiler_StageEmitterCallKeepsDepth) {
    // 이미터 틀은 호출 깊이를 늘리지 않는다: 이미터 그래프가 부른 모듈(깊이 1)의 Module.Accel은
    // 즉시 상수 Constants.A.Gravity.Accel이다.
    ScriptEnv env;
    ScriptDoc module(env);
    const ModuleShell shell = MakeModuleShell(module);
    const Guid get = module.MapGet({{"Module.Accel", "float"}});
    const Guid set = module.MapSet({{"Emitter.Accel", "float"}});
    module.Connect(shell.map, "Output", get, "Source");
    module.Connect(shell.map, "Output", set, "Source");
    module.Connect(get, "Module.Accel", set, "Emitter.Accel");
    module.Connect(set, "Dest", shell.output, "Source");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), module);
    StageEmitterDoc emitterA(env);
    const Guid call = ModuleCall(emitterA.doc, "Gravity", CallScriptId(1));
    emitterA.doc.Connect(emitterA.map, "Output", call, "Source");
    emitterA.doc.Connect(call, "Dest", emitterA.update, "Source");
    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitters = emitters;
    const Guid ref = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {ref});
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    REQUIRE(StageUniform(compiled, "Constants.A.Gravity.Accel") != nullptr);
    CHECK(StageWritten(env, compiled, "A.Accel"));
    ScriptRun run(compiled, StageRows);
    run.SetUniform("Constants.A.Gravity.Accel", 0, FloatBits(StageDeltaTime));
    run.Execute();
    CHECK(run.OutFloat("A.Accel", 0, 0) == StageDeltaTime);
}

} // namespace rocks::plume_compiler_test
