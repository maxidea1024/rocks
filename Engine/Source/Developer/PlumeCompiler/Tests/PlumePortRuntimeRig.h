#pragma once

#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEmitterSimSettings.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeInstanceDataRow.h>
#include <Plume/PlumeInterpolatedSpawnMode.h>
#include <Plume/PlumeLwcTileUpdateMode.h>
#include <Plume/PlumePortLimits.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeScriptExecutionMode.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSimulationHostSettings.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeSystemSimSettings.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeCompiler/PlumeSystemCompileEventHandler.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <TestSupport/Test.h>

// PU8d1 포트 실행 시험 틀이다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.9절 —
// PU8d2b가 PlumePortRuntimeTests.cpp에서 옮겼다): 손 그래프 시스템(시스템 갱신·입자 생성·갱신이
// Tick· Fixture 포트 함수를 부름)을 컴파일 → 결과 형식 쓰기 → 읽기 → PlumeSimulationHost로 돌리고,
// 실행 객체는 시험이 만든 기록 객체다. PU8d1 시험(PlumePortRuntimeTests.cpp)과 PU8d2b 시험
// (PlumePortRuntimeFlowTests.cpp)이 같이 쓴다.
namespace rocks::plume_compiler_test::port_runtime_test {

inline constexpr StringView RuntimeTickType = "PlumeFixtureTickPort";
inline constexpr StringView RuntimeFixtureType = "PlumeFixturePort";
inline constexpr int32 RuntimeStateActive = static_cast<int32>(PlumeExecutionState::Active);
inline constexpr int32 RuntimeSpawnCount = 2;
inline constexpr float RuntimeSpawnZero = 0.0f;
inline constexpr float RuntimeDelta = 0.25f;
inline constexpr uint64 RuntimeHostSeed = 5;
inline constexpr int32 RuntimeSystemSeed = 13;
inline constexpr int32 RuntimeFrames = 4;
// Fixture Scale 입력 기본값(PlumeFixturePorts.cpp ScaleDefault)과 시험 실행 객체 배율이다.
inline constexpr float RuntimeScaleInput = 2.0f;
inline constexpr float RuntimeScale = 3.0f;
// 형식 스크립트 번호다(시스템 생성·갱신, A 입자 생성·갱신).
inline constexpr int32 RuntimeSystemUpdate = 1;
inline constexpr int32 RuntimeParticleSpawn = 2;
inline constexpr int32 RuntimeParticleUpdate = 3;
inline constexpr usize RuntimeMaxSources = 8;
// 기록 데이터의 초기화 표지다.
inline constexpr uint32 RuntimeMagic = 0x52554e54u;
// User 포트 바꾸기 시험의 둘째 객체 초기화 번호 시작이다.
inline constexpr uint32 RuntimeSecondBase = 10;
// tick 그룹 시험 값이다.
inline constexpr uint32 RuntimeSystemFirst = 2;
inline constexpr uint32 RuntimeSystemLast = 6;
inline constexpr uint32 RuntimeParticleFirst = 4;
// chunk 나누기 시험: 가장 작은 chunk(8행)에 인스턴스 열(두 chunk)과 둘째 프레임에 더하는 둘.
inline constexpr uint32 RuntimeSmallChunk = 8;
inline constexpr usize RuntimeManyInstances = 10;
inline constexpr usize RuntimeLateInstances = 2;
inline constexpr usize RuntimeAllInstances = RuntimeManyInstances + RuntimeLateInstances;
// warmup 시험의 걸음 수다.
inline constexpr int32 RuntimeWarmupTicks = 3;
// 이미터 slot 수 상한이다(A와 처리기 시험의 수신 이미터 B — PU8d2b).
inline constexpr usize RuntimeMaxEmitters = 2;
// 이벤트 처리기 시험의 이벤트 이름·payload·처리기 id(출력 stageId — 0이 아니어야 한다)·생성 수다.
inline constexpr StringView RuntimeEventName = "Hit";
inline constexpr float RuntimeEventPayload = 1.5f;
inline constexpr uint64 RuntimeHandlerHigh = 0x9E11;
inline constexpr uint64 RuntimeHandlerLow = 1;
inline constexpr int32 RuntimeHandlerSpawn = 1;

inline constexpr StringView InitTemplate =
    "Plume port {Index} of system {System} could not initialize ({Error}); the instance completes";
inline constexpr StringView BindTemplate =
    "Plume port function {Function} of system {System} could not "
    "bind ({Error}); the instance completes";
inline constexpr StringView SharedBindTemplate =
    "Plume port function {Function} of system {System} could not bind ({Error})";

// 실행 객체 호출 기록이다.
struct RuntimeLog {
    uint32 inits = 0;
    uint32 destroys = 0;
    uint32 preTicks = 0;
    uint32 postTicks = 0;
    // 프레임 끝 호출 수와, 앞 tick 안에서 부른 호스트 RunPortFrameEnd의 오류다(probe를 건 때).
    uint32 frameEnds = 0;
    ErrorCode probeError = ErrorCode::None;
    uint32 binds = 0;
    uint32 nullBinds = 0;
    uint32 initFailures = 0;
    // 정렬·0 채움·문맥·초기화 표지·tick dt 어김 수다.
    uint32 badData = 0;
    // 마지막 해제 때 본 인스턴스의 이미터 수와 첫 이미터 입자 수다(결합 재설정 차례 — PU8d2b).
    usize destroyEmitters = 0;
    int32 destroyParticles = -1;
};

// 기록 실행 객체 설정이다.
struct LogSettings {
    uint32 initBase = 0;
    bool failInit = false;
    // 0보다 크면 이만큼 초기화한 뒤의 초기화(재초기화)가 실패한다.
    uint32 failInitAfter = 0;
    bool failBind = false;
    // 0보다 크면 앞 tick(reinitEvery)·뒤 tick(postReinitEvery)이 그 수마다 재초기화를 요청한다.
    uint32 reinitEvery = 0;
    uint32 postReinitEvery = 0;
    PlumePortTickGroups groups;
    // 앞·뒤 tick이 받아야 할 dt다(고정 tick이면 걸음 dt).
    float tickDelta = RuntimeDelta;
};

// Tick 포트 인스턴스 데이터 앞부분이다(나머지는 0으로 남는다).
struct LogData {
    uint32 magic;
    uint32 initNumber;
    uint32 preTicks;
    uint32 postTicks;
};

static_assert(sizeof(LogData) <= PlumeFixtureTickDataSize, "log data must fit the Tick data");

inline LogData& DataOf(void* data) noexcept {
    return *static_cast<LogData*>(data);
}

inline const LogData& DataOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const LogData*>(context.UserData());
}

inline bool Zeroed(const void* data) noexcept {
    const auto* bytes = static_cast<const uint8*>(data);
    for (uint32 index = 0; index < PlumeFixtureTickDataSize; ++index) {
        if (bytes[index] != 0) {
            return false;
        }
    }

    return true;
}

inline ErrorCode InitCountRows(const PlumeVmExternalContext& context) noexcept {
    const auto value = static_cast<float>(DataOf(context).initNumber);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, value);
    }

    return ErrorCode::None;
}

inline ErrorCode PreTicksRows(const PlumeVmExternalContext& context) noexcept {
    const auto value = static_cast<float>(DataOf(context).preTicks);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, value);
    }

    return ErrorCode::None;
}

inline ErrorCode ScaleRows(const PlumeVmExternalContext& context) noexcept {
    const float scale = *static_cast<const float*>(context.UserData());
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, context.InputFloat(0, row) * scale);
    }

    return ErrorCode::None;
}

// Tick 포트(InitCount·PreTicks)의 기록 실행 객체다.
class LogRuntime final : public PlumePortRuntime {
public:
    LogRuntime(RuntimeLog& log, const LogSettings& settings) noexcept
        : log_(log), settings_(settings) {
    }

    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override {
        const bool failAfter = settings_.failInitAfter > 0 && log_.inits >= settings_.failInitAfter;
        if (settings_.failInit || failAfter) {
            ++log_.initFailures;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const bool aligned =
            data != nullptr && reinterpret_cast<uptr>(data) % PlumePortInstanceDataAlignment == 0;
        if (!aligned || !Zeroed(data) || context.instance == nullptr ||
            context.compiled == nullptr) {
            ++log_.badData;
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        ++log_.inits;
        DataOf(data).magic = RuntimeMagic;
        DataOf(data).initNumber = settings_.initBase + log_.inits;
        return Result<void>::Success();
    }

    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override {
        log_.badData += DataOf(data).magic == RuntimeMagic ? 0 : 1;
        ++log_.destroys;
        log_.destroyEmitters = context.instance->EmitterCount();
        log_.destroyParticles =
            log_.destroyEmitters > 0 ? context.instance->Emitter(0).NumParticles() : -1;
        DataOf(data).magic = 0;
    }

    bool TickInstance(void* data, const PlumePortInstanceContext& context,
                      float deltaSeconds) const noexcept override {
        (void)context;
        log_.badData +=
            DataOf(data).magic == RuntimeMagic && deltaSeconds == settings_.tickDelta ? 0 : 1;
        ++log_.preTicks;
        if (probe_ != nullptr) {
            auto ran = probe_->RunPortFrameEnd();
            log_.probeError = ran ? ErrorCode::None : ran.Error();
        }

        const uint32 ticks = ++DataOf(data).preTicks;
        return settings_.reinitEvery > 0 && ticks % settings_.reinitEvery == 0;
    }

    bool TickInstancePostSimulate(void* data, const PlumePortInstanceContext& context,
                                  float deltaSeconds) const noexcept override {
        (void)context;
        log_.badData +=
            DataOf(data).magic == RuntimeMagic && deltaSeconds == settings_.tickDelta ? 0 : 1;
        ++log_.postTicks;
        const uint32 ticks = ++DataOf(data).postTicks;
        return settings_.postReinitEvery > 0 && ticks % settings_.postReinitEvery == 0;
    }

    void FrameEndInstance(void* data,
                          const PlumePortInstanceContext& context) const noexcept override {
        log_.badData += DataOf(data).magic == RuntimeMagic && context.instance != nullptr ? 0 : 1;
        ++log_.frameEnds;
    }

    // 앞 tick 안에서 host.RunPortFrameEnd를 불러 오류를 기록한다(Busy 시험 — host는 이 객체보다
    // 오래 산다).
    void ProbeFrameEnd(PlumeSimulationHost* host) noexcept {
        probe_ = host;
    }

    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override {
        ++log_.binds;
        if (data == nullptr) {
            ++log_.nullBinds;
            return Result<PlumeVmBoundExternal>::Failure(ErrorCode::InvalidArgument);
        }

        log_.badData += DataOf(data).magic == RuntimeMagic ? 0 : 1;
        if (settings_.failBind || info.inputCount != 0 || info.outputCount != 1) {
            return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
        }

        if (info.function == "InitCount") {
            return Result<PlumeVmBoundExternal>::Success(
                PlumeVmBoundExternal{&InitCountRows, data});
        }

        if (info.function == "PreTicks") {
            return Result<PlumeVmBoundExternal>::Success(PlumeVmBoundExternal{&PreTicksRows, data});
        }

        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    PlumePortTickGroups TickGroups(const void* data) const noexcept override {
        (void)data;
        return settings_.groups;
    }

private:
    RuntimeLog& log_;
    LogSettings settings_;
    PlumeSimulationHost* probe_ = nullptr;
};

// Fixture 포트 Scale의 기록 실행 객체다(인스턴스 데이터 없음).
class ScaleRuntime final : public PlumePortRuntime {
public:
    ScaleRuntime(RuntimeLog& log, bool failBind) noexcept : log_(log), failBind_(failBind) {
    }

    // failSwitch가 참인 동안 결합이 실패한다(시험이 묶음을 만든 뒤 켠다 — 스위치는 이 객체보다
    // 오래 산다).
    ScaleRuntime(RuntimeLog& log, const bool* failSwitch) noexcept
        : log_(log), failBind_(false), failSwitch_(failSwitch) {
    }

    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override {
        ++log_.binds;
        log_.nullBinds += data == nullptr ? 1 : 0;
        const bool switched = failSwitch_ != nullptr && *failSwitch_;
        if (failBind_ || switched || info.function != "Scale" || info.inputCount != 1 ||
            info.outputCount != 1) {
            return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
        }

        return Result<PlumeVmBoundExternal>::Success(
            PlumeVmBoundExternal{&ScaleRows, const_cast<float*>(&scale_)});
    }

private:
    RuntimeLog& log_;
    bool failBind_;
    const bool* failSwitch_ = nullptr;
    float scale_ = RuntimeScale;
};

// 생성 정보 값 byte다(Count int, InterpStartDt float, IntervalDt float, SpawnGroup int).
inline Array<uint8> SpawnInfoBytes(int32 count) noexcept {
    Array<uint8> bytes = IntBytes({count});
    const Array<uint8> floats = FloatBytes({RuntimeSpawnZero, RuntimeSpawnZero});
    const Array<uint8> groups = IntBytes({0});
    Need(static_cast<bool>(bytes.TryAppend(floats.View())) &&
             static_cast<bool>(bytes.TryAppend(groups.View())),
         "spawn info bytes failed");
    return bytes;
}

// 사슬의 끝이다(다음 set의 Source가 node의 pin에 이어진다).
struct RuntimeFront {
    Guid node;
    StringView pin;
};

// 이미터 A 하나(프레임마다 RuntimeSpawnCount개 생성)와 시스템 그래프다. 시험이 시스템 갱신·입자
// 생성·갱신 사슬에 포트 호출을 더하고 Compile이 사슬을 닫는다.
struct RuntimeScene {
    explicit RuntimeScene(PortScriptEnv& environment) noexcept
        : env(environment), emitter(environment), receiver(environment), doc(environment) {
        emitter.Pass(emitter.emitterSpawn);
        Guid node;
        StringView pin;
        emitter.Front(emitter.emitterUpdate, node, pin);
        const Guid info = emitter.doc.MapSet({{"Emitter.Info", PlumeSpawnInfoTypeName}});
        emitter.doc.SetValue(info, "Emitter.Info", SpawnInfoBytes(RuntimeSpawnCount));
        emitter.doc.Connect(node, pin, info, "Source");
        emitter.doc.Connect(info, "Dest", emitter.emitterUpdate, "Source");
        particleSpawn = RuntimeFront{emitter.map, "Output"};
        particleUpdate = RuntimeFront{emitter.map, "Output"};
        const Guid spawnMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({RuntimeStateActive}));
        doc.Connect(spawnMap, "Output", state, "Source");
        spawnFront = RuntimeFront{state, "Dest"};
        updateMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        update = doc.Output(PlumeScriptRole::SystemUpdate);
        updateFront = RuntimeFront{updateMap, "Output"};
    }

    // graph의 front 사슬에 from(pin) → function(portType, 멤버 핀 member) → set{target}을 더한다.
    static void CallInto(ScriptDoc& graph, RuntimeFront& front, Guid from, StringView fromPin,
                         PlumeTypeId portType, StringView member, StringView function,
                         StringView target) noexcept {
        const Guid call = PortCall(graph, portType, function);
        const Guid set = graph.MapSet({{target, "float"}});
        graph.Connect(from, fromPin, call, member);
        graph.Connect(call, "result", set, target);
        graph.Connect(front.node, front.pin, set, "Source");
        front = RuntimeFront{set, "Dest"};
    }

    // 시스템 갱신에 Tick 포트 Input input → function → set{target}을 더한다.
    void SystemTick(StringView input, StringView function, StringView target) noexcept {
        const Guid port = PortInput(doc, input, RuntimeTickType);
        CallInto(doc, updateFront, port, "Output", env.ports.tick, "Tick", function, target);
    }

    // 시스템 갱신에 Fixture 포트 Input input → Scale(기본 입력) → set{target}을 더한다.
    void SystemScale(StringView input, StringView target) noexcept {
        const Guid port = PortInput(doc, input, RuntimeFixtureType);
        CallInto(doc, updateFront, port, "Output", env.ports.port, "Fixture", "Scale", target);
    }

    // 시스템 갱신에 get{user}(Tick 포트) → InitCount → set{target}을 더한다.
    void SystemUserTick(StringView user, StringView target) noexcept {
        const Guid get = doc.MapGet({{user, RuntimeTickType}});
        doc.Connect(updateMap, "Output", get, "Source");
        CallInto(doc, updateFront, get, user, env.ports.tick, "Tick", "InitCount", target);
    }

    // 입자 생성(inSpawn)·갱신에 Tick 포트 Input input → PreTicks → set{target}을 더한다.
    void ParticleTick(bool inSpawn, StringView input, StringView target) noexcept {
        const Guid port = PortInput(emitter.doc, input, RuntimeTickType);
        CallInto(emitter.doc, inSpawn ? particleSpawn : particleUpdate, port, "Output",
                 env.ports.tick, "Tick", "PreTicks", target);
    }

    // 입자 생성에 Fixture 포트 Input input → Scale(기본 입력) → set{target}을 더한다.
    void ParticleScale(StringView input, StringView target) noexcept {
        const Guid port = PortInput(emitter.doc, input, RuntimeFixtureType);
        CallInto(emitter.doc, particleSpawn, port, "Output", env.ports.port, "Fixture", "Scale",
                 target);
    }

    // 이미터 A의 Tick 포트 Input input 노드다(한 노드를 입자 생성·갱신 둘에 잇는 시험 — PUD263).
    Guid ParticleTickInput(StringView input) noexcept {
        return PortInput(emitter.doc, input, RuntimeTickType);
    }

    // 입자 생성(inSpawn)·갱신에 Tick 포트 노드 port → function → set{target}을 더한다.
    void ParticleTickFrom(bool inSpawn, Guid port, StringView function,
                          StringView target) noexcept {
        CallInto(emitter.doc, inSpawn ? particleSpawn : particleUpdate, port, "Output",
                 env.ports.tick, "Tick", function, target);
    }

    // 이미터 A의 입자 갱신 사슬에 WriteEvent RuntimeEventName{Value = RuntimeEventPayload}를
    // 더한다(조건 핀은 기본값 없음 = 참).
    void WriteHit() noexcept {
        const Guid write =
            emitter.doc.Event(PlumeNodeKind::WriteEvent, RuntimeEventName, {{"Value", "float"}});
        emitter.doc.SetValue(write, "Value", FloatBytes({RuntimeEventPayload}));
        emitter.doc.Connect(particleUpdate.node, particleUpdate.pin, write, "Source");
        particleUpdate = RuntimeFront{write, "Dest"};
    }

    // 수신 이미터 B(slot 1)를 둔다: 생성·갱신은 통과(자기 생성 없음)이고, 처리기(A의
    // RuntimeEventName, SpawnedParticles RuntimeHandlerSpawn개)가 Tick 포트 Input input →
    // PreTicks → set{target}을 돈다.
    void ReceiverTick(StringView input, StringView target) noexcept {
        hasReceiver = true;
        const Guid output = receiver.doc.Output(PlumeScriptRole::ParticleEvent,
                                                Guid{RuntimeHandlerHigh, RuntimeHandlerLow});
        const Guid port = PortInput(receiver.doc, input, RuntimeTickType);
        RuntimeFront front{receiver.map, "Output"};
        CallInto(receiver.doc, front, port, "Output", env.ports.tick, "Tick", "PreTicks", target);
        receiver.doc.Connect(front.node, front.pin, output, "Source");
        handler.id = Guid{RuntimeHandlerHigh, RuntimeHandlerLow};
        handler.output = output;
        handler.mode = PlumeScriptExecutionMode::SpawnedParticles;
        handler.sourceEmitterId = StageEmitterId(0);
        handler.sourceEventName = env.Intern(RuntimeEventName);
        handler.spawnNumber = RuntimeHandlerSpawn;
    }

    PlumeCompiledSystem Compile(Span<const PlumeUserParameterDecl> users) noexcept {
        emitter.doc.Connect(particleSpawn.node, particleSpawn.pin, emitter.particleSpawn, "Source");
        emitter.doc.Connect(particleUpdate.node, particleUpdate.pin, emitter.particleUpdate,
                            "Source");
        if (hasReceiver) {
            receiver.Pass(receiver.emitterSpawn);
            receiver.Pass(receiver.emitterUpdate);
            receiver.Pass(receiver.particleSpawn);
            receiver.Pass(receiver.particleUpdate);
            StageChain(doc, spawnFront.node, spawnFront.pin,
                       {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn),
                        StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterSpawn)},
                       spawn);
            StageChain(doc, updateFront.node, updateFront.pin,
                       {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate),
                        StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate)},
                       update);
        } else {
            StageChain(doc, spawnFront.node, spawnFront.pin,
                       {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn)},
                       spawn);
            StageChain(doc, updateFront.node, updateFront.pin,
                       {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate)},
                       update);
        }

        doc.Canonicalize();
        PlumeSystemCompileEmitter emitters[RuntimeMaxEmitters] = {
            emitter.Entry(0, SystemEmitterA), receiver.Entry(1, SystemEmitterB)};
        emitters[0].interpolatedSpawn = interpolation;
        emitters[1].eventHandlers = Span<const PlumeSystemCompileEventHandler>(&handler, 1);
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters =
            Span<const PlumeSystemCompileEmitter>(emitters, hasReceiver ? RuntimeMaxEmitters : 1);
        request.userParameters = users;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled) && compiled.Value().succeeded,
             "port runtime compile failed");
        return Move(compiled.Value());
    }

    PortScriptEnv& env;
    SystemEmitterDoc emitter;
    // 수신 이미터 B다(ReceiverTick을 부르면 컴파일에 든다).
    SystemEmitterDoc receiver;
    bool hasReceiver = false;
    PlumeSystemCompileEventHandler handler;
    // 이미터 A의 보간 생성 모드다(컴파일 요청과 이미터 실행 설정에 같이 둔다).
    PlumeInterpolatedSpawnMode interpolation = PlumeInterpolatedSpawnMode::NoInterpolation;
    ScriptDoc doc;
    Guid spawn;
    Guid updateMap;
    Guid update;
    RuntimeFront spawnFront;
    RuntimeFront updateFront;
    RuntimeFront particleSpawn;
    RuntimeFront particleUpdate;
};

// 근원마다의 실행 객체 테이블이다.
struct RuntimeTable {
    Span<const PlumePortRuntime* const> View() const noexcept {
        return Span<const PlumePortRuntime* const>(entries, count);
    }

    const PlumePortRuntime* entries[RuntimeMaxSources] = {};
    usize count = 0;
};

// 호스트 설정이다: chunkRows·parallelThreshold가 0이 아니면 VM chunk 행 수·병렬 문턱, scheduler가
// 있으면 행 병렬(PU8d2b 병렬 시험 — scheduler는 호스트보다 오래 산다).
struct RuntimeHostOptions {
    uint32 chunkRows = 0;
    uint32 parallelThreshold = 0;
    WorkerScheduler* scheduler = nullptr;
};

// 묶음 설정이다(PU8d2b): 고정 tick 간격과 LWC tile 갱신 모드.
struct RuntimeBatchOptions {
    Optional<float> fixedTick;
    PlumeLwcTileUpdateMode tileMode = PlumeLwcTileUpdateMode::Rebase;
    // 묶음 User 값 기본값이다(이름·타입·byte — 인스턴스 Users()가 이 이름만 안다).
    Span<const PlumeSimUserParameter> userParameters;
};

// 컴파일 → 쓰기 → 읽기 결과와 호스트다(실행 객체는 이 값보다 먼저 만든다 — 묶음보다 오래 산다).
struct RuntimeRun {
    RuntimeRun(PortScriptEnv& env, RuntimeScene& scene,
               Span<const PlumeUserParameterDecl> users = Span<const PlumeUserParameterDecl>(),
               uint32 chunkRows = 0) noexcept
        : RuntimeRun(env, scene, users,
                     RuntimeHostOptions{
                         .chunkRows = chunkRows, .parallelThreshold = 0, .scheduler = nullptr}) {
    }

    RuntimeRun(PortScriptEnv& env, RuntimeScene& scene, Span<const PlumeUserParameterDecl> users,
               const RuntimeHostOptions& options) noexcept
        : bytes(env.allocator), host(HostSettings(options)) {
        const PlumeCompiledSystem compiled = scene.Compile(users);
        Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)),
             "port runtime write failed");
        Need(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)),
             "port runtime read failed");
        Need(data.portSources.Size() <= RuntimeMaxSources, "port runtime has too many sources");
        Need(data.emitters.Size() <= RuntimeMaxEmitters, "port runtime has too many emitters");
        emitterSettings[0].interpolatedSpawn = scene.interpolation;
    }

    static PlumeSimulationHostSettings HostSettings(const RuntimeHostOptions& options) noexcept {
        PlumeSimulationHostSettings settings;
        settings.seed = RuntimeHostSeed;
        settings.limitDeltaTime = false;
        settings.scheduler = options.scheduler;
        if (options.chunkRows != 0) {
            settings.vmOptions.chunkRows = options.chunkRows;
        }

        if (options.parallelThreshold != 0) {
            settings.vmOptions.parallelThreshold = options.parallelThreshold;
        }

        return settings;
    }

    // 근원 종류로 실행 객체를 고른다: Tick 시스템 갱신 근원 system, Tick 입자 근원 particle,
    // Fixture 근원 scale, User 근원 null.
    RuntimeTable Pick(const PlumePortRuntime* system, const PlumePortRuntime* particle,
                      const PlumePortRuntime* scale) const noexcept {
        RuntimeTable table;
        table.count = data.portSources.Size();
        for (usize index = 0; index < table.count; ++index) {
            const PlumeCompiledPortSourceData& source = data.portSources[index];
            if (source.kind == PlumePortSourceKind::User) {
                continue;
            }

            if (source.type == PlumeEnsureFixturePorts().port) {
                table.entries[index] = scale;
            } else if (source.kind == PlumePortSourceKind::Collection) {
                // 컬렉션 자리는 스크립트가 없다(script −1 — 실행 객체는 인스턴스의 컬렉션 저장소가
                // 준다). 공유 표에 주면 거부되는지 보도록 입자 쪽 객체를 넣는다(시험이 비운다).
                table.entries[index] = particle;
            } else if (source.script == RuntimeSystemUpdate) {
                table.entries[index] = system;
            } else {
                // 입자 생성·갱신과 처리기 스크립트(형식 번호는 시스템 스크립트 둘 뒤)다.
                Need(source.script >= RuntimeParticleSpawn,
                     "port runtime source script is unexpected");
                table.entries[index] = particle;
            }
        }

        return table;
    }

    // 묶음 설정이다(table은 묶음을 만드는 동안 유효해야 한다 — 실행 객체는 묶음보다 오래 산다).
    PlumeSystemSimSettings Settings(const RuntimeTable& table,
                                    const RuntimeBatchOptions& options = {}) const noexcept {
        PlumeSystemSimSettings settings;
        settings.compiled = &data;
        settings.randomSeed = RuntimeSystemSeed;
        settings.emitters =
            Span<const PlumeEmitterSimSettings>(emitterSettings, data.emitters.Size());
        settings.ports = table.View();
        settings.fixedTick = options.fixedTick;
        settings.lwcTileUpdateMode = options.tileMode;
        settings.userParameters = options.userParameters;
        return settings;
    }

    Result<PlumeSystemBatch*> Add(const RuntimeTable& table,
                                  const RuntimeBatchOptions& options = {}) noexcept {
        return host.AddSystem(Settings(table, options));
    }

    static PlumeSystemInstance* Instance(PlumeSystemBatch& batch,
                                         Span<const PlumePortRuntime* const> userPorts =
                                             Span<const PlumePortRuntime* const>()) noexcept {
        PlumeInstanceSimSettings settings;
        settings.userPorts = userPorts;
        auto added = batch.AddInstance(settings);
        Need(static_cast<bool>(added), "port runtime AddInstance failed");
        return added.Value();
    }

    void Tick() noexcept {
        Need(static_cast<bool>(host.Tick(RuntimeDelta)), "port runtime tick failed");
    }

    // 인스턴스 System 값(float)이다.
    float SystemFloat(const PlumeSystemInstance& instance, StringView name) const noexcept {
        auto found = data.instanceLayout.FindVariable(name);
        Need(static_cast<bool>(found), "port runtime system float is missing");
        const PlumeInstanceDataRow at = instance.InstanceDataRow();
        Need(at.buffer != nullptr, "port runtime instance has no data row");
        return at.buffer->FloatComponent(
            data.instanceLayout.Variable(found.Value()).floatStart)[at.row];
    }

    // 입자가 있고 모든 입자의 name(float) 값이 value인가.
    bool AllParticles(const PlumeSystemInstance& instance, StringView name,
                      float value) const noexcept {
        const PlumeEmitterInstance& emitter = instance.Emitter(0);
        const PlumeDataSetLayout& layout = data.emitters[0].particleLayout;
        auto found = layout.FindVariable(name);
        const ParticleBuffer* buffer = emitter.Particles().CurrentData();
        if (!found || buffer == nullptr || emitter.NumParticles() == 0) {
            return false;
        }

        const float* column = buffer->FloatComponent(layout.Variable(found.Value()).floatStart);
        for (int32 row = 0; row < emitter.NumParticles(); ++row) {
            if (column[row] != value) {
                return false;
            }
        }

        return true;
    }

    // 이미터 emitter의 입자 name(float) 값이 모두 [low, high] 안인가와 가장 큰 값(top — 입자가
    // 없으면 거짓).
    bool ParticlesWithin(const PlumeSystemInstance& instance, usize emitter, StringView name,
                         float low, float high, float& top) const noexcept {
        const PlumeEmitterInstance& at = instance.Emitter(emitter);
        const PlumeDataSetLayout& layout = data.emitters[emitter].particleLayout;
        auto found = layout.FindVariable(name);
        const ParticleBuffer* buffer = at.Particles().CurrentData();
        if (!found || buffer == nullptr || at.NumParticles() == 0) {
            return false;
        }

        const float* column = buffer->FloatComponent(layout.Variable(found.Value()).floatStart);
        top = column[0];
        for (int32 row = 0; row < at.NumParticles(); ++row) {
            if (column[row] < low || column[row] > high) {
                return false;
            }

            top = column[row] > top ? column[row] : top;
        }

        return true;
    }

    Array<uint8> bytes;
    PlumeCompiledSystemData data;
    PlumeEmitterSimSettings emitterSettings[RuntimeMaxEmitters];
    PlumeSimulationHost host;
};

// 결합 시험 장면: 시스템 갱신 Tick InitCount → System.F0·Fixture Scale → System.F1, 입자 생성 Tick
// PreTicks → X0·Fixture Scale → X1, 입자 갱신 Tick PreTicks → X0.
inline void BindingScene(RuntimeScene& scene) noexcept {
    scene.SystemTick("STick", "InitCount", "System.F0");
    scene.SystemScale("SFix", "System.F1");
    scene.ParticleTick(true, "PTick", "Particles.X0");
    scene.ParticleScale("PFix", "Particles.X1");
    scene.ParticleTick(false, "UTick", "Particles.X0");
}

inline bool Paired(const RuntimeLog& log) noexcept {
    return log.inits == log.destroys && log.badData == 0;
}

} // namespace rocks::plume_compiler_test::port_runtime_test
