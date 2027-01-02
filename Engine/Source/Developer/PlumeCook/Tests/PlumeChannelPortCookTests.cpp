#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeChannelTestSupport.h"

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

// PU11c1a 효과 채널 포트 끝에서 끝 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.11절). 쿠킹한 시스템(입자 갱신이 User.CW Append·User.CR
// Num·Read·Consume — SystemCookChannel*)을 채널 여섯을 실은 World의 효과 컴포넌트로 돌려, 채널에
// 나간 원소와 입자가 읽은 값을 본다.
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
    shape.spawnCount = LoadArraySpawnCount;
    scene.Build(shape);
    scene.At<PlumeEmitterVersion>(scene.emitterVersion).localSpace = system.localSpace;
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
        if (system.channelLow != 0) {
            Need(value.channel.TryAssign(channel, StringView()).IsOk(), "read channel was not set");
        }

        Need(ports.TryPushBack(port).IsOk(), "read port was not kept");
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

} // namespace rocks::plume_channel_port_cook_test

#endif
