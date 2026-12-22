#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeControlColumns.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeParameterColumns.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/Test.h>

#include <string.h>

// PU5b2 시스템 묶음 시험이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.6·
// 8.16.9절). 손으로 조립한 시스템(PlumeVmProgramBuilder — 시스템 생성·갱신이 매개변수 열과 dt
// uniform을 인스턴스 열에 옮기고 갱신은 프레임 수 열을 1 늘린다)으로 묶음 만들기 검사, 인스턴스
// 추가·생성 행 묶기·짧은 갱신 dt, 행 바꿔 지우기, 실행 상태 옮기기·완료 처리, 꺼진 이미터, 실행
// 실패 Disabled를 본다. 실제 모듈 사슬과의 bit 비교는 PlumeCook
// 시험(PlumeSystemBatchChainTests.cpp)이다.
namespace plume_system_batch_tests_file {

using namespace rocks;

namespace {

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

void Need(bool condition, const char* message) noexcept {
    if (!condition) {
        platform::Fatal(message);
    }
}

// 인스턴스 layout 성분 자리다(int32: 실행 상태 둘·태그(시드)·tick·인스턴스 수·프레임 수, float:
// 나이·dt).
constexpr uint16 StateInt = 0;
constexpr uint16 EmitterStateInt = 1;
constexpr uint16 TagInt = 2;
constexpr uint16 TickInt = 3;
constexpr uint16 CountInt = 4;
constexpr uint16 FramesInt = 5;
constexpr uint16 InstanceInts = 6;
constexpr uint16 AgeFloat = 0;
constexpr uint16 DtFloat = 1;
constexpr uint16 InstanceFloats = 2;
// 매개변수 성분 자리다(int32: 시드·tick·인스턴스 수·User 상태 둘, float: 나이).
constexpr uint16 SeedParameter = 0;
constexpr uint16 TickParameter = 1;
constexpr uint16 CountParameter = 2;
constexpr uint16 StateParameter = 3;
constexpr uint16 EmitterStateParameter = 4;
constexpr uint16 ParameterInts = 5;
constexpr uint16 AgeParameter = 0;
constexpr uint16 ParameterFloats = 1;
// A.ExecutionState 변수 번호와 float 변수(System.Age) 번호다.
constexpr int32 EmitterStateVariable = 1;
constexpr int32 AgeVariable = 6;
constexpr int32 OutOfRangeVariable = 99;

constexpr float FrameDelta = 1.0f / 60.0f;
// float quiet NaN·+무한의 bit다(dt 계약 위반 시험).
constexpr uint32 QuietNaNBits = 0x7FC00000u;
constexpr uint32 InfinityBits = 0x7F800000u;
constexpr float TinyDelta = 1.0e-9f;
constexpr float ShortDelta = 0.0001f;
constexpr int32 SystemSeed = 1000;
constexpr int32 OffsetStep = 10;
constexpr uint64 HostSeed = 7;

constexpr const char* DisabledTemplate = "System batch disabled: {Reason} ({Error})";
constexpr const char* GpuTemplate =
    "Emitter {Name} uses GPU simulation, which is not supported yet; the emitter is disabled";
constexpr const char* InterpolatedTemplate = "Emitter {Name} uses interpolated spawning, which is "
                                             "not supported yet; the emitter is disabled";

enum class ScriptFault : uint8 {
    None,
    DropRows,  // acquire_index로 모든 행을 버린다(실행 보고 행 수 ≠ 실행 행 수)
    SkipColumn // 프레임 수 열을 쓰지 않는다(묶음 만들기 CorruptData)
};

// 조립 시스템의 바꿀 자리다(음성 시험).
struct HandOptions {
    ScriptFault updateFault = ScriptFault::None;
    bool secondEmitter = false; // 실행 상태 열이 없는 이미터 B
    bool firstEnabled = true;
    bool truncateSpawn = false;
    uint32 extraUniforms = 0;
    int32 systemStateColumn = 0;
    int32 emitterStateColumn = EmitterStateVariable;
    bool spawnInfoOnInt = false; // 생성 정보로 int 열 하나를 가리킨다
    bool dropAgeParameter = false;
    bool spawnExternal = false;                       // 시스템 생성에 외부 함수 선언
    int32 secondEmitterColumn = PlumeNoControlColumn; // 이미터 B의 실행 상태 열
};

int32 EngineIndex(StringView name) noexcept {
    const Span<const PlumeEngineConstant> constants = PlumeEngineConstants();
    for (usize index = 0; index < constants.Size(); ++index) {
        if (constants[index].name == name) {
            return static_cast<int32>(index);
        }
    }

    platform::Fatal("Plume batch test engine constant is missing");
}

// 시스템 스크립트를 조립한다: 매개변수(시드·tick·인스턴스 수·User 상태 둘·나이)와 uniform 0(dt)을
// 인스턴스 열로 옮기고, 프레임 수 열은 생성 0·갱신 입력 + 1이다.
void BuildScript(bool update, ScriptFault fault, bool external, Array<uint8>& out) noexcept {
    PlumeVmProgramBuilder builder;
    if (external) {
        (void)builder.AddExternal(0, "BatchTestExternal", 0, 0);
    }

    const uint16 instances =
        builder.AddDataSet({{InstanceFloats, InstanceInts, 0}, {InstanceFloats, InstanceInts, 0}});
    const uint16 parameters = builder.AddDataSet({{ParameterFloats, ParameterInts, 0}, {0, 0, 0}});
    uint16 ints[InstanceInts] = {};
    for (uint16& value : ints) {
        value = builder.AddRegister();
    }

    builder.Emit(PlumeVmOp::InputDataInt32, {parameters, StateParameter, ints[StateInt]});
    builder.Emit(PlumeVmOp::InputDataInt32,
                 {parameters, EmitterStateParameter, ints[EmitterStateInt]});
    builder.Emit(PlumeVmOp::InputDataInt32, {parameters, SeedParameter, ints[TagInt]});
    builder.Emit(PlumeVmOp::InputDataInt32, {parameters, TickParameter, ints[TickInt]});
    builder.Emit(PlumeVmOp::InputDataInt32, {parameters, CountParameter, ints[CountInt]});
    if (update) {
        builder.Emit(PlumeVmOp::InputDataInt32, {instances, FramesInt, ints[FramesInt]});
        builder.Emit(PlumeVmOp::AddI, {ints[FramesInt], builder.LiteralInt(1), ints[FramesInt]});
    } else {
        builder.Emit(PlumeVmOp::AddI,
                     {builder.LiteralInt(0), builder.LiteralInt(0), ints[FramesInt]});
    }

    const uint16 age = builder.AddRegister();
    const uint16 delta = builder.AddRegister();
    builder.Emit(PlumeVmOp::InputDataFloat, {parameters, AgeParameter, age});
    builder.Emit(PlumeVmOp::Add, {builder.Uniform(0), builder.LiteralFloat(0.0f), delta});
    // 출력 앞에 행 확보가 있어야 한다(VM 로드 규칙). DropRows는 모든 행을 버린다.
    const int32 keep = fault == ScriptFault::DropRows ? 0 : -1;
    builder.Emit(PlumeVmOp::AcquireIndex, {instances, builder.LiteralInt(keep)});

    for (uint16 component = 0; component < InstanceInts; ++component) {
        if (fault == ScriptFault::SkipColumn && component == FramesInt) {
            continue;
        }

        builder.Emit(PlumeVmOp::OutputDataInt32, {instances, component, ints[component]});
    }

    builder.Emit(PlumeVmOp::OutputDataFloat, {instances, AgeFloat, age});
    builder.Emit(PlumeVmOp::OutputDataFloat, {instances, DtFloat, delta});
    builder.Emit(PlumeVmOp::Done, {});
    builder.SetUniformCount(1);
    Need(static_cast<bool>(builder.Finish(out)), "Plume batch test script was not assembled");
}

void AddParameter(PlumeCompiledScriptData& script, StringView name, PlumeTypeId type,
                  PlumeUniformSourceKind kind, int32 index) noexcept {
    Need(static_cast<bool>(script.parameterLayout.AddVariable(name, type)),
         "Plume batch test parameter layout failed");
    PlumeCompiledParameterData parameter(TestAllocator());
    Need(static_cast<bool>(parameter.name.TryAssign(name)), "parameter name failed");
    parameter.type = type;
    parameter.source = {kind, index, -1};
    Need(static_cast<bool>(script.parameters.TryPushBack(Move(parameter))), "parameter failed");
}

void FillScript(PlumeCompiledScriptData& script, PlumeScriptRole role, bool update,
                const HandOptions& options) noexcept {
    script.role = role;
    Array<uint8> bytes(TestAllocator());
    BuildScript(update, update ? options.updateFault : ScriptFault::None,
                !update && options.spawnExternal, bytes);
    if (!update && options.truncateSpawn) {
        Need(static_cast<bool>(bytes.TryResize(bytes.Size() / 2)), "truncate failed");
    }

    Need(static_cast<bool>(script.bytecode.TryAppend(bytes.View())), "bytecode failed");
    PlumeCompiledUniformData uniform(TestAllocator());
    Need(static_cast<bool>(uniform.name.TryAssign("Engine.DeltaTime")), "uniform name failed");
    uniform.type = PlumeTypes::Float;
    uniform.firstSlot = 0;
    uniform.slotCount = 1;
    uniform.source = {PlumeUniformSourceKind::Engine, EngineIndex("Engine.DeltaTime"), -1};
    Need(static_cast<bool>(script.uniforms.TryPushBack(Move(uniform))), "uniform failed");
    AddParameter(script, "Engine.System.RandomSeed", PlumeTypes::Int,
                 PlumeUniformSourceKind::Engine, EngineIndex("Engine.System.RandomSeed"));
    AddParameter(script, "Engine.System.TickCount", PlumeTypes::Int, PlumeUniformSourceKind::Engine,
                 EngineIndex("Engine.System.TickCount"));
    AddParameter(script, "Engine.NumSystemInstances", PlumeTypes::Int,
                 PlumeUniformSourceKind::Engine, EngineIndex("Engine.NumSystemInstances"));
    AddParameter(script, "User.State", PlumeTypes::Int, PlumeUniformSourceKind::User, 0);
    AddParameter(script, "User.EmitterState", PlumeTypes::Int, PlumeUniformSourceKind::User, 1);
    if (!options.dropAgeParameter) {
        AddParameter(script, "Engine.System.Age", PlumeTypes::Float, PlumeUniformSourceKind::Engine,
                     EngineIndex("Engine.System.Age"));
    }

    script.stats.uniformCount = 1 + options.extraUniforms;
}

void AddEmitter(PlumeCompiledSystemData& data, StringView name, bool enabled,
                int32 stateColumn) noexcept {
    auto emitter = data.emitters.TryEmplaceBack();
    Need(static_cast<bool>(emitter), "emitter failed");
    Need(static_cast<bool>(emitter.Value()->name.TryAssign(name)), "emitter name failed");
    emitter.Value()->enabled = enabled;
    emitter.Value()->executionState = stateColumn;
}

void AddUserName(PlumeCompiledSystemData& data, StringView name) noexcept {
    auto added = data.userNames.TryEmplaceBack(TestAllocator());
    Need(static_cast<bool>(added) && static_cast<bool>(added.Value()->TryAssign(name)),
         "user name failed");
}

// 조립 시스템이다(이미터 A — 실행 상태 열 A.ExecutionState, 생성 정보 없음).
void MakeSystem(PlumeCompiledSystemData& data, const HandOptions& options = {}) noexcept {
    for (const StringView name : {"System.ExecutionState", "A.ExecutionState", "System.Tag",
                                  "System.Tick", "System.Count", "System.Frames"}) {
        Need(static_cast<bool>(data.instanceLayout.AddVariable(name, PlumeTypes::Int)),
             "instance layout failed");
    }

    for (const StringView name : {"System.Age", "System.Dt"}) {
        Need(static_cast<bool>(data.instanceLayout.AddVariable(name, PlumeTypes::Float)),
             "instance layout failed");
    }

    data.systemExecutionState = options.systemStateColumn;
    FillScript(data.systemSpawn, PlumeScriptRole::SystemSpawn, false, options);
    FillScript(data.systemUpdate, PlumeScriptRole::SystemUpdate, true, options);
    AddUserName(data, "User.State");
    AddUserName(data, "User.EmitterState");
    AddEmitter(data, "A", options.firstEnabled, options.emitterStateColumn);
    if (options.spawnInfoOnInt) {
        Need(static_cast<bool>(data.emitters[0].spawnInfos.TryPushBack(TagInt)), "info failed");
    }

    if (options.secondEmitter) {
        AddEmitter(data, "B", true, options.secondEmitterColumn);
    }
}

// 설정이다(User 기본값 둘 — 상태 Active 0, position User 하나).
struct HandSettings {
    explicit HandSettings(const PlumeCompiledSystemData& data, bool determinism = true) noexcept {
        users[0] = {"User.State", PlumeTypes::Int,
                    Span<const uint8>(reinterpret_cast<const uint8*>(&state), sizeof(state))};
        users[1] = {"User.EmitterState", PlumeTypes::Int,
                    Span<const uint8>(reinterpret_cast<const uint8*>(&state), sizeof(state))};
        users[2] = {"User.Where", PlumeTypes::Position,
                    Span<const uint8>(reinterpret_cast<const uint8*>(&where), sizeof(where))};
        settings.compiled = &data;
        settings.determinism = determinism;
        settings.randomSeed = SystemSeed;
        settings.userParameters = Span<const PlumeSimUserParameter>(users);
        settings.emitters = Span<const PlumeEmitterSimSettings>(emitters, data.emitters.Size());
    }

    int32 state = 0;
    Vec3d where = Vec3d(1.0e7, -2.5, 3.25);
    PlumeSimUserParameter users[3];
    PlumeEmitterSimSettings emitters[2];
    PlumeSystemSimSettings settings;
};

UniquePtr<PlumeSystemBatch> MakeBatch(const PlumeSystemSimSettings& settings) noexcept {
    auto batch = PlumeSystemBatch::Create(settings);
    Need(static_cast<bool>(batch), "Plume batch test batch was not created");
    return Move(batch.Value());
}

PlumeSystemInstance* Add(PlumeSystemBatch& batch, RandomStream& stream, int32 offset) noexcept {
    PlumeInstanceSimSettings settings;
    settings.randomSeedOffset = offset;
    auto instance = batch.AddInstance(settings, stream);
    Need(static_cast<bool>(instance), "Plume batch test instance was not added");
    return instance.Value();
}

void Tick(PlumeSystemBatch& batch, float deltaTime, float& time) noexcept {
    time += deltaTime;
    PlumeBatchTickArgs args;
    args.worldDeltaTime = deltaTime;
    args.deltaTime = deltaTime;
    args.time = time;
    args.realTime = time;
    Need(static_cast<bool>(batch.Tick(args)), "Plume batch test tick failed");
}

int32 IntAt(const PlumeSystemBatch& batch, uint16 component, usize row) noexcept {
    return batch.InstanceData().CurrentData()->Int32Component(component)[row];
}

uint32 FloatBitsAt(const PlumeSystemBatch& batch, uint16 component, usize row) noexcept {
    return platform::BitCast<uint32>(
        batch.InstanceData().CurrentData()->FloatComponent(component)[row]);
}

uint32 Bits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

// 행 row가 기대 값인가(태그 = 시드 + offset, tick·인스턴스 수·프레임 수, 나이·dt bit).
bool RowIs(const PlumeSystemBatch& batch, usize row, int32 tag, int32 tick, int32 count,
           int32 frames, float age, float delta) noexcept {
    return IntAt(batch, TagInt, row) == tag && IntAt(batch, TickInt, row) == tick &&
           IntAt(batch, CountInt, row) == count && IntAt(batch, FramesInt, row) == frames &&
           FloatBitsAt(batch, AgeFloat, row) == Bits(age) &&
           FloatBitsAt(batch, DtFloat, row) == Bits(delta);
}

// 경고 템플릿을 세는 로그 sink다.
class BatchLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct BatchLogs {
    BatchLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(LogLevel::Warning, text);
    }

    SystemAllocator allocator;
    BatchLogCapture capture;
    LogSystem logs;
};

} // namespace

// 묶음 만들기 검사: compiled 없음·이미터 설정 수 다름 InvalidArgument, 잘린 프로그램·uniform 수·
// 쓰지 않는 인스턴스 열·제어 열 범위·크기·매개변수 layout 불일치 CorruptData.
TEST(Plume_SystemBatchCreateErrors) {
    {
        PlumeSystemSimSettings settings;
        CHECK(PlumeSystemBatch::Create(settings).Error() == ErrorCode::InvalidArgument);
    }

    {
        PlumeCompiledSystemData data;
        MakeSystem(data);
        HandSettings hand(data);
        hand.settings.emitters = Span<const PlumeEmitterSimSettings>(hand.emitters, 2);
        CHECK(PlumeSystemBatch::Create(hand.settings).Error() == ErrorCode::InvalidArgument);
        hand.settings.emitters = Span<const PlumeEmitterSimSettings>(hand.emitters, 1);
        CHECK(static_cast<bool>(PlumeSystemBatch::Create(hand.settings)));
    }

    HandOptions corrupt[7];
    corrupt[0].truncateSpawn = true;
    corrupt[1].extraUniforms = 1;
    corrupt[2].updateFault = ScriptFault::SkipColumn;
    corrupt[3].systemStateColumn = OutOfRangeVariable;
    corrupt[4].emitterStateColumn = AgeVariable;
    corrupt[5].spawnInfoOnInt = true;
    corrupt[6].dropAgeParameter = true;
    for (const HandOptions& options : corrupt) {
        PlumeCompiledSystemData data;
        MakeSystem(data, options);
        HandSettings hand(data);
        CHECK(PlumeSystemBatch::Create(hand.settings).Error() == ErrorCode::CorruptData);
    }

    // 외부 함수가 있는 시스템 스크립트는 아직 받지 않는다(PU7).
    HandOptions external;
    external.spawnExternal = true;
    PlumeCompiledSystemData data;
    MakeSystem(data, external);
    HandSettings hand(data);
    CHECK(PlumeSystemBatch::Create(hand.settings).Error() == ErrorCode::Unsupported);
}

// 인스턴스 넷 → 프레임 0(생성 + 짧은 갱신 dt 0.0001, tick 0, 나이 0, 인스턴스 수 0) → 프레임 1(dt,
// tick 1, 인스턴스 수 4) → 둘 추가(새 행: 생성 행 묶기·짧은 갱신·인스턴스 수 = 이전 수 4) → 가운데
// 행 제거(마지막 행이 옮겨 옴, 읽기 참조 버퍼는 그대로) → PendingSpawn 제거 → dt < 1e-8 프레임.
TEST(Plume_SystemBatchInstancesAndRows) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instances[6] = {};
    for (int32 index = 0; index < 4; ++index) {
        instances[index] = Add(*batch, stream, index * OffsetStep);
        CHECK(instances[index]->State() == PlumeSystemInstanceState::PendingSpawn);
        CHECK(instances[index]->RandomSeed() == SystemSeed);
        CHECK(instances[index]->RandomSeedOffset() == index * OffsetStep);
    }

    CHECK(batch->PendingCount() == 4);
    CHECK(batch->RunningCount() == 0);
    // User 기본값과 position User(원값).
    CHECK(instances[0]->Users().GetInt("User.State").Value() == 0);
    CHECK(instances[0]->Users().GetPosition("User.Where").Value() == hand.where);

    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    CHECK(batch->TickCount() == 1);
    CHECK(batch->PendingCount() == 0);
    REQUIRE(batch->RunningCount() == 4);
    for (usize row = 0; row < 4; ++row) {
        CHECK(batch->Running(row) == instances[row]);
        CHECK(RowIs(*batch, row, SystemSeed + static_cast<int32>(row) * OffsetStep, 0, 0, 1, 0.0f,
                    ShortDelta));
    }

    CHECK(instances[0]->State() == PlumeSystemInstanceState::Running);
    CHECK(instances[0]->Age() == FrameDelta);
    CHECK(instances[0]->TickCount() == 1);
    CHECK(instances[0]->Frame().systemTickCount == 0);
    CHECK(instances[0]->Frame().inverseDeltaTime == 1.0f / FrameDelta);

    Tick(*batch, FrameDelta, time);
    for (usize row = 0; row < 4; ++row) {
        CHECK(RowIs(*batch, row, SystemSeed + static_cast<int32>(row) * OffsetStep, 1, 4, 2,
                    FrameDelta, FrameDelta));
    }

    CHECK(instances[1]->Frame().numSystemInstances == 4);
    CHECK(instances[1]->Frame().time == time);

    instances[4] = Add(*batch, stream, 4 * OffsetStep);
    instances[5] = Add(*batch, stream, 5 * OffsetStep);
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 6);
    const float twoFrames = FrameDelta + FrameDelta;
    for (usize row = 0; row < 4; ++row) {
        CHECK(RowIs(*batch, row, SystemSeed + static_cast<int32>(row) * OffsetStep, 2, 4, 3,
                    twoFrames, FrameDelta));
    }

    CHECK(RowIs(*batch, 4, SystemSeed + 4 * OffsetStep, 0, 4, 1, 0.0f, ShortDelta));
    CHECK(RowIs(*batch, 5, SystemSeed + 5 * OffsetStep, 0, 4, 1, 0.0f, ShortDelta));

    // 읽기 참조가 있는 버퍼는 바꾸지 않는다(새 버퍼에 남은 행).
    const ParticleBuffer* held = batch->InstanceData().CurrentData();
    const_cast<ParticleBuffer*>(held)->AddReadRef();
    REQUIRE(static_cast<bool>(batch->RemoveInstance(instances[1])));
    CHECK(batch->InstanceData().CurrentData() != held);
    CHECK(held->InstanceCount() == 6);
    CHECK(held->Int32Component(TagInt)[1] == SystemSeed + OffsetStep);
    const_cast<ParticleBuffer*>(held)->ReleaseReadRef();
    REQUIRE(batch->RunningCount() == 5);
    CHECK(batch->Running(1) == instances[5]);
    CHECK(RowIs(*batch, 1, SystemSeed + 5 * OffsetStep, 0, 4, 1, 0.0f, ShortDelta));
    CHECK(RowIs(*batch, 0, SystemSeed, 2, 4, 3, twoFrames, FrameDelta));
    // 읽기 참조가 없으면 제자리다.
    const ParticleBuffer* current = batch->InstanceData().CurrentData();
    REQUIRE(static_cast<bool>(batch->RemoveInstance(instances[0])));
    CHECK(batch->InstanceData().CurrentData() == current);
    CHECK(batch->Running(0) == instances[4]);
    CHECK(RowIs(*batch, 0, SystemSeed + 4 * OffsetStep, 0, 4, 1, 0.0f, ShortDelta));

    // PendingSpawn 제거·모르는 인스턴스.
    PlumeSystemInstance* pending = Add(*batch, stream, 0);
    CHECK(batch->PendingCount() == 1);
    REQUIRE(static_cast<bool>(batch->RemoveInstance(pending)));
    CHECK(batch->PendingCount() == 0);
    CHECK(batch->RemoveInstance(pending).Error() == ErrorCode::NotFound);
    CHECK(batch->RemoveInstance(nullptr).Error() == ErrorCode::NotFound);

    // 남은 넷(행: 4·5·2·3 인스턴스)의 다음 프레임: 프레임 수가 이어지고 인스턴스 수는 4다.
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 4);
    CHECK(batch->Running(0) == instances[4]);
    CHECK(batch->Running(1) == instances[5]);
    CHECK(batch->Running(2) == instances[2]);
    CHECK(batch->Running(3) == instances[3]);
    CHECK(RowIs(*batch, 0, SystemSeed + 4 * OffsetStep, 1, 4, 2, FrameDelta, FrameDelta));
    CHECK(
        RowIs(*batch, 2, SystemSeed + 2 * OffsetStep, 3, 4, 4, twoFrames + FrameDelta, FrameDelta));

    // dt < 1e-8: 시스템 단계는 그대로 돈다(tick 수 +1, 나이 +dt).
    const float ageBefore = instances[2]->Age();
    Tick(*batch, TinyDelta, time);
    CHECK(batch->TickCount() == 5);
    CHECK(instances[2]->TickCount() == 5);
    CHECK(instances[2]->Age() == ageBefore + TinyDelta);
    CHECK(IntAt(*batch, FramesInt, 2) == 5);
}

// 실행 상태 옮기기: User.State(시스템)·User.EmitterState(이미터 A) 열을 프레임마다 읽는다.
// Inactive는 묶음에 남고, Complete·Disabled는 행이 빠지고 이미터는 HandleCompletion(Complete), 실행
// 상태 열이 없는 이미터 B는 Disabled, 이미터가 모두 Complete·Disabled면 시스템이 Active여도
// Complete, enum 밖 값은 묶음 Disabled.
TEST(Plume_SystemBatchExecutionStates) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeCompiledSystemData data;
    HandOptions options;
    options.secondEmitter = true;
    MakeSystem(data, options);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    PlumeSystemInstance* second = Add(*batch, stream, OffsetStep);
    PlumeSystemInstance* third = Add(*batch, stream, 2 * OffsetStep);
    PlumeSystemInstance* fourth = Add(*batch, stream, 3 * OffsetStep);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    CHECK(first->ActualExecutionState() == PlumeExecutionState::Active);
    CHECK(first->Emitter(0).ExecutionState() == PlumeExecutionState::Active);
    CHECK(first->Emitter(1).ExecutionState() == PlumeExecutionState::Disabled);

    const auto inactive = static_cast<int32>(PlumeExecutionState::Inactive);
    const auto complete = static_cast<int32>(PlumeExecutionState::Complete);
    const auto disabled = static_cast<int32>(PlumeExecutionState::Disabled);
    REQUIRE(static_cast<bool>(first->Users().SetInt("User.State", inactive)));
    REQUIRE(static_cast<bool>(first->Users().SetInt("User.EmitterState", inactive)));
    REQUIRE(static_cast<bool>(second->Users().SetInt("User.State", complete)));
    REQUIRE(static_cast<bool>(third->Users().SetInt("User.State", disabled)));
    REQUIRE(static_cast<bool>(fourth->Users().SetInt("User.EmitterState", disabled)));
    Tick(*batch, FrameDelta, time);
    CHECK(first->ActualExecutionState() == PlumeExecutionState::Inactive);
    CHECK(first->Emitter(0).ExecutionState() == PlumeExecutionState::Inactive);
    CHECK(second->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(second->State() == PlumeSystemInstanceState::None);
    CHECK(second->Emitter(0).ExecutionState() == PlumeExecutionState::Complete);
    CHECK(third->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(third->State() == PlumeSystemInstanceState::None);
    CHECK(third->Emitter(0).ExecutionState() == PlumeExecutionState::Complete);
    CHECK(third->Emitter(1).ExecutionState() == PlumeExecutionState::Disabled);
    // 시스템은 Active여도 이미터가 모두 Disabled면 끝난다(UE HandleCompletion) — Disabled
    // 이미터는 강제 완료에도 그대로다.
    CHECK(fourth->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(fourth->RequestedExecutionState() == PlumeExecutionState::Complete);
    CHECK(fourth->State() == PlumeSystemInstanceState::None);
    CHECK(fourth->Emitter(0).ExecutionState() == PlumeExecutionState::Disabled);
    REQUIRE(batch->RunningCount() == 1);
    CHECK(batch->Running(0) == first);
    CHECK(IntAt(*batch, TagInt, 0) == SystemSeed);

    // 다시 Active: 열 값대로 Inactive 이미터가 Active로 돌아온다.
    REQUIRE(static_cast<bool>(first->Users().SetInt("User.State", 0)));
    REQUIRE(static_cast<bool>(first->Users().SetInt("User.EmitterState", 0)));
    Tick(*batch, FrameDelta, time);
    CHECK(first->ActualExecutionState() == PlumeExecutionState::Active);
    CHECK(first->Emitter(0).ExecutionState() == PlumeExecutionState::Active);
    REQUIRE(static_cast<bool>(batch->RemoveInstance(second)));
    REQUIRE(static_cast<bool>(batch->RemoveInstance(third)));
    REQUIRE(static_cast<bool>(batch->RemoveInstance(fourth)));
    CHECK(logs.Count(DisabledTemplate) == 0);

    // enum 밖 값은 계약 위반이다: 묶음 Disabled·경고 한 번.
    REQUIRE(static_cast<bool>(first->Users().SetInt("User.State", 7)));
    Tick(*batch, FrameDelta, time);
    CHECK(batch->IsDisabled());
    CHECK(first->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(first->State() == PlumeSystemInstanceState::None);
    CHECK(logs.Count(DisabledTemplate) == 1);
}

// 꺼진 이미터: GPU·보간 생성은 Disabled + 만들기 때 경고 한 번, 꺼진 이미터는 경고 없음. 모든
// 이미터가 Disabled면 곧바로 Complete(묶음 밖)이고 인스턴스 시드를 뽑지 않는다(비결정이어도
// randomSeed). User 기본값 크기가 틀리면 InvalidArgument이고 인스턴스를 만들지 않으며 난수를 쓰지
// 않는다.
TEST(Plume_SystemBatchDisabledEmitters) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    {
        PlumeCompiledSystemData data;
        HandOptions options;
        options.secondEmitter = true;
        MakeSystem(data, options);
        HandSettings hand(data);
        hand.emitters[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
        hand.emitters[1].simTarget = PlumeSimTarget::Gpu;
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        CHECK(logs.Count(GpuTemplate) == 1);
        CHECK(logs.Count(InterpolatedTemplate) == 1);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        CHECK(instance->ActualExecutionState() == PlumeExecutionState::Complete);
        CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Complete);
        CHECK(instance->State() == PlumeSystemInstanceState::None);
        CHECK(batch->PendingCount() == 0);
        CHECK(logs.Count(GpuTemplate) == 1);
        REQUIRE(static_cast<bool>(batch->RemoveInstance(instance)));
    }

    {
        // GPU 이미터 A는 상태 열이 Active여도 Disabled로 남는다(B는 같은 열로 Active).
        PlumeCompiledSystemData data;
        HandOptions options;
        options.secondEmitter = true;
        options.secondEmitterColumn = EmitterStateVariable;
        MakeSystem(data, options);
        HandSettings hand(data);
        hand.emitters[0].simTarget = PlumeSimTarget::Gpu;
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        CHECK(logs.Count(GpuTemplate) == 2);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        float time = 0.0f;
        Tick(*batch, FrameDelta, time);
        Tick(*batch, FrameDelta, time);
        CHECK(batch->RunningCount() == 1);
        CHECK(IntAt(*batch, EmitterStateInt, 0) == static_cast<int32>(PlumeExecutionState::Active));
        CHECK(instance->Emitter(0).ExecutionState() == PlumeExecutionState::Disabled);
        CHECK(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Active);
        CHECK(instance->Frame().systemNumEmittersAlive == 1);
        CHECK(instance->Frame().emitters[0].instanceSeed == 0);
        CHECK(instance->Frame().emitters[1].instanceSeed ==
              instance->Emitter(1).Frame().instanceSeed);
    }

    {
        PlumeCompiledSystemData data;
        HandOptions options;
        options.firstEnabled = false;
        options.secondEmitter = true;
        MakeSystem(data, options);
        HandSettings hand(data, false);
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        CHECK(instance->Emitter(0).ExecutionState() == PlumeExecutionState::Disabled);
        CHECK(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Active);
        CHECK(instance->State() == PlumeSystemInstanceState::PendingSpawn);
        // 비결정 시스템: 이미터 InstanceSeed 둘 → 인스턴스 시드 차례로 뽑는다.
        RandomStream expected(HostSeed, PlumeHostRandomStream);
        const int32 seedA = PlumeHostRandom(expected);
        const int32 seedB = PlumeHostRandom(expected);
        CHECK(instance->Emitter(0).Frame().instanceSeed == seedA);
        CHECK(instance->Emitter(1).Frame().instanceSeed == seedB);
        CHECK(instance->RandomSeed() == PlumeHostRandom(expected));
        CHECK(instance->Emitter(1).Frame().id == 1);
        CHECK(instance->Emitter(1).Frame().randomSeed == 0);
    }

    PlumeCompiledSystemData data;
    HandOptions options;
    options.firstEnabled = false;
    MakeSystem(data, options);
    HandSettings hand(data, false);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    CHECK(logs.Count(GpuTemplate) == 2);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, OffsetStep);
    CHECK(instance->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(instance->State() == PlumeSystemInstanceState::None);
    CHECK(instance->RandomSeed() == SystemSeed);
    RandomStream expected(HostSeed, PlumeHostRandomStream);
    (void)PlumeHostRandom(expected);
    CHECK(PlumeHostRandom(stream) == PlumeHostRandom(expected));

    // User 기본값 크기 틀림: 인스턴스를 만들지 않고 난수도 쓰지 않는다.
    PlumeCompiledSystemData active;
    MakeSystem(active);
    HandSettings wrong(active);
    wrong.users[0].value = wrong.users[0].value.Slice(0, 2);
    UniquePtr<PlumeSystemBatch> wrongBatch = MakeBatch(wrong.settings);
    RandomStream untouched(HostSeed, PlumeHostRandomStream);
    CHECK(wrongBatch->AddInstance({}, untouched).Error() == ErrorCode::InvalidArgument);
    CHECK(wrongBatch->PendingCount() == 0);
    RandomStream fresh(HostSeed, PlumeHostRandomStream);
    CHECK(PlumeHostRandom(untouched) == PlumeHostRandom(fresh));
    HandSettings wrongWhere(active);
    wrongWhere.users[2].value = wrongWhere.users[2].value.Slice(0, sizeof(Vec3));
    UniquePtr<PlumeSystemBatch> whereBatch = MakeBatch(wrongWhere.settings);
    CHECK(whereBatch->AddInstance({}, untouched).Error() == ErrorCode::InvalidArgument);
}

// 실행 실패: 시스템 갱신이 행을 버리면(실행 보고 행 수 ≠ 실행 행 수) 묶음 Disabled·모든 인스턴스
// Disabled·경고 한 번이고 Tick은 성공이다. 그 뒤 Tick은 아무것도 하지 않고 AddInstance는
// WrongContext, RemoveInstance는 된다.
TEST(Plume_SystemBatchFailureDisables) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeCompiledSystemData data;
    HandOptions options;
    options.updateFault = ScriptFault::DropRows;
    MakeSystem(data, options);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    PlumeSystemInstance* second = Add(*batch, stream, OffsetStep);
    float time = 0.0f;
    // dt 계약 위반은 InvalidArgument이고 아무것도 바꾸지 않는다.
    const float badDeltas[] = {-FrameDelta, platform::BitCast<float>(QuietNaNBits),
                               platform::BitCast<float>(InfinityBits)};
    for (const float bad : badDeltas) {
        PlumeBatchTickArgs args;
        args.deltaTime = bad;
        CHECK(batch->Tick(args).Error() == ErrorCode::InvalidArgument);
        args.deltaTime = FrameDelta;
        args.worldDeltaTime = bad;
        CHECK(batch->Tick(args).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(batch->PendingCount() == 2);
    CHECK(first->Age() == 0.0f);
    Tick(*batch, FrameDelta, time);
    CHECK(batch->IsDisabled());
    CHECK(batch->RunningCount() == 0);
    CHECK(batch->TickCount() == 0);
    CHECK(batch->InstanceData().CurrentData()->InstanceCount() == 0);
    for (PlumeSystemInstance* instance : {first, second}) {
        CHECK(instance->ActualExecutionState() == PlumeExecutionState::Disabled);
        CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Complete);
        CHECK(instance->State() == PlumeSystemInstanceState::None);
        CHECK(instance->Emitter(0).ExecutionState() == PlumeExecutionState::Complete);
    }

    CHECK(logs.Count(DisabledTemplate) == 1);
    Tick(*batch, FrameDelta, time);
    CHECK(logs.Count(DisabledTemplate) == 1);
    CHECK(batch->AddInstance({}, stream).Error() == ErrorCode::WrongContext);
    CHECK(static_cast<bool>(batch->RemoveInstance(first)));
    CHECK(static_cast<bool>(batch->RemoveInstance(second)));
}

// 완료 차례: 앞 행부터 보고 끝난 자리로 마지막 행을 옮겨 같은 번호로 다시 본다(UE
// FinalizeTick_GameThread). [A, B, C, D]에서 A·B가 끝나면 [D, C]이고 옮겨 온 인스턴스의 행 번호도
// 바뀐다(그 뒤 RemoveInstance가 맞는 행을 지운다). 시스템 실행 상태 열이 없으면 모든 인스턴스가
// Disabled로 끝난다.
TEST(Plume_SystemBatchCompletionOrder) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instances[4] = {};
    for (int32 index = 0; index < 4; ++index) {
        instances[index] = Add(*batch, stream, index * OffsetStep);
    }

    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    const auto complete = static_cast<int32>(PlumeExecutionState::Complete);
    REQUIRE(static_cast<bool>(instances[0]->Users().SetInt("User.State", complete)));
    REQUIRE(static_cast<bool>(instances[1]->Users().SetInt("User.State", complete)));
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 2);
    CHECK(batch->Running(0) == instances[3]);
    CHECK(batch->Running(1) == instances[2]);
    CHECK(IntAt(*batch, TagInt, 0) == PlumeSeedWithOffset(SystemSeed, 3 * OffsetStep));
    CHECK(IntAt(*batch, TagInt, 1) == PlumeSeedWithOffset(SystemSeed, 2 * OffsetStep));
    CHECK(instances[0]->State() == PlumeSystemInstanceState::None);
    CHECK(instances[1]->RequestedExecutionState() == PlumeExecutionState::Complete);
    REQUIRE(static_cast<bool>(batch->RemoveInstance(instances[3])));
    REQUIRE(batch->RunningCount() == 1);
    CHECK(batch->Running(0) == instances[2]);
    CHECK(IntAt(*batch, TagInt, 0) == PlumeSeedWithOffset(SystemSeed, 2 * OffsetStep));
    Tick(*batch, FrameDelta, time);
    CHECK(IntAt(*batch, FramesInt, 0) == 3);

    HandOptions stateless;
    stateless.systemStateColumn = PlumeNoControlColumn;
    PlumeCompiledSystemData statelessData;
    MakeSystem(statelessData, stateless);
    HandSettings statelessHand(statelessData);
    UniquePtr<PlumeSystemBatch> statelessBatch = MakeBatch(statelessHand.settings);
    PlumeSystemInstance* lone = Add(*statelessBatch, stream, 0);
    Tick(*statelessBatch, FrameDelta, time);
    CHECK(statelessBatch->RunningCount() == 0);
    CHECK(lone->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(lone->State() == PlumeSystemInstanceState::None);
    CHECK(lone->Emitter(0).ExecutionState() == PlumeExecutionState::Complete);
    CHECK(!statelessBatch->IsDisabled());
}

// 매개변수 열: half 성분 CorruptData, 열 포인터·행 수, 입력만 있는 바인딩.
TEST(Plume_ParameterColumns) {
    PlumeDataSetLayout half;
    REQUIRE(static_cast<bool>(half.AddVariable("User.Size", PlumeTypes::Half)));
    PlumeParameterColumns columns;
    CHECK(columns.Init(half).Error() == ErrorCode::CorruptData);

    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("User.Speed", PlumeTypes::Vec2)));
    REQUIRE(static_cast<bool>(layout.AddVariable("User.Count", PlumeTypes::Int)));
    REQUIRE(static_cast<bool>(columns.Init(layout)));
    REQUIRE(static_cast<bool>(columns.Resize(3)));
    CHECK(columns.RowCount() == 3);
    REQUIRE(columns.FloatColumns().Size() == 2);
    REQUIRE(columns.Int32Columns().Size() == 1);
    for (usize row = 0; row < 3; ++row) {
        columns.FloatColumns()[1][row] = static_cast<float>(row) + 0.5f;
        columns.Int32Columns()[0][row] = static_cast<int32>(row) * 7;
    }

    const PlumeVmDataSetBinding binding = columns.Binding(1);
    CHECK(binding.inputOffset == 1);
    CHECK(binding.inputRowCount == 3);
    CHECK(binding.inputFloat.Size() == 2);
    CHECK(binding.inputFloat[1][2] == 2.5f);
    CHECK(binding.inputInt32[0][1] == 7);
    CHECK(binding.outputFloat.IsEmpty());
    CHECK(binding.inputHalf.IsEmpty());
    REQUIRE(static_cast<bool>(columns.Resize(5)));
    CHECK(columns.Binding(0).inputRowCount == 5);
}

} // namespace plume_system_batch_tests_file
