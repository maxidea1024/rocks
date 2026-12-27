#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeExecutionState.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <TestSupport/Test.h>

// PU5g2 이벤트 합성 시험이다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md 8.21.3·
// 8.21.4절): 이미터 생성기(생성·갱신 공유, 이름 차례, layout 어긋남), 처리기 원천(slot·생성기,
// 비활성 원천, EventNotFound, ReadEvent layout 어긋남), 보간 생성 link 번호, 처리기 스크립트
// 컴파일·모으기·다듬기, 실행 순서(사슬·다이아몬드·자기·순환·비활성).
namespace rocks::plume_compiler_test::system_event_test {

namespace {

constexpr uint64 SystemEventHigh = 0xE5E5;
constexpr uint64 SystemEventHandlerLow = 0x6001;
constexpr float SystemEventPayload = 6.0f;
constexpr int32 SystemEventSpawnNumber = 2;
constexpr int32 SystemEventMaxEvents = 5;
constexpr usize SystemEventMaxEmitters = 4;
// 순서 시험 한 이미터의 최대 의존 수다.
constexpr usize SystemEventMaxDependencies = 2;
constexpr int32 SystemEventIntPayload = 1;
constexpr int32 SystemEventMinSpawn = 1;
constexpr usize SystemEventRows = 3;
// link 스크립트 데이터셋 수다(입자 + 이벤트 둘).
constexpr uint32 SystemEventLinkDataSets = 3;
// 생성·갱신이 저마다 쓰는 이벤트 수다(따로는 1 + 4 ≤ 8, link 합 1 + 8 > 8).
constexpr uint32 SystemEventHalfWrites = 4;
constexpr int32 SystemEventStateActive = static_cast<int32>(PlumeExecutionState::Active);
constexpr StringView SystemEventNames[SystemEventMaxEmitters] = {"A", "B", "C", "D"};

Guid SystemEventId(uint64 low) noexcept {
    return Guid{SystemEventHigh, low};
}

bool SystemEventNameIs(ScriptEnv& env, Name name, StringView text) noexcept {
    auto lease = env.names.Acquire(name);
    return lease && lease.Value().View() == text;
}

// 시스템 그래프다: 생성·갱신 사슬이 이미터 0..count−1의 EmitterRef를 차례로 지난다.
struct SystemEventGraph {
    SystemEventGraph(ScriptEnv& environment, usize count) noexcept : doc(environment) {
        const Guid spawnMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({SystemEventStateActive}));
        doc.Connect(spawnMap, "Output", state, "Source");
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        Chain(state, "Dest", PlumeScriptRole::EmitterSpawn, count, spawn);
        const Guid updateMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        update = doc.Output(PlumeScriptRole::SystemUpdate);
        Chain(updateMap, "Output", PlumeScriptRole::EmitterUpdate, count, update);
    }

    void Chain(Guid front, StringView frontPin, PlumeScriptRole role, usize count,
               Guid output) noexcept {
        Guid from = front;
        StringView fromPin = frontPin;
        for (usize index = 0; index < count; ++index) {
            const Guid ref = StageEmitterRef(doc, StageEmitterId(index), role);
            doc.Connect(from, fromPin, ref, "InputMap");
            from = ref;
            fromPin = "OutputMap";
        }

        doc.Connect(from, fromPin, output, "Source");
    }

    PlumeCompiledSystem Compile(ScriptEnv& env,
                                Span<const PlumeSystemCompileEmitter> emitters) noexcept {
        doc.Canonicalize();
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.trimAttributes = trim;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled), "CompilePlumeSystem failed");
        return Move(compiled.Value());
    }

    ScriptDoc doc;
    Guid spawn;
    Guid update;
    bool trim = false;
};

// output 앞에 map → WriteEvent(eventName{Value type}) 사슬을 둔다(값은 int면 SystemEventIntPayload,
// 아니면 SystemEventPayload). WriteEvent 노드 id다.
Guid SystemEventWriteOnly(SystemEmitterDoc& emitter, Guid output, StringView eventName,
                          StringView type) noexcept {
    const Guid write = emitter.doc.Event(PlumeNodeKind::WriteEvent, eventName, {{"Value", type}});
    emitter.doc.SetValue(write, "Value",
                         type == "int" ? IntBytes({SystemEventIntPayload})
                                       : FloatBytes({SystemEventPayload}));
    emitter.doc.Connect(emitter.map, "Output", write, "Source");
    emitter.doc.Connect(write, "Dest", output, "Source");
    return write;
}

// 처리기 출력 사슬이다. readEvent가 비면 map → 출력, 아니면 map → ReadEvent(readEvent{Value
// type}) → set(target ← Value) → 출력이다.
struct SystemEventHandlerGraph {
    Guid output;
    Guid read;
};

SystemEventHandlerGraph SystemEventHandlerChain(SystemEmitterDoc& emitter, Guid handlerId,
                                                StringView readEvent = StringView(),
                                                StringView type = "float",
                                                StringView target = "Particles.Mass") noexcept {
    SystemEventHandlerGraph graph;
    graph.output = emitter.doc.Output(PlumeScriptRole::ParticleEvent, handlerId);
    if (readEvent.IsEmpty()) {
        emitter.doc.Connect(emitter.map, "Output", graph.output, "Source");
        return graph;
    }

    graph.read = emitter.doc.Event(PlumeNodeKind::ReadEvent, readEvent, {{"Value", type}});
    const Guid set = emitter.doc.MapSet({{target, type}});
    emitter.doc.Connect(emitter.map, "Output", graph.read, "Source");
    emitter.doc.Connect(graph.read, "Dest", set, "Source");
    emitter.doc.Connect(graph.read, "Value", set, target);
    emitter.doc.Connect(set, "Dest", graph.output, "Source");
    return graph;
}

// 원천 source의 eventName을 받는 처리기 요청이다(EveryParticle).
PlumeSystemCompileEventHandler SystemEventHandler(ScriptEnv& env, Guid output, Guid source,
                                                  StringView eventName) noexcept {
    PlumeSystemCompileEventHandler handler;
    handler.id = SystemEventId(SystemEventHandlerLow);
    handler.output = output;
    handler.sourceEmitterId = source;
    handler.sourceEventName = env.Intern(eventName);
    return handler;
}

// output 앞에 map → WriteEvent(<prefix>0{Value float}) → … → WriteEvent(<prefix>count−1) 사슬을
// 둔다(값은 SystemEventPayload).
void SystemEventWriteMany(SystemEmitterDoc& emitter, Guid output, StringView prefix,
                          uint32 count) noexcept {
    Guid source = emitter.map;
    StringView sourcePin = "Output";
    StringBuilder<> name(TestAllocator());
    for (uint32 index = 0; index < count; ++index) {
        name.Clear();
        Need(static_cast<bool>(name.TryAppendFormat("{}{}", prefix, index)), "event name failed");
        const Guid write =
            emitter.doc.Event(PlumeNodeKind::WriteEvent, name.View(), {{"Value", "float"}});
        emitter.doc.SetValue(write, "Value", FloatBytes({SystemEventPayload}));
        emitter.doc.Connect(source, sourcePin, write, "Source");
        source = write;
        sourcePin = "Dest";
    }

    emitter.doc.Connect(source, sourcePin, output, "Source");
}

// 처리기 하나가 결과 형식을 지나도 같은가(id·mode·수·표지·원천).
bool SystemEventSameHandler(const PlumeCompiledEventHandler& want,
                            const PlumeCompiledEventHandlerData& got) noexcept {
    return got.id == want.id && got.mode == want.mode && got.spawnNumber == want.spawnNumber &&
           got.maxEventsPerFrame == want.maxEventsPerFrame &&
           got.minSpawnNumber == want.minSpawnNumber &&
           got.randomSpawnNumber == want.randomSpawnNumber &&
           got.updateInitialValues == want.updateInitialValues &&
           got.sourceEmitter == want.sourceEmitter && got.sourceGenerator == want.sourceGenerator;
}

// 컴파일 결과를 결과 형식으로 쓰고 읽으면 이미터마다 생성기(이름·layout 이름·타입·생성·갱신
// 데이터셋 번호)·처리기·처리기 스크립트 byte·uniform 수가 같은가(형식 6 왕복 — 생성 쪽·공유
// 생성기·자기·비활성 원천, PU5g3 구현 리뷰).
bool SystemEventRoundTrip(const PlumeCompiledSystem& compiled) noexcept {
    Array<uint8> bytes(TestAllocator());
    PlumeCompiledSystemData data;
    if (!WritePlumeCompiledSystemData(compiled, bytes) ||
        !ReadPlumeCompiledSystemData(bytes.View(), data) ||
        data.emitters.Size() != compiled.emitters.Size()) {
        return false;
    }

    for (usize slot = 0; slot < data.emitters.Size(); ++slot) {
        const Array<PlumeCompiledEventGenerator>& expected =
            compiled.emitters[slot].eventGenerators;
        const Array<PlumeCompiledEventGeneratorData>& read = data.emitters[slot].eventGenerators;
        if (read.Size() != expected.Size()) {
            return false;
        }

        const PlumeCompiledEmitter& wantEmitter = compiled.emitters[slot];
        const PlumeCompiledEmitterData& gotEmitter = data.emitters[slot];
        if (gotEmitter.eventHandlers.Size() != wantEmitter.eventHandlers.Size() ||
            gotEmitter.eventHandlerScripts.Size() != wantEmitter.eventHandlerScripts.Size()) {
            return false;
        }

        for (usize index = 0; index < gotEmitter.eventHandlers.Size(); ++index) {
            const PlumeCompiledScript& wantScript = wantEmitter.eventHandlerScripts[index];
            const PlumeCompiledScriptData& gotScript = gotEmitter.eventHandlerScripts[index];
            if (!SystemEventSameHandler(wantEmitter.eventHandlers[index],
                                        gotEmitter.eventHandlers[index]) ||
                !SystemSameBytes(gotScript.bytecode, wantScript.vm.bytecode) ||
                gotScript.uniforms.Size() != wantScript.uniforms.Size()) {
                return false;
            }
        }

        for (usize index = 0; index < read.Size(); ++index) {
            const PlumeCompiledEventGenerator& want = expected[index];
            const PlumeCompiledEventGeneratorData& got = read[index];
            if (got.name.View() != want.name.View() || got.spawnDataSet != want.spawnDataSet ||
                got.updateDataSet != want.updateDataSet ||
                got.layout.VariableCount() != want.layout.VariableCount()) {
                return false;
            }

            for (int32 variable = 0; variable < got.layout.VariableCount(); ++variable) {
                if (got.layout.Variable(variable).name != want.layout.Variable(variable).name ||
                    got.layout.Variable(variable).type != want.layout.Variable(variable).type) {
                    return false;
                }
            }
        }
    }

    return true;
}

bool SystemEventOrderIs(const PlumeCompiledSystem& compiled,
                        std::initializer_list<int32> order) noexcept {
    if (compiled.emitterOrder.Size() != order.size()) {
        return false;
    }

    usize index = 0;
    for (const int32 slot : order) {
        if (compiled.emitterOrder[index++] != slot) {
            return false;
        }
    }

    return true;
}

// 기본 사슬 이미터 count개(slot 차례 id 0..count−1)와 의존(deps[slot] — slot 번호 목록)으로
// 컴파일한다. disabled slot은 꺼진다(-1이면 없음).
struct SystemEventOrderCase {
    usize count = 0;
    // deps[slot]의 의존 slot 목록이다(최대 둘, -1은 비움).
    int32 deps[SystemEventMaxEmitters][SystemEventMaxDependencies] = {
        {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}};
    int32 disabled = -1;
};

PlumeCompiledSystem SystemEventOrderCompile(ScriptEnv& env,
                                            const SystemEventOrderCase& orderCase) noexcept {
    SystemEmitterDoc docs[SystemEventMaxEmitters] = {SystemEmitterDoc(env), SystemEmitterDoc(env),
                                                     SystemEmitterDoc(env), SystemEmitterDoc(env)};
    PlumeSystemCompileEmitter emitters[SystemEventMaxEmitters];
    Guid deps[SystemEventMaxEmitters][SystemEventMaxDependencies];
    for (usize slot = 0; slot < orderCase.count; ++slot) {
        SystemDefaultChains(docs[slot]);
        emitters[slot] = docs[slot].Entry(slot, SystemEventNames[slot]);
        usize depCount = 0;
        for (const int32 dependency : orderCase.deps[slot]) {
            if (dependency >= 0) {
                deps[slot][depCount++] = StageEmitterId(static_cast<uint64>(dependency));
            }
        }

        emitters[slot].emitterDependencies = Span<const Guid>(deps[slot], depCount);
        emitters[slot].enabled = static_cast<int32>(slot) != orderCase.disabled;
    }

    SystemEventGraph system(env, orderCase.count);
    return system.Compile(env, Span<const PlumeSystemCompileEmitter>(emitters, orderCase.count));
}

} // namespace

TEST(PlumeCompiler_SystemEventGenerators) {
    // 생성이 Alpha, 갱신이 Hit·Alpha를 쓰면(갱신 Alpha는 같은 layout) 생성기는 이름 차례로
    // Alpha(생성 1·갱신 2)·Hit(생성 없음·갱신 1)이다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitter.Pass(emitter.emitterUpdate);
    SystemEventWriteOnly(emitter, emitter.particleSpawn, "Alpha", "float");
    const Guid hit = emitter.doc.Event(PlumeNodeKind::WriteEvent, "Hit", {{"Value", "float"}});
    const Guid alpha = emitter.doc.Event(PlumeNodeKind::WriteEvent, "Alpha", {{"Value", "float"}});
    emitter.doc.SetValue(hit, "Value", FloatBytes({SystemEventPayload}));
    emitter.doc.SetValue(alpha, "Value", FloatBytes({SystemEventPayload}));
    emitter.doc.Connect(emitter.map, "Output", hit, "Source");
    emitter.doc.Connect(hit, "Dest", alpha, "Source");
    emitter.doc.Connect(alpha, "Dest", emitter.particleUpdate, "Source");
    SystemDoc system(env);
    const PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const Array<PlumeCompiledEventGenerator>& generators = compiled.emitters[0].eventGenerators;
    REQUIRE(generators.Size() == 2);
    CHECK(generators[0].name.View() == "Alpha");
    CHECK(generators[0].spawnDataSet == 1);
    CHECK(generators[0].updateDataSet == 2);
    CHECK(SystemLayoutIs(generators[0].layout, {"Value"}));
    CHECK(generators[0].layout.Variable(0).type == PlumeTypes::Float);
    CHECK(generators[1].name.View() == "Hit");
    CHECK(generators[1].spawnDataSet == -1);
    CHECK(generators[1].updateDataSet == 1);
    // 처리기가 없으면 처리기 목록·스크립트는 비고 순서는 이미터 하나다.
    CHECK(compiled.emitters[0].eventHandlers.IsEmpty());
    CHECK(compiled.emitters[0].eventHandlerScripts.IsEmpty());
    CHECK(SystemEventOrderIs(compiled, {0}));
    // 생성기 둘(생성·갱신 공유 하나)이 결과 형식을 지나도 같다.
    CHECK(SystemEventRoundTrip(compiled));
}

TEST(PlumeCompiler_SystemEventGeneratorLayoutMismatch) {
    // 생성과 갱신이 같은 이름을 다른 payload 타입으로 쓰면 갱신 쪽 노드에 EventLayoutMismatch다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitter.Pass(emitter.emitterUpdate);
    SystemEventWriteOnly(emitter, emitter.particleSpawn, "Hit", "float");
    const Guid updateWrite = SystemEventWriteOnly(emitter, emitter.particleUpdate, "Hit", "int");
    SystemDoc system(env);
    const PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    CHECK(!compiled.succeeded);
    REQUIRE(SystemOnly(compiled, PlumeCompileMessageCode::EventLayoutMismatch, "Hit"));
    CHECK(compiled.messages[0].node == updateWrite);
    CHECK(compiled.messages[0].role == PlumeScriptRole::ParticleUpdate);
    CHECK(compiled.messages[0].emitter == StageEmitterId(0));
}

TEST(PlumeCompiler_SystemEventHandlerSource) {
    // B(slot 0)의 처리기가 A(slot 1)의 Hit를 받는다: 원천 slot 1·생성기 0, 처리기 필드가
    // 옮겨지고 처리기 스크립트가 컴파일된다. 실행 순서는 A 다음 B다.
    ScriptEnv env;
    SystemEmitterDoc emitterB(env);
    SystemDefaultChains(emitterB);
    const SystemEventHandlerGraph graph =
        SystemEventHandlerChain(emitterB, SystemEventId(SystemEventHandlerLow), "Hit");
    SystemEmitterDoc emitterA(env);
    SystemEventChains(emitterA, "Hit", SystemEventPayload);
    PlumeSystemCompileEventHandler handlers[] = {
        SystemEventHandler(env, graph.output, StageEmitterId(1), "Hit")};
    handlers[0].mode = PlumeScriptExecutionMode::SpawnedParticles;
    handlers[0].spawnNumber = SystemEventSpawnNumber;
    handlers[0].maxEventsPerFrame = SystemEventMaxEvents;
    handlers[0].randomSpawnNumber = true;
    handlers[0].minSpawnNumber = SystemEventMinSpawn;
    handlers[0].updateInitialValues = false;
    PlumeSystemCompileEmitter emitters[] = {emitterB.Entry(0, SystemEmitterB),
                                            emitterA.Entry(1, SystemEmitterA)};
    emitters[0].eventHandlers = handlers;
    SystemEventGraph system(env, 2);
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const PlumeCompiledEmitter& b = compiled.emitters[0];
    REQUIRE(b.eventHandlers.Size() == 1);
    const PlumeCompiledEventHandler& handler = b.eventHandlers[0];
    CHECK(handler.id == SystemEventId(SystemEventHandlerLow));
    CHECK(handler.mode == PlumeScriptExecutionMode::SpawnedParticles);
    CHECK(handler.spawnNumber == SystemEventSpawnNumber);
    CHECK(handler.maxEventsPerFrame == SystemEventMaxEvents);
    CHECK(handler.randomSpawnNumber);
    CHECK(handler.minSpawnNumber == 1);
    CHECK(!handler.updateInitialValues);
    CHECK(handler.sourceEmitter == 1);
    CHECK(handler.sourceGenerator == 0);
    REQUIRE(b.eventHandlerScripts.Size() == 1);
    const PlumeCompiledScript& script = b.eventHandlerScripts[0];
    CHECK(script.succeeded);
    REQUIRE(script.eventsRead.Size() == 1);
    CHECK(script.eventsRead[0].node == graph.read);
    CHECK(script.eventsRead[0].dataSet == 1);
    // 처리기 스크립트 layout은 이미터 layout이다(Mass를 쓴다).
    CHECK(static_cast<bool>(script.particleLayout.FindVariable("Particles.Mass")));
    CHECK(script.particleLayout.VariableCount() == b.particleLayout.VariableCount());
    // A는 생성기 하나(갱신 Hit)이고 처리기가 없다.
    REQUIRE(compiled.emitters[1].eventGenerators.Size() == 1);
    CHECK(compiled.emitters[1].eventHandlers.IsEmpty());
    CHECK(SystemEventOrderIs(compiled, {1, 0}));
}

TEST(PlumeCompiler_SystemEventHandlerSelfAndDisabled) {
    // 원천 id가 비면 자기 이미터다. 꺼진 원천은 원천 -1·생성기 -1이고 EventNotFound를 내지 않는다
    // (EventSourceDisabled Warning만 — PU5g1).
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemEventChains(emitterA, "Hit", SystemEventPayload);
    const SystemEventHandlerGraph graph =
        SystemEventHandlerChain(emitterA, SystemEventId(SystemEventHandlerLow), "Hit");
    {
        const PlumeSystemCompileEventHandler handlers[] = {
            SystemEventHandler(env, graph.output, Guid(), "Hit")};
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
        emitters[0].eventHandlers = handlers;
        SystemEventGraph system(env, 1);
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(compiled.emitters[0].eventHandlers.Size() == 1);
        CHECK(compiled.emitters[0].eventHandlers[0].sourceEmitter == 0);
        CHECK(compiled.emitters[0].eventHandlers[0].sourceGenerator == 0);
        CHECK(SystemEventOrderIs(compiled, {0}));
        // 자기 원천 처리기도 결과 형식을 지나 같다.
        CHECK(SystemEventRoundTrip(compiled));
    }

    {
        SystemEmitterDoc emitterB(env);
        SystemDefaultChains(emitterB);
        const SystemEventHandlerGraph other =
            SystemEventHandlerChain(emitterB, SystemEventId(SystemEventHandlerLow), "Hit");
        const PlumeSystemCompileEventHandler handlers[] = {
            SystemEventHandler(env, other.output, StageEmitterId(0), "Hit")};
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                                emitterB.Entry(1, SystemEmitterB)};
        emitters[0].enabled = false;
        emitters[1].eventHandlers = handlers;
        SystemEventGraph system(env, 2);
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(compiled.succeeded);
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::EventNotFound) == 0);
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::EventSourceDisabled) == 1);
        REQUIRE(compiled.emitters[1].eventHandlers.Size() == 1);
        CHECK(compiled.emitters[1].eventHandlers[0].sourceEmitter == -1);
        CHECK(compiled.emitters[1].eventHandlers[0].sourceGenerator == -1);
        CHECK(SystemEventOrderIs(compiled, {1}));
        // 비활성 원천(-1·-1)도 결과 형식을 지나 같다.
        CHECK(SystemEventRoundTrip(compiled));
    }
}

TEST(PlumeCompiler_SystemEventHandlerErrors) {
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemEventChains(emitterA, "Hit", SystemEventPayload);
    {
        // 원천에 그 이름 생성기가 없으면 처리기 출력에 EventNotFound다(ReadEvent 없는 처리기).
        SystemEmitterDoc emitterB(env);
        SystemDefaultChains(emitterB);
        const SystemEventHandlerGraph graph =
            SystemEventHandlerChain(emitterB, SystemEventId(SystemEventHandlerLow));
        const PlumeSystemCompileEventHandler handlers[] = {
            SystemEventHandler(env, graph.output, StageEmitterId(0), "Missing")};
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                                emitterB.Entry(1, SystemEmitterB)};
        emitters[1].eventHandlers = handlers;
        SystemEventGraph system(env, 2);
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(!compiled.succeeded);
        REQUIRE(SystemOnly(compiled, PlumeCompileMessageCode::EventNotFound, "Missing"));
        CHECK(compiled.messages[0].node == graph.output);
        CHECK(compiled.messages[0].role == PlumeScriptRole::ParticleEvent);
        CHECK(compiled.messages[0].emitter == StageEmitterId(1));
    }

    {
        // ReadEvent payload 타입이 원천 생성기와 다르면 읽기 노드에 EventLayoutMismatch다.
        SystemEmitterDoc emitterB(env);
        SystemDefaultChains(emitterB);
        const SystemEventHandlerGraph graph = SystemEventHandlerChain(
            emitterB, SystemEventId(SystemEventHandlerLow), "Hit", "int", "Particles.Count");
        const PlumeSystemCompileEventHandler handlers[] = {
            SystemEventHandler(env, graph.output, StageEmitterId(0), "Hit")};
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                                emitterB.Entry(1, SystemEmitterB)};
        emitters[1].eventHandlers = handlers;
        SystemEventGraph system(env, 2);
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(!compiled.succeeded);
        REQUIRE(SystemOnly(compiled, PlumeCompileMessageCode::EventLayoutMismatch, "Hit"));
        CHECK(compiled.messages[0].node == graph.read);
        CHECK(compiled.messages[0].role == PlumeScriptRole::ParticleEvent);
        CHECK(compiled.messages[0].emitter == StageEmitterId(1));
    }
}

TEST(PlumeCompiler_SystemEventInterpolated) {
    // 보간 생성 link: 생성 Alpha·갱신 Hit면 link 스크립트 이벤트는 Alpha 1·Hit 2(갱신 번호 + 생성
    // 수)이고, 생성기 Hit는 생성 2·갱신 1을 같이 쓴다. 둘이 같은 이름을 쓰면 갱신 쪽
    // DuplicateEventWrite다.
    ScriptEnv env;
    {
        SystemEmitterDoc emitter(env);
        emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
        emitter.Pass(emitter.emitterUpdate);
        SystemEventWriteOnly(emitter, emitter.particleSpawn, "Alpha", "float");
        SystemEventWriteOnly(emitter, emitter.particleUpdate, "Hit", "float");
        SystemDoc system(env);
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        emitters[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        const PlumeCompiledEmitter& a = compiled.emitters[0];
        REQUIRE(a.particleSpawn.eventsWritten.Size() == 2);
        CHECK(SystemEventNameIs(env, a.particleSpawn.eventsWritten[0].name, "Alpha"));
        CHECK(a.particleSpawn.eventsWritten[0].dataSet == 1);
        CHECK(SystemEventNameIs(env, a.particleSpawn.eventsWritten[1].name, "Hit"));
        CHECK(a.particleSpawn.eventsWritten[1].dataSet == 2);
        REQUIRE(a.particleUpdate.eventsWritten.Size() == 1);
        CHECK(a.particleUpdate.eventsWritten[0].dataSet == 1);
        REQUIRE(a.eventGenerators.Size() == 2);
        CHECK(a.eventGenerators[0].spawnDataSet == 1);
        CHECK(a.eventGenerators[0].updateDataSet == -1);
        CHECK(a.eventGenerators[1].spawnDataSet == 2);
        CHECK(a.eventGenerators[1].updateDataSet == 1);
        // 보간 link의 생성 쪽 번호(Hit 생성 2·갱신 1)도 결과 형식을 지나 같다.
        CHECK(SystemEventRoundTrip(compiled));
        // link 스크립트 실행: 데이터셋 1·2 모두 모든 행이 payload를 쓴다.
        ScriptRun run(a.particleSpawn, SystemEventRows);
        CHECK(run.program.DataSetCount() == SystemEventLinkDataSets);
        const PlumeVmExecutionReport report = run.Execute();
        CHECK(report.outputCount[1] == static_cast<int32>(SystemEventRows));
        CHECK(report.outputCount[2] == static_cast<int32>(SystemEventRows));
        CHECK(run.EventOutFloat(1, 0, 0) == SystemEventPayload);
        CHECK(run.EventOutFloat(2, 0, 0) == SystemEventPayload);
    }

    {
        // 갱신만 쓰면 link 스크립트도 그 이벤트를 1로 쓴다(생성 이벤트 0개).
        SystemEmitterDoc emitter(env);
        emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
        emitter.Pass(emitter.emitterUpdate);
        emitter.WriteFloat(emitter.particleSpawn, "Particles.Age", SystemSpawnAge);
        SystemEventWriteOnly(emitter, emitter.particleUpdate, "Hit", "float");
        SystemDoc system(env);
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        emitters[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        const PlumeCompiledEmitter& a = compiled.emitters[0];
        REQUIRE(a.particleSpawn.eventsWritten.Size() == 1);
        CHECK(a.particleSpawn.eventsWritten[0].dataSet == 1);
        REQUIRE(a.eventGenerators.Size() == 1);
        CHECK(a.eventGenerators[0].spawnDataSet == 1);
        CHECK(a.eventGenerators[0].updateDataSet == 1);
        ScriptRun run(a.particleSpawn, SystemEventRows);
        const PlumeVmExecutionReport report = run.Execute();
        CHECK(report.outputCount[1] == static_cast<int32>(SystemEventRows));
        CHECK(run.EventOutFloat(1, 0, SystemEventRows - 1) == SystemEventPayload);
    }

    {
        // 생성·갱신이 따로는 VM 상한 안이어도 link 합(1 + 생성 수 + 갱신 수)이 넘으면 link
        // ScriptTooLarge다(role ParticleSpawnInterpolated).
        SystemEmitterDoc emitter(env);
        emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
        emitter.Pass(emitter.emitterUpdate);
        SystemEventWriteMany(emitter, emitter.particleSpawn, "S", SystemEventHalfWrites);
        SystemEventWriteMany(emitter, emitter.particleUpdate, "U", SystemEventHalfWrites);
        SystemDoc system(env);
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        emitters[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(!compiled.succeeded);
        REQUIRE(SystemOnly(compiled, PlumeCompileMessageCode::ScriptTooLarge,
                           "InterpolatedSpawn link"));
        CHECK(compiled.messages[0].role == PlumeScriptRole::ParticleSpawnInterpolated);
    }

    {
        SystemEmitterDoc emitter(env);
        emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
        emitter.Pass(emitter.emitterUpdate);
        SystemEventWriteOnly(emitter, emitter.particleSpawn, "Hit", "float");
        const Guid updateWrite =
            SystemEventWriteOnly(emitter, emitter.particleUpdate, "Hit", "float");
        SystemDoc system(env);
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        emitters[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(!compiled.succeeded);
        REQUIRE(SystemOnly(compiled, PlumeCompileMessageCode::DuplicateEventWrite, "Hit"));
        CHECK(compiled.messages[0].node == updateWrite);
        CHECK(compiled.messages[0].role == PlumeScriptRole::ParticleUpdate);
    }
}

TEST(PlumeCompiler_SystemEventHandlerGather) {
    // 처리기만 쓰는 속성(Particles.Count — 렌더러가 읽는다)도 이미터 layout에 모인다. 다듬기는
    // 처리기만 읽는 속성(Particles.Age)을 남긴다(읽는 곳 없는 생성 Age는 처리기가 없으면
    // 다듬어진다). 처리기 이미터 B(slot 0)는 이벤트를 쓰지 않고 A(slot 1)의 Hit를 받는다. 이벤트를
    // 쓰는 A는 다듬지 않는다(06.12.11절 다듬기 5항 — 읽는 곳 없는 Age도 남는다).
    ScriptEnv env;
    for (const bool withHandler : {false, true}) {
        SystemEmitterDoc emitterB(env);
        SystemDefaultChains(emitterB);
        PlumeSystemCompileEventHandler handlers[1];
        if (withHandler) {
            const Guid output = emitterB.doc.Output(PlumeScriptRole::ParticleEvent,
                                                    SystemEventId(SystemEventHandlerLow));
            const Guid get = emitterB.doc.MapGet({{"Particles.Age", "float"}});
            const Guid set = emitterB.doc.MapSet({{"Particles.Count", "float"}});
            emitterB.doc.Connect(emitterB.map, "Output", get, "Source");
            emitterB.doc.Connect(emitterB.map, "Output", set, "Source");
            emitterB.doc.Connect(get, "Particles.Age", set, "Particles.Count");
            emitterB.doc.Connect(set, "Dest", output, "Source");
            handlers[0] = SystemEventHandler(env, output, StageEmitterId(1), "Hit");
        }

        SystemEmitterDoc emitterA(env);
        SystemEventChains(emitterA, "Hit", SystemEventPayload);
        PlumeSystemCompileEmitter emitters[] = {emitterB.Entry(0, SystemEmitterB),
                                                emitterA.Entry(1, SystemEmitterA)};
        const usize handlerCount = withHandler ? 1 : 0;
        emitters[0].eventHandlers =
            Span<const PlumeSystemCompileEventHandler>(handlers, handlerCount);
        const Name renderer[] = {env.Intern("Particles.Count")};
        emitters[0].rendererAttributes = Span<const Name>(renderer, handlerCount);
        SystemEventGraph system(env, 2);
        system.trim = true;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        const PlumeCompiledEmitter& b = compiled.emitters[0];
        CHECK(static_cast<bool>(b.particleLayout.FindVariable("Particles.Age")) == withHandler);
        CHECK(static_cast<bool>(b.particleLayout.FindVariable("Particles.Count")) == withHandler);
        if (withHandler) {
            REQUIRE(b.eventHandlerScripts.Size() == 1);
            CHECK(b.eventHandlerScripts[0].particleLayout.VariableCount() ==
                  b.particleLayout.VariableCount());
        }

        const PlumeCompiledEmitter& a = compiled.emitters[1];
        CHECK(static_cast<bool>(a.particleLayout.FindVariable("Particles.Age")));
        CHECK(static_cast<bool>(a.particleLayout.FindVariable("Particles.Mass")));
    }
}

TEST(PlumeCompiler_SystemEventOrder) {
    ScriptEnv env;
    {
        // 사슬: A ← B ← C(A가 B에, B가 C에 의존) → C·B·A.
        SystemEventOrderCase orderCase;
        orderCase.count = 3;
        orderCase.deps[0][0] = 1;
        orderCase.deps[1][0] = 2;
        const PlumeCompiledSystem compiled = SystemEventOrderCompile(env, orderCase);
        CHECK(compiled.messages.IsEmpty());
        CHECK(SystemEventOrderIs(compiled, {2, 1, 0}));
    }

    {
        // 다이아몬드: A → B·C, B·C → D → D, B, C, A(같은 우선순위는 slot 차례).
        SystemEventOrderCase orderCase;
        orderCase.count = 4;
        orderCase.deps[0][0] = 1;
        orderCase.deps[0][1] = 2;
        orderCase.deps[1][0] = 3;
        orderCase.deps[2][0] = 3;
        const PlumeCompiledSystem compiled = SystemEventOrderCompile(env, orderCase);
        CHECK(compiled.messages.IsEmpty());
        CHECK(SystemEventOrderIs(compiled, {3, 1, 2, 0}));
    }

    {
        // 자기 의존은 무시한다(경고 없음).
        SystemEventOrderCase orderCase;
        orderCase.count = 2;
        orderCase.deps[0][0] = 0;
        const PlumeCompiledSystem compiled = SystemEventOrderCompile(env, orderCase);
        CHECK(compiled.messages.IsEmpty());
        CHECK(SystemEventOrderIs(compiled, {0, 1}));
    }

    {
        // 순환 A ↔ B: 뒤 간선(B → A) 하나만 무시하고 EmitterOrderCycle Warning은 한 번(B)이다.
        // 순환에 의존하는 C는 그래도 뒤다.
        SystemEventOrderCase orderCase;
        orderCase.count = 3;
        orderCase.deps[0][0] = 1;
        orderCase.deps[1][0] = 0;
        orderCase.deps[2][0] = 0;
        const PlumeCompiledSystem compiled = SystemEventOrderCompile(env, orderCase);
        CHECK(compiled.succeeded);
        REQUIRE(SystemOnly(compiled, PlumeCompileMessageCode::EmitterOrderCycle, "B"));
        CHECK(compiled.messages[0].severity == PlumeCompileSeverity::Warning);
        CHECK(compiled.messages[0].role == PlumeScriptRole::SystemSpawn);
        CHECK(compiled.messages[0].emitter == StageEmitterId(1));
        CHECK(SystemEventOrderIs(compiled, {1, 0, 2}));
    }

    {
        // 꺼진 이미터는 순서에 없고 그 의존은 무시한다.
        SystemEventOrderCase orderCase;
        orderCase.count = 3;
        orderCase.deps[0][0] = 1;
        orderCase.disabled = 1;
        const PlumeCompiledSystem compiled = SystemEventOrderCompile(env, orderCase);
        CHECK(compiled.messages.IsEmpty());
        CHECK(SystemEventOrderIs(compiled, {0, 2}));
    }
}

} // namespace rocks::plume_compiler_test::system_event_test
