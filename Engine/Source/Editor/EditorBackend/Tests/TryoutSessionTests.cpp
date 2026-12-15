#include "EditorAssetSessionTestSupport.h"
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <Gameplay/GameInstanceClient.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/CrashReporting.h>
#include <TestSupport/Test.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Tryout 세션 시험이다(Docs/Design/RocksStrata/35-Tryout.ko.md 35.8절 ST10b2·ST10c — 전체 계획
// 22.6절 PI02·PI06). 편집 World의 레벨 본문으로 세션을 시작하면 Engine 하나가 Tryout World를 열고
// 편입하며, Step이 프레임을 돌리고 Stop이 Engine을 끝낸다. pause 중 한 프레임 진행은 게임 시간을
// 정확히 한 step만 옮긴다. 시작 실패는 Failed와 정리, Play/Stop 반복 뒤 Engine이 남지 않는다.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;

namespace tryout_session_tests_file {

using asset_test::AssetEnv;
using editor::TryoutSession;
using editor::TryoutStartArgs;
using editor::TryoutState;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

namespace {

// 저장 fixture Actor 수다(EditorOnly Actor 하나는 따로 더한다).
constexpr uint32 SessionActors = 2;
// 시험 프레임 delta(초)다.
constexpr double SessionFrameSeconds = 1.0 / 60.0;
// 시작 뒤 돌릴 프레임 수다.
constexpr uint32 SessionFrames = 5;
// Play/Stop 반복 수다(PI06).
constexpr uint32 PlayStopRounds = 1000;
// 편집 World 문맥이다("TRYSES").
constexpr ContextId EditSceneContext{0x545259534553ull, 1};
// 시험 World 시간 단계의 프레임 delta 상한(초)·최대 하위 단계 수다.
constexpr double SessionMaxFrameSeconds = 0.25;
constexpr uint32 SessionMaxSubsteps = 8;

Result<void> RegisterSessionFixtures(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

// 편집 World와 그 레벨 본문이다(편집기 타입 Registry — Tryout Engine과 다른 Registry).
struct EditScene {
    explicit EditScene(AssetEnv& env) noexcept : body(env.allocator) {
        if (!RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(env.modules)) {
            return;
        }

        WorldDesc desc;
        desc.name = "TryoutSessionEdit";
        desc.kind = WorldKind::Editor;
        desc.context = EditSceneContext;
        desc.timeStep = {SessionFrameSeconds, SessionMaxFrameSeconds, SessionMaxSubsteps};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        edit = Move(made.Value());
        auto level = edit->CreateLevel("SessionMain");
        if (!level) {
            return;
        }

        SpawnParams params;
        params.level = level.Value();
        for (uint32 index = 0; index < SessionActors; ++index) {
            auto actor = edit->SpawnActorDeferred<SaveActor>(params);
            if (!actor || !edit->AddComponent<SaveComponent>(actor.Value()) ||
                !edit->FinishSpawning(actor.Value())) {
                return;
            }
        }

        auto marker = edit->SpawnActorDeferred<world_fixture::EditorMarkerActor>(params);
        ready = marker && edit->FinishSpawning(marker.Value()) && SyncLevelsForTryout(*edit) &&
                EncodeLevelForTryout(env.allocator, *edit, level.Value(), body);
    }

    ~EditScene() {
        if (edit.Get() != nullptr) {
            CHECK(edit->Shutdown().IsOk());
        }
    }

    // body 사본이다(세션마다 하나씩 넘긴다).
    bool Copy(TryoutLevelBody& out) const noexcept {
        out.level = body.level;
        out.actorCount = body.actorCount;
        return out.bytes.TryAppend(body.bytes.View()).IsOk() &&
               out.types.TryAppend(body.types.View()).IsOk() &&
               out.subobjects.TryAppend(body.subobjects.View()).IsOk();
    }

    UniquePtr<World> edit;
    TryoutLevelBody body;
    bool ready = false;
};

TryoutStartArgs SessionArgs(uint32 id) noexcept {
    TryoutStartArgs args;
    args.modules = &test::ProcessModules();
    args.registerModuleTypes = &RegisterSessionFixtures;
    args.fixedFrameDeltaSeconds = SessionFrameSeconds;
    args.gcWorkers = 0;
    args.sessionId = id;
    args.mapName = "SessionMain";
    args.game.timeStep = {SessionFrameSeconds, SessionMaxFrameSeconds, SessionMaxSubsteps};
    return args;
}

uint32 CountActors(World& world) noexcept {
    uint32 count = 0;
    world.ForEachActor([&](ObjectHandle) noexcept { ++count; });
    return count;
}

// 엔진 묶음을 시험 동안 하나 쥔다(STD175 — 셸이 쥐는 것과 같다).
struct EngineGroupHold {
    EngineGroupHold() noexcept {
        held = test::ProcessModules().StartEngineGroup().IsOk();
    }

    ~EngineGroupHold() {
        if (held) {
            test::ProcessModules().ShutdownEngineGroup();
        }
    }

    bool held = false;
};

} // namespace
} // namespace tryout_session_tests_file

using namespace tryout_session_tests_file;

TEST(TryoutSession_StartsStepsAndStops) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    TryoutSession session(env.allocator);
    CHECK(session.State() == TryoutState::Idle);
    CHECK(session.Step().Error() == ErrorCode::InvalidArgument);
    TryoutLevelBody body(env.allocator);
    REQUIRE(scene.Copy(body));
    // Tryout Engine은 크래시 기록 단계를 바꾸지 않는다(STD180 3 — publishProcessState 거짓).
    const char* hostStage = platform::CurrentRunStage();
    REQUIRE(session.Start(SessionArgs(1), Move(body)));
    CHECK(platform::CurrentRunStage() == hostStage);
    CHECK(session.State() == TryoutState::Running);
    CHECK(session.Adoption().adopted.actors == SessionActors);
    CHECK(session.Adoption().removedActors == 1);
    REQUIRE(session.GetEngine() != nullptr);
    REQUIRE(session.GetEngine()->WorldCount() == 1);
    World* world = session.GetEngine()->WorldAt(0);
    REQUIRE(world != nullptr);
    CHECK(world->Kind() == WorldKind::Tryout);
    CHECK(CountActors(*world) >= SessionActors);

    // 다시 시작은 Busy다.
    TryoutLevelBody again(env.allocator);
    CHECK(session.Start(SessionArgs(1), Move(again)).Error() == ErrorCode::Busy);

    for (uint32 frame = 0; frame < SessionFrames; ++frame) {
        REQUIRE(session.Step());
    }

    CHECK(session.Frames() == SessionFrames);
    CHECK(session.GetEngine()->Time().frameIndex == SessionFrames);
    CHECK(platform::CurrentRunStage() == hostStage);
    // 편집 World는 그대로다(Tryout은 사본만 돌린다).
    CHECK(CountActors(*scene.edit) == SessionActors + 1);

    // 끝내기는 표시만 하고 다음 Step이 Engine을 끝낸다.
    session.RequestStop();
    CHECK(session.State() == TryoutState::Running);
    REQUIRE(session.Step());
    CHECK(session.State() == TryoutState::Stopped);
    CHECK(session.GetEngine() == nullptr);
    CHECK(session.Step());
    CHECK(session.SetPaused(true).Error() == ErrorCode::InvalidArgument);
}

TEST(TryoutSession_PauseAndSingleStep) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    TryoutSession session(env.allocator);
    TryoutLevelBody body(env.allocator);
    REQUIRE(scene.Copy(body));
    REQUIRE(session.Start(SessionArgs(2), Move(body)));
    World* world = session.GetEngine()->WorldAt(0);
    REQUIRE(world != nullptr);
    REQUIRE(session.Step());

    // pause 아닐 때 한 프레임 진행은 거부된다(GameClock 규칙).
    CHECK(session.RequestSingleStep().Error() == ErrorCode::InvalidArgument);
    REQUIRE(session.SetPaused(true));
    CHECK(session.IsPaused() && world->IsPaused());
    const double paused = world->Clock().GameTimeSeconds();
    REQUIRE(session.Step());
    REQUIRE(session.Step());
    CHECK(world->Clock().GameTimeSeconds() == paused);

    CHECK(!world->LastStep().singleStep && world->LastStep().fixedSteps == 0);

    // 한 프레임 진행은 정확히 한 step이다(그 프레임만 디버그 단일 스텝이고 고정 스텝 하나).
    REQUIRE(session.RequestSingleStep());
    REQUIRE(session.Step());
    const double stepped = world->Clock().GameTimeSeconds();
    CHECK(world->LastStep().singleStep && world->LastStep().fixedSteps == 1);
    CHECK(stepped > paused);
    REQUIRE(session.Step());
    CHECK(!world->LastStep().singleStep && world->LastStep().fixedSteps == 0);
    CHECK(world->Clock().GameTimeSeconds() == stepped);

    REQUIRE(session.SetPaused(false));
    REQUIRE(session.Step());
    CHECK(world->Clock().GameTimeSeconds() > stepped);
    session.RequestStop();
    REQUIRE(session.Step());
    CHECK(session.State() == TryoutState::Stopped);
}

// 에디터 Pause·Resume은 디버그 pause라서 게임이 스스로 건 pause를 풀지 않는다(엔진 런타임 5.1절,
// Strata 35장 ST10c 주의 해소).
TEST(TryoutSession_EditorResumeKeepsGamePause) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    TryoutSession session(env.allocator);
    TryoutLevelBody body(env.allocator);
    REQUIRE(scene.Copy(body));
    REQUIRE(session.Start(SessionArgs(2), Move(body)));
    World* world = session.GetEngine()->WorldAt(0);
    REQUIRE(world != nullptr);
    REQUIRE(session.Step());

    // 게임이 pause한 World에 에디터 Pause → Resume을 해도 게임 pause는 남는다.
    world->SetPaused(true);
    REQUIRE(session.SetPaused(true));
    CHECK(world->IsGamePaused() && world->IsDebugPaused());
    REQUIRE(session.SetPaused(false));
    CHECK(world->IsPaused() && world->IsGamePaused() && !world->IsDebugPaused());
    const double held = world->Clock().GameTimeSeconds();
    REQUIRE(session.Step());
    CHECK(world->Clock().GameTimeSeconds() == held);

    // 에디터 Pause 중 디버그 pause가 빠진 World(그 뒤 열린 World와 같은 처지)는 Step이 다시 건다 —
    // 게임 pause가 걸려 있어도 그렇다. 그래서 게임이 pause를 풀어도 에디터 Pause 동안은 멈춘다.
    REQUIRE(session.SetPaused(true));
    world->SetDebugPaused(false);
    REQUIRE(session.Step());
    CHECK(world->IsDebugPaused());
    world->SetPaused(false);
    REQUIRE(session.Step());
    CHECK(world->IsPaused() && world->Clock().GameTimeSeconds() == held);

    // 한 프레임 진행은 게임 pause가 다시 걸려 있어도 한 프레임을 흐른다.
    world->SetPaused(true);
    REQUIRE(session.RequestSingleStep());
    REQUIRE(session.Step());
    CHECK(world->LastStep().singleStep && world->Clock().GameTimeSeconds() > held);
    const double stepped = world->Clock().GameTimeSeconds();

    // 에디터 Resume 뒤에도 게임 pause로 멈춰 있고, 게임이 풀어야 흐른다.
    REQUIRE(session.SetPaused(false));
    REQUIRE(session.Step());
    CHECK(world->Clock().GameTimeSeconds() == stepped);
    world->SetPaused(false);
    REQUIRE(session.Step());
    CHECK(world->Clock().GameTimeSeconds() > stepped);
    session.RequestStop();
    REQUIRE(session.Step());
    CHECK(session.State() == TryoutState::Stopped);
}

TEST(TryoutSession_StartFailuresClean) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);
    const usize users = test::ProcessModules().EngineGroupUsers();

    // 로더 없음.
    {
        TryoutSession session(env.allocator);
        TryoutStartArgs args = SessionArgs(3);
        args.modules = nullptr;
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        CHECK(session.Start(Move(args), Move(body)).Error() == ErrorCode::InvalidArgument);
        CHECK(session.State() == TryoutState::Failed && session.GetEngine() == nullptr);
    }

    // Tryout Engine에 fixture 모듈 타입이 없으면 편입이 NotFound로 실패하고 Engine을 정리한다.
    {
        TryoutSession session(env.allocator);
        TryoutStartArgs args = SessionArgs(4);
        args.registerModuleTypes = nullptr;
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        CHECK(session.Start(Move(args), Move(body)).Error() == ErrorCode::NotFound);
        CHECK(session.State() == TryoutState::Failed && session.GetEngine() == nullptr);
        CHECK(session.Step());
    }

    // 손상 본문.
    {
        TryoutSession session(env.allocator);
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        REQUIRE(body.bytes.TryResize(body.bytes.Size() / 2));
        CHECK(session.Start(SessionArgs(5), Move(body)).Error() == ErrorCode::CorruptData);
        CHECK(session.Diagnostic() == AssetDiagnosticCode::CorruptPackage);
        CHECK(session.State() == TryoutState::Failed && session.GetEngine() == nullptr);
    }

    CHECK(test::ProcessModules().EngineGroupUsers() == users);
}

// 게임이 Engine::RequestExit를 부르면 세션이 끝내기 요청으로 보고 다음 Step이 끝낸다(UE PIE
// quit → RequestEndPlayMap).
TEST(TryoutSession_GameExitStops) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    TryoutSession session(env.allocator);
    TryoutLevelBody body(env.allocator);
    REQUIRE(scene.Copy(body));
    REQUIRE(session.Start(SessionArgs(6), Move(body)));
    REQUIRE(session.Step());
    session.GetEngine()->RequestExit();
    REQUIRE(session.Step());
    CHECK(session.State() == TryoutState::Running);
    REQUIRE(session.Step());
    CHECK(session.State() == TryoutState::Stopped && session.GetEngine() == nullptr);
}

TEST(TryoutSession_RepeatedPlayStopLeavesNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);
    const usize users = test::ProcessModules().EngineGroupUsers();

    uint32 stopped = 0;
    for (uint32 round = 0; round < PlayStopRounds; ++round) {
        TryoutSession session(env.allocator);
        TryoutLevelBody body(env.allocator);
        if (!scene.Copy(body) || !session.Start(SessionArgs(round + 1), Move(body)) ||
            !session.Step()) {
            break;
        }

        session.RequestStop();
        if (!session.Step() || session.State() != TryoutState::Stopped) {
            break;
        }

        ++stopped;
    }

    CHECK(stopped == PlayStopRounds);
    CHECK(test::ProcessModules().EngineGroupUsers() == users);
}

#endif
