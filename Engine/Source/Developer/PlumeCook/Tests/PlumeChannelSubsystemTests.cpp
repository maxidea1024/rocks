#include <Base/Compiler.h>

#include "PlumeChannelTestSupport.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeChannelPortTarget.h>
#include <Platform/Memory.h>
#include <Plume/PlumeChannelStore.h>
#include <Plume/PlumeTypeRegistry.h>
#include <EnginePlume/PlumeChannelAccess.h>
#include <EnginePlume/PlumeChannelAccessContext.h>
#include <EnginePlume/EnginePlumeSettings.h>
#include <EnginePlume/PlumeChannelSubsystem.h>
#include <Plume/PlumeChannel.generated.h>
#include <Plume/PlumeChannel.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <World/Subsystem.h>

// PU11b1 효과 채널 subsystem 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.12절 EnginePlume): 쿠킹한 채널 자산을 시험 관리자로 싣고,
// 단계마다 tick하는 탐침 Subsystem이 쓰고 읽어 소비 시점·오류·가시성·늦은 쓰기·구독·자산 바뀜·전용
// 서버를 본다.
namespace rocks::plume_channel_subsystem_test {

using namespace rocks::plume_channel_test;
using namespace rocks::plume_system_cook_load_test;

namespace {

uint32 PhaseIndex(TickPhase phase) noexcept {
    return static_cast<uint32>(phase);
}

// 소비 시점 기록이다: write 단계의 탐침이 Value 1을 쓰고, 단계마다 쓰기 전후의 원소 수를 남긴다.
struct Timeline {
    Optional<TickPhase> write;
    int32 before[TickPhaseCount] = {-2, -2, -2, -2, -2};
    int32 after[TickPhaseCount] = {-2, -2, -2, -2, -2};
    int32 previous[TickPhaseCount] = {-2, -2, -2, -2, -2};

    static void Act(void* user, World& world, TickPhase phase) noexcept {
        Timeline& line = *static_cast<Timeline*>(user);
        PlumeChannelSubsystem& channels = Channels(world);
        const uint32 index = PhaseIndex(phase);
        line.before[index] = Count(channels, MainLow);
        line.previous[index] = Count(channels, MainLow, true);
        if (line.write.HasValue() && line.write.Value() == phase) {
            CHECK(WriteValue(channels, MainLow, 1.0));
        }

        line.after[index] = Count(channels, MainLow);
    }

    void Attach() noexcept {
        ChannelProbe::act = &Act;
        ChannelProbe::user = this;
    }
};

} // namespace

// 소비 시점: 단계 시작마다 소비하므로 PrePhysics 쓰기는 같은 단계에서 보이지 않고 PostPhysics부터
// 보인다. 다음 프레임에는 현재가 비고 이전 프레임에 남는다. 처리기는 처음 찾을 때 생긴다.
TEST(PlumeChannelSubsystem_PrePhysicsWriteSeenAfterPhysics) {
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    CHECK(Channels(rig).GetStats().handlers == 0);
    Timeline line;
    line.write = TickPhase::PrePhysics;
    line.Attach();
    REQUIRE(rig.Tick());
    CHECK(line.before[PhaseIndex(TickPhase::PrePhysics)] == 0);
    CHECK(line.after[PhaseIndex(TickPhase::PrePhysics)] == 0);
    CHECK(line.before[PhaseIndex(TickPhase::PostPhysics)] == 1);
    CHECK(line.before[PhaseIndex(TickPhase::LateUpdate)] == 1);
    CHECK(line.before[PhaseIndex(TickPhase::PreRender)] == 1);
    CHECK(Count(Channels(rig), MainLow) == 1);
    CHECK(ValueAt(Channels(rig), MainLow, 0) == 1.0);
    CHECK(Channels(rig).GetStats().handlers == 1);

    line.write.Reset();
    REQUIRE(rig.Tick());
    CHECK(line.before[PhaseIndex(TickPhase::PrePhysics)] == 0);
    CHECK(line.previous[PhaseIndex(TickPhase::PrePhysics)] == 1);
    CHECK(Count(Channels(rig), MainLow) == 0);
    CHECK(Count(Channels(rig), MainLow, true) == 0);
}

// LateUpdate 쓰기는 PreRender에서, PreRender 쓰기는 마지막 소비 뒤(프레임 밖)에 보이고 다음
// 프레임에는 이전 프레임이다.
TEST(PlumeChannelSubsystem_LateWritesSeenLaterInFrame) {
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    Timeline line;
    line.write = TickPhase::LateUpdate;
    line.Attach();
    REQUIRE(rig.Tick());
    CHECK(line.before[PhaseIndex(TickPhase::LateUpdate)] == 0);
    CHECK(line.before[PhaseIndex(TickPhase::PreRender)] == 1);

    line.write = TickPhase::PreRender;
    REQUIRE(rig.Tick());
    CHECK(line.before[PhaseIndex(TickPhase::PreRender)] == 0);
    CHECK(line.after[PhaseIndex(TickPhase::PreRender)] == 0);
    CHECK(Count(Channels(rig), MainLow) == 1);

    line.write.Reset();
    REQUIRE(rig.Tick());
    CHECK(line.before[PhaseIndex(TickPhase::PrePhysics)] == 0);
    CHECK(line.previous[PhaseIndex(TickPhase::PrePhysics)] == 1);
}

// 프레임 사이 쓰기(게임 코드가 tick 밖에서)는 다음 프레임 PrePhysics 첫 tick에서 보인다.
TEST(PlumeChannelSubsystem_BetweenFramesWriteSeenInPrePhysics) {
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    REQUIRE(rig.Tick());
    Timeline line;
    line.Attach();
    REQUIRE(WriteValue(Channels(rig), MainLow, 3.0));
    CHECK(Count(Channels(rig), MainLow) == 0);
    REQUIRE(rig.Tick());
    CHECK(line.before[PhaseIndex(TickPhase::PrePhysics)] == 1);
    CHECK(ValueAt(Channels(rig), MainLow, 0) == 3.0);
}

// pause: 단계 시작 소비는 하지 않고(탐침은 pause 중에도 돈다) 마지막 소비와 프레임 열기는 한다.
TEST(PlumeChannelSubsystem_PausedFrameConsumesAtEnd) {
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    REQUIRE(WriteValue(Channels(rig), MainLow, 1.0));
    REQUIRE(rig.Tick());
    CHECK(Count(Channels(rig), MainLow) == 1);

    rig.world->SetPaused(true);
    Timeline line;
    line.Attach();
    REQUIRE(WriteValue(Channels(rig), MainLow, 2.0));
    REQUIRE(rig.Tick());
    // 탐침은 pause 중 돌지 않는다(tickWhenPaused 거짓). 마지막 소비가 쓰기를 받았고 프레임 열기가
    // 앞 프레임을 이전으로 옮겼다.
    CHECK(line.before[PhaseIndex(TickPhase::PrePhysics)] == -2);
    CHECK(Count(Channels(rig), MainLow) == 1);
    CHECK(ValueAt(Channels(rig), MainLow, 0) == 2.0);
    CHECK(ValueAt(Channels(rig), MainLow, 0, true) == 1.0);
    rig.world->SetPaused(false);
}

// keepPreviousFrameData 거짓: 이전 읽기는 Unsupported이고 Warning은 채널마다 한 번이다.
TEST(PlumeChannelSubsystem_NoPreviousFrame) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    REQUIRE(WriteValue(Channels(rig), NoKeepLow, 1.0));
    REQUIRE(rig.Tick());
    CHECK(Count(Channels(rig), NoKeepLow) == 1);
    auto previous = Channels(rig).BeginRead(Id(NoKeepLow), PlumeChannelAccessContext{}, true);
    REQUIRE(!previous);
    CHECK(previous.Error() == ErrorCode::Unsupported);
    CHECK(Count(Channels(rig), NoKeepLow, true) == -1);
    CHECK(logs.CountContaining(LogLevel::Warning, "does not keep the previous frame") == 1);
    REQUIRE(rig.Tick());
    CHECK(Count(Channels(rig), NoKeepLow) == 0);
}

// 쓰기 오류: 인자, 싣지 않은 자산(Warning 한 번), layout 실패 채널, Islands 처리기(Error 한 번),
// index 범위 밖, 없는 이름·타입 다름(이름마다 Warning 한 번), 소비 뒤 낡은 writer, Find한 slot
// 쓰기.
TEST(PlumeChannelSubsystem_WriteErrors) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    PlumeChannelSubsystem& channels = Channels(rig);
    const PlumeChannelAccessContext context;
    CHECK(channels.BeginWrite(Id(MainLow), context, 0, Game).Error() == ErrorCode::InvalidArgument);
    CHECK(channels.BeginWrite(Id(MainLow), context, -1, Game).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(channels.BeginWrite(Id(MainLow), context, 1, PlumeChannelVisibility::None).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(channels.BeginWrite(Id(MainLow), context, 1, static_cast<PlumeChannelVisibility>(0x80))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(channels.BeginWrite(AssetId{}, context, 1, Game).Error() == ErrorCode::InvalidArgument);

    CHECK(channels.BeginWrite(Id(UnheldLow), context, 1, Game).Error() == ErrorCode::NotReady);
    CHECK(channels.BeginWrite(Id(UnheldLow), context, 1, Game).Error() == ErrorCode::NotReady);
    CHECK(logs.CountContaining(LogLevel::Warning, "is not loaded in the World") == 1);

    const auto bad = channels.BeginWrite(Id(BadLow), context, 1, Game);
    REQUIRE(!bad);
    CHECK(bad.Error() == ErrorCode::CorruptData);
    CHECK(channels.BeginRead(Id(BadLow), context, false).Error() == ErrorCode::CorruptData);

    CHECK(channels.BeginWrite(Id(IslandsLow), context, 1, Game).Error() == ErrorCode::Unsupported);
    CHECK(channels.BeginWrite(Id(IslandsLow), context, 1, Game).Error() == ErrorCode::Unsupported);
    CHECK(logs.CountContaining(LogLevel::Error, "Islands") == 1);

    auto writer = channels.BeginWrite(Id(MainLow), context, 2, Game);
    REQUIRE(writer);
    CHECK(writer.Value().Num() == 2);
    CHECK(writer.Value().SetFloat("Value", 2, 1.0).Error() == ErrorCode::InvalidArgument);
    CHECK(writer.Value().SetFloat("Value", -1, 1.0).Error() == ErrorCode::InvalidArgument);
    CHECK(writer.Value().SetFloat("Missing", 0, 1.0).Error() == ErrorCode::NotFound);
    CHECK(writer.Value().SetFloat("Missing", 1, 1.0).Error() == ErrorCode::NotFound);
    CHECK(logs.CountContaining(LogLevel::Warning, "the channel has no variable") == 1);
    CHECK(writer.Value().SetVec3("Value", 0, Vec3d(1.0, 2.0, 3.0)).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(writer.Value().SetInt("Value", 0, 4).Error() == ErrorCode::TypeMismatch);
    CHECK(logs.CountContaining(LogLevel::Warning, "is not a {Kind} variable") == 1);

    auto slot = writer.Value().Find("Where", PlumeChannelValueKind::Position);
    REQUIRE(slot);
    const Vec3d far(1.0e9 + 0.25, -2.0e9 + 0.5, 3.0);
    CHECK(writer.Value().SetPosition(slot.Value(), 1, far).IsOk());
    CHECK(writer.Value().Find("Where", PlumeChannelValueKind::Float).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(writer.Value().SetInt("Count", 1, 7).IsOk());
    CHECK(writer.Value().SetFloat("Value", 1, 5.5).IsOk());
    REQUIRE(rig.Tick());
    CHECK(writer.Value().SetFloat("Value", 0, 1.0).Error() == ErrorCode::StaleHandle);

    auto reader = channels.BeginRead(Id(MainLow), context, false);
    REQUIRE(reader);
    REQUIRE(reader.Value().Num() == 2);
    CHECK(reader.Value().GetFloat("Value", 0).Value() == 0.0);
    CHECK(reader.Value().GetFloat("Value", 1).Value() == 5.5);
    CHECK(reader.Value().GetInt("Count", 1).Value() == 7);
    CHECK(reader.Value().GetPosition("Where", 1).Value() == far);
    CHECK(reader.Value().GetFloat("Value", 2).Error() == ErrorCode::InvalidArgument);
    CHECK(PlumeChannelWriter().SetFloat("Value", 0, 1.0).Error() == ErrorCode::WrongContext);
    CHECK(PlumeChannelReader().Num() == 0);
}

// 가시성: Game만이면 reader에 보이고, Cpu·Gpu만이면 reader Num 0이다.
TEST(PlumeChannelSubsystem_Visibility) {
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    REQUIRE(WriteValue(Channels(rig), MainLow, 1.0, PlumeChannelVisibility::Cpu));
    REQUIRE(WriteValue(Channels(rig), MainLow, 2.0, PlumeChannelVisibility::Gpu));
    REQUIRE(rig.Tick());
    CHECK(Count(Channels(rig), MainLow) == 0);
    REQUIRE(WriteValue(Channels(rig), MainLow, 3.0, PlumeChannelVisibility::All));
    REQUIRE(WriteValue(Channels(rig), MainLow, 4.0, Game));
    REQUIRE(rig.Tick());
    REQUIRE(Count(Channels(rig), MainLow) == 2);
    CHECK(ValueAt(Channels(rig), MainLow, 0) == 3.0);
    CHECK(ValueAt(Channels(rig), MainLow, 1) == 4.0);
}

namespace {

// 늦은 쓰기 탐침: write 단계에서 EnforceLow에 하나씩 쓴다.
struct LateWriter {
    TickPhase write = TickPhase::LateUpdate;

    static void Act(void* user, World& world, TickPhase phase) noexcept {
        const LateWriter& late = *static_cast<LateWriter*>(user);
        if (phase == late.write) {
            CHECK(WriteValue(Channels(world), EnforceLow, 1.0));
        }
    }
};

// EnginePlume CVar를 콘솔 줄로 바꾸는 설정 문맥이다(EnginePlume 시험의 DebugDrawVariables와 같은
// 틀).
struct ChannelVariables {
    ChannelVariables() noexcept : fixture(rocks::test::config::DevelopmentRules()) {
        Need(RegisterEnginePlumeSettings(fixture.Context()).IsOk() &&
                 fixture.Context().Sync().IsOk() && fixture.Context().CompleteStartup().IsOk(),
             "Plume channel test settings could not be made");
    }

    bool Run(StringView line) noexcept {
        const auto queued = fixture.Context().ExecuteConsoleLine(line, nullptr);
        return queued && queued.Value() == config::ConsoleLineResult::Queued &&
               fixture.Context().Sync().IsOk();
    }

    rocks::test::config::ConfigFixture fixture;
};

} // namespace

// CVar plume.channels.warn_on_late_writes를 끄면 늦은 쓰기를 보지 않는다(Warning도 개수도 없다 — UE
// WarnOnLateWrites와 같다). 자료는 그대로 받고, 다시 켜면 그 뒤 늦은 쓰기를 센다(12.14.6절).
TEST(PlumeChannelSubsystem_LateWriteWarningOff) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ChannelVariables variables;
    REQUIRE(variables.Run("plume.channels.warn_on_late_writes false"));
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    LateWriter late;
    ChannelProbe::act = &LateWriter::Act;
    ChannelProbe::user = &late;
    const uint32 lateIndex = PhaseIndex(TickPhase::LateUpdate);
    REQUIRE(rig.Tick());
    REQUIRE(rig.Tick());
    CHECK(Count(Channels(rig), EnforceLow) == 1);
    CHECK(Channels(rig).GetStats().lateWrites[lateIndex] == 0);
    CHECK(logs.CountContaining(LogLevel::Warning, "after its final write phase") == 0);

    REQUIRE(variables.Run("plume.channels.warn_on_late_writes true"));
    REQUIRE(rig.Tick());
    CHECK(Channels(rig).GetStats().lateWrites[lateIndex] == 1);
    CHECK(logs.CountContaining(LogLevel::Warning, "after its final write phase") == 1);
    ChannelProbe::act = nullptr;
    ChannelProbe::user = nullptr;
}

namespace {

// Physics 고정 스텝 쓰기 기록이다: 스텝마다 MainLow에 스텝 번호 값을 쓰고 PostPhysics 처음 원소
// 수를 남긴다.
struct FixedSteps {
    int32 writes = 0;
    int32 postPhysics = -2;

    static void Write(void* user, World& world) noexcept {
        FixedSteps& steps = *static_cast<FixedSteps*>(user);
        CHECK(WriteValue(Channels(world), MainLow, static_cast<double>(steps.writes)));
        ++steps.writes;
    }

    static void Act(void* user, World& world, TickPhase phase) noexcept {
        if (phase == TickPhase::PostPhysics) {
            static_cast<FixedSteps*>(user)->postPhysics = Count(Channels(world), MainLow);
        }
    }
};

} // namespace

// Physics 고정 스텝(기본 1/60초)의 쓰기: 1/30초 프레임의 두 스텝이 쓴 원소 둘은 PostPhysics
// 처음에 모두 보인다(스텝 차례). 스텝이 없는 짧은 프레임에는 쓰기도 원소도 없다(12.14.6절).
TEST(PlumeChannelSubsystem_FixedStepWritesSeenInPostPhysics) {
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    auto spawned = rig.world->SpawnActor<CookLoadFixedActor>();
    REQUIRE(static_cast<bool>(spawned));
    FixedSteps steps;
    CookLoadFixedActor::fixed = &FixedSteps::Write;
    CookLoadFixedActor::user = &steps;
    ChannelProbe::act = &FixedSteps::Act;
    ChannelProbe::user = &steps;
    REQUIRE(rig.world->Tick(1.0 / 30.0).IsOk());
    CHECK(steps.writes == 2);
    CHECK(steps.postPhysics == 2);
    CHECK(ValueAt(Channels(rig), MainLow, 0) == 0.0);
    CHECK(ValueAt(Channels(rig), MainLow, 1) == 1.0);

    // 고정 스텝 누적이 남지 않게 한 스텝보다 짧은 프레임이다.
    steps = FixedSteps{};
    REQUIRE(rig.world->Tick(1.0 / 1000.0).IsOk());
    CHECK(steps.writes == 0);
    CHECK(steps.postPhysics == 0);
    CookLoadFixedActor::fixed = nullptr;
    CookLoadFixedActor::user = nullptr;
    ChannelProbe::act = nullptr;
    ChannelProbe::user = nullptr;
}

// 늦은 쓰기: enforce 참·finalWritePhase Physics 채널에 LateUpdate 쓰기는 Warning 한 번과 개수 셈,
// 자료는 늘 받는다. PrePhysics 쓰기는 Warning 없다. enforce 거짓 채널은 세지 않는다.
TEST(PlumeChannelSubsystem_LateWriteWarning) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    LateWriter late;
    ChannelProbe::act = &LateWriter::Act;
    ChannelProbe::user = &late;
    const uint32 lateIndex = PhaseIndex(TickPhase::LateUpdate);
    REQUIRE(rig.Tick());
    CHECK(Count(Channels(rig), EnforceLow) == 1);
    CHECK(Channels(rig).GetStats().lateWrites[lateIndex] == 1);
    CHECK(logs.CountContaining(LogLevel::Warning, "after its final write phase") == 1);
    REQUIRE(rig.Tick());
    CHECK(Channels(rig).GetStats().lateWrites[lateIndex] == 2);
    CHECK(logs.CountContaining(LogLevel::Warning, "after its final write phase") == 1);

    late.write = TickPhase::PrePhysics;
    REQUIRE(rig.Tick());
    CHECK(Channels(rig).GetStats().lateWrites[lateIndex] == 2);
    CHECK(Channels(rig).GetStats().lateWrites[PhaseIndex(TickPhase::PrePhysics)] == 0);
    CHECK(Count(Channels(rig), EnforceLow) == 1);

    // enforce 거짓 채널은 세지 않는다.
    ChannelProbe::act = [](void*, World& world, TickPhase phase) noexcept {
        if (phase == TickPhase::PreRender) {
            CHECK(WriteValue(Channels(world), MainLow, 1.0));
        }
    };
    REQUIRE(rig.Tick());
    CHECK(Channels(rig).GetStats().lateWrites[PhaseIndex(TickPhase::PreRender)] == 0);
    CHECK(Count(Channels(rig), MainLow) == 1);
}

namespace {

// 구독 기록이다.
struct Calls {
    int32 calls = 0;
    int32 first = -1;
    int32 count = 0;
    double firstValue = 0.0;
};

template <class Callable>
Function<void(const PlumeChannelUpdate&)> Callback(Allocator& allocator,
                                                   Callable&& callable) noexcept {
    auto made = Function<void(const PlumeChannelUpdate&)>::TryCreate(allocator, Move(callable));
    Need(static_cast<bool>(made), "callback was not made");
    return Move(made.Value());
}

Function<void(const PlumeChannelUpdate&)> Recorder(Allocator& allocator, Calls& calls) noexcept {
    auto made = Function<void(const PlumeChannelUpdate&)>::TryCreate(
        allocator, [&calls](const PlumeChannelUpdate& update) noexcept {
            ++calls.calls;
            calls.first = update.first;
            calls.count = update.count;
            CHECK(update.last == update.first + update.count - 1);
            auto value = update.reader->GetFloat("Value", update.first);
            calls.firstValue = value ? value.Value() : -1.0;
        });
    Need(static_cast<bool>(made), "callback was not made");
    return Move(made.Value());
}

} // namespace

// 구독: 새 원소마다 범위가 맞고, 새 원소가 없으면 부르지 않으며, 구독 차례로 부른다. 해제 뒤에는
// 부르지 않고 없는 token은 NotFound다.
TEST(PlumeChannelSubsystem_SubscribeBasics) {
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    PlumeChannelSubsystem& channels = Channels(rig);
    Calls a;
    Calls b;
    int32 order = 0;
    int32 orderA = -1;
    int32 orderB = -1;
    auto first =
        channels.Subscribe(Id(MainLow), PlumeChannelAccessContext{},
                           Callback(rig.allocator, [&](const PlumeChannelUpdate& update) noexcept {
                               orderA = order++;
                               ++a.calls;
                               a.first = update.first;
                               a.count = update.count;
                           }));
    REQUIRE(first);
    auto second =
        channels.Subscribe(Id(MainLow), PlumeChannelAccessContext{},
                           Callback(rig.allocator, [&](const PlumeChannelUpdate& update) noexcept {
                               orderB = order++;
                               ++b.calls;
                               b.count = update.count;
                           }));
    REQUIRE(second);
    CHECK(channels
              .Subscribe(Id(MainLow), PlumeChannelAccessContext{},
                         Function<void(const PlumeChannelUpdate&)>())
              .Error() == ErrorCode::InvalidArgument);

    REQUIRE(rig.Tick());
    CHECK(a.calls == 0);

    REQUIRE(WriteValue(channels, MainLow, 1.0));
    REQUIRE(WriteValue(channels, MainLow, 2.0));
    REQUIRE(rig.Tick());
    CHECK(a.calls == 1);
    CHECK(a.first == 0);
    CHECK(a.count == 2);
    CHECK(b.calls == 1);
    CHECK(orderA == 0);
    CHECK(orderB == 1);

    // 같은 프레임의 두 번째 소비는 앞 원소 뒤부터다.
    Timeline line;
    line.write = TickPhase::PrePhysics;
    line.Attach();
    REQUIRE(WriteValue(channels, MainLow, 3.0));
    REQUIRE(rig.Tick());
    CHECK(a.calls == 3);
    CHECK(a.first == 1);
    CHECK(a.count == 1);
    ChannelProbe::act = nullptr;

    REQUIRE(channels.Unsubscribe(first.Value()).IsOk());
    CHECK(channels.Unsubscribe(first.Value()).Error() == ErrorCode::NotFound);
    CHECK(channels.Unsubscribe(PlumeChannelSubscription{0x12345}).Error() == ErrorCode::NotFound);
    REQUIRE(WriteValue(channels, MainLow, 4.0));
    REQUIRE(rig.Tick());
    CHECK(a.calls == 3);
    CHECK(b.calls == 4);
}

namespace {

// 콜백 안의 변경 기록이다.
struct Reentry {
    PlumeChannelSubsystem* channels = nullptr;
    Allocator* allocator = nullptr;
    Optional<PlumeChannelSubscription> other;
    Optional<PlumeChannelSubscription> added;
    Calls otherCalls;
    Calls addedCalls;
    Calls mainCalls;
    int32 writes = 0;
    bool removeOther = false;
    bool addOne = false;
    bool writeOne = false;
    bool touchNew = false;
    Result<int32> touched = Result<int32>::Failure(ErrorCode::NotReady);
};

} // namespace

// 콜백 안: 해제는 남은 차례에서 바로 빠지고, 새 구독은 다음 소비부터, 쓰기는 다음 소비에
// 들어가며(writer는 곧바로 낡지 않는다), 처음 찾는 채널은 다음 소비부터 돈다.
TEST(PlumeChannelSubsystem_SubscribeReentry) {
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    PlumeChannelSubsystem& channels = Channels(rig);
    Reentry state;
    state.channels = &channels;
    state.allocator = &rig.allocator;
    auto main = channels.Subscribe(
        Id(MainLow), PlumeChannelAccessContext{},
        Callback(rig.allocator, [&state](const PlumeChannelUpdate& update) noexcept {
            ++state.mainCalls.calls;
            state.mainCalls.count = update.count;
            if (state.removeOther && state.other.HasValue()) {
                CHECK(state.channels->Unsubscribe(state.other.Value()).IsOk());
                state.other.Reset();
            }

            if (state.addOne) {
                state.addOne = false;
                auto added =
                    state.channels->Subscribe(Id(MainLow), PlumeChannelAccessContext{},
                                              Recorder(*state.allocator, state.addedCalls));
                CHECK(static_cast<bool>(added));
                if (added) {
                    state.added = added.Value();
                }
            }

            if (state.writeOne) {
                state.writeOne = false;
                auto writer =
                    state.channels->BeginWrite(Id(MainLow), PlumeChannelAccessContext{}, 1, Game);
                CHECK(static_cast<bool>(writer));
                if (writer) {
                    CHECK(writer.Value().SetFloat("Value", 0, 9.0).IsOk());
                    ++state.writes;
                }
            }

            if (state.touchNew) {
                state.touchNew = false;
                state.touched =
                    state.channels->ElementCount(Id(NoKeepLow), PlumeChannelAccessContext{}, false);
                CHECK(WriteValue(*state.channels, NoKeepLow, 1.0));
            }
        }));
    REQUIRE(main);
    auto other = channels.Subscribe(Id(MainLow), PlumeChannelAccessContext{},
                                    Recorder(rig.allocator, state.otherCalls));
    REQUIRE(other);
    state.other = other.Value();

    state.removeOther = true;
    state.addOne = true;
    state.writeOne = true;
    state.touchNew = true;
    REQUIRE(WriteValue(channels, MainLow, 1.0));
    REQUIRE(rig.Tick());
    // 첫 소비(PrePhysics): main이 other를 빼 other는 불리지 않고, 새 구독은 이 소비에 불리지
    // 않는다.
    CHECK(state.otherCalls.calls == 0);
    CHECK(state.writes == 1);
    CHECK(state.touched.IsOk());
    // 콜백의 쓰기는 다음 소비(Physics 시작)에 들어가 main과 새 구독을 한 번씩 더 부른다.
    CHECK(state.mainCalls.calls == 2);
    CHECK(state.addedCalls.calls == 1);
    CHECK(state.addedCalls.count == 1);
    CHECK(state.addedCalls.firstValue == 9.0);
    CHECK(Count(channels, MainLow) == 2);
    // 콜백 안에서 처음 찾은 채널의 쓰기도 다음 소비에 들어갔다.
    CHECK(Count(channels, NoKeepLow) == 1);
}

// 자산 새 판: 변수를 더하면 처리기를 다시 만들어 자료가 비고 옛 reader는 StaleHandle, 구독은
// 남는다. layout이 같으면 자료는 그대로이고 설정은 새 값이다(keep 참 → 거짓이면 이전 읽기가
// Unsupported).
TEST(PlumeChannelSubsystem_AssetChange) {
    CookLoadRig rig;
    rig.refreshable = true;
    REQUIRE(StartChannels(rig));
    PlumeChannelSubsystem& channels = Channels(rig);
    Calls calls;
    REQUIRE(channels.Subscribe(Id(MainLow), PlumeChannelAccessContext{},
                               Recorder(rig.allocator, calls)));
    REQUIRE(WriteValue(channels, MainLow, 1.0));
    REQUIRE(rig.Tick());
    auto before = channels.BeginRead(Id(MainLow), PlumeChannelAccessContext{}, false);
    REQUIRE(before);
    CHECK(before.Value().Num() == 1);

    ChannelShape same = Shape(PlumeChannelHandlerKind::Global, false);
    REQUIRE(rig.Resave(MainLow, CookChannel(rig.allocator, MainLow, same)));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    CHECK(before.Value().GetFloat("Value", 0).Error() != ErrorCode::StaleHandle);
    CHECK(channels.BeginRead(Id(MainLow), PlumeChannelAccessContext{}, true).Error() ==
          ErrorCode::Unsupported);

    ChannelShape grown;
    grown.variables = Span<const ChannelVar>(GrownVars);
    REQUIRE(rig.Resave(MainLow, CookChannel(rig.allocator, MainLow, grown)));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    CHECK(before.Value().GetFloat("Value", 0).Error() == ErrorCode::StaleHandle);
    CHECK(before.Value().Num() == 0);
    auto after = channels.BeginWrite(Id(MainLow), PlumeChannelAccessContext{}, 1, Game);
    REQUIRE(after);
    CHECK(after.Value().SetFloat("Extra", 0, 2.0).IsOk());
    const int32 callsBefore = calls.calls;
    REQUIRE(rig.Tick());
    CHECK(calls.calls == callsBefore + 1);
    CHECK(Count(channels, MainLow) == 1);
}

// 전용 서버 World: 모든 접근이 Unsupported이고 Warning이 없으며 처리기를 만들지 않는다.
TEST(PlumeChannelSubsystem_DedicatedServer) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    rig.world->SetDedicatedServer(true);
    PlumeChannelSubsystem& channels = Channels(rig);
    const PlumeChannelAccessContext context;
    CHECK(channels.BeginWrite(Id(MainLow), context, 1, Game).Error() == ErrorCode::Unsupported);
    CHECK(channels.BeginWrite(Id(UnheldLow), context, 0, Game).Error() == ErrorCode::Unsupported);
    CHECK(channels.BeginRead(Id(MainLow), context, false).Error() == ErrorCode::Unsupported);
    CHECK(channels.ElementCount(Id(MainLow), context, false).Error() == ErrorCode::Unsupported);
    Calls calls;
    CHECK(channels.Subscribe(Id(MainLow), context, Recorder(rig.allocator, calls)).Error() ==
          ErrorCode::Unsupported);
    REQUIRE(rig.Tick());
    CHECK(channels.GetStats().handlers == 0);
    CHECK(logs.CountContaining(LogLevel::Warning, "Plume channel") == 0);
}

// 포트 길(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.4절):
// FindForPort는 BeginRead와 같은 찾기이고 채널 칸을 돌려준다. AppendForPort는 묶음 원소를 지금
// 단계 표지로 붙여 다음 단계에 보이게 하고, 낡은 자리는 StaleHandle, 0개는 아무것도 하지 않는다.
TEST(PlumeChannelSubsystem_PortPath) {
    CookLoadRig rig;
    REQUIRE(StartChannels(rig));
    PlumeChannelSubsystem& channels = Channels(rig);
    const PlumeChannelAccessContext context;
    auto unheld = channels.FindForPort(Id(UnheldLow), context);
    CHECK(!unheld && unheld.Error() == ErrorCode::NotReady);
    CHECK(channels.FindForPort(AssetId(), context).Error() == ErrorCode::InvalidArgument);

    auto found = channels.FindForPort(Id(EnforceLow), context);
    REQUIRE(found);
    const PlumeChannelPortTarget target = found.Value();
    REQUIRE(target.layout);
    CHECK(target.enforce);
    CHECK(target.keepPrevious);
    CHECK(target.finalPhase == PlumeChannelWritePhase::Physics);
    CHECK(target.layout->Variables().Size() == 3);
    CHECK(channels.ResolveData(target.handler, target.data).IsOk());

    PlumeChannelStore store(rig.allocator, target.layout);
    REQUIRE(store.TryGrow(2));
    const auto value = target.layout->Find("Value", PlumeTypes::Float);
    REQUIRE(value);
    for (usize index = 0; index < 2; ++index) {
        const double stored = 8.0 + static_cast<double>(index);
        platform::MemoryCopy(store.Element(value.Value(), index), &stored, sizeof(stored));
    }

    REQUIRE(channels.AppendForPort(target, store, 0, Game));
    REQUIRE(channels.AppendForPort(target, store, 2, Game));
    CHECK(Count(channels, EnforceLow) == 0);
    REQUIRE(rig.Tick());
    CHECK(Count(channels, EnforceLow) == 2);
    CHECK(ValueAt(channels, EnforceLow, 1) == 9.0);

    // 다른 채널의 자리는 layout이 달라 거절된다(묶음 layout은 그 채널 것이어야 한다).
    auto main = channels.FindForPort(Id(MainLow), context);
    REQUIRE(main);
    CHECK(channels.AppendForPort(main.Value(), store, 1, Game).Error() ==
          ErrorCode::InvalidArgument);
    // 없는 처리기 차례는 낡은 자리다.
    PlumeChannelPortTarget stale = target;
    stale.handler += 1000;
    CHECK(channels.AppendForPort(stale, store, 1, Game).Error() == ErrorCode::StaleHandle);
}

} // namespace rocks::plume_channel_subsystem_test
