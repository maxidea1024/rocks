#include "PlumeCompileCacheTestEnv.h"

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeMemoryCompileCache.h>
#include <PlumeCompiler/PlumeScriptCompiler.h>

// PU4e5a 메시지 위치 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e5 구현 결정, 시험 목록 06.12.12절): 시스템 틀·이미터 틀·두 단계 호출·입자 단계의
// emitter·role· callPath, 같은 모듈을 두 곳·두 이미터가 부른 같은 결함은 메시지가 따로, 결합·값
// 입히기 메시지는 그 uniform을 처음 읽은 스크립트 자리.
namespace rocks::plume_compiler_test {

namespace {

// 시험 모듈 자산 번호다.
constexpr uint64 PlaceStrayScript = 1;
constexpr uint64 PlaceOuterScript = 2;
constexpr uint64 PlaceSystemWriteScript = 3;
constexpr float PlaceStrayValue = 1.0f;
constexpr StringView PlaceStrayName = "Particles.Stray";
constexpr StringView PlaceSystemStrayName = "System.Stray";
constexpr StringView PlaceMissingUser = "User.Missing";

// map → set{name} → 모듈 출력인 모듈이다. set 노드 id다.
Guid PlaceWriteModule(ScriptDoc& callee, StringView name) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid set = callee.MapSet({{name, "float"}});
    callee.SetValue(set, name, FloatBytes({PlaceStrayValue}));
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(set, "Dest", shell.output, "Source");
    return set;
}

// 시험 장면이다: 모듈 Stray는 Particles.Stray를 쓴다(시스템·이미터 틀이면 InvalidWriteNamespace
// Warning), Outer는 Stray를 Inner로 부르고, SystemWrite는 System.Stray를 쓴다(입자 단계면
// ExternalConstantWrite). 시스템 생성은 Stray를 S1로 부른 뒤 이미터 A·B의 EmitterRef를 지난다.
// 이미터 A의 이미터 생성은 E1(Stray)·Outer를, 입자 생성은 P1(SystemWrite)을 부르고, B의 이미터
// 생성은 E1(Stray)을 부른다.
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
        callA = ModuleCall(emitterA.doc, "E1", CallScriptId(PlaceStrayScript));
        outerCall = ModuleCall(emitterA.doc, "Outer", CallScriptId(PlaceOuterScript));
        emitterA.doc.Connect(front, frontPin, callA, "Source");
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
        emitterB.Pass(emitterB.emitterUpdate);
        emitterB.Pass(emitterB.particleSpawn);
        emitterB.Pass(emitterB.particleUpdate);

        ScriptDoc& doc = system;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({0}));
        doc.Connect(map, "Output", state, "Source");
        systemCall = ModuleCall(doc, "S1", CallScriptId(PlaceStrayScript));
        doc.Connect(state, "Dest", systemCall, "Source");
        refA = StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn);
        refB = StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterSpawn);
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        StageChain(doc, systemCall, "Dest", {refA, refB}, spawn);
        update =
            StageSystem(doc, PlumeScriptRole::SystemUpdate,
                        {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate),
                         StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate)});
        emitters[0] = emitterA.Entry(0, SystemEmitterA);
        emitters[1] = emitterB.Entry(1, SystemEmitterB);
    }

    PlumeCompiledSystem Compile() noexcept {
        system.Canonicalize();
        PlumeSystemCompileRequest request{system.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.scripts = &scripts;
        auto compiled = CompilePlumeSystem(request);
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
    Guid inner;
    Guid callA;
    Guid outerCall;
    Guid particleCall;
    Guid callB;
    Guid systemCall;
    Guid refA;
    Guid refB;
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
    // 시스템 틀 호출 결함은 emitter 0·role SystemSpawn·경로 {S1}, 이미터 틀은 그 이미터·
    // EmitterSpawn·경로 {EmitterRef, 호출}, 두 단계 호출은 경로 셋, 입자 단계는 그 이미터·
    // ParticleSpawn·경로 {P1}. 같은 모듈(같은 노드 Guid)을 두 곳·두 이미터가 불러도 메시지가
    // 따로다.
    PlaceScene scene;
    const PlumeCompiledSystem compiled = scene.Compile();
    const PlumeCompileMessageCode stray = PlumeCompileMessageCode::InvalidWriteNamespace;
    const Guid idA = StageEmitterId(0);
    const Guid idB = StageEmitterId(1);
    CHECK(PlaceCodeCount(compiled.messages, stray) == 4);
    CHECK(PlaceCount(compiled.messages, stray, PlumeScriptRole::SystemSpawn, Guid(),
                     {scene.systemCall}, scene.strayWrite) == 1);
    CHECK(PlaceCount(compiled.messages, stray, PlumeScriptRole::EmitterSpawn, idA,
                     {scene.refA, scene.callA}, scene.strayWrite) == 1);
    CHECK(PlaceCount(compiled.messages, stray, PlumeScriptRole::EmitterSpawn, idA,
                     {scene.refA, scene.outerCall, scene.inner}, scene.strayWrite) == 1);
    CHECK(PlaceCount(compiled.messages, stray, PlumeScriptRole::EmitterSpawn, idB,
                     {scene.refB, scene.callB}, scene.strayWrite) == 1);
    CHECK(PlaceCodeCount(compiled.messages, PlumeCompileMessageCode::ExternalConstantWrite) == 1);
    CHECK(PlaceCount(compiled.messages, PlumeCompileMessageCode::ExternalConstantWrite,
                     PlumeScriptRole::ParticleSpawn, idA, {scene.particleCall},
                     scene.systemStrayWrite) == 1);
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
    // 결합 메시지는 그 uniform을 처음 읽은 스크립트(결합 순서 — 시스템 생성·갱신, 이미터의 입자
    // 생성·갱신) 자리 하나이고 경로는 빈다. 실행 상태 메시지는 role SystemSpawn이고 이미터 상태는
    // 그 이미터다.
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

    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.Pass(emitterA.emitterUpdate);
    SystemReads(emitterA, emitterA.particleSpawn, {{PlaceMissingUser, "float", "Particles.X"}});
    emitterA.Pass(emitterA.particleUpdate);
    SystemDoc system(env, true, PlaceMissingUser);
    const PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    CHECK(PlaceCodeCount(compiled.messages, PlumeCompileMessageCode::ParameterNotProvided) == 1);
    CHECK(PlaceCount(compiled.messages, PlumeCompileMessageCode::ParameterNotProvided,
                     PlumeScriptRole::SystemSpawn, Guid(), {}) == 1);
}

TEST(PlumeCompiler_MessagePlaceLiveValues) {
    // 즉시 상수 값 메시지는 그 즉시 상수를 처음 읽은 스크립트 자리다(Gravity는 입자 생성, Drag는
    // 입자 갱신만 읽는다). 새 컴파일(결합)·캐시 적중(입히기) 모두 같다.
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

} // namespace rocks::plume_compiler_test
