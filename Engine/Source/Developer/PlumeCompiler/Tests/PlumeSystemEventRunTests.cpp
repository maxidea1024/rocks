#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Plume/ParticleAllocationMode.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEmitterSimSettings.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimUserParameter.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <TestSupport/Test.h>

// PU5g4 이벤트 실행 시험이다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md 8.21.5절, 시험
// 목록 8.21.6절): 손 그래프 시스템(원천 이미터 A의 입자 갱신이 이벤트 Hit을 쓰고, 받는 이미터 B가
// 처리기로 받는다)을 컴파일 → 결과 형식 쓰기 → 읽기 → PlumeSimulationHost로 돌린다. 기대는 tick 전
// 입자 수로 세운다: A의 갱신은 tick 처음의 A 입자마다 이벤트 하나를 쓰고, B는 실행 순서상 A 뒤라
// 같은 tick 이벤트를 받는다(지연 0). 자기 원천은 지난 tick 이벤트다(지연 1).
namespace rocks::plume_compiler_test::system_event_run_test {

namespace {

constexpr usize RunFrames = 5;
constexpr float RunDelta = 0.25f;
constexpr uint64 RunHostSeed = 3;
constexpr int32 RunSystemSeed = 11;
constexpr int32 RunStateActive = static_cast<int32>(PlumeExecutionState::Active);
constexpr int32 RunSourceSpawn = 2;
constexpr int32 RunReceiverSpawn = 3;
constexpr int32 RunSpawnNumber = 2;
constexpr int32 RunMaxEvents = 3;
constexpr int32 RunRandomMin = 1;
constexpr int32 RunRandomMax = 3;
constexpr float RunPayload = 6.5f;
constexpr float RunSourceMass = 1.0f;
constexpr float RunSpawnZero = 0.0f;
constexpr int32 RunAliveFalse = 0;
constexpr uint64 RunHandlerHigh = 0xE7E7;
constexpr uint64 RunHandlerLow = 1;
constexpr usize RunSourceSlot = 0;
constexpr usize RunReceiverSlot = 1;
constexpr usize RunTwoEmitters = 2;
constexpr usize RunOneEmitter = 1;
// 공유 생성기 시험의 생성 쪽 payload다(갱신 쪽은 RunPayload).
constexpr float RunSpawnPayload = 2.5f;
// 받는 쪽 생성 때 Mass 값이다.
constexpr float RunMassStart = 0.0f;
// 할당 한도 시험의 처리기 생성 수(원천 2행이면 PlumeMaxCpuParticlesPerEmitter를 넘는다)다.
constexpr int32 RunHugeSpawnNumber = 600000;
// min 0 무작위 수 시험의 범위다.
constexpr int32 RunZeroMin = 0;
// 원천 이미터 상태를 정하는 User 매개변수다.
constexpr StringView RunStateUser = "User.AState";
constexpr int32 RunStateInactive = static_cast<int32>(PlumeExecutionState::Inactive);
constexpr int32 RunStateInactiveClear = static_cast<int32>(PlumeExecutionState::InactiveClear);
// 상태를 바꾸기 전에 돌리는 프레임 수다.
constexpr usize RunWarmFrames = 3;
// 처리기가 읽는 User 값이다(기본값·바꾼 값).
constexpr StringView RunScaleUser = "User.Scale";
constexpr float RunScaleBefore = 4.0f;
constexpr float RunScaleAfter = 7.0f;
// chunk 결정성 시험의 VM chunk 행 수다(첫 값이 기준).
constexpr uint32 RunChunkRows[] = {128u, 8u, 64u};
// 생성 순서 한 원소(처리기 원소)의 입자 수로 행을 묶는 나눗수다(= RunSpawnNumber).
constexpr int32 RunEntrySize = RunSpawnNumber;
// 처리기가 죽이는 원천 행 수다: Tag(원천 행 번호) ≤ ExecutionCount(원소 크기 = RunSpawnNumber)인
// 행 0..RunSpawnNumber.
constexpr int32 RunKilledTagRows = RunSpawnNumber + 1;
// FixedCount 이미터 상한과 그 시험의 자기 처리기 생성 수다(이벤트 생성 합이 상한을 크게 넘는다).
constexpr int32 RunFixedCount = 16;
// 두 번째 처리기(ReadEvent 없음)의 id 아래 값·생성 수·Mass 값이다.
constexpr uint64 RunSecondHandlerLow = 2;
constexpr int32 RunSecondSpawnNumber = 1;
constexpr float RunSecondMass = 9.5f;
// 결정성 시험의 두 번째 호스트 seed다(인스턴스 seed가 달라지는 값).
constexpr uint64 RunOtherHostSeed = 99;

// 시스템 그래프다: 생성·갱신 사슬이 이미터 0..count−1의 EmitterRef를 차례로 지난다.
struct RunGraph {
    RunGraph(ScriptEnv& environment, usize count) noexcept : doc(environment) {
        const Guid spawnMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({RunStateActive}));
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

    ScriptDoc doc;
    Guid spawn;
    Guid update;
};

// PlumeSpawnInfo 값 byte다(member 차례 — Count int, InterpStartDt float, IntervalDt float,
// SpawnGroup int).
Array<uint8> RunSpawnInfo(int32 count) noexcept {
    Array<uint8> bytes = IntBytes({count});
    const Array<uint8> floats = FloatBytes({RunSpawnZero, RunSpawnZero});
    const Array<uint8> groups = IntBytes({0});
    Need(static_cast<bool>(bytes.TryAppend(floats.View())) &&
             static_cast<bool>(bytes.TryAppend(groups.View())),
         "spawn info bytes failed");
    return bytes;
}

// 이미터 생성은 실행 상태, 이미터 갱신은 프레임마다 count개 생성 정보(Emitter.Info)를 쓴다.
// userState면 이미터 갱신이 Emitter.ExecutionState를 User.AState로 쓴다(시험이 상태를 바꾼다).
void RunSpawnChains(SystemEmitterDoc& emitter, int32 count, bool userState = false) noexcept {
    emitter.Pass(emitter.emitterSpawn);
    Guid node;
    StringView pin;
    emitter.Front(emitter.emitterUpdate, node, pin);
    if (!userState) {
        const Guid set = emitter.doc.MapSet({{"Emitter.Info", PlumeSpawnInfoTypeName}});
        emitter.doc.SetValue(set, "Emitter.Info", RunSpawnInfo(count));
        emitter.doc.Connect(node, pin, set, "Source");
        emitter.doc.Connect(set, "Dest", emitter.emitterUpdate, "Source");
        return;
    }

    const Guid get = emitter.doc.MapGet({{RunStateUser, PlumeExecutionStateTypeName}});
    const Guid set = emitter.doc.MapSet({{"Emitter.Info", PlumeSpawnInfoTypeName},
                                         {"Emitter.ExecutionState", PlumeExecutionStateTypeName}});
    emitter.doc.SetValue(set, "Emitter.Info", RunSpawnInfo(count));
    emitter.doc.Connect(node, pin, get, "Source");
    emitter.doc.Connect(node, pin, set, "Source");
    emitter.doc.Connect(get, RunStateUser, set, "Emitter.ExecutionState");
    emitter.doc.Connect(set, "Dest", emitter.emitterUpdate, "Source");
}

// 원천: count개씩 생성, 입자 갱신이 Hit{Value = RunPayload}를 쓴다(조건 기본값 참 — 모든 행).
void RunSource(SystemEmitterDoc& emitter, int32 count) noexcept {
    RunSpawnChains(emitter, count);
    emitter.Pass(emitter.particleSpawn);
    emitter.WriteEventChain(emitter.particleUpdate, "Particles.Mass", RunSourceMass, "Hit",
                            RunPayload);
}

// 원천: count개씩 생성, 입자 생성이 Hit{Value = RunPayload}를 쓰고 갱신은 그대로다.
void RunSpawnSource(SystemEmitterDoc& emitter, int32 count) noexcept {
    RunSpawnChains(emitter, count);
    emitter.WriteEventChain(emitter.particleSpawn, "Particles.Mass", RunSourceMass, "Hit",
                            RunPayload);
    emitter.Pass(emitter.particleUpdate);
}

// 원천: 생성이 Hit{RunSpawnPayload}, 갱신이 Hit{RunPayload}를 쓴다(공유 생성기 하나).
void RunSharedSource(SystemEmitterDoc& emitter, int32 count) noexcept {
    RunSpawnChains(emitter, count);
    emitter.WriteEventChain(emitter.particleSpawn, "Particles.Mass", RunSourceMass, "Hit",
                            RunSpawnPayload);
    emitter.WriteEventChain(emitter.particleUpdate, "Particles.Mass", RunSourceMass, "Hit",
                            RunPayload);
}

// 원천: count개씩 생성(userState면 상태는 User.AState), 갱신이 Hit{Value = RunPayload}를 쓴 뒤
// 자기 입자를 모두 죽인다(이벤트는 죽은 행도 쓴다 — 조건 기본값 참).
void RunKillSource(SystemEmitterDoc& emitter, int32 count, bool userState) noexcept {
    RunSpawnChains(emitter, count, userState);
    emitter.Pass(emitter.particleSpawn);
    const Guid write = emitter.doc.Event(PlumeNodeKind::WriteEvent, "Hit", {{"Value", "float"}});
    emitter.doc.SetValue(write, "Value", FloatBytes({RunPayload}));
    const Guid kill = emitter.doc.MapSet({{"DataInstance.Alive", "bool"}});
    emitter.doc.SetValue(kill, "DataInstance.Alive", IntBytes({RunAliveFalse}));
    emitter.doc.Connect(emitter.map, "Output", write, "Source");
    emitter.doc.Connect(write, "Dest", kill, "Source");
    emitter.doc.Connect(kill, "Dest", emitter.particleUpdate, "Source");
}

// 원천: count개씩 생성, 갱신이 Hit{Value int = Particles.UniqueID}를 쓴다(원천은 죽이지 않아
// UniqueID = 행 번호다).
void RunUidSource(SystemEmitterDoc& emitter, int32 count) noexcept {
    RunSpawnChains(emitter, count);
    emitter.Pass(emitter.particleSpawn);
    const Guid get = emitter.doc.MapGet({{"Particles.UniqueID", "int"}});
    const Guid write = emitter.doc.Event(PlumeNodeKind::WriteEvent, "Hit", {{"Value", "int"}});
    emitter.doc.Connect(emitter.map, "Output", get, "Source");
    emitter.doc.Connect(emitter.map, "Output", write, "Source");
    emitter.doc.Connect(get, "Particles.UniqueID", write, "Value");
    emitter.doc.Connect(write, "Dest", emitter.particleUpdate, "Source");
}

// 처리기 출력이다: ReadEvent(Hit{Value int}) → Particles.Tag = Value. kill이면 DataInstance.Alive =
// Engine.ExecutionCount < Value(원소 수보다 작은 값의 원소는 모두 죽는다).
Guid RunTagHandlerGraph(SystemEmitterDoc& emitter, bool kill) noexcept {
    ScriptDoc& doc = emitter.doc;
    const Guid output =
        doc.Output(PlumeScriptRole::ParticleEvent, Guid{RunHandlerHigh, RunHandlerLow});
    const Guid read = doc.Event(PlumeNodeKind::ReadEvent, "Hit", {{"Value", "int"}});
    doc.Connect(emitter.map, "Output", read, "Source");
    if (!kill) {
        const Guid set = doc.MapSet({{"Particles.Tag", "int"}});
        doc.Connect(read, "Dest", set, "Source");
        doc.Connect(read, "Value", set, "Particles.Tag");
        doc.Connect(set, "Dest", output, "Source");
        return output;
    }

    const Guid count = doc.MapGet({{"Engine.ExecutionCount", "int"}});
    const Guid less = doc.Op("Numeric::CmpLT");
    const Guid set = doc.MapSet({{"Particles.Tag", "int"}, {"DataInstance.Alive", "bool"}});
    doc.Connect(emitter.map, "Output", count, "Source");
    doc.Connect(count, "Engine.ExecutionCount", less, "A");
    doc.Connect(read, "Value", less, "B");
    doc.Connect(read, "Dest", set, "Source");
    doc.Connect(read, "Value", set, "Particles.Tag");
    doc.Connect(less, "Result", set, "DataInstance.Alive");
    doc.Connect(set, "Dest", output, "Source");
    return output;
}

// 처리기 출력이다: Particles.Mass += ReadEvent(Hit{Value float}).Value(EveryParticle — 행마다
// 더한다).
Guid RunAddHandlerGraph(SystemEmitterDoc& emitter) noexcept {
    ScriptDoc& doc = emitter.doc;
    const Guid output =
        doc.Output(PlumeScriptRole::ParticleEvent, Guid{RunHandlerHigh, RunHandlerLow});
    const Guid read = doc.Event(PlumeNodeKind::ReadEvent, "Hit", {{"Value", "float"}});
    const Guid mass = doc.MapGet({{"Particles.Mass", "float"}});
    const Guid add = doc.Op("Numeric::Add");
    const Guid set = doc.MapSet({{"Particles.Mass", "float"}});
    doc.Connect(emitter.map, "Output", read, "Source");
    doc.Connect(emitter.map, "Output", mass, "Source");
    doc.Connect(mass, "Particles.Mass", add, "A");
    doc.Connect(read, "Value", add, "B");
    doc.Connect(read, "Dest", set, "Source");
    doc.Connect(add, "Result", set, "Particles.Mass");
    doc.Connect(set, "Dest", output, "Source");
    return output;
}

// 처리기 출력이다: kill이면 DataInstance.Alive = 거짓, 아니면 ReadEvent(Hit{Value}) →
// Particles.Mass.
Guid RunHandlerGraph(SystemEmitterDoc& emitter, bool kill) noexcept {
    const Guid output =
        emitter.doc.Output(PlumeScriptRole::ParticleEvent, Guid{RunHandlerHigh, RunHandlerLow});
    const Guid read = emitter.doc.Event(PlumeNodeKind::ReadEvent, "Hit", {{"Value", "float"}});
    emitter.doc.Connect(emitter.map, "Output", read, "Source");
    if (kill) {
        const Guid set = emitter.doc.MapSet({{"DataInstance.Alive", "bool"}});
        emitter.doc.SetValue(set, "DataInstance.Alive", IntBytes({RunAliveFalse}));
        emitter.doc.Connect(read, "Dest", set, "Source");
        emitter.doc.Connect(set, "Dest", output, "Source");
        return output;
    }

    const Guid set = emitter.doc.MapSet({{"Particles.Mass", "float"}});
    emitter.doc.Connect(read, "Dest", set, "Source");
    emitter.doc.Connect(read, "Value", set, "Particles.Mass");
    emitter.doc.Connect(set, "Dest", output, "Source");
    return output;
}

// 처리기 요청이다(원천 source, 이벤트 Hit).
PlumeSystemCompileEventHandler RunHandler(ScriptEnv& env, Guid output, Guid source,
                                          PlumeScriptExecutionMode mode) noexcept {
    PlumeSystemCompileEventHandler handler;
    handler.id = Guid{RunHandlerHigh, RunHandlerLow};
    handler.output = output;
    handler.sourceEmitterId = source;
    handler.sourceEventName = env.Intern("Hit");
    handler.mode = mode;
    handler.spawnNumber = RunSpawnNumber;
    return handler;
}

// 시스템 하나의 선택 설정이다: User 매개변수 선언·실행 값, VM chunk 행 수(0이면 기본), 호스트
// seed, slot마다 이미터 실행 설정.
struct RunConfig {
    Span<const PlumeUserParameterDecl> users;
    Span<const PlumeSimUserParameter> simUsers;
    uint32 chunkRows = 0;
    uint64 hostSeed = RunHostSeed;
    PlumeEmitterSimSettings emitterSettings[RunTwoEmitters];
};

// 컴파일 → 쓰기 → 읽기 → 호스트에 올린 시스템 인스턴스 하나다.
struct RunSystem {
    RunSystem(ScriptEnv& env, RunGraph& graph, Span<const PlumeSystemCompileEmitter> emitters,
              usize emitterCount, const RunConfig& config = {}) noexcept
        : bytes(env.allocator), host(HostSettings(config.chunkRows, config.hostSeed)) {
        for (usize slot = 0; slot < RunTwoEmitters; ++slot) {
            emitterSettings[slot] = config.emitterSettings[slot];
        }

        graph.doc.Canonicalize();
        PlumeSystemCompileRequest request{graph.doc.document, env.registry};
        request.spawnOutput = graph.spawn;
        request.updateOutput = graph.update;
        request.emitters = emitters;
        request.userParameters = config.users;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled), "CompilePlumeSystem failed");
        if (!compiled.Value().succeeded) {
            return;
        }

        Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled.Value(), bytes)),
             "compiled write failed");
        Need(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)),
             "compiled read failed");
        PlumeSystemSimSettings settings;
        settings.compiled = &data;
        settings.randomSeed = RunSystemSeed;
        settings.emitters = Span<const PlumeEmitterSimSettings>(emitterSettings, emitterCount);
        settings.userParameters = config.simUsers;
        auto batch = host.AddSystem(settings);
        Need(static_cast<bool>(batch), "AddSystem failed");
        auto added = batch.Value()->AddInstance(PlumeInstanceSimSettings{});
        Need(static_cast<bool>(added), "AddInstance failed");
        instance = added.Value();
        ready = true;
    }

    // chunkRows가 0이 아니면 VM chunk 행 수다.
    static PlumeSimulationHostSettings HostSettings(uint32 chunkRows, uint64 seed) noexcept {
        PlumeSimulationHostSettings settings;
        settings.seed = seed;
        settings.limitDeltaTime = false;
        if (chunkRows != 0) {
            settings.vmOptions.chunkRows = chunkRows;
        }

        return settings;
    }

    int32 Count(usize slot) const noexcept {
        return instance->Emitter(slot).NumParticles();
    }

    // slot 이미터의 모든 입자 name(float) 값이 value인가.
    bool AllFloat(usize slot, StringView name, float value) const noexcept {
        const PlumeEmitterInstance& emitter = instance->Emitter(slot);
        const PlumeDataSetLayout& layout = data.emitters[slot].particleLayout;
        auto found = layout.FindVariable(name);
        const ParticleBuffer* buffer = emitter.Particles().CurrentData();
        if (!found || buffer == nullptr) {
            return emitter.NumParticles() == 0;
        }

        const float* column = buffer->FloatComponent(layout.Variable(found.Value()).floatStart);
        for (int32 row = 0; row < emitter.NumParticles(); ++row) {
            if (column[row] != value) {
                return false;
            }
        }

        return true;
    }

    // slot 이미터 row 행의 name(float) 값이다.
    float FloatAt(usize slot, StringView name, int32 row) const noexcept {
        const PlumeDataSetLayout& layout = data.emitters[slot].particleLayout;
        auto found = layout.FindVariable(name);
        Need(static_cast<bool>(found), "run float attribute is missing");
        const ParticleBuffer* buffer = instance->Emitter(slot).Particles().CurrentData();
        Need(buffer != nullptr, "run emitter has no particle buffer");
        return buffer->FloatComponent(layout.Variable(found.Value()).floatStart)[row];
    }

    // slot 이미터 row 행의 name(int·Id 첫 성분) 값이다.
    int32 IntAt(usize slot, StringView name, int32 row) const noexcept {
        const PlumeDataSetLayout& layout = data.emitters[slot].particleLayout;
        auto found = layout.FindVariable(name);
        Need(static_cast<bool>(found), "run int attribute is missing");
        const ParticleBuffer* buffer = instance->Emitter(slot).Particles().CurrentData();
        Need(buffer != nullptr, "run emitter has no particle buffer");
        return buffer->Int32Component(layout.Variable(found.Value()).int32Start)[row];
    }

    Array<uint8> bytes;
    PlumeCompiledSystemData data;
    PlumeEmitterSimSettings emitterSettings[RunTwoEmitters];
    PlumeSimulationHost host;
    PlumeSystemInstance* instance = nullptr;
    bool ready = false;
};

// 원천 모양이다(RunPair가 A 그래프를 고른다).
enum class RunSourceKind : uint32 {
    Update,
    Spawn,
    Shared,
    Kill,
    KillUserState,
    Uid
};

// A(원천)·B(처리기, 자기 생성 0) 시스템을 만든다. 처리기는 SpawnedParticles·Hit{Value float} →
// Mass이고(Uid 원천이면 Tag 처리기 — tagKill이면 kill), handler는 B 처리기를 고친다.
struct RunPair {
    explicit RunPair(ScriptEnv& env, RunSourceKind kind = RunSourceKind::Update,
                     bool tagKill = false) noexcept
        : graph(env, RunTwoEmitters), source(env), receiver(env) {
        switch (kind) {
        case RunSourceKind::Update:
            RunSource(source, RunSourceSpawn);
            break;
        case RunSourceKind::Spawn:
            RunSpawnSource(source, RunSourceSpawn);
            break;
        case RunSourceKind::Shared:
            RunSharedSource(source, RunSourceSpawn);
            break;
        case RunSourceKind::Kill:
        case RunSourceKind::KillUserState:
            RunKillSource(source, RunSourceSpawn, kind == RunSourceKind::KillUserState);
            break;
        case RunSourceKind::Uid:
            RunUidSource(source, RunSourceSpawn);
            break;
        }

        RunSpawnChains(receiver, 0);
        receiver.Pass(receiver.particleSpawn);
        receiver.Pass(receiver.particleUpdate);
        const Guid output = kind == RunSourceKind::Uid ? RunTagHandlerGraph(receiver, tagKill)
                                                       : RunHandlerGraph(receiver, false);
        handlers[0] = RunHandler(env, output, StageEmitterId(RunSourceSlot),
                                 PlumeScriptExecutionMode::SpawnedParticles);
        if (kind == RunSourceKind::KillUserState) {
            auto state = PlumeTypeRegistry::Find(PlumeExecutionStateTypeName);
            Need(static_cast<bool>(state), "execution state type is missing");
            users[0] = PlumeUserParameterDecl{env.Intern(RunStateUser), state.Value()};
            simUsers[0] = PlumeSimUserParameter{
                RunStateUser, state.Value(),
                Span<const uint8>(reinterpret_cast<const uint8*>(&stateDefault),
                                  sizeof(stateDefault))};
            userCount = 1;
        }
    }

    // 실행 중 User.AState를 바꾼다(enum 매개변수라 SetInt가 아니라 형식 있는 SetValue —
    // KillUserState).
    static Result<void> SetState(RunSystem& run, int32 state) noexcept {
        auto type = PlumeTypeRegistry::Find(PlumeExecutionStateTypeName);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        return run.instance->Users().SetValue(
            RunStateUser, type.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(&state), sizeof(state)));
    }

    // config의 User 매개변수는 이 쌍의 것으로 바꾼다(KillUserState).
    RunSystem Build(ScriptEnv& env, uint32 chunkRows = 0, RunConfig config = {}) noexcept {
        emitters[RunSourceSlot] = source.Entry(RunSourceSlot, "A");
        emitters[RunReceiverSlot] = receiver.Entry(RunReceiverSlot, "B");
        emitters[RunReceiverSlot].eventHandlers =
            Span<const PlumeSystemCompileEventHandler>(handlers, handlerCount);
        emitters[RunReceiverSlot].persistentIds = receiverIds;
        emitters[RunSourceSlot].enabled = sourceEnabled;
        emitters[RunReceiverSlot].determinism = receiverDeterminism;
        config.emitterSettings[RunReceiverSlot].determinism = receiverDeterminism;
        config.users = Span<const PlumeUserParameterDecl>(users, userCount);
        config.simUsers = Span<const PlumeSimUserParameter>(simUsers, userCount);
        config.chunkRows = chunkRows;
        return RunSystem(env, graph, emitters, RunTwoEmitters, config);
    }

    // 이번 tick 전 수를 기록해 tick하고 B가 만든 수를 돌려준다.
    static int32 TickMade(RunSystem& run, int32& sourceBefore) noexcept {
        sourceBefore = run.Count(RunSourceSlot);
        const int32 receiverBefore = run.Count(RunReceiverSlot);
        Need(static_cast<bool>(run.host.Tick(RunDelta)), "run tick failed");
        return run.Count(RunReceiverSlot) - receiverBefore;
    }

    PlumeUserParameterDecl users[1];
    PlumeSimUserParameter simUsers[1];
    int32 stateDefault = RunStateActive;
    usize userCount = 0;
    bool receiverIds = false;
    bool sourceEnabled = true;
    bool receiverDeterminism = false;
    usize handlerCount = 1;

    RunGraph graph;
    SystemEmitterDoc source;
    SystemEmitterDoc receiver;
    PlumeSystemCompileEventHandler handlers[RunTwoEmitters];
    PlumeSystemCompileEmitter emitters[RunTwoEmitters];
};

} // namespace

TEST(PlumeCompiler_EventRunSpawnedParticles) {
    // SpawnedParticles: B는 tick마다 (tick 처음 A 입자 수) × spawnNumber개를 만들고, 모두 payload를
    // Particles.Mass로 받는다. 실행 순서는 A → B다(처리기 의존).
    ScriptEnv env;
    RunPair pair(env);
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    REQUIRE(run.data.emitterOrder.Size() == RunTwoEmitters);
    CHECK(run.data.emitterOrder[0] == static_cast<int32>(RunSourceSlot));
    CHECK(run.data.emitterOrder[1] == static_cast<int32>(RunReceiverSlot));
    bool grew = false;
    for (usize frame = 0; frame < RunFrames; ++frame) {
        const int32 sourceBefore = run.Count(RunSourceSlot);
        const int32 receiverBefore = run.Count(RunReceiverSlot);
        REQUIRE(static_cast<bool>(run.host.Tick(RunDelta)));
        CHECK(run.Count(RunReceiverSlot) == receiverBefore + sourceBefore * RunSpawnNumber);
        CHECK(run.AllFloat(RunReceiverSlot, "Particles.Mass", RunPayload));
        grew = grew || run.Count(RunReceiverSlot) > 0;
    }

    CHECK(grew);
}

TEST(PlumeCompiler_EventRunMaxEvents) {
    // maxEventsPerFrame: 프레임마다 앞 RunMaxEvents개 이벤트만 센다.
    ScriptEnv env;
    RunPair pair(env);
    pair.handlers[0].maxEventsPerFrame = RunMaxEvents;
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    for (usize frame = 0; frame < RunFrames; ++frame) {
        const int32 sourceBefore = run.Count(RunSourceSlot);
        const int32 receiverBefore = run.Count(RunReceiverSlot);
        REQUIRE(static_cast<bool>(run.host.Tick(RunDelta)));
        const int32 events = sourceBefore < RunMaxEvents ? sourceBefore : RunMaxEvents;
        CHECK(run.Count(RunReceiverSlot) == receiverBefore + events * RunSpawnNumber);
    }
}

TEST(PlumeCompiler_EventRunRandomSpawnNumber) {
    // 무작위 생성 수: 행마다 [min, spawnNumber] 안이고, 같은 설정 두 실행은 수가 같다(해시 —
    // PUD158).
    ScriptEnv env;
    RunPair first(env);
    RunPair second(env);
    for (RunPair* pair : {&first, &second}) {
        pair->handlers[0].spawnNumber = RunRandomMax;
        pair->handlers[0].minSpawnNumber = RunRandomMin;
        pair->handlers[0].randomSpawnNumber = true;
    }

    RunSystem runFirst = first.Build(env);
    RunSystem runSecond = second.Build(env);
    REQUIRE(runFirst.ready);
    REQUIRE(runSecond.ready);
    bool varied = false;
    for (usize frame = 0; frame < RunFrames; ++frame) {
        const int32 sourceBefore = runFirst.Count(RunSourceSlot);
        const int32 receiverBefore = runFirst.Count(RunReceiverSlot);
        REQUIRE(static_cast<bool>(runFirst.host.Tick(RunDelta)));
        REQUIRE(static_cast<bool>(runSecond.host.Tick(RunDelta)));
        const int32 made = runFirst.Count(RunReceiverSlot) - receiverBefore;
        CHECK(made >= sourceBefore * RunRandomMin);
        CHECK(made <= sourceBefore * RunRandomMax);
        varied =
            varied || (made != sourceBefore * RunRandomMin && made != sourceBefore * RunRandomMax);
        CHECK(runFirst.Count(RunReceiverSlot) == runSecond.Count(RunReceiverSlot));
    }

    CHECK(varied);
}

TEST(PlumeCompiler_EventRunEveryParticleKill) {
    // EveryParticle: 이벤트가 있는 tick에는 처리기가 B 입자 전부를 죽인다(그 tick 생성 뒤에 돈다).
    // 이벤트가 없는 첫 tick에는 B 생성이 그대로 남는다.
    ScriptEnv env;
    RunGraph graph(env, RunTwoEmitters);
    SystemEmitterDoc source(env);
    SystemEmitterDoc receiver(env);
    RunSource(source, RunSourceSpawn);
    RunSpawnChains(receiver, RunReceiverSpawn);
    receiver.Pass(receiver.particleSpawn);
    receiver.Pass(receiver.particleUpdate);
    PlumeSystemCompileEventHandler handlers[] = {
        RunHandler(env, RunHandlerGraph(receiver, true), StageEmitterId(RunSourceSlot),
                   PlumeScriptExecutionMode::EveryParticle)};
    PlumeSystemCompileEmitter emitters[] = {source.Entry(RunSourceSlot, "A"),
                                            receiver.Entry(RunReceiverSlot, "B")};
    emitters[RunReceiverSlot].eventHandlers = handlers;
    RunSystem run(env, graph, emitters, RunTwoEmitters);
    REQUIRE(run.ready);
    for (usize frame = 0; frame < RunFrames; ++frame) {
        const int32 sourceBefore = run.Count(RunSourceSlot);
        const int32 receiverBefore = run.Count(RunReceiverSlot);
        REQUIRE(static_cast<bool>(run.host.Tick(RunDelta)));
        const int32 expected = sourceBefore > 0 ? 0 : receiverBefore + RunReceiverSpawn;
        CHECK(run.Count(RunReceiverSlot) == expected);
    }
}

TEST(PlumeCompiler_EventRunSelfSource) {
    // 자기 원천은 지난 tick 이벤트를 받는다(지연 1): tick 뒤 A = 앞 A + 생성 + 지난 tick 이벤트 수
    // × spawnNumber이고, 이번 tick 이벤트 수는 tick 처음 A 수다(갱신만 쓴다).
    ScriptEnv env;
    RunGraph graph(env, RunOneEmitter);
    SystemEmitterDoc source(env);
    RunSource(source, RunSourceSpawn);
    PlumeSystemCompileEventHandler handlers[] = {RunHandler(
        env, RunHandlerGraph(source, false), Guid(), PlumeScriptExecutionMode::SpawnedParticles)};
    PlumeSystemCompileEmitter emitters[] = {source.Entry(RunSourceSlot, "A")};
    emitters[RunSourceSlot].eventHandlers = handlers;
    RunSystem run(env, graph, emitters, RunOneEmitter);
    REQUIRE(run.ready);
    int32 previousEvents = 0;
    for (usize frame = 0; frame < RunFrames; ++frame) {
        const int32 before = run.Count(RunSourceSlot);
        REQUIRE(static_cast<bool>(run.host.Tick(RunDelta)));
        CHECK(run.Count(RunSourceSlot) ==
              before + RunSourceSpawn + previousEvents * RunSpawnNumber);
        previousEvents = before;
    }
}

TEST(PlumeCompiler_EventRunSpawnEvent) {
    // 생성 이벤트: A의 입자 생성이 새 입자마다 Hit을 쓰면 B는 첫 tick부터 tick마다 생성 수 ×
    // spawnNumber개를 받는다(지연 0).
    ScriptEnv env;
    RunPair pair(env, RunSourceKind::Spawn);
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    for (usize frame = 0; frame < RunFrames; ++frame) {
        int32 sourceBefore = 0;
        CHECK(RunPair::TickMade(run, sourceBefore) == RunSourceSpawn * RunSpawnNumber);
        CHECK(run.AllFloat(RunReceiverSlot, "Particles.Mass", RunPayload));
    }
}

TEST(PlumeCompiler_EventRunSharedGeneratorRows) {
    // 공유 생성기 행 차례: 갱신 행(앞 입자 수 — RunPayload)이 먼저, 생성 행(RunSpawnPayload)이
    // 뒤다. B의 새 입자도 원소(행) 차례라 앞 2n개가 갱신 값, 뒤가 생성 값이다.
    ScriptEnv env;
    RunPair pair(env, RunSourceKind::Shared);
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    for (usize frame = 0; frame < RunFrames; ++frame) {
        const int32 receiverBefore = run.Count(RunReceiverSlot);
        int32 sourceBefore = 0;
        const int32 made = RunPair::TickMade(run, sourceBefore);
        REQUIRE(made == (sourceBefore + RunSourceSpawn) * RunSpawnNumber);
        for (int32 index = 0; index < made; ++index) {
            const float expected =
                index < sourceBefore * RunSpawnNumber ? RunPayload : RunSpawnPayload;
            CHECK(run.FloatAt(RunReceiverSlot, "Particles.Mass", receiverBefore + index) ==
                  expected);
        }
    }
}

TEST(PlumeCompiler_EventRunRandomZeroSkip) {
    // min 0 무작위 수: 수 0인 행은 목록에서 빠지지만 뒤 원소는 제 행을 읽는다(PUD157). A의
    // payload는 UniqueID(= 원천 행 번호)라 B의 새 입자 Tag가 그 원소의 원천 행이다: Tag는 행 차례로
    // 늘어나고(같은 원소는 같은 값) 원소 크기는 [1, max]이며, 어느 tick에는 빠진 행이 보인다.
    ScriptEnv env;
    RunPair pair(env, RunSourceKind::Uid);
    pair.handlers[0].spawnNumber = RunRandomMax;
    pair.handlers[0].minSpawnNumber = RunZeroMin;
    pair.handlers[0].randomSpawnNumber = true;
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    bool skipped = false;
    for (usize frame = 0; frame < RunFrames; ++frame) {
        const int32 receiverBefore = run.Count(RunReceiverSlot);
        int32 sourceBefore = 0;
        const int32 made = RunPair::TickMade(run, sourceBefore);
        int32 groups = 0;
        int32 groupSize = 0;
        int32 previous = -1;
        for (int32 index = 0; index < made; ++index) {
            const int32 tag = run.IntAt(RunReceiverSlot, "Particles.Tag", receiverBefore + index);
            CHECK(tag >= 0);
            CHECK(tag < sourceBefore);
            CHECK(tag >= previous);
            if (tag != previous) {
                CHECK(previous < 0 || groupSize <= RunRandomMax);
                skipped = skipped || tag != groups;
                ++groups;
                groupSize = 0;
                previous = tag;
            }

            ++groupSize;
        }

        CHECK(groupSize <= RunRandomMax);
    }

    CHECK(skipped);
}

TEST(PlumeCompiler_EventRunHandlerKillInputRow) {
    // 처리기 kill 뒤 입력 행(PUD157): Tag ≤ 원소 수(2)인 원소는 처리기가 죽인다. 남은 원소는 제
    // 입력 구간(원래 생성 시작)을 읽으므로 B의 UniqueID(생성 차례)가 그 원소의 원천 행과 맞는다:
    // (UniqueID − 이번 tick 전 B 생성 누계) / 원소 크기 = Tag. 남는 수 = 2 × max(0, n − 3).
    ScriptEnv env;
    RunPair pair(env, RunSourceKind::Uid, true);
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    int32 spawnedTotal = 0;
    bool survived = false;
    for (usize frame = 0; frame < RunFrames; ++frame) {
        const int32 receiverBefore = run.Count(RunReceiverSlot);
        int32 sourceBefore = 0;
        const int32 made = RunPair::TickMade(run, sourceBefore);
        const int32 killedRows = sourceBefore < RunKilledTagRows ? sourceBefore : RunKilledTagRows;
        CHECK(made == (sourceBefore - killedRows) * RunSpawnNumber);
        for (int32 index = 0; index < made; ++index) {
            const int32 row = receiverBefore + index;
            const int32 tag = run.IntAt(RunReceiverSlot, "Particles.Tag", row);
            const int32 unique = run.IntAt(RunReceiverSlot, "Particles.UniqueID", row);
            CHECK(tag > RunSpawnNumber);
            CHECK((unique - spawnedTotal) / RunEntrySize == tag);
            survived = true;
        }

        spawnedTotal += sourceBefore * RunSpawnNumber;
    }

    CHECK(survived);
}

TEST(PlumeCompiler_EventRunPersistentIds) {
    // 영속 ID: 처리기가 죽여도 살아 있는 행마다 ID 표가 그 행을 가리키고(처리되지 않은 앞 행 포함 —
    // CarryIds), ID가 겹치지 않으며 maxUsedId가 모든 ID를 덮고, 이번 프레임 SpawnedIds는 죽인
    // 입자도 남긴다(이벤트 생성 수와 같다).
    ScriptEnv env;
    RunPair pair(env, RunSourceKind::Uid, true);
    pair.receiverIds = true;
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    bool checked = false;
    for (usize frame = 0; frame < RunFrames; ++frame) {
        int32 sourceBefore = 0;
        RunPair::TickMade(run, sourceBefore);
        const ParticleSet& set = run.instance->Emitter(RunReceiverSlot).Particles();
        CHECK(set.SpawnedIds().Size() == static_cast<usize>(sourceBefore * RunSpawnNumber));
        const ParticleBuffer* buffer = set.CurrentData();
        const int32 count = run.Count(RunReceiverSlot);
        if (buffer == nullptr) {
            CHECK(count == 0);
            continue;
        }

        const Span<const int32> idToIndex = buffer->IdToIndex();
        for (int32 row = 0; row < count; ++row) {
            const int32 id = run.IntAt(RunReceiverSlot, "Particles.ID", row);
            REQUIRE(id >= 0);
            CHECK(id <= set.MaxUsedId());
            REQUIRE(static_cast<usize>(id) < idToIndex.Size());
            CHECK(idToIndex[static_cast<usize>(id)] == row);
            for (int32 earlier = 0; earlier < row; ++earlier) {
                CHECK(run.IntAt(RunReceiverSlot, "Particles.ID", earlier) != id);
            }

            checked = true;
        }
    }

    CHECK(checked);
}

TEST(PlumeCompiler_EventRunEveryParticleRows) {
    // EveryParticle 행마다 실행: 처리기가 이벤트 행마다 B 입자 전부의 Mass에 payload를 더한다. tick
    // 뒤 앞 입자는 앞 값 + n × payload, 새 입자(생성 Mass 0)는 n × payload다(n = 이벤트 수).
    ScriptEnv env;
    RunGraph graph(env, RunTwoEmitters);
    SystemEmitterDoc source(env);
    SystemEmitterDoc receiver(env);
    RunSource(source, RunSourceSpawn);
    RunSpawnChains(receiver, RunReceiverSpawn);
    receiver.WriteFloat(receiver.particleSpawn, "Particles.Mass", RunMassStart);
    receiver.Pass(receiver.particleUpdate);
    PlumeSystemCompileEventHandler handlers[] = {
        RunHandler(env, RunAddHandlerGraph(receiver), StageEmitterId(RunSourceSlot),
                   PlumeScriptExecutionMode::EveryParticle)};
    PlumeSystemCompileEmitter emitters[] = {source.Entry(RunSourceSlot, "A"),
                                            receiver.Entry(RunReceiverSlot, "B")};
    emitters[RunReceiverSlot].eventHandlers = handlers;
    RunSystem run(env, graph, emitters, RunTwoEmitters);
    REQUIRE(run.ready);
    Array<float> masses(TestAllocator());
    bool added = false;
    for (usize frame = 0; frame < RunFrames; ++frame) {
        const int32 receiverBefore = run.Count(RunReceiverSlot);
        masses.Clear();
        for (int32 row = 0; row < receiverBefore; ++row) {
            REQUIRE(static_cast<bool>(
                masses.TryPushBack(run.FloatAt(RunReceiverSlot, "Particles.Mass", row))));
        }

        const int32 sourceBefore = run.Count(RunSourceSlot);
        REQUIRE(static_cast<bool>(run.host.Tick(RunDelta)));
        const float gain = static_cast<float>(sourceBefore) * RunPayload;
        REQUIRE(run.Count(RunReceiverSlot) == receiverBefore + RunReceiverSpawn);
        for (int32 row = 0; row < run.Count(RunReceiverSlot); ++row) {
            const float start =
                row < receiverBefore ? masses[static_cast<usize>(row)] : RunMassStart;
            CHECK(run.FloatAt(RunReceiverSlot, "Particles.Mass", row) == start + gain);
        }

        added = added || sourceBefore > 0;
    }

    CHECK(added);
}

TEST(PlumeCompiler_EventRunAllocationLimit) {
    // 할당 한도: 이벤트 생성 합이 CPU 입자 상한을 넘으면 그 프레임 이벤트 생성을 모두 버린다(B는
    // 그대로, A는 영향 없음).
    ScriptEnv env;
    RunPair pair(env);
    pair.handlers[0].spawnNumber = RunHugeSpawnNumber;
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    bool over = false;
    for (usize frame = 0; frame < RunFrames; ++frame) {
        int32 sourceBefore = 0;
        CHECK(RunPair::TickMade(run, sourceBefore) == 0);
        CHECK(run.Count(RunSourceSlot) == sourceBefore + RunSourceSpawn);
        over = over || static_cast<int64>(sourceBefore) * RunHugeSpawnNumber >
                           PlumeMaxCpuParticlesPerEmitter;
    }

    CHECK(over);
}

TEST(PlumeCompiler_EventRunInactiveClear) {
    // InactiveClear: A가 입자를 지우고 일찍 돌아오는 tick은 A의 이벤트 버퍼도 비우므로 B는 그
    // tick과 다음 tick(A가 쉼) 모두 받지 않는다(UE는 지난 버퍼를 다시 받는다 — PUD157).
    ScriptEnv env;
    RunPair pair(env, RunSourceKind::KillUserState);
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    for (usize frame = 0; frame < RunWarmFrames; ++frame) {
        int32 sourceBefore = 0;
        CHECK(RunPair::TickMade(run, sourceBefore) == sourceBefore * RunSpawnNumber);
    }

    REQUIRE(static_cast<bool>(RunPair::SetState(run, RunStateInactiveClear)));
    for (usize frame = RunWarmFrames; frame < RunFrames; ++frame) {
        int32 sourceBefore = 0;
        CHECK(RunPair::TickMade(run, sourceBefore) == 0);
        CHECK(run.Count(RunSourceSlot) == 0);
    }
}

TEST(PlumeCompiler_EventRunKilledSourceStops) {
    // kill로 0개가 된 원천: A는 갱신마다 이벤트를 쓰고 자기 입자를 모두 죽인다. Inactive로 바꾼
    // tick에는 남은 입자의 이벤트를 받고(A는 0개가 됨), 그다음 tick부터는 A가 쉬어 이벤트 버퍼를
    // 비우므로 받지 않는다.
    ScriptEnv env;
    RunPair pair(env, RunSourceKind::KillUserState);
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    for (usize frame = 0; frame < RunWarmFrames; ++frame) {
        int32 sourceBefore = 0;
        CHECK(RunPair::TickMade(run, sourceBefore) == sourceBefore * RunSpawnNumber);
    }

    REQUIRE(static_cast<bool>(RunPair::SetState(run, RunStateInactive)));
    int32 sourceBefore = 0;
    CHECK(RunPair::TickMade(run, sourceBefore) == RunSourceSpawn * RunSpawnNumber);
    CHECK(sourceBefore == RunSourceSpawn);
    CHECK(run.Count(RunSourceSlot) == 0);
    for (usize frame = RunWarmFrames + 1; frame < RunFrames; ++frame) {
        CHECK(RunPair::TickMade(run, sourceBefore) == 0);
    }
}

TEST(PlumeCompiler_EventRunReInit) {
    // 재초기화 뒤에도 처리기가 원천을 slot으로 다시 찾는다(낡은 포인터 없음): ReInit 뒤 프레임마다
    // B가 만든 수가 새 시스템의 같은 프레임과 같고, 두 실행의 B Mass 값이 bit까지 같다.
    ScriptEnv env;
    RunPair fresh(env);
    RunPair again(env);
    RunSystem freshRun = fresh.Build(env);
    RunSystem againRun = again.Build(env);
    REQUIRE(freshRun.ready);
    REQUIRE(againRun.ready);
    for (usize frame = 0; frame < RunWarmFrames; ++frame) {
        REQUIRE(static_cast<bool>(againRun.host.Tick(RunDelta)));
    }

    REQUIRE(static_cast<bool>(againRun.instance->Activate(PlumeResetMode::ReInit)));
    for (usize frame = 0; frame < RunFrames; ++frame) {
        int32 freshBefore = 0;
        int32 againBefore = 0;
        const int32 freshMade = RunPair::TickMade(freshRun, freshBefore);
        CHECK(RunPair::TickMade(againRun, againBefore) == freshMade);
        CHECK(againBefore == freshBefore);
        REQUIRE(againRun.Count(RunReceiverSlot) == freshRun.Count(RunReceiverSlot));
        for (int32 row = 0; row < freshRun.Count(RunReceiverSlot); ++row) {
            CHECK(againRun.FloatAt(RunReceiverSlot, "Particles.Mass", row) ==
                  freshRun.FloatAt(RunReceiverSlot, "Particles.Mass", row));
        }
    }
}

TEST(PlumeCompiler_EventRunHandlerUser) {
    // 처리기 uniform: ReadEvent 없는 처리기(데이터셋 하나)가 User.Scale을 Mass에 쓴다. 처리기
    // uniform은 tick마다 채우므로 첫 tick부터 기본값이고, 값을 바꾼 tick에 새로 만든 입자는 새
    // 값이다 (앞 입자는 그대로 — SpawnedParticles는 새 입자에만 돈다).
    ScriptEnv env;
    RunGraph graph(env, RunTwoEmitters);
    SystemEmitterDoc source(env);
    SystemEmitterDoc receiver(env);
    RunSource(source, RunSourceSpawn);
    RunSpawnChains(receiver, 0);
    receiver.Pass(receiver.particleSpawn);
    receiver.Pass(receiver.particleUpdate);
    const Guid output =
        receiver.doc.Output(PlumeScriptRole::ParticleEvent, Guid{RunHandlerHigh, RunHandlerLow});
    const Guid get = receiver.doc.MapGet({{RunScaleUser, "float"}});
    const Guid set = receiver.doc.MapSet({{"Particles.Mass", "float"}});
    receiver.doc.Connect(receiver.map, "Output", get, "Source");
    receiver.doc.Connect(receiver.map, "Output", set, "Source");
    receiver.doc.Connect(get, RunScaleUser, set, "Particles.Mass");
    receiver.doc.Connect(set, "Dest", output, "Source");
    PlumeSystemCompileEventHandler handlers[] = {RunHandler(
        env, output, StageEmitterId(RunSourceSlot), PlumeScriptExecutionMode::SpawnedParticles)};
    PlumeSystemCompileEmitter emitters[] = {source.Entry(RunSourceSlot, "A"),
                                            receiver.Entry(RunReceiverSlot, "B")};
    emitters[RunReceiverSlot].eventHandlers = handlers;
    const PlumeUserParameterDecl users[] = {{env.Intern(RunScaleUser), PlumeTypes::Float}};
    const float scale = RunScaleBefore;
    const PlumeSimUserParameter simUsers[] = {
        {RunScaleUser, PlumeTypes::Float,
         Span<const uint8>(reinterpret_cast<const uint8*>(&scale), sizeof(scale))}};
    RunConfig config;
    config.users = users;
    config.simUsers = simUsers;
    RunSystem run(env, graph, emitters, RunTwoEmitters, config);
    REQUIRE(run.ready);
    REQUIRE(run.data.emitters[RunReceiverSlot].eventHandlerScripts.Size() == 1);
    int32 changedFrom = -1;
    for (usize frame = 0; frame < RunFrames; ++frame) {
        if (frame == RunWarmFrames) {
            REQUIRE(static_cast<bool>(run.instance->Users().SetFloat(RunScaleUser, RunScaleAfter)));
            changedFrom = run.Count(RunReceiverSlot);
        }

        const int32 sourceBefore = run.Count(RunSourceSlot);
        const int32 receiverBefore = run.Count(RunReceiverSlot);
        REQUIRE(static_cast<bool>(run.host.Tick(RunDelta)));
        CHECK(run.Count(RunReceiverSlot) == receiverBefore + sourceBefore * RunSpawnNumber);
        for (int32 row = 0; row < run.Count(RunReceiverSlot); ++row) {
            const bool after = changedFrom >= 0 && row >= changedFrom;
            CHECK(run.FloatAt(RunReceiverSlot, "Particles.Mass", row) ==
                  (after ? RunScaleAfter : RunScaleBefore));
        }
    }

    CHECK(changedFrom > 0);
}

TEST(PlumeCompiler_EventRunChunkDeterminism) {
    // 무작위 생성 수(min 0)와 처리기 결과가 VM chunk 행 수와 무관하게 bit로 같다(해시 생성 수 —
    // PUD158, 처리기 run 번호는 (처리기, 행)).
    ScriptEnv env;
    RunPair pairs[] = {RunPair(env, RunSourceKind::Uid), RunPair(env, RunSourceKind::Uid),
                       RunPair(env, RunSourceKind::Uid)};
    for (RunPair& pair : pairs) {
        pair.handlers[0].spawnNumber = RunRandomMax;
        pair.handlers[0].minSpawnNumber = RunZeroMin;
        pair.handlers[0].randomSpawnNumber = true;
    }

    RunSystem baseline = pairs[0].Build(env, RunChunkRows[0]);
    RunSystem small = pairs[1].Build(env, RunChunkRows[1]);
    RunSystem middle = pairs[2].Build(env, RunChunkRows[2]);
    REQUIRE(baseline.ready && small.ready && middle.ready);
    for (usize frame = 0; frame < RunFrames; ++frame) {
        for (RunSystem* run : {&baseline, &small, &middle}) {
            REQUIRE(static_cast<bool>(run->host.Tick(RunDelta)));
        }

        for (const RunSystem* run : {&small, &middle}) {
            REQUIRE(run->Count(RunReceiverSlot) == baseline.Count(RunReceiverSlot));
            for (int32 row = 0; row < baseline.Count(RunReceiverSlot); ++row) {
                CHECK(run->IntAt(RunReceiverSlot, "Particles.Tag", row) ==
                      baseline.IntAt(RunReceiverSlot, "Particles.Tag", row));
                CHECK(run->IntAt(RunReceiverSlot, "Particles.UniqueID", row) ==
                      baseline.IntAt(RunReceiverSlot, "Particles.UniqueID", row));
            }
        }
    }

    CHECK(baseline.Count(RunReceiverSlot) > 0);
}

TEST(PlumeCompiler_EventRunFixedCountClip) {
    // FixedCount 이미터(상한 RunFixedCount)가 생성에서 Hit을 쓰고 자기 처리기로 아주 많이 받는다.
    // FixedCount는 필요 수가 커도 한도 초과가 아니라서, 생성 쪽 이벤트 행·ID 표를 할당 남은 자리로
    // 자르지 않으면 이벤트 버퍼가 CPU 입자 상한을 넘어 이미터가 Disabled가 된다(리뷰 24.94).
    ScriptEnv env;
    RunGraph graph(env, RunOneEmitter);
    SystemEmitterDoc source(env);
    RunSpawnSource(source, RunSourceSpawn);
    PlumeSystemCompileEventHandler handlers[] = {RunHandler(
        env, RunHandlerGraph(source, false), Guid(), PlumeScriptExecutionMode::SpawnedParticles)};
    handlers[0].spawnNumber = RunHugeSpawnNumber;
    PlumeSystemCompileEmitter emitters[] = {source.Entry(RunSourceSlot, "A")};
    emitters[RunSourceSlot].eventHandlers = handlers;
    emitters[RunSourceSlot].persistentIds = true;
    RunConfig config;
    config.emitterSettings[RunSourceSlot].allocation = ParticleAllocationMode::FixedCount;
    config.emitterSettings[RunSourceSlot].preAllocationCount = RunFixedCount;
    RunSystem run(env, graph, emitters, RunOneEmitter, config);
    REQUIRE(run.ready);
    for (usize frame = 0; frame < RunFrames; ++frame) {
        REQUIRE(static_cast<bool>(run.host.Tick(RunDelta)));
        CHECK(run.instance->Emitter(RunSourceSlot).ExecutionState() == PlumeExecutionState::Active);
        CHECK(run.Count(RunSourceSlot) <= RunFixedCount);
    }

    // 첫 tick 생성분의 이벤트(지연 1)가 둘째 tick에 남은 자리를 모두 채운다.
    CHECK(run.Count(RunSourceSlot) == RunFixedCount);
}

TEST(PlumeCompiler_EventRunDisabledSource) {
    // 비활성 원천(slot −1): 처리기는 돌지 않고 수 0이다. B는 Active로 남는다.
    ScriptEnv env;
    RunPair pair(env);
    pair.sourceEnabled = false;
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    REQUIRE(run.data.emitters[RunReceiverSlot].eventHandlers.Size() == 1);
    CHECK(run.data.emitters[RunReceiverSlot].eventHandlers[0].sourceEmitter < 0);
    for (usize frame = 0; frame < RunFrames; ++frame) {
        int32 sourceBefore = 0;
        CHECK(RunPair::TickMade(run, sourceBefore) == 0);
        CHECK(run.instance->Emitter(RunReceiverSlot).ExecutionState() ==
              PlumeExecutionState::Active);
    }
}

TEST(PlumeCompiler_EventRunHandlerOrder) {
    // 처리기 둘: 생성 목록은 처리기 차례 → 행 차례다. B의 새 입자는 처리기 0(원소 RunSpawnNumber,
    // Mass = payload) 행이 모두 앞이고 처리기 1(ReadEvent 없음, 원소 RunSecondSpawnNumber, Mass =
    // RunSecondMass) 행이 뒤다.
    ScriptEnv env;
    RunPair pair(env);
    const Guid second = pair.receiver.doc.Output(PlumeScriptRole::ParticleEvent,
                                                 Guid{RunHandlerHigh, RunSecondHandlerLow});
    const Guid set = pair.receiver.doc.MapSet({{"Particles.Mass", "float"}});
    pair.receiver.doc.SetValue(set, "Particles.Mass", FloatBytes({RunSecondMass}));
    pair.receiver.doc.Connect(pair.receiver.map, "Output", set, "Source");
    pair.receiver.doc.Connect(set, "Dest", second, "Source");
    pair.handlers[1] = RunHandler(env, second, StageEmitterId(RunSourceSlot),
                                  PlumeScriptExecutionMode::SpawnedParticles);
    pair.handlers[1].id = Guid{RunHandlerHigh, RunSecondHandlerLow};
    pair.handlers[1].spawnNumber = RunSecondSpawnNumber;
    pair.handlerCount = RunTwoEmitters;
    RunSystem run = pair.Build(env);
    REQUIRE(run.ready);
    REQUIRE(run.data.emitters[RunReceiverSlot].eventHandlers.Size() == RunTwoEmitters);
    for (usize frame = 0; frame < RunFrames; ++frame) {
        const int32 receiverBefore = run.Count(RunReceiverSlot);
        int32 sourceBefore = 0;
        const int32 made = RunPair::TickMade(run, sourceBefore);
        const int32 firstRows = sourceBefore * RunSpawnNumber;
        REQUIRE(made == firstRows + sourceBefore * RunSecondSpawnNumber);
        for (int32 index = 0; index < made; ++index) {
            CHECK(run.FloatAt(RunReceiverSlot, "Particles.Mass", receiverBefore + index) ==
                  (index < firstRows ? RunPayload : RunSecondMass));
        }
    }
}

TEST(PlumeCompiler_EventRunDeterministicSeed) {
    // 결정성 이미터는 인스턴스 seed 0을 쓴다(8.21.5절): 호스트 seed가 달라도 무작위 생성 수와
    // 처리기 결과가 bit까지 같다.
    ScriptEnv env;
    RunPair first(env, RunSourceKind::Uid);
    RunPair second(env, RunSourceKind::Uid);
    for (RunPair* pair : {&first, &second}) {
        pair->handlers[0].spawnNumber = RunRandomMax;
        pair->handlers[0].minSpawnNumber = RunZeroMin;
        pair->handlers[0].randomSpawnNumber = true;
        pair->receiverDeterminism = true;
    }

    RunConfig otherSeed;
    otherSeed.hostSeed = RunOtherHostSeed;
    RunSystem runFirst = first.Build(env);
    RunSystem runSecond = second.Build(env, 0, otherSeed);
    REQUIRE(runFirst.ready && runSecond.ready);
    for (usize frame = 0; frame < RunFrames; ++frame) {
        REQUIRE(static_cast<bool>(runFirst.host.Tick(RunDelta)));
        REQUIRE(static_cast<bool>(runSecond.host.Tick(RunDelta)));
        REQUIRE(runSecond.Count(RunReceiverSlot) == runFirst.Count(RunReceiverSlot));
        for (int32 row = 0; row < runFirst.Count(RunReceiverSlot); ++row) {
            CHECK(runSecond.IntAt(RunReceiverSlot, "Particles.Tag", row) ==
                  runFirst.IntAt(RunReceiverSlot, "Particles.Tag", row));
        }
    }

    CHECK(runFirst.Count(RunReceiverSlot) > 0);
}

} // namespace rocks::plume_compiler_test::system_event_run_test
