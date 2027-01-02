#include "PlumeEmitterStateExpected.h"
#include "PlumeFunctionBench.h"

#include <Base/InitializerList.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEngineScriptIds.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

// PU5g4 이벤트 쿠킹 시험이다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md 8.21.5절, 시험
// 목록 8.21.6절 쿠킹): 엔진 모듈(System State·Emitter State·Spawn Rate)을 가져와 원천 이미터 A(입자
// 갱신이 Hit{Value}를 쓴다)와 받는 이미터 B(A의 Hit를 SpawnedParticles 처리기로 받아 Mass에 쓴다)
// 시스템을 컴파일 → 결과 형식 쓰기 → 읽기 → PlumeSimulationHost로 돌린다. A의 입자는 죽지 않으므로
// B는 tick마다 (tick 처음 A 입자 수) × spawnNumber개를 받는다(A → B 실행 순서 — 지연 0).
namespace rocks::plume_cook_test::event_host_test {

namespace {

namespace pct = plume_compiler_test;

constexpr usize EvFrames = 8;
constexpr float EvRate = 8.0f;
constexpr float EvPayload = 3.5f;
constexpr int32 EvSpawnNumber = 2;
constexpr uint64 EvHostSeed = 5;
constexpr int32 EvSystemSeed = 23;
constexpr uint64 EvHandlerHigh = 0xEAEA;
constexpr uint64 EvHandlerLow = 1;
constexpr usize EvSourceSlot = 0;
constexpr usize EvReceiverSlot = 1;
constexpr usize EvEmitterCount = 2;
constexpr usize EvSystemStaticCount = 3;
constexpr usize EvEmitterStaticCount = 9;
constexpr int32 EvStateActive = static_cast<int32>(PlumeExecutionState::Active);
constexpr StringView EvMassName = "Particles.Mass";

// 이미터 갱신 첫 호출 Emitter State(static 기본 — 무한 반복)다.
void EvEmitterState(BenchFunctionEmitter& function) noexcept {
    const BenchStaticValue statics[EvEmitterStaticCount] = {
        {"Life Cycle Mode", PlumeEmitterLifeCycleModeTypeName, 0, false},
        {"Scalability Mode", PlumeEmitterScalabilityModeLimitedTypeName, 0, false},
        {"Loop Behavior", PlumeEmitterStateOptionsTypeName, 0, false},
        {"Loop Duration Mode", PlumeInfiniteLoopDurationTypeName, 0, false},
        {"Inactive Response", PlumeInactiveModeTypeName, 0, false},
        {"UseLoopDelay", "bool", 0, false},
        {"Enable Distance Culling", "bool", 0, false},
        {"Enable Visibility Culling", "bool", 0, false},
        {"Scale Spawn Count", "bool", 0, false}};
    function.emitterUpdate.Then(BenchModuleCallStatics(function.emitter.doc, "EmitterState",
                                                       BenchEntry(PlumeEngineScriptEmitterStateId),
                                                       Span<const BenchStaticValue>(statics)));
}

// 원천: Emitter State → Spawn Rate(EvRate), 입자 갱신이 Hit{Value = EvPayload}를 쓴다.
void EvSource(BenchFunctionEmitter& function) noexcept {
    EvEmitterState(function);
    BenchChain& emitterUpdate = function.emitterUpdate;
    emitterUpdate.Write("SpawnRate.SpawnRate", "float", pct::FloatBytes({EvRate}));
    emitterUpdate.Write("SpawnRate.SpawnGroup", "int", pct::IntBytes({0}));
    emitterUpdate.Then(BenchModuleCall(function.emitter.doc, "SpawnRate",
                                       BenchEntry(PlumeEngineScriptSpawnRateId),
                                       {{"Use Spawn Probability", false}}));
    pct::ScriptDoc& doc = function.emitter.doc;
    const Guid write = doc.Event(PlumeNodeKind::WriteEvent, "Hit", {{"Value", "float"}});
    doc.SetValue(write, "Value", pct::FloatBytes({EvPayload}));
    function.update.Then(write);
}

// 받는 쪽: Emitter State만(자기 생성 없음), 처리기 출력은 ReadEvent(Hit{Value}) → Particles.Mass다.
Guid EvReceiver(BenchFunctionEmitter& function) noexcept {
    EvEmitterState(function);
    pct::ScriptDoc& doc = function.emitter.doc;
    const Guid output =
        doc.Output(PlumeScriptRole::ParticleEvent, Guid{EvHandlerHigh, EvHandlerLow});
    const Guid read = doc.Event(PlumeNodeKind::ReadEvent, "Hit", {{"Value", "float"}});
    const Guid set = doc.MapSet({{EvMassName, "float"}});
    doc.Connect(function.emitter.map, "Output", read, "Source");
    doc.Connect(read, "Dest", set, "Source");
    doc.Connect(read, "Value", set, EvMassName);
    doc.Connect(set, "Dest", output, "Source");
    return output;
}

// 시험 시스템이다: 시스템 생성은 실행 상태 → A·B EmitterRef, 시스템 갱신은 System State(무한
// 반복) → A·B EmitterRef다.
struct EvSystem {
    explicit EvSystem(ModuleBench& bench) noexcept : doc(bench.env) {
        const Guid spawnMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", pct::IntBytes({EvStateActive}));
        doc.Connect(spawnMap, "Output", state, "Source");
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        pct::StageChain(doc, state, "Dest",
                        {pct::StageEmitterRef(doc, pct::StageEmitterId(EvSourceSlot),
                                              PlumeScriptRole::EmitterSpawn),
                         pct::StageEmitterRef(doc, pct::StageEmitterId(EvReceiverSlot),
                                              PlumeScriptRole::EmitterSpawn)},
                        spawn);

        const Guid updateMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        update = doc.Output(PlumeScriptRole::SystemUpdate);
        BenchChain chain(doc, updateMap);
        const BenchStaticValue statics[EvSystemStaticCount] = {
            {"Loop Behavior", PlumeEmitterStateOptionsTypeName, EmitterLoopInfinite, false},
            {"Inactive Response", PlumeSystemInactiveModeTypeName, 0, false},
            {"UseLoopDelay", "bool", 0, false}};
        chain.Then(BenchModuleCallStatics(doc, "SystemState",
                                          BenchEntry(PlumeEngineScriptSystemStateId),
                                          Span<const BenchStaticValue>(statics)));
        pct::StageChain(doc, chain.node, chain.pin,
                        {pct::StageEmitterRef(doc, pct::StageEmitterId(EvSourceSlot),
                                              PlumeScriptRole::EmitterUpdate),
                         pct::StageEmitterRef(doc, pct::StageEmitterId(EvReceiverSlot),
                                              PlumeScriptRole::EmitterUpdate)},
                        update);
    }

    PlumeSystemCompileRequest Request(ModuleBench& bench,
                                      Span<const PlumeSystemCompileEmitter> emitters) noexcept {
        doc.Canonicalize();
        PlumeSystemCompileRequest request{doc.document, bench.env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.scripts = &bench;
        return request;
    }

    pct::ScriptDoc doc;
    Guid spawn;
    Guid update;
};

} // namespace

TEST(PlumeCook_EventHostSpawnedParticles) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    BenchFunctionEmitter source(bench);
    BenchFunctionEmitter receiver(bench);
    EvSource(source);
    const Guid output = EvReceiver(receiver);
    source.Finish(false, false);
    receiver.Finish(false, false);
    PlumeSystemCompileEventHandler handlers[1];
    handlers[0].id = Guid{EvHandlerHigh, EvHandlerLow};
    handlers[0].output = output;
    handlers[0].sourceEmitterId = pct::StageEmitterId(EvSourceSlot);
    handlers[0].sourceEventName = bench.env.Intern("Hit");
    handlers[0].mode = PlumeScriptExecutionMode::SpawnedParticles;
    handlers[0].spawnNumber = EvSpawnNumber;
    PlumeSystemCompileEmitter emitters[EvEmitterCount] = {
        source.emitter.Entry(EvSourceSlot, pct::SystemEmitterA),
        receiver.emitter.Entry(EvReceiverSlot, pct::SystemEmitterB)};
    emitters[EvReceiverSlot].eventHandlers = handlers;

    EvSystem system(bench);
    // 메시지도 없다: 지연 없는 System State와 Emitter State 조합의 System.CurrentLoopDelay 읽기는
    // 처음 값 0이다(06.12.11 uniform 근원 4a, PUD553).
    BenchCompile compiled(bench, system.Request(bench, emitters));
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        compiled.PrintMessages();
    }

    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const PlumeCompiledSystemData& data = compiled.data;
    REQUIRE(data.emitterOrder.Size() == EvEmitterCount);
    CHECK(data.emitterOrder[0] == static_cast<int32>(EvSourceSlot));
    CHECK(data.emitterOrder[1] == static_cast<int32>(EvReceiverSlot));
    REQUIRE(data.emitters[EvReceiverSlot].eventHandlers.Size() == 1);

    PlumeSimulationHostSettings hostSettings;
    hostSettings.seed = EvHostSeed;
    hostSettings.limitDeltaTime = false;
    PlumeSimulationHost host(hostSettings);
    PlumeEmitterSimSettings emitterSettings[EvEmitterCount];
    PlumeSystemSimSettings settings;
    settings.compiled = &data;
    settings.randomSeed = EvSystemSeed;
    settings.emitters = Span<const PlumeEmitterSimSettings>(emitterSettings);
    auto batch = host.AddSystem(settings);
    REQUIRE(static_cast<bool>(batch));
    auto added = batch.Value()->AddInstance(PlumeInstanceSimSettings{});
    REQUIRE(static_cast<bool>(added));
    const PlumeSystemInstance& instance = *added.Value();
    const auto massOf = [&](int32 row) noexcept {
        const PlumeDataSetLayout& layout = data.emitters[EvReceiverSlot].particleLayout;
        auto found = layout.FindVariable(EvMassName);
        pct::Need(static_cast<bool>(found), "event host mass is missing");
        const ParticleBuffer* buffer = instance.Emitter(EvReceiverSlot).Particles().CurrentData();
        pct::Need(buffer != nullptr, "event host receiver has no buffer");
        return buffer->FloatComponent(layout.Variable(found.Value()).floatStart)[row];
    };

    bool received = false;
    for (usize frame = 0; frame < EvFrames; ++frame) {
        const int32 sourceBefore = instance.Emitter(EvSourceSlot).NumParticles();
        const int32 receiverBefore = instance.Emitter(EvReceiverSlot).NumParticles();
        REQUIRE(static_cast<bool>(host.Tick(BenchDeltaTime)));
        const int32 receiverAfter = instance.Emitter(EvReceiverSlot).NumParticles();
        CHECK(receiverAfter == receiverBefore + sourceBefore * EvSpawnNumber);
        for (int32 row = 0; row < receiverAfter; ++row) {
            CHECK(massOf(row) == EvPayload);
        }

        received = received || receiverAfter > 0;
    }

    CHECK(received);
}

} // namespace rocks::plume_cook_test::event_host_test
