#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeChannelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <EnginePlume/ChannelReadPort.generated.h>
#include <EnginePlume/ChannelReadPort.h>
#include <EnginePlume/ChannelWritePort.generated.h>
#include <EnginePlume/ChannelWritePort.h>
#include <EnginePlume/PlumeChannelAccess.h>
#include <EnginePlume/PlumeChannelSubsystem.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

// PU11c1a·c1b 효과 채널 포트 끝에서 끝 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.11절). 쿠킹한 시스템(입자 갱신이 User.CW Append·User.CR
// Num·Read·Consume — SystemCookChannel*, 이미터 갱신이 User.CR 생성 함수·입자 생성이
// GetNDCSpawnData — SystemCookChannelSpawn)을 채널 여섯을 실은 World의 효과 컴포넌트로 돌려, 채널에
// 나간 원소, 입자가 읽은 값, 채널 원소로 생긴 입자를 본다.
namespace rocks::plume_channel_port_cook_test {

using namespace rocks::plume_channel_test;
using namespace rocks::plume_system_cook_load_test;

namespace {

// 시스템 패키지 id 아래 값이다(채널 패키지보다 크다 — 매니페스트는 id 오름차순).
constexpr uint64 PortSystemLow = 0x7c10;
constexpr StringView WriteObjectName = "UserChannelWrite";
constexpr StringView ReadObjectName = "UserChannelRead";

// 쿠킹할 채널 포트 시스템의 모양이다.
struct PortSystem {
    bool write = false;
    bool read = false;
    bool missingPin = false;
    bool publishGame = true;
    bool publishCpu = true;
    uint32 allocationCount = 64;
    bool readCurrentFrame = false;
    // 0이면 채널 참조가 빈다.
    uint64 channelLow = MainLow;
    PlumeChannelAllocationMode allocationMode = PlumeChannelAllocationMode::Static;
    bool localSpace = false;
    // 쿠킹 의존 열기에 둘 채널 대표 객체의 모양과 class다(class가 채널이 아니면 모양은 무시).
    ChannelShape channel;
    TypeId channelType = TypeIdOf<PlumeChannel>();
    // 생성 함수(SystemCookShape::channelSpawn과 그 입력)와 스크립트 생성 수다.
    SystemCookChannelSpawn spawn = SystemCookChannelSpawn::None;
    int32 spawnMode = 0;
    int32 scaleMode = 0;
    int32 spawnOperator = 0;
    int32 spawnMin = 1;
    int32 spawnMax = 1;
    bool spawnEnable = true;
    bool spawnCondition = false;
    float conditionValue = 0.0f;
    int32 scriptSpawns = LoadArraySpawnCount;
    bool overrideSpawnGroup = false;
    bool onlySpawnOnceOnSubticks = true;
    // 0보다 크면 시스템 고정 틱 간격(초)이다.
    float fixedTick = 0.0f;
    // 0보다 크면 이미터 할당이 FixedCount(그 수가 상한)다.
    int32 fixedAllocation = 0;
};

// 채널 포트 시스템 패키지 byte다. 포트 기본 객체는 시스템 하위 객체이고 채널은 channelLow다(쿠킹이
// Hard 의존으로 적고 쿠킹 검사가 읽으므로 의존 열기에 system.channel 모양의 채널 패키지를 둔다).
// warnings가 있으면 쿠킹 경고를 그 뒤에 더한다.
Array<uint8> CookPortSystem(Allocator& allocator, const PortSystem& system,
                            Array<CookDiagnostic>* warnings = nullptr) noexcept {
    EnginePlumeCookScene scene;
    Need(scene.ready, "channel port cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = PortSystemLow;
    shape.callScript = false;
    shape.userChannelWrite = system.write;
    shape.channelMissingPin = system.missingPin;
    shape.userChannelRead = system.read;
    shape.spawnCount = system.scriptSpawns;
    shape.channelSpawn = system.spawn;
    shape.channelSpawnMode = system.spawnMode;
    shape.channelScaleMode = system.scaleMode;
    shape.channelSpawnOperator = system.spawnOperator;
    shape.channelSpawnMin = system.spawnMin;
    shape.channelSpawnMax = system.spawnMax;
    shape.channelSpawnEnable = system.spawnEnable;
    shape.channelSpawnCondition = system.spawnCondition;
    shape.channelConditionValue = system.conditionValue;
    scene.Build(shape);
    scene.At<PlumeEmitterVersion>(scene.emitterVersion).localSpace = system.localSpace;
    if (system.fixedAllocation > 0) {
        PlumeEmitterVersion& emitter = scene.At<PlumeEmitterVersion>(scene.emitterVersion);
        emitter.allocation = ParticleAllocationMode::FixedCount;
        emitter.preAllocationCount = system.fixedAllocation;
    }
    const AssetId channel = system.channelLow != 0 ? SystemCookId(system.channelLow) : AssetId{};
    Array<ObjectHandle> ports(scene.env.allocator);
    if (system.write) {
        const ObjectHandle port = scene.NewInner<ChannelWritePort>(scene.system, WriteObjectName);
        ChannelWritePort& value = scene.At<ChannelWritePort>(port);
        value.allocationCount = system.allocationCount;
        value.publishToGame = system.publishGame;
        value.publishToCpu = system.publishCpu;
        value.allocationMode = system.allocationMode;
        if (system.channelLow != 0) {
            Need(value.channel.TryAssign(channel, StringView()).IsOk(),
                 "write channel was not set");
        }

        Need(ports.TryPushBack(port).IsOk(), "write port was not kept");
    }

    if (system.read) {
        const ObjectHandle port = scene.NewInner<ChannelReadPort>(scene.system, ReadObjectName);
        ChannelReadPort& value = scene.At<ChannelReadPort>(port);
        value.readCurrentFrame = system.readCurrentFrame;
        value.overrideSpawnGroupToChannelIndex = system.overrideSpawnGroup;
        value.onlySpawnOnceOnSubticks = system.onlySpawnOnceOnSubticks;
        if (system.channelLow != 0) {
            Need(value.channel.TryAssign(channel, StringView()).IsOk(), "read channel was not set");
        }

        Need(ports.TryPushBack(port).IsOk(), "read port was not kept");
    }

    if (system.fixedTick > 0.0f) {
        scene.At<PlumeSystem>(scene.system).fixedTick = system.fixedTick;
    }

    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& value) noexcept {
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, value.userParameterObjects,
                              Span<const ObjectHandle>(ports.Data(), ports.Size()))
            .IsOk();
    });
    SystemCookOpener opener;
    RootRef<Package> channelPackage;
    if (system.channelLow != 0) {
        const ObjectHandle made =
            scene.NewRepresentative(channel, system.channelType, channelPackage);
        if (system.channelType == TypeIdOf<PlumeChannel>()) {
            FillChannel(scene, made, system.channel);
        }

        opener.Add(channel, channelPackage.Handle());
    }

    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    Need(static_cast<bool>(scene.Cook(out, &opener)), "channel port system cook failed");
    if (warnings != nullptr) {
        for (const CookDiagnostic& warning : out.warnings) {
            Need(warnings->TryPushBack(warning).IsOk(), "cook warning was not kept");
        }
    }

    Array<uint8> bytes(allocator);
    Need(bytes.TryAppend(out.sink.Bytes()).IsOk(), "copy failed");
    return bytes;
}

// 입자 한 행의 채널 포트 속성이다(bool은 VM 참 −1).
struct PortRow {
    bool writeOk = false;
    int32 channelNum = 0;
    bool readOk = false;
    float readValue = 0.0f;
    Vec3 readWhere;
    int32 consumeIndex = 0;
    int32 consumeCount = 0;
};

// 채널 포트 시스템을 실은 World다.
struct PortWorld {
    explicit PortWorld(const PortSystem& system) noexcept {
        Array<uint8> bytes = CookPortSystem(rig.allocator, system);
        Need(StartChannels(rig, ChannelShape{}, &bytes, PortSystemLow),
             "channel port world did not start");
        effect = rig.Spawn(SystemCookId(PortSystemLow));
        Need(rig.Settle(), "channel port system did not load");
    }

    void Frames(uint32 count) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            Need(rig.Tick(), "world did not tick");
            Need(rig.Settle(), "loader did not settle");
        }
    }

    PlumeChannelSubsystem& Channels() noexcept {
        return plume_channel_test::Channels(rig);
    }

    Array<PortRow> Rows() noexcept {
        Array<PortRow> rows(rig.allocator);
        rig.On(effect, [&](EffectComponent& value) noexcept {
            const PlumeSystemInstance* instance = value.Instance();
            const PlumeSystemRuntimeData* data = value.SystemData().Get();
            Need(instance != nullptr && data != nullptr, "channel effect has no instance");
            const PlumeDataSetLayout& layout = data->compiled.emitters[0].particleLayout;
            const ParticleBuffer* buffer = instance->Emitter(0).Particles().CurrentData();
            Need(buffer != nullptr, "channel effect has no particles");
            auto ints = [&](StringView name) noexcept -> const int32* {
                auto found = layout.FindVariable(name);
                return found ? buffer->Int32Component(layout.Variable(found.Value()).int32Start)
                             : nullptr;
            };
            auto floats = [&](StringView name) noexcept -> int64 {
                auto found = layout.FindVariable(name);
                return found ? static_cast<int64>(layout.Variable(found.Value()).floatStart) : -1;
            };
            const int32* writeOk = ints(SystemCookWriteOkName);
            const int32* num = ints(SystemCookChannelNumName);
            const int32* readOk = ints(SystemCookReadOkName);
            const int32* consumeIndex = ints(SystemCookConsumeIndexName);
            const int32* consumeCount = ints(SystemCookConsumeCountName);
            const int64 readValue = floats(SystemCookReadValueName);
            const int64 readWhere = floats(SystemCookReadWhereName);
            for (int32 row = 0; row < instance->Emitter(0).NumParticles(); ++row) {
                PortRow value;
                value.writeOk = writeOk != nullptr && writeOk[row] != 0;
                value.channelNum = num != nullptr ? num[row] : 0;
                value.readOk = readOk != nullptr && readOk[row] != 0;
                value.consumeIndex = consumeIndex != nullptr ? consumeIndex[row] : 0;
                value.consumeCount = consumeCount != nullptr ? consumeCount[row] : 0;
                if (readValue >= 0) {
                    value.readValue = buffer->FloatComponent(static_cast<uint32>(readValue))[row];
                }

                if (readWhere >= 0) {
                    const uint32 start = static_cast<uint32>(readWhere);
                    value.readWhere = Vec3(buffer->FloatComponent(start)[row],
                                           buffer->FloatComponent(start + 1)[row],
                                           buffer->FloatComponent(start + 2)[row]);
                }

                Need(rows.TryPushBack(value).IsOk(), "row was not kept");
            }
        });
        return rows;
    }

    CookLoadRig rig;
    ObjectHandle effect;
};

int32 CountWriteOk(const Array<PortRow>& rows) noexcept {
    int32 count = 0;
    for (const PortRow& row : rows) {
        count += row.writeOk ? 1 : 0;
    }

    return count;
}

// 채널 MainLow 원소 index의 Count(int)다.
int32 CountAt(PlumeChannelSubsystem& channels, int32 index, bool previous = false) noexcept {
    auto reader = channels.BeginRead(Id(MainLow), PlumeChannelAccessContext{}, previous);
    Need(static_cast<bool>(reader), "channel was not read");
    auto value = reader.Value().GetInt("Count", index);
    Need(static_cast<bool>(value), "count was not read");
    return value.Value();
}

// 채널 포트 쿠킹 검사 종류 번호다(12.15.9절 표 — setting 값은 형식처럼 굳은 약속이라 시험이 숫자로
// 적는다).
namespace channel_port_check {

constexpr uint32 NoChannel = 1;
constexpr uint32 NotChannel = 2;
constexpr uint32 MissingVariables = 3;
constexpr uint32 PreviousFrameNotKept = 4;
constexpr uint32 DynamicAllocation = 5;
constexpr uint32 ZeroAllocation = 6;
constexpr uint32 NotPublished = 7;
constexpr uint32 EnforcedReadWrite = 8;
constexpr uint32 LocalSpacePosition = 9;
constexpr uint32 InvalidChannel = 10;

} // namespace channel_port_check

// 쿠킹 경고 가운데 포트 쿠킹 검사 종류 kind의 수다.
int32 CountCheck(const Array<CookDiagnostic>& warnings, uint32 kind) noexcept {
    int32 count = 0;
    for (const CookDiagnostic& warning : warnings) {
        count +=
            warning.code == AssetDiagnosticCode::PlumePortCookWarning && warning.setting == kind
                ? 1
                : 0;
    }

    return count;
}

// 포트 쿠킹 검사 경고의 수다.
int32 CountChecks(const Array<CookDiagnostic>& warnings) noexcept {
    int32 count = 0;
    for (const CookDiagnostic& warning : warnings) {
        count += warning.code == AssetDiagnosticCode::PlumePortCookWarning ? 1 : 0;
    }

    return count;
}

// system을 쿠킹하고 그 쿠킹 경고를 돌려준다.
Array<CookDiagnostic> CookWarnings(const PortSystem& system) noexcept {
    Array<CookDiagnostic> warnings(TestAllocator());
    (void)CookPortSystem(TestAllocator(), system, &warnings);
    return warnings;
}

PortSystem Writer() noexcept {
    PortSystem system;
    system.write = true;
    return system;
}

PortSystem Reader() noexcept {
    PortSystem system;
    system.read = true;
    return system;
}

} // namespace

// Append: 입자 갱신 행마다 원소 하나를 채널에 내고(값 Value·Count·Where) Success가 참이다. 낸
// 원소는 그 프레임 안에서 게임 코드에 보인다.
TEST(PlumeChannelPort_AppendPublishes) {
    PortSystem system;
    system.write = true;
    PortWorld world(system);
    world.Frames(3);
    const Array<PortRow> rows = world.Rows();
    REQUIRE(!rows.IsEmpty());
    const int32 written = Count(world.Channels(), MainLow);
    CHECK(written > 0);
    CHECK(written <= static_cast<int32>(rows.Size()));
    CHECK(CountWriteOk(rows) == written);
    for (int32 index = 0; index < written; ++index) {
        CHECK(ValueAt(world.Channels(), MainLow, index) ==
              static_cast<double>(SystemCookChannelValue));
        CHECK(CountAt(world.Channels(), index) == SystemCookChannelCount);
    }
}

// 자리가 모자라면(allocationCount) 넘는 행은 Success 거짓이고 원소는 잡은 수만 나간다(PUD588).
TEST(PlumeChannelPort_AppendCapacity) {
    PortSystem system;
    system.write = true;
    system.allocationCount = 1;
    PortWorld world(system);
    world.Frames(3);
    const Array<PortRow> rows = world.Rows();
    REQUIRE(rows.Size() > 1);
    CHECK(Count(world.Channels(), MainLow) == 1);
    CHECK(CountWriteOk(rows) == 1);
}

// 채널에 없는 가변 핀: 결합 때 Warning 한 번(쿠킹 검사도 한 번), 그 성분은 건너뛰고 Success 거짓,
// 쓴 다른 성분은 남는다(PUD593).
TEST(PlumeChannelPort_MissingVariable) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortSystem system;
    system.write = true;
    system.missingPin = true;
    PortWorld world(system);
    world.Frames(3);
    const Array<PortRow> rows = world.Rows();
    REQUIRE(!rows.IsEmpty());
    CHECK(CountWriteOk(rows) == 0);
    const int32 written = Count(world.Channels(), MainLow);
    CHECK(written > 0);
    CHECK(ValueAt(world.Channels(), MainLow, 0) == static_cast<double>(SystemCookChannelValue));
    // 쿠킹 검사 한 번(12.15.9절)과 실행 결합 한 번이다.
    CHECK(logs.CountContaining(LogLevel::Warning, "do not exist in data channel") == 2);
    CHECK(logs.CountContaining(LogLevel::Warning, "Missing") == 2);
}

// 가시성 셋이 모두 거짓이면 아무것도 쓰지 않는다(UE ShouldPublish — Success 거짓).
TEST(PlumeChannelPort_NotPublished) {
    PortSystem system;
    system.write = true;
    system.publishGame = false;
    system.publishCpu = false;
    PortWorld world(system);
    world.Frames(3);
    const Array<PortRow> rows = world.Rows();
    REQUIRE(!rows.IsEmpty());
    CHECK(CountWriteOk(rows) == 0);
    CHECK(Count(world.Channels(), MainLow) == 0);
}

// Game에만 낸 원소는 CPU 읽기 포트에 보이지 않는다(가시성 — 12.14.8절).
TEST(PlumeChannelPort_GameOnlyNotSeenByReader) {
    PortSystem system;
    system.write = true;
    system.read = true;
    system.publishCpu = false;
    PortWorld world(system);
    world.Frames(3);
    const Array<PortRow> rows = world.Rows();
    REQUIRE(!rows.IsEmpty());
    CHECK(Count(world.Channels(), MainLow) > 0);
    for (const PortRow& row : rows) {
        CHECK(row.channelNum == 0);
        CHECK(!row.readOk);
        CHECK(row.consumeIndex == -1);
    }
}

// 읽기: 기본은 이전 프레임이다. 게임 코드가 프레임 사이에 쓴 원소 하나(Value 4)를 다음 프레임에
// 채널이 받고, 그 다음 프레임에 읽기 포트가 읽는다. Consume은 행 차례로 번호를 가져가고 끝을
// 지나면 −1이다. 없는 Count(게임 코드가 쓰지 않음)는 0이다.
TEST(PlumeChannelPort_ReadPreviousFrame) {
    PortSystem system;
    system.read = true;
    PortWorld world(system);
    world.Frames(2);
    REQUIRE(WriteValue(world.Channels(), MainLow, 4.0, PlumeChannelVisibility::Cpu));
    world.Frames(1);
    // 이번 프레임에 받았으므로 입자는 아직 못 본다(이전 프레임 읽기).
    for (const PortRow& row : world.Rows()) {
        CHECK(row.channelNum == 0);
        CHECK(!row.readOk);
    }

    world.Frames(1);
    const Array<PortRow> rows = world.Rows();
    REQUIRE(rows.Size() > 1);
    int32 consumed = 0;
    for (const PortRow& row : rows) {
        CHECK(row.channelNum == 1);
        CHECK(row.readOk);
        CHECK(row.readValue == 4.0f);
        CHECK(row.readWhere == Vec3(0.0f, 0.0f, 0.0f));
        if (row.consumeIndex == 0) {
            ++consumed;
            CHECK(row.consumeCount == 0);
        } else {
            CHECK(row.consumeIndex == -1);
        }
    }

    CHECK(consumed == 1);
}

// 같은 시스템의 쓰기 포트가 낸 원소를 다음 프레임 읽기 포트가 읽는다(Cpu 가시성).
TEST(PlumeChannelPort_WriteThenRead) {
    PortSystem system;
    system.write = true;
    system.read = true;
    PortWorld world(system);
    world.Frames(3);
    const int32 last = Count(world.Channels(), MainLow);
    REQUIRE(last > 0);
    world.Frames(1);
    const Array<PortRow> rows = world.Rows();
    REQUIRE(!rows.IsEmpty());
    for (const PortRow& row : rows) {
        CHECK(row.channelNum == last);
        CHECK(row.readOk);
        CHECK(row.readValue == SystemCookChannelValue);
    }
}

// 쿠킹 검사(12.15.9절 — PUD600): 맞는 쓰기·읽기 포트는 경고가 없다.
TEST(PlumeChannelPortCook_CleanPorts) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortSystem system;
    system.write = true;
    system.read = true;
    CHECK(CountChecks(CookWarnings(system)) == 0);
    CHECK(logs.CountContaining(LogLevel::Warning, "Plume port") == 0);
}

// 채널 참조가 빔(종류 1): 쓰기·읽기 둘 다 하나씩.
TEST(PlumeChannelPortCook_NoChannel) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortSystem system;
    system.write = true;
    system.read = true;
    system.channelLow = 0;
    const Array<CookDiagnostic> warnings = CookWarnings(system);
    CHECK(CountCheck(warnings, channel_port_check::NoChannel) == 2);
    CHECK(CountChecks(warnings) == 2);
    CHECK(logs.CountContaining(LogLevel::Warning, "has no data channel") == 2);
    CHECK(logs.CountContaining(LogLevel::Warning, SystemCookChannelWriteUserName) == 1);
}

// 채널 자산이 아님(종류 2 — UE 문구).
TEST(PlumeChannelPortCook_NotChannel) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortSystem system = Writer();
    system.channelType = TypeIdOf<PlumeParameterCollection>();
    const Array<CookDiagnostic> warnings = CookWarnings(system);
    CHECK(CountCheck(warnings, channel_port_check::NotChannel) == 1);
    CHECK(CountChecks(warnings) == 1);
    CHECK(logs.CountContaining(LogLevel::Warning, "does not exist") == 1);
}

// 채널 변수가 잘못됨(종류 10 — layout 만들기의 Error도 남는다).
TEST(PlumeChannelPortCook_InvalidChannel) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortSystem system = Writer();
    system.channel.variables = Span<const ChannelVar>(BadVars);
    const Array<CookDiagnostic> warnings = CookWarnings(system);
    CHECK(CountCheck(warnings, channel_port_check::InvalidChannel) == 1);
    CHECK(CountChecks(warnings) == 1);
    CHECK(logs.CountContaining(LogLevel::Warning, "whose variables are invalid") == 1);
}

// 없는 변수(종류 3): 이름 목록에 Missing만.
TEST(PlumeChannelPortCook_MissingVariables) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortSystem system = Writer();
    system.missingPin = true;
    const Array<CookDiagnostic> warnings = CookWarnings(system);
    CHECK(CountCheck(warnings, channel_port_check::MissingVariables) == 1);
    CHECK(CountChecks(warnings) == 1);
    CHECK(logs.CountContaining(LogLevel::Warning, "do not exist in data channel") == 1);
    CHECK(logs.CountContaining(LogLevel::Warning, ": Missing") == 1);
}

// 타입이 다른 변수(종류 3): 채널의 Where가 float이면 position 핀 Where가 맞지 않는다. 읽기 포트는
// 출력 핀을 본다.
TEST(PlumeChannelPortCook_TypeMismatch) {
    constexpr ChannelVar FloatWhere[] = {{"Value", "float"}, {"Where", "float"}, {"Count", "int"}};
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortSystem system;
    system.write = true;
    system.read = true;
    system.channel.variables = Span<const ChannelVar>(FloatWhere);
    const Array<CookDiagnostic> warnings = CookWarnings(system);
    CHECK(CountCheck(warnings, channel_port_check::MissingVariables) == 2);
    CHECK(logs.CountContaining(LogLevel::Warning, ": Where") == 2);
}

// 이전 프레임을 두지 않는 채널의 이전 프레임 읽기(종류 4 — PUD589). 지금 프레임 읽기는 괜찮다.
TEST(PlumeChannelPortCook_PreviousFrameNotKept) {
    PortSystem system = Reader();
    system.channel.keepPrevious = false;
    CHECK(CountCheck(CookWarnings(system), channel_port_check::PreviousFrameNotKept) == 1);
    system.readCurrentFrame = true;
    CHECK(CountChecks(CookWarnings(system)) == 0);
}

// Dynamic 할당(종류 5), Static 0칸(종류 6), 가시성 없음(종류 7).
TEST(PlumeChannelPortCook_WriteSettings) {
    PortSystem dynamic = Writer();
    dynamic.allocationMode = PlumeChannelAllocationMode::Dynamic;
    Array<CookDiagnostic> warnings = CookWarnings(dynamic);
    CHECK(CountCheck(warnings, channel_port_check::DynamicAllocation) == 1);
    CHECK(CountChecks(warnings) == 1);

    PortSystem zero = Writer();
    zero.allocationCount = 0;
    warnings = CookWarnings(zero);
    CHECK(CountCheck(warnings, channel_port_check::ZeroAllocation) == 1);
    CHECK(CountChecks(warnings) == 1);

    PortSystem hidden = Writer();
    hidden.publishGame = false;
    hidden.publishCpu = false;
    warnings = CookWarnings(hidden);
    CHECK(CountCheck(warnings, channel_port_check::NotPublished) == 1);
    CHECK(CountChecks(warnings) == 1);
}

// 같은 강제 채널의 읽기·쓰기(종류 8 — 읽기 포트 쪽 한 번). 강제가 아니면 없다.
TEST(PlumeChannelPortCook_EnforcedReadWrite) {
    PortSystem system;
    system.write = true;
    system.read = true;
    system.channel.enforce = true;
    Array<CookDiagnostic> warnings = CookWarnings(system);
    CHECK(CountCheck(warnings, channel_port_check::EnforcedReadWrite) == 1);
    CHECK(CountChecks(warnings) == 1);
    system.write = false;
    CHECK(CountChecks(CookWarnings(system)) == 0);
}

// 로컬 공간 이미터의 position 핀(종류 9 — PUD594, 값은 바꾸지 않는다).
TEST(PlumeChannelPortCook_LocalSpacePosition) {
    PortSystem system;
    system.write = true;
    system.read = true;
    system.localSpace = true;
    const Array<CookDiagnostic> warnings = CookWarnings(system);
    CHECK(CountCheck(warnings, channel_port_check::LocalSpacePosition) == 2);
    CHECK(CountChecks(warnings) == 2);
}

namespace {

// 채널 원소 하나의 게임 쓰기 값이다.
struct SpawnElement {
    double value = 0.0;
    int32 count = 0;
};

// 게임 코드가 elements를 Cpu 가시성으로 MainLow에 쓴다.
bool WriteElements(PlumeChannelSubsystem& channels,
                   std::initializer_list<SpawnElement> elements) noexcept {
    auto writer =
        channels.BeginWrite(Id(MainLow), PlumeChannelAccessContext{},
                            static_cast<int32>(elements.size()), PlumeChannelVisibility::Cpu);
    if (!writer) {
        return false;
    }

    int32 index = 0;
    for (const SpawnElement& element : elements) {
        if (!writer.Value().SetFloat("Value", index, element.value).IsOk() ||
            !writer.Value().SetInt("Count", index, element.count).IsOk()) {
            return false;
        }

        ++index;
    }

    return true;
}

// 입자 한 행의 GetNDCSpawnData 값이다.
struct SpawnRow {
    int32 element = 0;
    int32 spawnIndex = 0;
    int32 spawnCount = 0;

    bool operator==(const SpawnRow& other) const noexcept {
        return element == other.element && spawnIndex == other.spawnIndex &&
               spawnCount == other.spawnCount;
    }
};

// 첫 이미터 입자의 NDC 속성이다(입자 차례 — 생성 차례).
Array<SpawnRow> SpawnRows(PortWorld& world) noexcept {
    Array<SpawnRow> rows(world.rig.allocator);
    world.rig.On(world.effect, [&](EffectComponent& value) noexcept {
        const PlumeSystemInstance* instance = value.Instance();
        const PlumeSystemRuntimeData* data = value.SystemData().Get();
        Need(instance != nullptr && data != nullptr, "channel spawn effect has no instance");
        const int32 particles = instance->Emitter(0).NumParticles();
        if (particles == 0) {
            return;
        }

        const PlumeDataSetLayout& layout = data->compiled.emitters[0].particleLayout;
        const ParticleBuffer* buffer = instance->Emitter(0).Particles().CurrentData();
        Need(buffer != nullptr, "channel spawn effect has no particles");
        auto ints = [&](StringView name) noexcept -> const int32* {
            auto found = layout.FindVariable(name);
            Need(static_cast<bool>(found), "channel spawn attribute is missing");
            return buffer->Int32Component(layout.Variable(found.Value()).int32Start);
        };
        const int32* index = ints(SystemCookNdcIndexName);
        const int32* spawnIndex = ints(SystemCookNdcSpawnIndexName);
        const int32* spawnCount = ints(SystemCookNdcSpawnCountName);
        for (int32 row = 0; row < particles; ++row) {
            Need(rows.TryPushBack(SpawnRow{index[row], spawnIndex[row], spawnCount[row]}).IsOk(),
                 "spawn row was not kept");
        }
    });
    return rows;
}

// 채널 생성 시스템이다(스크립트 생성 없음, 읽기 포트, 생성 함수 spawn).
PortSystem Spawner(SystemCookChannelSpawn spawn) noexcept {
    PortSystem system;
    system.read = true;
    system.spawn = spawn;
    system.scriptSpawns = 0;
    return system;
}

// system을 돌려 두 프레임 뒤 elements를 쓰고, 그 원소를 읽는 프레임(이전 프레임 읽기 — 다음다음
// 프레임)까지 돌린 뒤 입자 NDC 속성을 돌려준다.
Array<SpawnRow> SpawnFrom(const PortSystem& system,
                          std::initializer_list<SpawnElement> elements) noexcept {
    PortWorld world(system);
    world.Frames(2);
    Need(SpawnRows(world).IsEmpty(), "channel spawner spawned without data");
    Need(WriteElements(world.Channels(), elements), "channel elements were not written");
    world.Frames(2);
    Array<SpawnRow> rows = SpawnRows(world);
    // 원소는 한 프레임만 있으므로 그 뒤에는 더 생기지 않는다.
    world.Frames(2);
    Need(SpawnRows(world).Size() == rows.Size(), "channel spawner spawned again");
    return rows;
}

bool SameRows(const Array<SpawnRow>& rows, std::initializer_list<SpawnRow> expected) noexcept {
    if (rows.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const SpawnRow& row : expected) {
        if (!(rows[index++] == row)) {
            return false;
        }
    }

    return true;
}

// 조건 생성 수다(채널 Value 2.5·1.0·2.5, 원소마다 3개).
usize ConditionalCount(int32 op, float conditionValue, int32 mode = 0) noexcept {
    PortSystem system = Spawner(SystemCookChannelSpawn::Conditional);
    system.spawnCondition = true;
    system.conditionValue = conditionValue;
    system.spawnOperator = op;
    system.spawnMode = mode;
    system.spawnMin = 3;
    system.spawnMax = 3;
    return SpawnFrom(system, {{2.5, 0}, {1.0, 0}, {2.5, 0}}).Size();
}

} // namespace

// SpawnDirect: 원소 Count(2·0·5)만큼 만들고, 합친 실행의 GetNDCSpawnData는 UE 2의 거듭제곱 칸 표
// 차례다(4칸: 원소 2의 0–3, 2칸: 원소 0의 0–1, 1칸: 원소 2의 4 — 12.15.7절).
TEST(PlumeChannelSpawn_DirectCombinedTable) {
    const Array<SpawnRow> rows =
        SpawnFrom(Spawner(SystemCookChannelSpawn::Direct), {{1.0, 2}, {1.0, 0}, {1.0, 5}});
    CHECK(SameRows(rows,
                   {{2, 0, 5}, {2, 1, 5}, {2, 2, 5}, {2, 3, 5}, {0, 0, 2}, {0, 1, 2}, {2, 4, 5}}));
}

// overrideSpawnGroupToChannelIndex: 원소마다 실행 하나(원소 차례)이고 GetNDCSpawnData는 그 실행의
// 원소로 답한다(PUD596).
TEST(PlumeChannelSpawn_DirectPerElement) {
    PortSystem system = Spawner(SystemCookChannelSpawn::Direct);
    system.overrideSpawnGroup = true;
    const Array<SpawnRow> rows = SpawnFrom(system, {{1.0, 2}, {1.0, 0}, {1.0, 5}});
    CHECK(SameRows(rows,
                   {{0, 0, 2}, {0, 1, 2}, {2, 0, 5}, {2, 1, 5}, {2, 2, 5}, {2, 3, 5}, {2, 4, 5}}));
}

// SpawnConditional: 조건 Value와 채널 Value를 연산자로 맞춘 원소마다 Min–Max개다. 합친 표 차례는
// (2칸: 원소 0·2, 1칸: 원소 0·2)다.
TEST(PlumeChannelSpawn_ConditionalEquals) {
    PortSystem system = Spawner(SystemCookChannelSpawn::Conditional);
    system.spawnCondition = true;
    system.conditionValue = 2.5f;
    system.spawnMin = 3;
    system.spawnMax = 3;
    const Array<SpawnRow> rows = SpawnFrom(system, {{2.5, 0}, {1.0, 0}, {2.5, 0}});
    CHECK(SameRows(rows, {{0, 0, 3}, {0, 1, 3}, {2, 0, 3}, {2, 1, 3}, {0, 2, 3}, {2, 2, 3}}));
}

// 연산자 여섯([2.5] op [채널 2.5·1.0·2.5]): 같음 둘, 다름 하나, 작음 없음, 작거나 같음 둘, 큼 하나,
// 크거나 같음 셋이다(원소마다 3개).
TEST(PlumeChannelSpawn_ConditionalOperators) {
    CHECK(ConditionalCount(0, 2.5f) == 6);
    CHECK(ConditionalCount(1, 2.5f) == 3);
    CHECK(ConditionalCount(2, 2.5f) == 0);
    CHECK(ConditionalCount(3, 2.5f) == 6);
    CHECK(ConditionalCount(4, 2.5f) == 3);
    CHECK(ConditionalCount(5, 2.5f) == 9);
    // 모르는 연산자는 맞지 않음이다.
    CHECK(ConditionalCount(6, 2.5f) == 0);
}

// 모드: Accumulate는 한 번 부르면 Override와 같고, None·모르는 값은 아무것도 하지 않는다.
TEST(PlumeChannelSpawn_ConditionalModes) {
    CHECK(ConditionalCount(0, 2.5f, 1) == 6);
    CHECK(ConditionalCount(0, 2.5f, 2) == 0);
    CHECK(ConditionalCount(0, 2.5f, 3) == 0);
}

// 조건 핀이 없으면 모든 원소다. Enable 거짓이면 아무것도 하지 않는다.
TEST(PlumeChannelSpawn_ConditionalNoConditionAndDisabled) {
    PortSystem system = Spawner(SystemCookChannelSpawn::Conditional);
    system.spawnMin = 2;
    system.spawnMax = 2;
    CHECK(SpawnFrom(system, {{2.5, 0}, {1.0, 0}, {2.5, 0}}).Size() == 6);
    system.spawnEnable = false;
    CHECK(SpawnFrom(system, {{2.5, 0}, {1.0, 0}, {2.5, 0}}).IsEmpty());
}

// Min·Max 난수: 원소마다 [1, 4]이고 같은 입력이면 같은 결과다.
TEST(PlumeChannelSpawn_ConditionalRandomRange) {
    PortSystem system = Spawner(SystemCookChannelSpawn::Conditional);
    system.spawnMin = 1;
    system.spawnMax = 4;
    const Array<SpawnRow> first = SpawnFrom(system, {{0.0, 0}, {0.0, 0}, {0.0, 0}, {0.0, 0}});
    const Array<SpawnRow> second = SpawnFrom(system, {{0.0, 0}, {0.0, 0}, {0.0, 0}, {0.0, 0}});
    REQUIRE(first.Size() == second.Size());
    CHECK(first.Size() >= 4);
    CHECK(first.Size() <= 16);
    for (usize index = 0; index < first.Size(); ++index) {
        CHECK(first[index] == second[index]);
        CHECK(first[index].spawnCount >= 1);
        CHECK(first[index].spawnCount <= 4);
    }
}

// ScaleSpawnCount(Scale — 곱하기)를 SpawnDirect보다 먼저 불러도 처음 배율 1에 곱한다(PUD590 — UE는
// 0에 곱해 생성이 없다). Count 2·4 × Value 1.5·0.5 = 3·2다.
TEST(PlumeChannelSpawn_ScaleBeforeDirect) {
    PortSystem system = Spawner(SystemCookChannelSpawn::ScaleThenDirect);
    system.scaleMode = 1;
    const Array<SpawnRow> rows = SpawnFrom(system, {{1.5, 2}, {0.5, 4}});
    CHECK(SameRows(rows, {{0, 0, 3}, {0, 1, 3}, {1, 0, 2}, {1, 1, 2}, {0, 2, 3}}));
}

// SpawnDirect가 받지 않는 specifier 타입(float)은 아무것도 하지 않고 Warning 한 번이다(PUD591).
TEST(PlumeChannelSpawn_DirectBadVariable) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const Array<SpawnRow> rows =
        SpawnFrom(Spawner(SystemCookChannelSpawn::DirectBadVar), {{1.0, 2}, {1.0, 5}});
    CHECK(rows.IsEmpty());
    CHECK(logs.CountContaining(LogLevel::Warning, "is not a supported variable") == 1);
}

// 고정 틱(60Hz 프레임에 240Hz — 한 프레임 네 번쯤, 누적 float 반올림으로 셋·다섯일 수 있다):
// onlySpawnOnceOnSubticks(기본 참)면 마지막 번에만 만들어 고정 틱이 없을 때와 같고, 거짓이면 번마다
// 같은 원소로 만든다(12.15.8절).
TEST(PlumeChannelSpawn_FixedTickSubsteps) {
    PortSystem system = Spawner(SystemCookChannelSpawn::Direct);
    system.fixedTick = 1.0f / 240.0f;
    const Array<SpawnRow> once = SpawnFrom(system, {{1.0, 2}, {1.0, 0}, {1.0, 5}});
    CHECK(SameRows(once,
                   {{2, 0, 5}, {2, 1, 5}, {2, 2, 5}, {2, 3, 5}, {0, 0, 2}, {0, 1, 2}, {2, 4, 5}}));
    system.onlySpawnOnceOnSubticks = false;
    const Array<SpawnRow> every = SpawnFrom(system, {{1.0, 2}, {1.0, 0}, {1.0, 5}});
    REQUIRE(every.Size() % once.Size() == 0);
    CHECK(every.Size() / once.Size() >= 3);
    CHECK(every.Size() / once.Size() <= 5);
    for (usize index = 0; index < every.Size(); ++index) {
        CHECK(every[index] == once[index % once.Size()]);
    }
}

// 이미터 자리(FixedCount 4)가 합친 생성 7개보다 적으면 원소 차례로 앞 원소부터 채워 자르고(원소 0의
// 2개, 원소 2의 2개), 표와 NDC Spawn Count는 자른 실제 수로 답한다(12.15.7절).
TEST(PlumeChannelSpawn_DirectTruncatedByAllocation) {
    PortSystem system = Spawner(SystemCookChannelSpawn::Direct);
    system.fixedAllocation = 4;
    const Array<SpawnRow> rows = SpawnFrom(system, {{1.0, 2}, {1.0, 0}, {1.0, 5}});
    CHECK(SameRows(rows, {{0, 0, 2}, {0, 1, 2}, {2, 0, 2}, {2, 1, 2}}));
}

// 스크립트 생성 실행의 GetNDCSpawnData는 −1 셋이다.
TEST(PlumeChannelSpawn_ScriptSpawnHasNoChannelData) {
    PortSystem system = Spawner(SystemCookChannelSpawn::Direct);
    system.scriptSpawns = LoadArraySpawnCount;
    PortWorld world(system);
    world.Frames(3);
    const Array<SpawnRow> rows = SpawnRows(world);
    REQUIRE(!rows.IsEmpty());
    for (const SpawnRow& row : rows) {
        CHECK(row == (SpawnRow{-1, -1, -1}));
    }
}

} // namespace rocks::plume_channel_port_cook_test

#endif
