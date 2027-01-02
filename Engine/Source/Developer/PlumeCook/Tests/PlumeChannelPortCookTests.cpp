#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeChannelTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <EnginePlume/ChannelReadPort.generated.h>
#include <EnginePlume/ChannelReadPort.h>
#include <EnginePlume/ChannelWritePort.generated.h>
#include <EnginePlume/ChannelWritePort.h>
#include <EnginePlume/PlumeChannelAccess.h>
#include <EnginePlume/PlumeChannelSubsystem.h>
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
    uint64 channelLow = MainLow;
};

// 채널 포트 시스템 패키지 byte다. 포트 기본 객체는 시스템 하위 객체이고 채널은 channelLow다(쿠킹이
// Hard 의존으로 적으므로 의존 열기에 빈 채널 패키지를 둔다).
Array<uint8> CookPortSystem(Allocator& allocator, const PortSystem& system) noexcept {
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
    const AssetId channel = SystemCookId(system.channelLow);
    Array<ObjectHandle> ports(scene.env.allocator);
    if (system.write) {
        const ObjectHandle port = scene.NewInner<ChannelWritePort>(scene.system, WriteObjectName);
        ChannelWritePort& value = scene.At<ChannelWritePort>(port);
        value.allocationCount = system.allocationCount;
        value.publishToGame = system.publishGame;
        value.publishToCpu = system.publishCpu;
        Need(value.channel.TryAssign(channel, StringView()).IsOk(), "write channel was not set");
        Need(ports.TryPushBack(port).IsOk(), "write port was not kept");
    }

    if (system.read) {
        const ObjectHandle port = scene.NewInner<ChannelReadPort>(scene.system, ReadObjectName);
        ChannelReadPort& value = scene.At<ChannelReadPort>(port);
        value.readCurrentFrame = system.readCurrentFrame;
        Need(value.channel.TryAssign(channel, StringView()).IsOk(), "read channel was not set");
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
    (void)scene.NewRepresentative(channel, TypeIdOf<PlumeChannel>(), channelPackage);
    opener.Add(channel, channelPackage.Handle());
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    Need(static_cast<bool>(scene.Cook(out, &opener)), "channel port system cook failed");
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

// 채널에 없는 가변 핀: 결합 때 Warning 한 번, 그 성분은 건너뛰고 Success 거짓, 쓴 다른 성분은
// 남는다(PUD593).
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
    CHECK(logs.CountContaining(LogLevel::Warning, "do not exist in data channel") == 1);
    CHECK(logs.CountContaining(LogLevel::Warning, "Missing") == 1);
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

} // namespace rocks::plume_channel_port_cook_test

#endif
