#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeCompileUsage.h>
#include <Plume/PlumeScriptContext.h>
#include <TestSupport/Test.h>

// PU4e1 컴파일 상수 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// 컴파일 상수, 시험 목록 06.12.12절 — UE GetLiteralConstantVariable): 이미터 표지, 대상, 용도·문맥,
// 디버그 상태, 시뮬레이션 위치, Plume.UsageSelect, Engine.Emitter.ID, DataInstance.Alive.
namespace rocks::plume_compiler_test {

namespace {

constexpr float ConstantTrue = 1.0f;
constexpr float ConstantFalse = 0.0f;
constexpr float ConstantOwnerX = 3.0f;
constexpr float ConstantCaseParticle = 10.0f;
constexpr float ConstantCaseEmitter = 20.0f;
constexpr float ConstantCaseSystem = 30.0f;

// 맵 끝 핀 하나다(노드·핀 이름).
struct ConstantEnd {
    Guid node;
    StringView pin;
};

// from → get{name bool} → If(참 1·거짓 0) → set{target float} → to다.
void ConstantBoolChain(ScriptDoc& doc, ConstantEnd from, ConstantEnd to, StringView name,
                       StringView target) noexcept {
    const Guid get = doc.MapGet({{name, "bool"}});
    PlumePinListProperties properties(doc.env.allocator);
    doc.env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid branch = doc.Add(PlumeNodeKind::If, properties);
    doc.SetValue(branch, "Value if True", FloatBytes({ConstantTrue}));
    doc.SetValue(branch, "Value if False", FloatBytes({ConstantFalse}));
    const Guid set = doc.MapSet({{target, "float"}});
    doc.Connect(from.node, from.pin, get, "Source");
    doc.Connect(from.node, from.pin, set, "Source");
    doc.Connect(get, name, branch, "Condition");
    doc.Connect(branch, "Value", set, target);
    doc.Connect(set, "Dest", to.node, to.pin);
}

// from → get{name type} → set{target type} → to다.
void ConstantCopyChain(ScriptDoc& doc, ConstantEnd from, ConstantEnd to, StringView name,
                       StringView type, StringView target) noexcept {
    const Guid get = doc.MapGet({{name, type}});
    const Guid set = doc.MapSet({{target, type}});
    doc.Connect(from.node, from.pin, get, "Source");
    doc.Connect(from.node, from.pin, set, "Source");
    doc.Connect(get, name, set, target);
    doc.Connect(set, "Dest", to.node, to.pin);
}

// 입자 갱신에서 bool 상수 name을 Particles.Out으로 옮긴 값이다(uniform이 있으면 실패).
float ConstantParticleBool(ScriptEnv& env, StringView name, bool localSpace, bool determinism,
                           bool interpolated) noexcept {
    ScriptDoc doc(env);
    doc.localSpace = localSpace;
    doc.determinism = determinism;
    doc.interpolatedSpawn = interpolated;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    ConstantBoolChain(doc, {map, "Output"}, {output, "Source"}, name, "Particles.Out");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    Need(compiled.succeeded && compiled.uniforms.IsEmpty(), "constant was not folded");
    ScriptRun run(compiled, StageRows);
    run.Execute();
    return run.OutFloat("Particles.Out", 0, 0);
}

// role 단계에서 enum 상수 name(type)을 target 속성에 옮긴 int 값이다(혼자 컴파일하는 이미터
// 단계는 emitterName A).
int32 ConstantStageEnum(ScriptEnv& env, PlumeScriptRole role, StringView name, StringView type,
                        StringView target, StringView column) noexcept {
    ScriptDoc doc(env);
    if (role == PlumeScriptRole::EmitterSpawn || role == PlumeScriptRole::EmitterUpdate) {
        doc.emitterName = "A";
    }

    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(role);
    ConstantCopyChain(doc, {map, "Output"}, {output, "Source"}, name, type, target);
    const PlumeCompiledScript compiled = doc.Compile(output, role);
    Need(compiled.succeeded && compiled.uniforms.IsEmpty(), "enum constant was not folded");
    ScriptRun run(compiled, StageRows);
    run.Execute();
    return run.OutInt(column, 0, 0);
}

} // namespace

TEST(PlumeCompiler_StageConstantEmitterFlags) {
    // Emitter.LocalSpace·Determinism·InterpolatedSpawn은 요청 표지 값(대소문자 무시),
    // OverrideGlobalSpawnCountScale은 늘 거짓이다.
    ScriptEnv env;
    for (const bool value : {true, false}) {
        const float expected = value ? ConstantTrue : ConstantFalse;
        CHECK(ConstantParticleBool(env, "Emitter.LocalSpace", value, false, false) == expected);
        CHECK(ConstantParticleBool(env, "Emitter.Localspace", value, false, false) == expected);
        CHECK(ConstantParticleBool(env, "Emitter.Determinism", false, value, false) == expected);
        CHECK(ConstantParticleBool(env, "Emitter.InterpolatedSpawn", false, false, value) ==
              expected);
        CHECK(ConstantParticleBool(env, "Emitter.OverrideGlobalSpawnCountScale", value, value,
                                   value) == ConstantFalse);
    }
}

TEST(PlumeCompiler_StageConstantTypeMustMatch) {
    // 타입이 다르면 상수로 접지 않고 보통 읽기로 간다: 엔진 표 타입(bool)과 달라
    // ConstantTypeMismatch다(int Emitter.LocalSpace).
    ScriptEnv env;
    ScriptDoc doc(env);
    doc.localSpace = true;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    ConstantCopyChain(doc, {map, "Output"}, {output, "Source"}, "Emitter.LocalSpace", "int",
                      "Particles.Flag");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    CHECK(!compiled.succeeded);
    const PlumeCompileMessage* mismatch =
        StageMessage(compiled, PlumeCompileMessageCode::ConstantTypeMismatch);
    REQUIRE(mismatch != nullptr);
    CHECK(mismatch->subject.View() == "Emitter.LocalSpace");
}

TEST(PlumeCompiler_StageConstantFrameFlags) {
    // 이미터 틀은 그 이미터 표지, 시스템 틀은 거짓이다(이미터가 없다).
    ScriptEnv env;
    StageEmitterDoc emitterA(env);
    ConstantBoolChain(emitterA.doc, {emitterA.map, "Output"}, {emitterA.update, "Source"},
                      "Emitter.LocalSpace", "Emitter.Local");
    PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
    emitters[0].localSpace = true;
    ScriptDoc doc(env);
    doc.emitters = emitters;
    doc.localSpace = true;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid ref = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    ConstantBoolChain(doc, {map, "Output"}, {ref, "InputMap"}, "Emitter.LocalSpace",
                      "System.Local");
    doc.Connect(ref, "OutputMap", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.uniforms.IsEmpty());
    CHECK(compiled.parameters.IsEmpty());
    ScriptRun run(compiled, StageRows);
    run.Execute();
    CHECK(run.OutFloat("System.Local", 0, 0) == ConstantFalse);
    CHECK(run.OutFloat("A.Local", 0, 0) == ConstantTrue);
}

TEST(PlumeCompiler_StageConstantUsageAndContext) {
    // Script.Usage는 단계 역할(생성 0·갱신 1), Script.Context는 틀 문맥(시스템 0·이미터 1·입자 2),
    // Emitter.SimulationTarget은 0, Function.DebugState는 NoDebug다.
    ScriptEnv env;
    struct Case {
        PlumeScriptRole role;
        StringView target;
        StringView column;
        int32 usage;
        int32 context;
    };

    const Case cases[] = {{PlumeScriptRole::ParticleSpawn, "Particles.V", "Particles.V", 0, 2},
                          {PlumeScriptRole::ParticleUpdate, "Particles.V", "Particles.V", 1, 2},
                          {PlumeScriptRole::SystemSpawn, "System.V", "System.V", 0, 0},
                          {PlumeScriptRole::SystemUpdate, "System.V", "System.V", 1, 0},
                          {PlumeScriptRole::EmitterSpawn, "Emitter.V", "A.V", 0, 1},
                          {PlumeScriptRole::EmitterUpdate, "Emitter.V", "A.V", 1, 1}};
    for (const Case& entry : cases) {
        CHECK(ConstantStageEnum(env, entry.role, "Script.Usage", "PlumeCompileUsage", entry.target,
                                entry.column) == entry.usage);
        CHECK(ConstantStageEnum(env, entry.role, "Script.Context", "PlumeScriptContext",
                                entry.target, entry.column) == entry.context);
        CHECK(ConstantStageEnum(env, entry.role, "Emitter.SimulationTarget", "PlumeSimTarget",
                                entry.target, entry.column) == 0);
        CHECK(ConstantStageEnum(env, entry.role, "Function.DebugState", "PlumeFunctionDebugState",
                                entry.target, entry.column) == 0);
    }
}

TEST(PlumeCompiler_StageConstantContextInFrames) {
    // 이미터 틀은 Emitter 문맥, 그 틀이 부른 모듈도 같은 문맥이다.
    ScriptEnv env;
    ScriptDoc module(env);
    const ModuleShell shell = MakeModuleShell(module);
    ConstantCopyChain(module, {shell.map, "Output"}, {shell.output, "Source"}, "Script.Context",
                      "PlumeScriptContext", "Emitter.CallContext");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), module);
    StageEmitterDoc emitterA(env);
    const Guid call = ModuleCall(emitterA.doc, "M", CallScriptId(1));
    emitterA.doc.Connect(emitterA.map, "Output", call, "Source");
    ConstantCopyChain(emitterA.doc, {call, "Dest"}, {emitterA.update, "Source"}, "Script.Context",
                      "PlumeScriptContext", "Emitter.Context");

    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitters = emitters;
    const Guid ref = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {ref});
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, StageRows);
    run.Execute();
    CHECK(run.OutInt("A.Context", 0, 0) == static_cast<int32>(PlumeScriptContext::Emitter));
    CHECK(run.OutInt("A.CallContext", 0, 0) == static_cast<int32>(PlumeScriptContext::Emitter));
}

TEST(PlumeCompiler_StageConstantWrittenStillConstant) {
    // 컴파일 상수 이름에 쓴 뒤 읽어도 상수다(UE와 같다).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid write = doc.MapSet({{"Script.Context", "PlumeScriptContext"}});
    doc.SetValue(write, "Script.Context", IntBytes({0}));
    doc.Connect(map, "Output", write, "Source");
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    ConstantCopyChain(doc, {write, "Dest"}, {output, "Source"}, "Script.Context",
                      "PlumeScriptContext", "Particles.C");

    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, StageRows);
    run.Execute();
    CHECK(run.OutInt("Particles.C", 0, 0) == static_cast<int32>(PlumeScriptContext::Particle));
}

TEST(PlumeCompiler_StageConstantSimulationPosition) {
    // 맵 읽기 Engine.Emitter.SimulationPosition: 로컬 공간이면 0 벡터, 아니면 Engine.Owner.Position
    // uniform. Input 노드는 로컬 공간이 아니면 그 이름 그대로다. 속성 기본값 근원도 로컬 공간이면
    // 0.
    ScriptEnv env;
    for (const bool local : {true, false}) {
        ScriptDoc doc(env);
        doc.localSpace = local;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid input =
            doc.Input("Engine.Emitter.SimulationPosition", "position", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Engine.Emitter.SimulationPosition", "position"}});
        const Guid set =
            doc.MapSet({{"Particles.Read", "position"}, {"Particles.Pin", "position"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, "Engine.Emitter.SimulationPosition", set, "Particles.Read");
        doc.Connect(input, "Output", set, "Particles.Pin");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.Position"), PlumeTypes::Position}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
        REQUIRE(compiled.succeeded);
        if (local) {
            CHECK(compiled.uniforms.IsEmpty());
            CHECK(compiled.parameters.IsEmpty());
        } else {
            CHECK(StageUniform(compiled, "Engine.Owner.Position") != nullptr);
            CHECK(StageUniform(compiled, "Engine.Emitter.SimulationPosition") != nullptr);
        }

        ScriptRun run(compiled, StageRows);
        if (!local) {
            run.SetUniform("Engine.Owner.Position", 0, FloatBits(ConstantOwnerX));
            run.SetUniform("Engine.Emitter.SimulationPosition", 0, FloatBits(ConstantOwnerX));
        }

        run.Execute();
        const float expected = local ? 0.0f : ConstantOwnerX;
        CHECK(run.OutFloat("Particles.Read", 0, 0) == expected);
        CHECK(run.OutFloat("Particles.Pin", 0, 0) == expected);
        CHECK(run.OutFloat("Particles.Position", 0, 0) == expected);
    }
}

TEST(PlumeCompiler_StageConstantInputNode) {
    // 단계 틀 Parameter Input 노드도 컴파일 상수다(UE GetParameter).
    ScriptEnv env;
    for (const bool value : {true, false}) {
        ScriptDoc doc(env);
        doc.determinism = value;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid input = doc.Input("Emitter.Determinism", "bool", PlumeInputUsage::Parameter);
        PlumePinListProperties properties(env.allocator);
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid branch = doc.Add(PlumeNodeKind::If, properties);
        doc.SetValue(branch, "Value if True", FloatBytes({ConstantTrue}));
        doc.SetValue(branch, "Value if False", FloatBytes({ConstantFalse}));
        const Guid set = doc.MapSet({{"Particles.Out", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(input, "Output", branch, "Condition");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(branch, "Value", set, "Particles.Out");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.uniforms.IsEmpty());
        CHECK(compiled.parameters.IsEmpty());
        ScriptRun run(compiled, StageRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == (value ? ConstantTrue : ConstantFalse));
    }
}

TEST(PlumeCompiler_StageUsageSelectByFrame) {
    // Plume.UsageSelect는 틀 문맥으로 고른다(입자·이미터 틀·시스템 틀).
    ScriptEnv env;
    const auto addSelect = [&env](ScriptDoc& doc) {
        PlumePinListProperties properties(env.allocator);
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid choose = doc.Add(PlumeNodeKind::UsageSelect, properties);
        doc.SetValue(choose, "Value if Particle", FloatBytes({ConstantCaseParticle}));
        doc.SetValue(choose, "Value if Emitter", FloatBytes({ConstantCaseEmitter}));
        doc.SetValue(choose, "Value if System", FloatBytes({ConstantCaseSystem}));
        return choose;
    };

    const auto writeSelect = [&addSelect](ScriptDoc& doc, Guid map, Guid output,
                                          StringView target) {
        const Guid choose = addSelect(doc);
        const Guid set = doc.MapSet({{target, "float"}});
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(choose, "Value", set, target);
        doc.Connect(set, "Dest", output, "Source");
    };

    {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        writeSelect(doc, map, output, "Particles.Out");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, StageRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == ConstantCaseParticle);
    }

    StageEmitterDoc emitterA(env);
    writeSelect(emitterA.doc, emitterA.map, emitterA.update, "Emitter.Out");
    const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A")};
    ScriptDoc doc(env);
    doc.emitters = emitters;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid choose = addSelect(doc);
    const Guid set = doc.MapSet({{"System.Out", "float"}});
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(choose, "Value", set, "System.Out");
    const Guid ref = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    StageChain(doc, set, "Dest", {ref}, output);
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, StageRows);
    run.Execute();
    CHECK(run.OutFloat("System.Out", 0, 0) == ConstantCaseSystem);
    CHECK(run.OutFloat("A.Out", 0, 0) == ConstantCaseEmitter);
}

TEST(PlumeCompiler_StageConstantEmitterId) {
    // 이미터 틀 Engine.Emitter.ID는 PlumeEmitterId{ID: slot}(둘째 이미터 1)이고, int로 읽으면
    // ConstantTypeMismatch다.
    ScriptEnv env;
    for (const bool emitterIdType : {true, false}) {
        const StringView type = emitterIdType ? StringView("PlumeEmitterId") : StringView("int");
        StageEmitterDoc emitterA(env);
        emitterA.doc.Connect(emitterA.map, "Output", emitterA.update, "Source");
        StageEmitterDoc emitterB(env);
        ConstantCopyChain(emitterB.doc, {emitterB.map, "Output"}, {emitterB.update, "Source"},
                          "Engine.Emitter.ID", type, "Emitter.Slot");
        const PlumeStageEmitter emitters[] = {emitterA.Entry(1, "A"), emitterB.Entry(2, "B")};
        ScriptDoc doc(env);
        doc.emitters = emitters;
        const Guid refA = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
        const Guid refB = StageEmitterRef(doc, StageEmitterId(2), PlumeScriptRole::EmitterUpdate);
        const Guid output = StageSystem(doc, PlumeScriptRole::SystemUpdate, {refA, refB});
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
        if (!emitterIdType) {
            REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::ConstantTypeMismatch,
                                "Engine.Emitter.ID"));
            continue;
        }

        REQUIRE(compiled.succeeded);
        CHECK(compiled.uniforms.IsEmpty());
        CHECK(compiled.parameters.IsEmpty());
        ScriptRun run(compiled, StageRows);
        run.Execute();
        CHECK(run.OutInt("B.Slot", 0, 0) == 1);
        // 이미터 노드 뒤 시스템 틀도 맵 기록으로 같은 값을 읽는다(UE History.AddVariable).
        ScriptDoc after(env);
        after.emitters = emitters;
        const Guid map = after.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid refAfterA =
            StageEmitterRef(after, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
        const Guid refAfterB =
            StageEmitterRef(after, StageEmitterId(2), PlumeScriptRole::EmitterUpdate);
        const Guid last = after.Output(PlumeScriptRole::SystemUpdate);
        const Guid get =
            after.MapGet({{"Engine.A.ID", "PlumeEmitterId"}, {"Engine.B.ID", "PlumeEmitterId"}});
        const Guid set =
            after.MapSet({{"System.A", "PlumeEmitterId"}, {"System.B", "PlumeEmitterId"}});
        StageChain(after, map, "Output", {refAfterA, refAfterB}, get);
        after.Connect(refAfterB, "OutputMap", set, "Source");
        after.Connect(get, "Engine.A.ID", set, "System.A");
        after.Connect(get, "Engine.B.ID", set, "System.B");
        after.Connect(set, "Dest", last, "Source");
        const PlumeCompiledScript read = after.Compile(last, PlumeScriptRole::SystemUpdate);
        REQUIRE(read.succeeded);
        CHECK(read.uniforms.IsEmpty());
        CHECK(read.parameters.IsEmpty());
        ScriptRun afterRun(read, StageRows);
        afterRun.Execute();
        CHECK(afterRun.OutInt("System.A", 0, 0) == 0);
        CHECK(afterRun.OutInt("System.B", 0, 0) == 1);
    }
}

TEST(PlumeCompiler_StageDataInstanceAliveInSystem) {
    // 시스템 단계 DataInstance.Alive 읽기는 상수 참이다(남김 mask가 없다).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    ConstantBoolChain(doc, {map, "Output"}, {output, "Source"}, "DataInstance.Alive",
                      "System.Alive");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.uniforms.IsEmpty());
    CHECK(compiled.parameters.IsEmpty());
    ScriptRun run(compiled, StageRows);
    run.Execute();
    CHECK(run.OutFloat("System.Alive", 0, 0) == ConstantTrue);
}

} // namespace rocks::plume_compiler_test
