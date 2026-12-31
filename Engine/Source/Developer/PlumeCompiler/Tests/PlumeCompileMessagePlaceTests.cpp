#include "../Private/PlumeLiveConstantValuesRead.h"
#include <PlumeTestFixtures/PlumeCompileCacheTestEnv.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeSimTarget.h>
#include <Plume/PlumeSimulationStage.h>
#include <PlumeCompiler/PlumeMemoryCompileCache.h>
#include <PlumeCompiler/PlumeScriptCompiler.h>
#include <TestSupport/Test.h>

// PU4e5 메시지 위치 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e5 구현 결정, 시험 목록 06.12.12절): 시스템 틀·이미터 틀·두 단계 호출·입자 단계의
// emitter·role· callPath, 같은 모듈을 두 곳·두 이미터가 부른 같은 결함은 메시지가 따로, 호출 노드
// 자신의 결함(조상 틀)·반복 밖 메시지, 결합·값 입히기·합성 메시지 자리(처리기·단계 스크립트만
// 읽는 즉시 상수 포함 — 08.21.4절·08.32.9.1절), 캐시 적중이 위치를 지킴.
namespace rocks::plume_compiler_test {

namespace {

// 시험 모듈 자산 번호다.
constexpr uint64 PlaceStrayScript = 1;
constexpr uint64 PlaceOuterScript = 2;
constexpr uint64 PlaceSystemWriteScript = 3;
constexpr uint64 PlaceFunctionScript = 4;
constexpr uint64 PlaceStaleScript = 5;
constexpr float PlaceStrayValue = 1.0f;
constexpr StringView PlaceStrayName = "Particles.Stray";
constexpr StringView PlaceDirectName = "Particles.Direct";
constexpr StringView PlaceSystemStrayName = "System.Stray";
constexpr StringView PlaceMissingUser = "User.Missing";
constexpr StringView PlaceUserRate = "User.Rate";
// 문서에 없는 노드 Guid를 만드는 번호다.
constexpr uint64 PlaceMissingNode = 99;
// 즉시 상수 값 입히기 손상 로그다.
constexpr StringView PlaceLiveValuesCorrupt =
    "Plume live constant values were not applied: {Cause}";
// 처리기만 읽는 즉시 상수 시험의 처리기 id·호출 이름·즉시 상수·자기 이벤트 값이다.
constexpr uint64 PlaceHandlerHigh = 0xE5E5;
constexpr uint64 PlaceHandlerLow = 1;
constexpr StringView PlaceKickCall = "Kick";
constexpr StringView PlaceKickConstant = "Constants.A.Kick.Accel";
constexpr float PlaceEventMass = 1.0f;
constexpr float PlaceEventPayload = 2.0f;
// 단계 스크립트만 읽는 즉시 상수 시험의 단계 id다.
constexpr uint64 PlaceStageHigh = 0x57A6;
constexpr uint64 PlaceStageLow = 1;
// 틀을 찾지 못한 컴파일러 결함 로그다.
constexpr StringView PlaceFrameMissing =
    "Plume compile message node is not in the frames searched; the message is placed in the "
    "current frame";

// map → set{name} → output 사슬 조각이다(front·frontPin 뒤). set 노드 id다.
Guid PlaceWrite(ScriptDoc& doc, StringView name, Guid front, StringView frontPin) noexcept {
    const Guid set = doc.MapSet({{name, "float"}});
    doc.SetValue(set, name, FloatBytes({PlaceStrayValue}));
    doc.Connect(front, frontPin, set, "Source");
    return set;
}

// map → set{name} → 모듈 출력인 모듈이다. set 노드 id다.
Guid PlaceWriteModule(ScriptDoc& callee, StringView name) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid set = PlaceWrite(callee, name, shell.map, "Output");
    callee.Connect(set, "Dest", shell.output, "Source");
    return set;
}

// 시험 장면이다: 모듈 Stray는 Particles.Stray를 쓴다(시스템·이미터 틀이면 InvalidWriteNamespace
// Warning), Outer는 Stray를 Inner로 부르고, SystemWrite는 System.Stray를 쓴다(입자 단계면
// ExternalConstantWrite).
// - 시스템 생성: 실행 상태 → Particles.Direct 직접 쓰기 → S1(Stray) → 이미터 A·B EmitterRef.
// - 이미터 A: 이미터 생성이 Particles.Direct 직접 쓰기 → E1(Stray) → Outer, 입자 생성이
//   P1(SystemWrite).
// - 이미터 B: 이미터 생성이 E1(Stray), 이미터 갱신이 U1(Stray).
struct PlaceScene {
    PlaceScene() noexcept
        : stray(env), outer(env), systemWrite(env), emitterA(env), emitterB(env), system(env) {
        strayWrite = PlaceWriteModule(stray, PlaceStrayName);
        systemStrayWrite = PlaceWriteModule(systemWrite, PlaceSystemStrayName);
        const ModuleShell outerShell = MakeModuleShell(outer);
        inner = ModuleCall(outer, "Inner", CallScriptId(PlaceStrayScript));
        outer.Connect(outerShell.map, "Output", inner, "Source");
        outer.Connect(inner, "Dest", outerShell.output, "Source");
        scripts.Add(CallScriptId(PlaceStrayScript), stray);
        scripts.Add(CallScriptId(PlaceOuterScript), outer);
        scripts.Add(CallScriptId(PlaceSystemWriteScript), systemWrite);

        Guid front;
        StringView frontPin;
        emitterA.Front(emitterA.emitterSpawn, front, frontPin);
        directEmitterWrite = PlaceWrite(emitterA.doc, PlaceDirectName, front, frontPin);
        callA = ModuleCall(emitterA.doc, "E1", CallScriptId(PlaceStrayScript));
        outerCall = ModuleCall(emitterA.doc, "Outer", CallScriptId(PlaceOuterScript));
        emitterA.doc.Connect(directEmitterWrite, "Dest", callA, "Source");
        emitterA.doc.Connect(callA, "Dest", outerCall, "Source");
        emitterA.doc.Connect(outerCall, "Dest", emitterA.emitterSpawn, "Source");
        emitterA.Pass(emitterA.emitterUpdate);
        particleCall = ModuleCall(emitterA.doc, "P1", CallScriptId(PlaceSystemWriteScript));
        emitterA.doc.Connect(emitterA.map, "Output", particleCall, "Source");
        emitterA.doc.Connect(particleCall, "Dest", emitterA.particleSpawn, "Source");
        emitterA.Pass(emitterA.particleUpdate);

        emitterB.Front(emitterB.emitterSpawn, front, frontPin);
        callB = ModuleCall(emitterB.doc, "E1", CallScriptId(PlaceStrayScript));
        emitterB.doc.Connect(front, frontPin, callB, "Source");
        emitterB.doc.Connect(callB, "Dest", emitterB.emitterSpawn, "Source");
        updateCallB = ModuleCall(emitterB.doc, "U1", CallScriptId(PlaceStrayScript));
        emitterB.doc.Connect(emitterB.map, "Output", updateCallB, "Source");
        emitterB.doc.Connect(updateCallB, "Dest", emitterB.emitterUpdate, "Source");
        emitterB.Pass(emitterB.particleSpawn);
        emitterB.Pass(emitterB.particleUpdate);

        ScriptDoc& doc = system;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({0}));
        doc.Connect(map, "Output", state, "Source");
        directSystemWrite = PlaceWrite(doc, PlaceDirectName, state, "Dest");
        systemCall = ModuleCall(doc, "S1", CallScriptId(PlaceStrayScript));
        doc.Connect(directSystemWrite, "Dest", systemCall, "Source");
        refA = StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn);
        refB = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterSpawn);
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        StageChain(doc, systemCall, "Dest", {refA, refB}, spawn);
        updateRefA = StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate);
        updateRefB = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
        update = StageSystem(doc, PlumeScriptRole::SystemUpdate, {updateRefA, updateRefB});
        emitters[0] = emitterA.Entry(0, SystemEmitterA);
        emitters[1] = emitterB.Entry(1, SystemEmitterB);
    }

    PlumeSystemCompileRequest Request() noexcept {
        system.Canonicalize();
        PlumeSystemCompileRequest request{system.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.scripts = &scripts;
        return request;
    }

    PlumeCompiledSystem Compile() noexcept {
        auto compiled = CompilePlumeSystem(Request());
        Need(static_cast<bool>(compiled), "CompilePlumeSystem failed");
        return Move(compiled.Value());
    }

    ScriptEnv env;
    ScriptDoc stray;
    ScriptDoc outer;
    ScriptDoc systemWrite;
    ScriptLibrary scripts;
    SystemEmitterDoc emitterA;
    SystemEmitterDoc emitterB;
    ScriptDoc system;
    Guid spawn;
    Guid update;
    PlumeSystemCompileEmitter emitters[2];
    Guid strayWrite;
    Guid systemStrayWrite;
    Guid directEmitterWrite;
    Guid directSystemWrite;
    Guid inner;
    Guid callA;
    Guid outerCall;
    Guid particleCall;
    Guid callB;
    Guid updateCallB;
    Guid systemCall;
    Guid refA;
    Guid refB;
    Guid updateRefA;
    Guid updateRefB;
};

// 실행 상태를 쓰고 이미터 A·B의 EmitterRef를 지나는 시스템 그래프다(SystemDoc은 A만 지난다).
struct PlaceBothSystem {
    explicit PlaceBothSystem(ScriptEnv& environment) noexcept : doc(environment) {
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({0}));
        doc.Connect(map, "Output", state, "Source");
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        StageChain(doc, state, "Dest",
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterSpawn)},
                   spawn);
        update =
            StageSystem(doc, PlumeScriptRole::SystemUpdate,
                        {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate),
                         StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate)});
    }

    PlumeCompiledSystem Compile(ScriptEnv& env, Span<const PlumeSystemCompileEmitter> emitters,
                                Span<const PlumeUserParameterDecl> users) noexcept {
        doc.Canonicalize();
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.userParameters = users;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled), "CompilePlumeSystem failed");
        return Move(compiled.Value());
    }

    ScriptDoc doc;
    Guid spawn;
    Guid update;
};

// code·role·emitter·callPath가 모두 같은 메시지 수다(node도 주면 같아야 한다).
usize PlaceCount(const Array<PlumeCompileMessage>& messages, PlumeCompileMessageCode code,
                 PlumeScriptRole role, Guid emitter, std::initializer_list<Guid> path,
                 Guid node = Guid()) noexcept {
    usize count = 0;
    for (const PlumeCompileMessage& message : messages) {
        if (message.code != code || message.role != role || !(message.emitter == emitter) ||
            message.callPath.Size() != path.size() ||
            (!(node == Guid()) && !(message.node == node))) {
            continue;
        }

        bool same = true;
        usize index = 0;
        for (const Guid& step : path) {
            same = same && message.callPath[index++] == step;
        }

        count += same ? 1 : 0;
    }

    return count;
}

usize PlaceCodeCount(const Array<PlumeCompileMessage>& messages,
                     PlumeCompileMessageCode code) noexcept {
    usize count = 0;
    for (const PlumeCompileMessage& message : messages) {
        count += message.code == code ? 1 : 0;
    }

    return count;
}

} // namespace

TEST(PlumeCompiler_MessagePlaceFrames) {
    // 시스템 틀 호출 결함은 emitter 0·role SystemSpawn·경로 {S1}, 시스템 틀 노드 직접 결함은 경로
    // 빔, 이미터 틀은 그 이미터·EmitterSpawn·경로 {EmitterRef, 호출}(직접 결함은 {EmitterRef}),
    // 두 단계 호출은 경로 셋, 이미터 갱신 틀은 EmitterUpdate, 입자 단계는 그 이미터·ParticleSpawn·
    // 경로 {P1}. 같은 모듈(같은 노드 Guid)을 두 곳·두 이미터가 불러도 메시지가 따로다. 틀을 찾지
    // 못한 결함 로그는 없다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PlaceScene scene;
    const PlumeCompiledSystem compiled = scene.Compile();
    const PlumeCompileMessageCode stray = PlumeCompileMessageCode::InvalidWriteNamespace;
    const Guid idA = StageEmitterId(0);
    const Guid idB = StageEmitterId(1);
    CHECK(PlaceCodeCount(compiled.messages, stray) == 7);
    CHECK(PlaceCount(compiled.messages, stray, PlumeScriptRole::SystemSpawn, Guid(), {},
                     scene.directSystemWrite) == 1);
    CHECK(PlaceCount(compiled.messages, stray, PlumeScriptRole::SystemSpawn, Guid(),
                     {scene.systemCall}, scene.strayWrite) == 1);
    CHECK(PlaceCount(compiled.messages, stray, PlumeScriptRole::EmitterSpawn, idA, {scene.refA},
                     scene.directEmitterWrite) == 1);
    CHECK(PlaceCount(compiled.messages, stray, PlumeScriptRole::EmitterSpawn, idA,
                     {scene.refA, scene.callA}, scene.strayWrite) == 1);
    CHECK(PlaceCount(compiled.messages, stray, PlumeScriptRole::EmitterSpawn, idA,
                     {scene.refA, scene.outerCall, scene.inner}, scene.strayWrite) == 1);
    CHECK(PlaceCount(compiled.messages, stray, PlumeScriptRole::EmitterSpawn, idB,
                     {scene.refB, scene.callB}, scene.strayWrite) == 1);
    CHECK(PlaceCount(compiled.messages, stray, PlumeScriptRole::EmitterUpdate, idB,
                     {scene.updateRefB, scene.updateCallB}, scene.strayWrite) == 1);
    CHECK(PlaceCodeCount(compiled.messages, PlumeCompileMessageCode::ExternalConstantWrite) == 1);
    CHECK(PlaceCount(compiled.messages, PlumeCompileMessageCode::ExternalConstantWrite,
                     PlumeScriptRole::ParticleSpawn, idA, {scene.particleCall},
                     scene.systemStrayWrite) == 1);
    CHECK(logs.Count(LogLevel::Warning, PlaceFrameMissing) == 0);
}

TEST(PlumeCompiler_MessagePlaceCachedHit) {
    // 경로가 있는 장면의 캐시 새 컴파일·적중 메시지가 캐시 없는 컴파일과 같다(위치 칸 왕복).
    PlaceScene scene;
    const PlumeCompiledSystem fresh = scene.Compile();
    PlumeMemoryCompileCache cache(CacheBudget);
    const PlumeSystemCompileRequest request = scene.Request();
    const PlumeCachedCompile first = CacheRun(request, cache);
    const PlumeCachedCompile hit = CacheRun(request, cache);
    CHECK(!first.hit);
    CHECK(hit.hit);
    CHECK(CacheSameMessages(first.messages, fresh.messages));
    CHECK(CacheSameMessages(hit.messages, fresh.messages));
}

TEST(PlumeCompiler_MessagePlaceAncestorFrame) {
    // 호출 노드 자신의 결함(낡은 호출 — 피호출 입력 X에 맞는 핀 없음)은 피호출 틀을 낮출 때 나도
    // 호출 노드가 있는 조상 틀 자리다: 그 모듈을 두 곳에서 부르면 메시지 둘, node = 호출 노드,
    // 경로 = 호출 노드 틀까지.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ScriptEnv env;
    ScriptDoc function(env);
    const Guid x = ExposedInput(function, "X", "float", true);
    const Guid out = FunctionOutput(function, PlumeScriptRole::Function, {{"Sum", "float"}});
    function.Connect(x, "Output", out, "Sum");
    ScriptDoc stale(env);
    const ModuleShell shell = MakeModuleShell(stale);
    const Guid staleCall =
        CallNode(stale, "Fn", CallScriptId(PlaceFunctionScript), {}, {{"Sum", "float"}});
    const Guid set = stale.MapSet({{"Particles.Age", "float"}});
    stale.Connect(shell.map, "Output", set, "Source");
    stale.Connect(staleCall, "Sum", set, "Particles.Age");
    stale.Connect(set, "Dest", shell.output, "Source");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(PlaceFunctionScript), function);
    scripts.Add(CallScriptId(PlaceStaleScript), stale);

    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid first = ModuleCall(doc, "O1", CallScriptId(PlaceStaleScript));
    const Guid second = ModuleCall(doc, "O2", CallScriptId(PlaceStaleScript));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(first, "Dest", second, "Source");
    doc.Connect(second, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    const PlumeCompileMessageCode mismatch = PlumeCompileMessageCode::CallInterfaceMismatch;
    CHECK(PlaceCodeCount(compiled.messages, mismatch) == 2);
    CHECK(PlaceCount(compiled.messages, mismatch, PlumeScriptRole::ParticleUpdate, Guid(), {first},
                     staleCall) == 1);
    CHECK(PlaceCount(compiled.messages, mismatch, PlumeScriptRole::ParticleUpdate, Guid(), {second},
                     staleCall) == 1);
    CHECK(logs.Count(LogLevel::Warning, PlaceFrameMissing) == 0);
}

TEST(PlumeCompiler_MessagePlaceEmitterRefs) {
    // 반복 밖 EmitterRefMissing(Guid 0)과 EmitterRef 출력 노드 없음은 단계 틀 자리(경로 빔)이고
    // emitter는 그 이미터다(이미터 이름이 subject — 06.12.11 PU4e5 리뷰 반영).
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemDefaultChains(emitterA);
    SystemEmitterDoc emitterB(env);
    SystemDefaultChains(emitterB);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                            emitterB.Entry(1, SystemEmitterB)};
    const PlumeCompiledSystem missing = system.Compile(env, emitters);
    for (const PlumeScriptRole role :
         {PlumeScriptRole::SystemSpawn, PlumeScriptRole::SystemUpdate}) {
        CHECK(PlaceCount(missing.messages, PlumeCompileMessageCode::EmitterRefMissing, role,
                         StageEmitterId(1), {}) == 1);
    }

    emitters[0].emitterSpawnOutput = StageEmitterId(PlaceMissingNode);
    const PlumeCompiledSystem noOutput =
        system.Compile(env, Span<const PlumeSystemCompileEmitter>(emitters, 1));
    CHECK(PlaceCount(noOutput.messages, PlumeCompileMessageCode::OutputNodeMissing,
                     PlumeScriptRole::SystemSpawn, StageEmitterId(0), {}) == 1);
}

TEST(PlumeCompiler_MessagePlaceSystemChecks) {
    // 합성 이미터 검사는 role SystemSpawn·그 이미터, DuplicateParameter는 role SystemSpawn·emitter
    // 0.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemDefaultChains(emitterA);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, "Emitter")};
    const PlumeCompiledSystem badName = system.Compile(env, emitters);
    CHECK(PlaceCount(badName.messages, PlumeCompileMessageCode::InvalidEmitterName,
                     PlumeScriptRole::SystemSpawn, StageEmitterId(0), {}) == 1);

    emitters[0] = emitterA.Entry(0, SystemEmitterA);
    const PlumeUserParameterDecl users[] = {{env.Intern(PlaceUserRate), PlumeTypes::Float},
                                            {env.Intern(PlaceUserRate), PlumeTypes::Float}};
    system.userParameters = users;
    const PlumeCompiledSystem duplicate = system.Compile(env, emitters);
    CHECK(PlaceCount(duplicate.messages, PlumeCompileMessageCode::DuplicateParameter,
                     PlumeScriptRole::SystemSpawn, Guid(), {}) == 1);
}

TEST(PlumeCompiler_MessagePlaceSingleScript) {
    // 단일 스크립트 컴파일은 role = 요청 role, emitter 0, 단계 틀 노드는 경로가 빈다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"System.Speed", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    CHECK(PlaceCount(compiled.messages, PlumeCompileMessageCode::ExternalConstantWrite,
                     PlumeScriptRole::ParticleUpdate, Guid(), {}, set) == 1);
}

TEST(PlumeCompiler_MessagePlaceBindings) {
    // 결합 메시지는 낸 스크립트 자리이고 경로는 빈다. ParameterNotProvided는 subject당 하나(처음
    // 읽은 스크립트 — 결합 순서는 시스템 생성·갱신, 이미터의 입자 생성·갱신), TypeMismatch는
    // 자리마다(두 이미터가 같은 User를 다른 타입으로 읽으면 둘). 실행 상태 메시지는 role
    // SystemSpawn이고 이미터 상태는 그 이미터다.
    {
        ScriptEnv env;
        SystemEmitterDoc emitterA(env);
        emitterA.writeState = false;
        emitterA.Pass(emitterA.emitterSpawn);
        emitterA.Pass(emitterA.emitterUpdate);
        SystemReads(emitterA, emitterA.particleSpawn, {{PlaceMissingUser, "float", "Particles.X"}});
        SystemReads(emitterA, emitterA.particleUpdate,
                    {{PlaceMissingUser, "float", "Particles.Y"}});
        SystemDoc system(env, false);
        const PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(PlaceCodeCount(compiled.messages, PlumeCompileMessageCode::ParameterNotProvided) ==
              1);
        CHECK(PlaceCount(compiled.messages, PlumeCompileMessageCode::ParameterNotProvided,
                         PlumeScriptRole::ParticleSpawn, StageEmitterId(0), {}) == 1);
        CHECK(PlaceCount(compiled.messages, PlumeCompileMessageCode::SystemStateNotWritten,
                         PlumeScriptRole::SystemSpawn, Guid(), {}) == 1);
        CHECK(PlaceCount(compiled.messages, PlumeCompileMessageCode::EmitterStateNotWritten,
                         PlumeScriptRole::SystemSpawn, StageEmitterId(0), {}) == 1);
    }

    {
        ScriptEnv env;
        SystemEmitterDoc emitterA(env);
        emitterA.Pass(emitterA.emitterSpawn);
        emitterA.Pass(emitterA.emitterUpdate);
        SystemReads(emitterA, emitterA.particleSpawn, {{PlaceMissingUser, "float", "Particles.X"}});
        emitterA.Pass(emitterA.particleUpdate);
        SystemDoc system(env, true, PlaceMissingUser);
        const PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(PlaceCodeCount(compiled.messages, PlumeCompileMessageCode::ParameterNotProvided) ==
              1);
        CHECK(PlaceCount(compiled.messages, PlumeCompileMessageCode::ParameterNotProvided,
                         PlumeScriptRole::SystemSpawn, Guid(), {}) == 1);
    }

    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemEmitterDoc emitterB(env);
    for (SystemEmitterDoc* emitter : {&emitterA, &emitterB}) {
        emitter->Pass(emitter->emitterSpawn);
        emitter->Pass(emitter->emitterUpdate);
        SystemReads(*emitter, emitter->particleSpawn, {{PlaceUserRate, "int", "Particles.N"}});
        emitter->Pass(emitter->particleUpdate);
    }

    PlaceBothSystem system(env);
    const PlumeUserParameterDecl users[] = {{env.Intern(PlaceUserRate), PlumeTypes::Float}};
    const PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                                  emitterB.Entry(1, SystemEmitterB)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters, users);
    CHECK(PlaceCodeCount(compiled.messages, PlumeCompileMessageCode::TypeMismatch) == 2);
    for (const Guid emitter : {StageEmitterId(0), StageEmitterId(1)}) {
        CHECK(PlaceCount(compiled.messages, PlumeCompileMessageCode::TypeMismatch,
                         PlumeScriptRole::ParticleSpawn, emitter, {}) == 1);
    }
}

TEST(PlumeCompiler_MessagePlaceLiveValues) {
    // 즉시 상수 값 메시지는 그 즉시 상수를 처음 읽은 스크립트 자리다(Gravity는 입자 생성, Drag는
    // 입자 갱신만 읽는다). 새 컴파일(결합)·캐시 새 컴파일·적중(입히기) 모두 같다.
    CacheScene scene;
    const Array<uint8> intValue = IntBytes({1});
    const PlumeCompileConstant values[] = {{CacheGravity, PlumeTypes::Int, intValue.View()},
                                           {CacheDrag, PlumeTypes::Int, intValue.View()}};
    const PlumeSystemCompileRequest request = scene.Request(values);
    const Guid idA = StageEmitterId(0);
    const PlumeCompileMessageCode mismatch = PlumeCompileMessageCode::LiveConstantTypeMismatch;
    const PlumeCompiledSystem fresh = scene.system.Compile(scene.env, scene.emitters);
    CHECK(PlaceCount(fresh.messages, mismatch, PlumeScriptRole::ParticleSpawn, idA, {}) == 1);
    CHECK(PlaceCount(fresh.messages, mismatch, PlumeScriptRole::ParticleUpdate, idA, {}) == 1);
    PlumeMemoryCompileCache cache(CacheBudget);
    const PlumeCachedCompile first = CacheRun(request, cache);
    const PlumeCachedCompile hit = CacheRun(request, cache);
    CHECK(hit.hit);
    for (const PlumeCachedCompile* run : {&first, &hit}) {
        CHECK(PlaceCount(run->messages, mismatch, PlumeScriptRole::ParticleSpawn, idA, {}) == 1);
        CHECK(PlaceCount(run->messages, mismatch, PlumeScriptRole::ParticleUpdate, idA, {}) == 1);
        CHECK(CacheSameMessages(run->messages, fresh.messages));
    }
}

TEST(PlumeCompiler_MessagePlaceLiveValuesHandler) {
    // 처리기 스크립트만 읽는 즉시 상수의 값 메시지는 처리기 자리(role ParticleEvent, 이미터 A)다
    // (ParameterLayouts 순서의 처리기 스크립트 — 08.21.4절). 이미터 A는 입자 갱신이 Hit를 쓰고
    // 자기 Hit 처리기가 Kick 호출(즉시 상수 Constants.A.Kick.Accel)을 부른다. 새 컴파일(결합)·캐시
    // 새 컴파일·적중(입히기) 모두 같다.
    ScriptEnv env;
    ScriptDoc accel(env);
    ScriptLibrary scripts;
    SystemAccelModule(accel, "float", "Particles.Age");
    scripts.Add(CallScriptId(1), accel);
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.Pass(emitterA.particleSpawn);
    emitterA.WriteEventChain(emitterA.particleUpdate, "Particles.Mass", PlaceEventMass, "Hit",
                             PlaceEventPayload);
    const Guid handlerId{PlaceHandlerHigh, PlaceHandlerLow};
    const Guid output = emitterA.doc.Output(PlumeScriptRole::ParticleEvent, handlerId);
    const Guid kick = ModuleCall(emitterA.doc, PlaceKickCall, CallScriptId(1));
    emitterA.doc.Connect(emitterA.map, "Output", kick, "Source");
    emitterA.doc.Connect(kick, "Dest", output, "Source");
    PlumeSystemCompileEventHandler handlers[1];
    handlers[0].id = handlerId;
    handlers[0].output = output;
    handlers[0].sourceEventName = env.Intern("Hit");
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    emitters[0].eventHandlers = handlers;

    SystemDoc system(env);
    system.scripts = &scripts;
    const Array<uint8> intValue = IntBytes({1});
    const PlumeCompileConstant values[] = {{PlaceKickConstant, PlumeTypes::Int, intValue.View()}};
    system.rapidIterationValues = values;
    const Guid idA = StageEmitterId(0);
    const PlumeCompileMessageCode mismatch = PlumeCompileMessageCode::LiveConstantTypeMismatch;
    const PlumeCompiledSystem fresh = system.Compile(env, emitters);
    REQUIRE(fresh.succeeded);
    CHECK(PlaceCodeCount(fresh.messages, mismatch) == 1);
    CHECK(PlaceCount(fresh.messages, mismatch, PlumeScriptRole::ParticleEvent, idA, {}) == 1);
    const PlumeSystemCompileRequest request = system.Request(env, emitters);
    PlumeMemoryCompileCache cache(CacheBudget);
    const PlumeCachedCompile first = CacheRun(request, cache);
    const PlumeCachedCompile hit = CacheRun(request, cache);
    CHECK(hit.hit);
    for (const PlumeCachedCompile* run : {&first, &hit}) {
        CHECK(PlaceCount(run->messages, mismatch, PlumeScriptRole::ParticleEvent, idA, {}) == 1);
        CHECK(CacheSameMessages(run->messages, fresh.messages));
    }
}

TEST(PlumeCompiler_MessagePlaceLiveValuesStage) {
    // 단계 스크립트만 읽는 즉시 상수의 값 메시지는 단계 자리(role ParticleSimulationStage, 이미터
    // A)다(ParameterLayouts 순서의 단계 스크립트 — 08.32.9.1절). GPU 이미터 A의 단계가 Kick 호출
    // (즉시 상수 Constants.A.Kick.Accel)을 부른다. 새 컴파일(결합)·캐시 새 컴파일·적중(입히기) 모두
    // 같다.
    ScriptEnv env;
    ScriptDoc accel(env);
    ScriptLibrary scripts;
    SystemAccelModule(accel, "float", "Particles.Age");
    scripts.Add(CallScriptId(1), accel);
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.Pass(emitterA.particleSpawn);
    emitterA.Pass(emitterA.particleUpdate);
    PlumeSimulationStage stage(env.allocator);
    stage.id = Guid{PlaceStageHigh, PlaceStageLow};
    stage.name = env.Intern("Push");
    const Guid output = emitterA.doc.Output(PlumeScriptRole::ParticleSimulationStage, stage.id);
    const Guid kick = ModuleCall(emitterA.doc, PlaceKickCall, CallScriptId(1));
    emitterA.doc.Connect(emitterA.map, "Output", kick, "Source");
    emitterA.doc.Connect(kick, "Dest", output, "Source");
    PlumeSystemCompileSimStage entry;
    entry.stage = &stage;
    entry.output = output;
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    emitters[0].simTarget = PlumeSimTarget::Gpu;
    emitters[0].simStages = Span<const PlumeSystemCompileSimStage>(&entry, 1);

    SystemDoc system(env);
    system.scripts = &scripts;
    const Array<uint8> intValue = IntBytes({1});
    const PlumeCompileConstant values[] = {{PlaceKickConstant, PlumeTypes::Int, intValue.View()}};
    system.rapidIterationValues = values;
    const Guid idA = StageEmitterId(0);
    const PlumeCompileMessageCode mismatch = PlumeCompileMessageCode::LiveConstantTypeMismatch;
    const PlumeScriptRole role = PlumeScriptRole::ParticleSimulationStage;
    const PlumeCompiledSystem fresh = system.Compile(env, emitters);
    REQUIRE(fresh.succeeded);
    REQUIRE(fresh.emitters[0].simStageScripts.Size() == 1);
    CHECK(PlaceCodeCount(fresh.messages, mismatch) == 1);
    CHECK(PlaceCount(fresh.messages, mismatch, role, idA, {}) == 1);
    const PlumeSystemCompileRequest request = system.Request(env, emitters);
    PlumeMemoryCompileCache cache(CacheBudget);
    const PlumeCachedCompile first = CacheRun(request, cache);
    const PlumeCachedCompile hit = CacheRun(request, cache);
    CHECK(hit.hit);
    for (const PlumeCachedCompile* run : {&first, &hit}) {
        CHECK(PlaceCount(run->messages, mismatch, role, idA, {}) == 1);
        CHECK(CacheSameMessages(run->messages, fresh.messages));
    }
}

TEST(PlumeCompiler_MessagePlaceLiveValuesUnread) {
    // 메시지를 낼 즉시 상수를 읽는 스크립트가 형식에 없으면(구역과 스크립트가 어긋난 손상)
    // CorruptData이고 원인 Error 로그를 남기며 형식·messages는 그대로다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CacheScene scene;
    const Array<uint8> format = CacheFresh(scene.Request({}));
    REQUIRE(!format.IsEmpty());
    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(bytes.TryAppend(format.View())));
    const Array<uint8> intValue = IntBytes({1});
    const PlumeCompileConstant values[] = {{CacheGravity, PlumeTypes::Int, intValue.View()}};
    const PlumeCompiledSystemData noScripts;
    Array<PlumeCompileMessage> messages(TestAllocator());
    auto applied =
        detail::ApplyPlumeLiveConstantValuesRead(bytes.View(), values, &noScripts, messages);
    REQUIRE(!applied);
    CHECK(applied.Error() == ErrorCode::CorruptData);
    CHECK(messages.IsEmpty());
    CHECK(SystemSameBytes(bytes, format));
    CHECK(logs.Count(LogLevel::Error, PlaceLiveValuesCorrupt) == 1);
}

} // namespace rocks::plume_compiler_test
