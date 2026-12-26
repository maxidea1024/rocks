#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEmitterSimSettings.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeInstanceDataRow.h>
#include <Plume/PlumePortLimits.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <TestSupport/Test.h>

// PU8d1 포트 실행 시험이다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.9절): 손
// 그래프 시스템(시스템 갱신·입자 생성·갱신이 Tick·Fixture 포트 함수를 부름)을 컴파일 → 결과 형식
// 쓰기 → 읽기 → PlumeSimulationHost로 돌린다. 실행 객체는 시험이 만든 기록 객체다: 이미터·시스템
// 공유·인스턴스별 결합과 값, 인스턴스 데이터 수명(0 채움·정렬·해제 짝), tick 앞뒤·재초기화, 초기화·
// 결합 실패의 인스턴스 완료, tick 그룹 교집합, 포트 테이블·User 포트 검사와 바꾸기.
namespace rocks::plume_compiler_test::port_runtime_test {

namespace {

constexpr StringView RuntimeTickType = "PlumeFixtureTickPort";
constexpr StringView RuntimeFixtureType = "PlumeFixturePort";
constexpr int32 RuntimeStateActive = static_cast<int32>(PlumeExecutionState::Active);
constexpr int32 RuntimeSpawnCount = 2;
constexpr float RuntimeSpawnZero = 0.0f;
constexpr float RuntimeDelta = 0.25f;
constexpr uint64 RuntimeHostSeed = 5;
constexpr int32 RuntimeSystemSeed = 13;
constexpr int32 RuntimeFrames = 4;
// Fixture Scale 입력 기본값(PlumeFixturePorts.cpp ScaleDefault)과 시험 실행 객체 배율이다.
constexpr float RuntimeScaleInput = 2.0f;
constexpr float RuntimeScale = 3.0f;
// 형식 스크립트 번호다(시스템 생성·갱신, A 입자 생성·갱신).
constexpr int32 RuntimeSystemUpdate = 1;
constexpr int32 RuntimeParticleSpawn = 2;
constexpr int32 RuntimeParticleUpdate = 3;
constexpr usize RuntimeMaxSources = 8;
// 기록 데이터의 초기화 표지다.
constexpr uint32 RuntimeMagic = 0x52554e54u;
// User 포트 바꾸기 시험의 둘째 객체 초기화 번호 시작이다.
constexpr uint32 RuntimeSecondBase = 10;
// tick 그룹 시험 값이다.
constexpr uint32 RuntimeSystemFirst = 2;
constexpr uint32 RuntimeSystemLast = 6;
constexpr uint32 RuntimeParticleFirst = 4;
// chunk 나누기 시험: 가장 작은 chunk(8행)에 인스턴스 열(두 chunk)과 둘째 프레임에 더하는 둘.
constexpr uint32 RuntimeSmallChunk = 8;
constexpr usize RuntimeManyInstances = 10;
constexpr usize RuntimeLateInstances = 2;
constexpr usize RuntimeAllInstances = RuntimeManyInstances + RuntimeLateInstances;
// warmup 시험의 걸음 수다.
constexpr int32 RuntimeWarmupTicks = 3;

constexpr StringView InitTemplate =
    "Plume port {Index} of system {System} could not initialize ({Error}); the instance completes";
constexpr StringView BindTemplate = "Plume port function {Function} of system {System} could not "
                                    "bind ({Error}); the instance completes";
constexpr StringView SharedBindTemplate =
    "Plume port function {Function} of system {System} could not bind ({Error})";

// 실행 객체 호출 기록이다.
struct RuntimeLog {
    uint32 inits = 0;
    uint32 destroys = 0;
    uint32 preTicks = 0;
    uint32 postTicks = 0;
    uint32 binds = 0;
    uint32 nullBinds = 0;
    uint32 initFailures = 0;
    // 정렬·0 채움·문맥·초기화 표지 어김 수다.
    uint32 badData = 0;
};

// 기록 실행 객체 설정이다.
struct LogSettings {
    uint32 initBase = 0;
    bool failInit = false;
    // 0보다 크면 이만큼 초기화한 뒤의 초기화(재초기화)가 실패한다.
    uint32 failInitAfter = 0;
    bool failBind = false;
    uint32 reinitEvery = 0;
    PlumePortTickGroups groups;
};

// Tick 포트 인스턴스 데이터 앞부분이다(나머지는 0으로 남는다).
struct LogData {
    uint32 magic;
    uint32 initNumber;
    uint32 preTicks;
    uint32 postTicks;
};

static_assert(sizeof(LogData) <= PlumeFixtureTickDataSize, "log data must fit the Tick data");

LogData& DataOf(void* data) noexcept {
    return *static_cast<LogData*>(data);
}

const LogData& DataOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const LogData*>(context.UserData());
}

bool Zeroed(const void* data) noexcept {
    const auto* bytes = static_cast<const uint8*>(data);
    for (uint32 index = 0; index < PlumeFixtureTickDataSize; ++index) {
        if (bytes[index] != 0) {
            return false;
        }
    }

    return true;
}

ErrorCode InitCountRows(const PlumeVmExternalContext& context) noexcept {
    const auto value = static_cast<float>(DataOf(context).initNumber);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, value);
    }

    return ErrorCode::None;
}

ErrorCode PreTicksRows(const PlumeVmExternalContext& context) noexcept {
    const auto value = static_cast<float>(DataOf(context).preTicks);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, value);
    }

    return ErrorCode::None;
}

ErrorCode ScaleRows(const PlumeVmExternalContext& context) noexcept {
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
        (void)context;
        log_.badData += DataOf(data).magic == RuntimeMagic ? 0 : 1;
        ++log_.destroys;
        DataOf(data).magic = 0;
    }

    bool TickInstance(void* data, const PlumePortInstanceContext& context,
                      float deltaSeconds) const noexcept override {
        (void)context;
        log_.badData += DataOf(data).magic == RuntimeMagic && deltaSeconds == RuntimeDelta ? 0 : 1;
        ++log_.preTicks;
        const uint32 ticks = ++DataOf(data).preTicks;
        return settings_.reinitEvery > 0 && ticks % settings_.reinitEvery == 0;
    }

    bool TickInstancePostSimulate(void* data, const PlumePortInstanceContext& context,
                                  float deltaSeconds) const noexcept override {
        (void)context;
        (void)deltaSeconds;
        log_.badData += DataOf(data).magic == RuntimeMagic ? 0 : 1;
        ++log_.postTicks;
        ++DataOf(data).postTicks;
        return false;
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
};

// Fixture 포트 Scale의 기록 실행 객체다(인스턴스 데이터 없음).
class ScaleRuntime final : public PlumePortRuntime {
public:
    ScaleRuntime(RuntimeLog& log, bool failBind) noexcept : log_(log), failBind_(failBind) {
    }

    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override {
        ++log_.binds;
        log_.nullBinds += data == nullptr ? 1 : 0;
        if (failBind_ || info.function != "Scale" || info.inputCount != 1 ||
            info.outputCount != 1) {
            return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
        }

        return Result<PlumeVmBoundExternal>::Success(
            PlumeVmBoundExternal{&ScaleRows, const_cast<float*>(&scale_)});
    }

private:
    RuntimeLog& log_;
    bool failBind_;
    float scale_ = RuntimeScale;
};

// 생성 정보 값 byte다(Count int, InterpStartDt float, IntervalDt float, SpawnGroup int).
Array<uint8> SpawnInfoBytes(int32 count) noexcept {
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
        : env(environment), emitter(environment), doc(environment) {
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

    PlumeCompiledSystem Compile(Span<const PlumeUserParameterDecl> users) noexcept {
        emitter.doc.Connect(particleSpawn.node, particleSpawn.pin, emitter.particleSpawn, "Source");
        emitter.doc.Connect(particleUpdate.node, particleUpdate.pin, emitter.particleUpdate,
                            "Source");
        StageChain(doc, spawnFront.node, spawnFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn)}, spawn);
        StageChain(doc, updateFront.node, updateFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate)},
                   update);
        doc.Canonicalize();
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.userParameters = users;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled) && compiled.Value().succeeded,
             "port runtime compile failed");
        return Move(compiled.Value());
    }

    PortScriptEnv& env;
    SystemEmitterDoc emitter;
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

// 컴파일 → 쓰기 → 읽기 결과와 호스트다(실행 객체는 이 값보다 먼저 만든다 — 묶음보다 오래 산다).
struct RuntimeRun {
    RuntimeRun(PortScriptEnv& env, RuntimeScene& scene,
               Span<const PlumeUserParameterDecl> users = Span<const PlumeUserParameterDecl>(),
               uint32 chunkRows = 0) noexcept
        : bytes(env.allocator), host(HostSettings(chunkRows)) {
        const PlumeCompiledSystem compiled = scene.Compile(users);
        Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)),
             "port runtime write failed");
        Need(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)),
             "port runtime read failed");
        Need(data.portSources.Size() <= RuntimeMaxSources, "port runtime has too many sources");
    }

    // chunkRows가 0이 아니면 VM chunk 행 수다.
    static PlumeSimulationHostSettings HostSettings(uint32 chunkRows) noexcept {
        PlumeSimulationHostSettings settings;
        settings.seed = RuntimeHostSeed;
        settings.limitDeltaTime = false;
        if (chunkRows != 0) {
            settings.vmOptions.chunkRows = chunkRows;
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
            } else if (source.script == RuntimeSystemUpdate) {
                table.entries[index] = system;
            } else {
                Need(source.script == RuntimeParticleSpawn ||
                         source.script == RuntimeParticleUpdate,
                     "port runtime source script is unexpected");
                table.entries[index] = particle;
            }
        }

        return table;
    }

    Result<PlumeSystemBatch*> Add(const RuntimeTable& table) noexcept {
        PlumeSystemSimSettings settings;
        settings.compiled = &data;
        settings.randomSeed = RuntimeSystemSeed;
        settings.emitters = Span<const PlumeEmitterSimSettings>(&emitterSettings, 1);
        settings.ports = table.View();
        return host.AddSystem(settings);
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

    Array<uint8> bytes;
    PlumeCompiledSystemData data;
    PlumeEmitterSimSettings emitterSettings;
    PlumeSimulationHost host;
};

// 결합 시험 장면: 시스템 갱신 Tick InitCount → System.F0·Fixture Scale → System.F1, 입자 생성 Tick
// PreTicks → X0·Fixture Scale → X1, 입자 갱신 Tick PreTicks → X0.
void BindingScene(RuntimeScene& scene) noexcept {
    scene.SystemTick("STick", "InitCount", "System.F0");
    scene.SystemScale("SFix", "System.F1");
    scene.ParticleTick(true, "PTick", "Particles.X0");
    scene.ParticleScale("PFix", "Particles.X1");
    scene.ParticleTick(false, "UTick", "Particles.X0");
}

bool Paired(const RuntimeLog& log) noexcept {
    return log.inits == log.destroys && log.badData == 0;
}

} // namespace

TEST(PlumePortRuntime_Bindings) {
    // 인스턴스 둘: 시스템 갱신 Tick은 인스턴스별 결합(행 = 인스턴스 — 초기화 번호가 인스턴스마다
    // 다르다), Fixture는 공유 결합 한 번(data null), 입자 스크립트는 인스턴스마다 결합한다. tick
    // 앞뒤는 인스턴스·근원마다 프레임에 한 번, 값은 그 프레임의 앞 tick 수다. 호스트가 없어지면
    // 초기화마다 해제 한 번이다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    const LogSettings settings;
    const LogRuntime system(systemLog, settings);
    const LogRuntime particle(particleLog, settings);
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        REQUIRE(run.data.portSources.Size() == 5);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        // 공유 결합은 Create에서 한 번이다.
        CHECK(scaleLog.binds == 1);
        CHECK(scaleLog.nullBinds == 1);
        PlumeSystemInstance* first = RuntimeRun::Instance(*batch.Value());
        PlumeSystemInstance* second = RuntimeRun::Instance(*batch.Value());
        CHECK(systemLog.inits == 2);
        CHECK(particleLog.inits == 4);
        CHECK(systemLog.binds == 2);
        CHECK(particleLog.binds == 4);
        // 입자 생성 Fixture Scale은 인스턴스마다 data null로 결합한다.
        CHECK(scaleLog.binds == 3);
        CHECK(scaleLog.nullBinds == 3);
        for (int32 frame = 1; frame <= RuntimeFrames; ++frame) {
            run.Tick();
            CHECK(run.SystemFloat(*first, "System.F0") == 1.0f);
            CHECK(run.SystemFloat(*second, "System.F0") == 2.0f);
            CHECK(run.SystemFloat(*first, "System.F1") == RuntimeScaleInput * RuntimeScale);
            CHECK(run.SystemFloat(*second, "System.F1") == RuntimeScaleInput * RuntimeScale);
            CHECK(run.AllParticles(*first, "Particles.X0", static_cast<float>(frame)));
            CHECK(run.AllParticles(*second, "Particles.X0", static_cast<float>(frame)));
            CHECK(run.AllParticles(*first, "Particles.X1", RuntimeScaleInput * RuntimeScale));
        }

        const auto frames = static_cast<uint32>(RuntimeFrames);
        CHECK(systemLog.preTicks == 2 * frames);
        CHECK(systemLog.postTicks == 2 * frames);
        CHECK(particleLog.preTicks == 4 * frames);
        CHECK(particleLog.postTicks == 4 * frames);
        CHECK(systemLog.destroys == 0);
        CHECK(particleLog.destroys == 0);
        // 결합은 다시 하지 않았다.
        CHECK(systemLog.binds == 2);
        CHECK(scaleLog.binds == 3);
        // 인스턴스 하나를 빼면 그 데이터만 해제한다.
        REQUIRE(batch.Value()->RemoveInstance(second).IsOk());
        CHECK(systemLog.destroys == 1);
        CHECK(particleLog.destroys == 2);
        run.Tick();
        CHECK(run.SystemFloat(*first, "System.F0") == 1.0f);
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
    CHECK(systemLog.nullBinds == 0);
    CHECK(particleLog.nullBinds == 0);
}

TEST(PlumePortRuntime_Reinit) {
    // 앞 tick이 두 번마다 재초기화를 요청한다: 그 근원만 해제 → 0 채움 → 초기화, 결합은 다시
    // 만든다. 값은 1, 0, 1, 0, …(재초기화한 프레임은 새 데이터의 0)이다. 다른 근원은 그대로다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    LogSettings every;
    every.reinitEvery = 2;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, every);
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        for (int32 frame = 1; frame <= RuntimeFrames + 1; ++frame) {
            run.Tick();
            const float expected = frame % 2 == 0 ? 0.0f : 1.0f;
            CHECK(run.AllParticles(*instance, "Particles.X0", expected));
            CHECK(run.SystemFloat(*instance, "System.F0") == 1.0f);
        }

        // 근원 둘 × (처음 + 재초기화 둘).
        CHECK(particleLog.inits == 6);
        CHECK(particleLog.destroys == 4);
        CHECK(systemLog.inits == 1);
        CHECK(systemLog.destroys == 0);
        // 재초기화마다 모든 결합을 다시 만든다(입자 근원 둘 × 3번, 시스템 1 × 3번).
        CHECK(particleLog.binds == 6);
        CHECK(systemLog.binds == 3);
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_ReinitFailureEmptiesBatch) {
    // 하나뿐인 인스턴스가 앞 tick 재초기화에 실패하면 묶음이 빈 채로 그 프레임을 끝낸다(시스템
    // 스크립트를 돌지 않고 tick 수도 그대로 — 9.10.6절). 다음 프레임도 빈 묶음으로 넘어간다.
    PortScriptEnv env;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    LogSettings failing;
    failing.reinitEvery = 2;
    // 입자 근원 둘의 처음 초기화만 성공한다.
    failing.failInitAfter = 2;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, failing);
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        int32 completions = 0;
        instance->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
            [&](PlumeSystemInstance&, bool) noexcept { ++completions; }));
        run.Tick();
        REQUIRE(!instance->IsComplete());
        const uint32 ticked = batch.Value()->TickCount();
        const uint32 before = logs.Count(LogLevel::Error, InitTemplate);
        run.Tick();
        CHECK(instance->IsComplete());
        CHECK(completions == 1);
        CHECK(batch.Value()->TickCount() == ticked);
        CHECK(logs.Count(LogLevel::Error, InitTemplate) == before + 1);
        // 첫 근원의 재초기화에서 멈춘다(둘째 근원은 그 프레임 앞 tick을 받지 않는다).
        CHECK(particleLog.initFailures == 1);
        CHECK(particleLog.inits == 2);
        CHECK(Paired(particleLog));
        CHECK(Paired(systemLog));
        run.Tick();
        CHECK(batch.Value()->TickCount() == ticked);
        CHECK(!batch.Value()->IsDisabled());
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_InitFailure) {
    // 초기화 실패: 인스턴스는 활성 뒤 완료로 끝나고(활성마다 Error 로그 하나, 처리기가 있으면 바깥
    // 완료 알림 한 번 — UE Complete(true)) 실패한 근원은 해제하지 않는다. 먼저 초기화한 근원은
    // 곧바로 해제한다.
    PortScriptEnv env;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    LogSettings failing;
    failing.failInit = true;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, failing);
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        // 처음 활성(AddInstance 안)에서 초기화가 실패한다: 인스턴스는 만들어지고 이미 끝났다.
        const uint32 before = logs.Count(LogLevel::Error, InitTemplate);
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        CHECK(instance->IsComplete());
        CHECK(logs.Count(LogLevel::Error, InitTemplate) == before + 1);
        CHECK(particleLog.initFailures == 1);
        CHECK(particleLog.inits == 0);
        CHECK(Paired(systemLog));
        // 처리기를 둔 뒤 다시 활성하면 다시 실패하고 바깥 완료 알림이 한 번 간다(재설정은 성공).
        int32 completions = 0;
        bool completedExternally = false;
        instance->SetCompletionHandler(
            PlumeCompletionHandler::CreateLambda([&](PlumeSystemInstance&, bool external) noexcept {
                ++completions;
                completedExternally = external;
            }));
        CHECK(static_cast<bool>(instance->Activate(PlumeResetMode::ReInit)));
        CHECK(instance->IsComplete());
        CHECK(completions == 1);
        CHECK(completedExternally);
        CHECK(logs.Count(LogLevel::Error, InitTemplate) == before + 2);
        CHECK(particleLog.initFailures == 2);
        CHECK(particleLog.inits == 0);
        CHECK(Paired(systemLog));
        run.Tick();
        // 실패한 인스턴스에는 tick도 결합도 없다.
        CHECK(particleLog.binds == 0);
        CHECK(particleLog.preTicks == 0);
    }

    CHECK(Paired(systemLog));
    CHECK(particleLog.destroys == 0);
}

TEST(PlumePortRuntime_BindFailure) {
    // 인스턴스별 결합 실패: 인스턴스가 끝나고 초기화한 모든 근원을 해제한다(Error 로그 하나).
    PortScriptEnv env;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    {
        RuntimeLog systemLog;
        RuntimeLog particleLog;
        RuntimeLog scaleLog;
        LogSettings failing;
        failing.failBind = true;
        const LogRuntime system(systemLog, failing);
        const LogRuntime particle(particleLog, LogSettings());
        const ScaleRuntime scale(scaleLog, false);
        {
            RuntimeScene scene(env);
            BindingScene(scene);
            RuntimeRun run(env, scene);
            auto batch = run.Add(run.Pick(&system, &particle, &scale));
            REQUIRE(static_cast<bool>(batch));
            const uint32 before = logs.Count(LogLevel::Error, BindTemplate);
            PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
            run.Tick();
            CHECK(instance->IsComplete());
            CHECK(logs.Count(LogLevel::Error, BindTemplate) == before + 1);
            CHECK(systemLog.inits == 1);
            CHECK(Paired(systemLog));
            CHECK(Paired(particleLog));
        }

        CHECK(Paired(systemLog));
        CHECK(Paired(particleLog));
    }

    // 공유 결합 실패: AddSystem이 실패한다(그 오류 — 묶음을 만들지 않는다).
    {
        RuntimeLog systemLog;
        RuntimeLog particleLog;
        RuntimeLog scaleLog;
        const LogRuntime system(systemLog, LogSettings());
        const LogRuntime particle(particleLog, LogSettings());
        const ScaleRuntime scale(scaleLog, true);
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        const uint32 before = logs.Count(LogLevel::Error, SharedBindTemplate);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        CHECK((!batch && batch.Error() == ErrorCode::NotFound));
        CHECK(logs.Count(LogLevel::Error, SharedBindTemplate) == before + 1);
        CHECK(systemLog.inits == 0);
    }
}

TEST(PlumePortRuntime_TickGroups) {
    // 인스턴스 tick 그룹은 TickGroups bit 근원 요구의 교집합이다(first 최대·last 최소). 데이터가
    // 없으면(끝난 인스턴스) 제한 없음이다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    LogSettings systemGroups;
    systemGroups.groups =
        PlumePortTickGroups{.first = RuntimeSystemFirst, .last = RuntimeSystemLast};
    LogSettings particleGroups;
    particleGroups.groups =
        PlumePortTickGroups{.first = RuntimeParticleFirst, .last = NumericLimits<uint32>::Max()};
    const LogRuntime system(systemLog, systemGroups);
    const LogRuntime particle(particleLog, particleGroups);
    const ScaleRuntime scale(scaleLog, false);
    RuntimeScene scene(env);
    BindingScene(scene);
    RuntimeRun run(env, scene);
    auto batch = run.Add(run.Pick(&system, &particle, &scale));
    REQUIRE(static_cast<bool>(batch));
    PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
    const PlumePortTickGroups groups = instance->PortTickGroups();
    CHECK(groups.first == RuntimeParticleFirst);
    CHECK(groups.last == RuntimeSystemLast);
    instance->Deactivate(true);
    const PlumePortTickGroups none = instance->PortTickGroups();
    CHECK(none.first == 0);
    CHECK(none.last == NumericLimits<uint32>::Max());
}

TEST(PlumePortRuntime_Table) {
    // 포트 테이블 검사: 수가 근원 수와 다름·Object 근원 null·User 근원 자리에 객체면
    // InvalidArgument.
    PortScriptEnv env;
    RuntimeLog log;
    const LogRuntime runtime(log, LogSettings());
    const ScaleRuntime scale(log, false);
    RuntimeScene scene(env);
    BindingScene(scene);
    scene.SystemUserTick("User.T", "System.F2");
    const PlumeUserParameterDecl users[] = {{env.Intern("User.T"), env.ports.tick}};
    RuntimeRun run(env, scene, users);
    RuntimeTable table = run.Pick(&runtime, &runtime, &scale);
    RuntimeTable shorter = table;
    shorter.count -= 1;
    auto rejected = run.Add(shorter);
    CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));
    usize user = RuntimeMaxSources;
    usize object = RuntimeMaxSources;
    for (usize index = 0; index < run.data.portSources.Size(); ++index) {
        if (run.data.portSources[index].kind == PlumePortSourceKind::User) {
            user = index;
        } else {
            object = index;
        }
    }

    REQUIRE(user < RuntimeMaxSources);
    REQUIRE(object < RuntimeMaxSources);
    RuntimeTable filled = table;
    filled.entries[user] = &runtime;
    rejected = run.Add(filled);
    CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));
    RuntimeTable missing = table;
    missing.entries[object] = nullptr;
    rejected = run.Add(missing);
    CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));
    CHECK(static_cast<bool>(run.Add(table)));
    CHECK(log.inits == 0);
}

TEST(PlumePortRuntime_UserPorts) {
    // User 근원: 인스턴스 userPorts가 객체를 준다(수·null 검사). SetUserPorts는 실행 중이면 ReInit
    // 재설정으로 옛 객체(초기화 기록)를 해제하고 새 객체로 초기화한다. 일시정지면 그 자리에서
    // 포트만 다시 만든다(일시정지 그대로). 끝나면 초기화마다 해제 한 번이다.
    PortScriptEnv env;
    RuntimeLog objectLog;
    RuntimeLog firstLog;
    RuntimeLog secondLog;
    RuntimeLog scaleLog;
    LogSettings secondSettings;
    secondSettings.initBase = RuntimeSecondBase;
    const LogRuntime object(objectLog, LogSettings());
    const LogRuntime first(firstLog, LogSettings());
    const LogRuntime second(secondLog, secondSettings);
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        scene.SystemUserTick("User.T", "System.F2");
        const PlumeUserParameterDecl users[] = {{env.Intern("User.T"), env.ports.tick}};
        RuntimeRun run(env, scene, users);
        auto batch = run.Add(run.Pick(&object, &object, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeInstanceSimSettings wrong;
        auto missing = batch.Value()->AddInstance(wrong);
        CHECK((!missing && missing.Error() == ErrorCode::InvalidArgument));
        const PlumePortRuntime* nulls[] = {nullptr};
        wrong.userPorts = nulls;
        auto nullUser = batch.Value()->AddInstance(wrong);
        CHECK((!nullUser && nullUser.Error() == ErrorCode::InvalidArgument));
        const PlumePortRuntime* firstPorts[] = {&first};
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value(), firstPorts);
        run.Tick();
        CHECK(run.SystemFloat(*instance, "System.F2") == 1.0f);
        CHECK(firstLog.inits == 1);
        const PlumePortRuntime* secondPorts[] = {&second};
        const PlumePortRuntime* tooMany[] = {&second, &first};
        auto many = instance->SetUserPorts(tooMany);
        CHECK((!many && many.Error() == ErrorCode::InvalidArgument));
        auto nullSet = instance->SetUserPorts(nulls);
        CHECK((!nullSet && nullSet.Error() == ErrorCode::InvalidArgument));
        // 검사 실패는 아무것도 바꾸지 않는다.
        CHECK(firstLog.destroys == 0);
        REQUIRE(instance->SetUserPorts(secondPorts).IsOk());
        CHECK(firstLog.destroys == 1);
        CHECK(secondLog.inits == 1);
        run.Tick();
        CHECK(run.SystemFloat(*instance, "System.F2") == static_cast<float>(RuntimeSecondBase + 1));
        // 일시정지 중 바꾸기: 상태는 그대로, 포트만 새 객체다.
        REQUIRE(instance->SetPaused(true).IsOk());
        REQUIRE(instance->SetUserPorts(firstPorts).IsOk());
        CHECK(instance->IsPaused());
        CHECK(secondLog.destroys == 1);
        CHECK(firstLog.inits == 2);
        REQUIRE(instance->SetPaused(false).IsOk());
        run.Tick();
        CHECK(run.SystemFloat(*instance, "System.F2") == 2.0f);
        // 끄는 중인 인스턴스: ReInit이 요청을 Active로 되돌린다.
        instance->Deactivate(false);
        CHECK(instance->RequestedExecutionState() != PlumeExecutionState::Active);
        REQUIRE(instance->SetUserPorts(firstPorts).IsOk());
        CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Active);
        CHECK(firstLog.destroys == 2);
        CHECK(firstLog.inits == 3);
        // 끝난 인스턴스: 객체만 바꾸고 다음 활성이 새 객체로 초기화한다.
        instance->Deactivate(true);
        CHECK(firstLog.destroys == 3);
        REQUIRE(instance->SetUserPorts(secondPorts).IsOk());
        CHECK(secondLog.inits == 1);
        REQUIRE(instance->Activate(PlumeResetMode::ResetAll).IsOk());
        CHECK(secondLog.inits == 2);
    }

    CHECK(Paired(objectLog));
    CHECK(Paired(firstLog));
    CHECK(Paired(secondLog));
}

TEST(PlumePortRuntime_Rows) {
    // 시스템 스크립트 인스턴스별 결합의 행 → 인스턴스: 8행 chunk에 인스턴스 열(chunk 둘)이 자기
    // 초기화 번호를 읽고, 다음 프레임에 더한 둘은 생성 행 실행(첫 행 = 기존 행 수)에서도 자기
    // 값이다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, LogSettings());
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene, Span<const PlumeUserParameterDecl>(), RuntimeSmallChunk);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instances[RuntimeAllInstances] = {};
        for (usize index = 0; index < RuntimeManyInstances; ++index) {
            instances[index] = RuntimeRun::Instance(*batch.Value());
        }

        run.Tick();
        for (usize index = RuntimeManyInstances; index < RuntimeAllInstances; ++index) {
            instances[index] = RuntimeRun::Instance(*batch.Value());
        }

        run.Tick();
        for (usize index = 0; index < RuntimeAllInstances; ++index) {
            CHECK(run.SystemFloat(*instances[index], "System.F0") == static_cast<float>(index + 1));
            CHECK(run.SystemFloat(*instances[index], "System.F1") ==
                  RuntimeScaleInput * RuntimeScale);
        }
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_PausedAndWarmup) {
    // 일시정지 인스턴스는 앞·뒤 tick이 없다. warmup은 걸음마다 앞·뒤 tick을 한 번씩 부르고(solo
    // 묶음으로 옮겨 돌아도 데이터·결합은 인스턴스와 같이 간다) 첫 프레임 값은 warmup 수 + 1이다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, LogSettings());
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* paused = RuntimeRun::Instance(*batch.Value());
        run.Tick();
        CHECK(systemLog.preTicks == 1);
        REQUIRE(paused->SetPaused(true).IsOk());
        run.Tick();
        CHECK(systemLog.preTicks == 1);
        CHECK(systemLog.postTicks == 1);
        REQUIRE(paused->SetPaused(false).IsOk());
        run.Tick();
        CHECK(systemLog.preTicks == 2);
        CHECK(run.SystemFloat(*paused, "System.F0") == 1.0f);

        PlumeInstanceSimSettings settings;
        settings.warmupTickCount = RuntimeWarmupTicks;
        settings.warmupTickDelta = RuntimeDelta;
        const uint32 before = systemLog.preTicks;
        const uint32 bindsBefore = systemLog.binds;
        auto added = batch.Value()->AddInstance(settings);
        REQUIRE(static_cast<bool>(added));
        PlumeSystemInstance* warmed = added.Value();
        CHECK(systemLog.preTicks == before + static_cast<uint32>(RuntimeWarmupTicks));
        CHECK(systemLog.postTicks == before + static_cast<uint32>(RuntimeWarmupTicks));
        // solo 옮기기는 다시 결합하지 않는다(초기화 때 한 번).
        CHECK(systemLog.binds == bindsBefore + 1);
        run.Tick();
        CHECK(
            run.AllParticles(*warmed, "Particles.X0", static_cast<float>(RuntimeWarmupTicks + 1)));
        CHECK(run.SystemFloat(*warmed, "System.F0") == 2.0f);
        CHECK(systemLog.badData == 0);
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

} // namespace rocks::plume_compiler_test::port_runtime_test
