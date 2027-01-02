#include <Base/Compiler.h>

#include "PlumeChannelTestSupport.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EnginePlume/Script/PlumeChannelListener.generated.h>
#include <EnginePlume/Script/PlumeChannelListener.h>
#include <EnginePlume/Script/PlumeChannelScriptReader.generated.h>
#include <EnginePlume/Script/PlumeChannelScriptReader.h>
#include <EnginePlume/Script/PlumeChannelScriptUpdate.generated.h>
#include <EnginePlume/Script/PlumeChannelScriptWriter.generated.h>
#include <EnginePlume/Script/PlumeChannelScriptWriter.h>
#include <EnginePlume/Script/PlumeChannelSystem.generated.h>
#include <EnginePlume/Script/PlumeChannelSystem.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

// PU11b1 효과 채널 Sparks 조각 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.9절): Sparks session을 묶은 Game World에서
// `World.System<PlumeChannelSystem>()`과 같은 객체를 얻어, 스크립트가 부르는 함수를 그대로 부른다.
// 쓰기·읽기 왕복, 실패의 빈 객체와 Warning, 객체 수명(두 번째 스크립트 재개), 구독 알림의 사본,
// 구독 풀기, 전용 서버를 본다.
namespace rocks::plume_channel_script_test {

using namespace rocks::plume_channel_test;
using namespace rocks::plume_system_cook_load_test;

namespace {

// 채널 World에 Sparks session을 붙인 틀이다. session은 World보다 오래 살고 World가 끝난 뒤
// EndWorld로 푼다.
struct ScriptChannels {
    ScriptChannels() noexcept : session(sessionAllocator) {
        rig.thirdSubsystem = ScriptWorldSubsystem::Type();
        rig.outerSubsystems = {&test::script_world::FindSession, &session};
        rig.afterShutdown = &EndSession;
        rig.afterShutdownUser = &session;
        ready = StartChannels(rig) && rig.world->GetSubsystem<ScriptWorldSubsystem>() != nullptr;
        if (ready) {
            system = rig.world->GetSubsystem<ScriptWorldSubsystem>()->FindOrCreateSystem(
                TypeIdOf<PlumeChannelSystem>());
            ready = !system.IsNull();
        }
    }

    static void EndSession(void* user, World& world) noexcept {
        ScriptSession& bound = *static_cast<ScriptSession*>(user);
        if (bound.BoundWorld() == &world) {
            CHECK(bound.EndWorld(world).IsOk());
        }
    }

    World& GetWorld() noexcept {
        return *rig.world;
    }

    SoftObjectRef<PlumeChannel> Ref(uint64 low) noexcept {
        SoftObjectRef<PlumeChannel> made(GetWorld().Objects().ObjectAllocator());
        made.asset = Id(low);
        return made;
    }

    // 시스템 함수 하나를 부른다(스크립트 호출과 같이 World 객체를 빌려서).
    template <class Call>
    void With(Call&& call) noexcept {
        REQUIRE(GetWorld()
                    .With<PlumeChannelSystem>(system,
                                              [&](PlumeChannelSystem& channels) noexcept {
                                                  call(static_cast<const PlumeChannelSystem&>(
                                                      channels));
                                              })
                    .IsOk());
    }

    WeakObjectRef<PlumeChannelScriptWriter> Write(uint64 low, int32 count, bool game = true,
                                                  bool cpu = true, bool gpu = true) noexcept {
        WeakObjectRef<PlumeChannelScriptWriter> made;
        With([&](const PlumeChannelSystem& channels) noexcept {
            made = channels.Write(Ref(low), PlumeChannelAccessContext{}, count, game, cpu, gpu);
        });
        return made;
    }

    WeakObjectRef<PlumeChannelScriptReader> Read(uint64 low, bool previous = false) noexcept {
        WeakObjectRef<PlumeChannelScriptReader> made;
        With([&](const PlumeChannelSystem& channels) noexcept {
            made = channels.Read(Ref(low), PlumeChannelAccessContext{}, previous);
        });
        return made;
    }

    int32 ElementCount(uint64 low, bool previous = false) noexcept {
        int32 count = -1;
        With([&](const PlumeChannelSystem& channels) noexcept {
            count = channels.ElementCount(Ref(low), PlumeChannelAccessContext{}, previous);
        });
        return count;
    }

    bool Alive(ObjectHandle object) noexcept {
        return GetWorld().With<Object>(object, [](Object&) noexcept {}).IsOk();
    }

    PlumeChannelScriptWriter&
    Writer(const WeakObjectRef<PlumeChannelScriptWriter>& writer) noexcept {
        PlumeChannelScriptWriter* found = nullptr;
        const bool borrowed =
            GetWorld()
                .With<PlumeChannelScriptWriter>(
                    writer.Handle(),
                    [&](PlumeChannelScriptWriter& value) noexcept { found = &value; })
                .IsOk();
        // 없으면 시험을 멈춘다(참조를 돌려줄 수 없다).
        Need(borrowed && found != nullptr, "script channel object is missing");
        return *found;
    }

    PlumeChannelScriptReader&
    Reader(const WeakObjectRef<PlumeChannelScriptReader>& reader) noexcept {
        PlumeChannelScriptReader* found = nullptr;
        const bool borrowed =
            GetWorld()
                .With<PlumeChannelScriptReader>(
                    reader.Handle(),
                    [&](PlumeChannelScriptReader& value) noexcept { found = &value; })
                .IsOk();
        // 없으면 시험을 멈춘다(참조를 돌려줄 수 없다).
        Need(borrowed && found != nullptr, "script channel object is missing");
        return *found;
    }

    // session은 rig보다 먼저 만들고 나중에 지운다(World가 먼저 끝난다).
    SystemAllocator sessionAllocator;
    ScriptSession session;
    CookLoadRig rig;
    ObjectHandle system;
    bool ready = false;
};

} // namespace

// 쓰기·읽기 왕복: 스크립트 writer가 쓴 값은 소비 뒤 스크립트 reader가 같은 값으로 읽는다. 다른
// 타입·없는 이름은 거짓·없음이고 Warning은 이름마다 한 번이다.
TEST(PlumeChannelScript_WriteReadRoundTrip) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ScriptChannels scene;
    REQUIRE(scene.ready);
    const WeakObjectRef<PlumeChannelScriptWriter> writer = scene.Write(MainLow, 2);
    REQUIRE(!writer.Handle().IsNull());
    PlumeChannelScriptWriter& write = scene.Writer(writer);
    CHECK(write.Num() == 2);
    CHECK(write.SetFloat("Value", 0, 1.5));
    CHECK(write.SetFloat("value", 1, 2.5));
    CHECK(write.SetPosition("Where", 1, Vec3d(100000.25, -3.0, 7.0)));
    CHECK(write.SetInt("Count", 0, 7));
    CHECK(!write.SetInt("Value", 0, 1));
    CHECK(!write.SetInt("Value", 1, 1));
    CHECK(!write.SetFloat("Missing", 0, 1.0));
    CHECK(!write.SetFloat("Value", 2, 1.0));
    CHECK(!write.SetFloat("Value", -1, 1.0));
    REQUIRE(scene.rig.Tick());

    CHECK(scene.ElementCount(MainLow) == 2);
    const WeakObjectRef<PlumeChannelScriptReader> reader = scene.Read(MainLow);
    REQUIRE(!reader.Handle().IsNull());
    PlumeChannelScriptReader& read = scene.Reader(reader);
    CHECK(read.Num() == 2);
    CHECK(read.GetFloat("Value", 0) == Optional<double>(1.5));
    CHECK(read.GetFloat("Value", 1) == Optional<double>(2.5));
    const Optional<Vec3d> where = read.GetPosition("Where", 1);
    REQUIRE(where.HasValue());
    CHECK(*where.TryGet() == Vec3d(100000.25, -3.0, 7.0));
    CHECK(read.GetInt("Count", 0) == Optional<int32>(7));
    CHECK(read.GetInt("Count", 1) == Optional<int32>(0));
    CHECK(!read.GetInt("Value", 0).HasValue());
    CHECK(!read.GetFloat("Missing", 0).HasValue());
    CHECK(!read.GetFloat("Value", 2).HasValue());
    CHECK(logs.CountContaining(LogLevel::Warning, "no variable 'Missing'") == 1);
    CHECK(logs.CountContaining(LogLevel::Warning, "variable 'Value' is not a int") == 1);
}

// 가시성 인자: game이 거짓이면 게임 reader에 보이지 않는다.
TEST(PlumeChannelScript_Visibility) {
    ScriptChannels scene;
    REQUIRE(scene.ready);
    PlumeChannelScriptWriter& hidden = scene.Writer(scene.Write(MainLow, 1, false, true, true));
    CHECK(hidden.SetFloat("Value", 0, 4.0));
    PlumeChannelScriptWriter& shown = scene.Writer(scene.Write(MainLow, 1, true, false, false));
    CHECK(shown.SetFloat("Value", 0, 5.0));
    REQUIRE(scene.rig.Tick());
    CHECK(scene.ElementCount(MainLow) == 1);
    CHECK(scene.Reader(scene.Read(MainLow)).GetFloat("Value", 0) == Optional<double>(5.0));
}

// 실패는 아무 일도 하지 않는 객체다: 빈 참조·대표 객체가 아닌 참조·싣지 않은 자산·count 음수는
// Num 0, Set 거짓, Get 없음이고 까닭은 Warning이다. 이전 프레임을 두지 않는 채널의 이전 읽기도
// 빈 reader다.
TEST(PlumeChannelScript_FailuresGiveEmptyObjects) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ScriptChannels scene;
    REQUIRE(scene.ready);

    WeakObjectRef<PlumeChannelScriptWriter> empty;
    scene.With([&](const PlumeChannelSystem& channels) noexcept {
        empty = channels.Write(
            SoftObjectRef<PlumeChannel>(scene.GetWorld().Objects().ObjectAllocator()),
            PlumeChannelAccessContext{}, 1, true, true, true);
    });
    REQUIRE(!empty.Handle().IsNull());
    CHECK(scene.Writer(empty).Num() == 0);
    CHECK(!scene.Writer(empty).SetFloat("Value", 0, 1.0));
    CHECK(logs.CountContaining(LogLevel::Warning, "empty channel reference") == 1);

    SoftObjectRef<PlumeChannel> inner = scene.Ref(MainLow);
    REQUIRE(static_cast<bool>(inner.TryAssign(Id(MainLow), "Inner")));
    WeakObjectRef<PlumeChannelScriptReader> innerReader;
    scene.With([&](const PlumeChannelSystem& channels) noexcept {
        innerReader = channels.Read(inner, PlumeChannelAccessContext{}, false);
    });
    CHECK(scene.Reader(innerReader).Num() == 0);
    CHECK(logs.CountContaining(LogLevel::Warning, "takes the channel asset itself") == 1);

    const WeakObjectRef<PlumeChannelScriptWriter> unheld = scene.Write(UnheldLow, 1);
    CHECK(scene.Writer(unheld).Num() == 0);
    const WeakObjectRef<PlumeChannelScriptWriter> negative = scene.Write(MainLow, -1);
    CHECK(scene.Writer(negative).Num() == 0);
    CHECK(scene.ElementCount(UnheldLow) == 0);

    const WeakObjectRef<PlumeChannelScriptReader> noPrevious = scene.Read(NoKeepLow, true);
    CHECK(scene.Reader(noPrevious).Num() == 0);
    CHECK(!scene.Reader(noPrevious).GetFloat("Value", 0).HasValue());
    CHECK(logs.CountContaining(LogLevel::Warning, "Plume channel") >= 2);
    REQUIRE(scene.rig.Tick());
    CHECK(scene.ElementCount(MainLow) == 0);
}

// 수명: 만든 객체는 다음 프레임의 스크립트 재개에서도 살아 있고 그다음 재개에서 놓인다. writer는
// 다음 소비 뒤 낡아 Set이 거짓이다(값은 그 전 것만 남는다).
TEST(PlumeChannelScript_ObjectsReleasedOnSecondResume) {
    ScriptChannels scene;
    REQUIRE(scene.ready);
    const WeakObjectRef<PlumeChannelScriptWriter> writer = scene.Write(MainLow, 1);
    const WeakObjectRef<PlumeChannelScriptReader> reader = scene.Read(MainLow);
    CHECK(scene.Writer(writer).SetFloat("Value", 0, 3.0));
    REQUIRE(scene.rig.Tick());
    CHECK(scene.Alive(writer.Handle()) && scene.Alive(reader.Handle()));
    CHECK(!scene.Writer(writer).SetFloat("Value", 0, 9.0));
    CHECK(scene.Writer(writer).Num() == 0);
    REQUIRE(scene.rig.Tick());
    REQUIRE(scene.rig.Tick());
    CHECK(!scene.Alive(writer.Handle()));
    CHECK(!scene.Alive(reader.Handle()));
}

// 구독: 새 원소가 소비될 때마다 listener의 received가 사본 reader와 번호를 준다. 사본은 프레임이
// 지나도 같은 값이다. Unsubscribe 뒤로는 알림이 없고 두 번째 Unsubscribe는 거짓이다.
TEST(PlumeChannelScript_SubscribeDelivers) {
    ScriptChannels scene;
    REQUIRE(scene.ready);
    WeakObjectRef<PlumeChannelListener> listener;
    scene.With([&](const PlumeChannelSystem& channels) noexcept {
        listener = channels.Subscribe(scene.Ref(MainLow), PlumeChannelAccessContext{});
    });
    REQUIRE(!listener.Handle().IsNull());

    struct Seen {
        int32 calls = 0;
        PlumeChannelScriptUpdate last;
    } seen;
    REQUIRE(scene.GetWorld()
                .With<PlumeChannelListener>(
                    listener.Handle(),
                    [&](PlumeChannelListener& value) noexcept {
                        REQUIRE(value.received
                                    .TryAddLambda(
                                        [&seen](const PlumeChannelScriptUpdate& update) noexcept {
                                            ++seen.calls;
                                            seen.last = update;
                                        })
                                    .IsOk());
                    })
                .IsOk());

    PlumeChannelScriptWriter& write = scene.Writer(scene.Write(MainLow, 2));
    CHECK(write.SetFloat("Value", 0, 6.0));
    CHECK(write.SetFloat("Value", 1, 8.0));
    REQUIRE(scene.rig.Tick());
    REQUIRE(seen.calls == 1);
    CHECK(seen.last.first == 0 && seen.last.last == 1 && seen.last.count == 2);
    const WeakObjectRef<PlumeChannelScriptReader> copy = seen.last.reader;
    CHECK(scene.Reader(copy).Num() == 2);
    CHECK(scene.Reader(copy).GetFloat("Value", 1) == Optional<double>(8.0));

    // 다음 프레임: 채널은 비었지만 사본은 그대로다.
    REQUIRE(scene.rig.Tick());
    CHECK(seen.calls == 1);
    CHECK(scene.ElementCount(MainLow) == 0);
    CHECK(scene.Alive(copy.Handle()));
    CHECK(scene.Reader(copy).GetFloat("Value", 0) == Optional<double>(6.0));

    bool first = false;
    bool second = true;
    scene.With([&](const PlumeChannelSystem& channels) noexcept {
        first = channels.Unsubscribe(listener);
        second = channels.Unsubscribe(listener);
    });
    CHECK(first && !second);
    CHECK(scene.Writer(scene.Write(MainLow, 1)).SetFloat("Value", 0, 1.0));
    REQUIRE(scene.rig.Tick());
    CHECK(seen.calls == 1);
}

// C++ 사본 reader: 범위 밖·음수는 InvalidArgument, 빈 범위는 Num 0이다.
TEST(PlumeChannelScript_SnapshotRanges) {
    ScriptChannels scene;
    REQUIRE(scene.ready);
    PlumeChannelSubsystem& channels = Channels(scene.rig);
    REQUIRE(WriteValue(channels, MainLow, 2.0));
    REQUIRE(scene.rig.Tick());
    auto reader = channels.BeginRead(Id(MainLow), PlumeChannelAccessContext{}, false);
    REQUIRE(static_cast<bool>(reader));
    CHECK(reader.Value().Snapshot(0, 2).Error() == ErrorCode::InvalidArgument);
    CHECK(reader.Value().Snapshot(-1, 1).Error() == ErrorCode::InvalidArgument);
    CHECK(reader.Value().Snapshot(0, -1).Error() == ErrorCode::InvalidArgument);
    auto none = reader.Value().Snapshot(1, 0);
    REQUIRE(static_cast<bool>(none));
    CHECK(none.Value().Num() == 0);
    auto one = reader.Value().Snapshot(0, 1);
    REQUIRE(static_cast<bool>(one));
    CHECK(one.Value().Num() == 1);
    CHECK(one.Value().GetFloat("Value", 0).Value() == 2.0);
    CHECK(!one.Value().PreviousFrame());
}

// 전용 서버: Warning 없이 빈 객체이고 Subscribe는 null이다.
TEST(PlumeChannelScript_DedicatedServer) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ScriptChannels scene;
    REQUIRE(scene.ready);
    scene.GetWorld().SetDedicatedServer(true);
    CHECK(scene.Writer(scene.Write(MainLow, 1)).Num() == 0);
    CHECK(scene.Reader(scene.Read(MainLow)).Num() == 0);
    CHECK(scene.ElementCount(MainLow) == 0);
    WeakObjectRef<PlumeChannelListener> listener;
    scene.With([&](const PlumeChannelSystem& channels) noexcept {
        listener = channels.Subscribe(scene.Ref(MainLow), PlumeChannelAccessContext{});
    });
    CHECK(listener.Handle().IsNull());
    REQUIRE(scene.rig.Tick());
    CHECK(logs.CountContaining(LogLevel::Warning, "Plume channel") == 0);
    CHECK(logs.CountContaining(LogLevel::Warning, "Sparks") == 0);
}

} // namespace rocks::plume_channel_script_test
