#include "EditorAssetSessionTestSupport.h"
#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <Gameplay/GameInstanceClient.h>
#include <HostConfig/HostSettings.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/CrashReporting.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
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

namespace {

// 모듈 없는 Sparks 프로그램 목록이다(목록 읽기·Subsystem 연결만 본다 — 모듈 실행은 ScriptGame
// 시험).
constexpr StringView EmptySparksProgram = "{\"format\": 1, \"modules\": []}\n";
// 읽지 못하는 목록이다(형식 번호 없음).
constexpr StringView BrokenSparksProgram = "{\"modules\": []}\n";

// 시험 프로그램 목록 파일이다(현재 폴더 아래 `rocks-tryout-sparks-<tag>-<pid>/
// Program.sparkprogram.json` — 끝나면 지운다).
struct TryoutSparksProgram {
    TryoutSparksProgram(const char* tag, StringView content) noexcept {
        const int rootCount = snprintf(root, sizeof(root), "rocks-tryout-sparks-%s-%u", tag,
                                       static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = rootCount > 0 ? static_cast<usize>(rootCount) : 0;
        const int fileCount = snprintf(file, sizeof(file), "%s/Program.sparkprogram.json", root);
        fileBytes = fileCount > 0 ? static_cast<usize>(fileCount) : 0;
        platform::FileSystem& files = platform::PhysicalFileSystem();
        if (rootBytes == 0 || rootBytes >= sizeof(root) || fileBytes == 0 ||
            fileBytes >= sizeof(file) || !platform::MakeDirectoryTree(files, root, rootBytes)) {
            return;
        }

        made = true;
        platform::File list;
        written = list.Open(files, file, fileBytes, platform::FileOpenMode::CreateAlways) &&
                  list.WriteAll(content.Data(), content.ByteCount()).status && list.Close();
    }

    ~TryoutSparksProgram() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        }
    }

    StringView File() const noexcept {
        return StringView(file, fileBytes);
    }

    char root[96] = {};
    usize rootBytes = 0;
    char file[160] = {};
    usize fileBytes = 0;
    bool made = false;
    bool written = false;
};

} // namespace

// Tryout이 Sparks 프로그램을 돌리는 연결이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D1):
// 봉인 전 Session 대입으로 넣은 `script.program_file`을 ScriptGameSubsystem이 읽고, ScriptWorld
// 모듈이 World catalog로 준 서비스가 모듈 Subsystem을 쓰는 Tryout World에 생겨 session에 묶인다.
// ScriptGame이 없는 Tryout(같은 catalog)에는 서비스가 생기지 않는다.
TEST(TryoutSession_RunsSparksProgram) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);
    TryoutSparksProgram program("empty", EmptySparksProgram);
    REQUIRE(program.written);

    HostSettings settings(env.allocator);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.processDefault = false;
    REQUIRE(settings.Initialize(options));
    REQUIRE(settings.Context().AddAssignment(config::ConfigLayer::Session, "tryout-sparks-test",
                                             "script.program_file", program.File()));
    REQUIRE(settings.CompleteStartup());

    const EngineSubsystemType engineSubsystems[] = {ScriptGameSubsystem::Type()};
    {
        TryoutSession session(env.allocator);
        TryoutStartArgs args = SessionArgs(7);
        args.settings = &settings.Context();
        args.subsystems = Span<const EngineSubsystemType>(engineSubsystems);
        args.game.moduleSubsystems = true;
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        REQUIRE(session.Start(Move(args), Move(body)));
        Engine* engine = session.GetEngine();
        REQUIRE(engine != nullptr);
        auto* script = engine->GetSubsystem<ScriptGameSubsystem>();
        REQUIRE(script != nullptr);
        CHECK(script->ProgramFile() == program.File());
        REQUIRE(script->CurrentProgram() != nullptr);
        REQUIRE(engine->WorldCount() == 1);
        World* world = engine->WorldAt(0);
        REQUIRE(world != nullptr);
        CHECK(world->GetSubsystem<ScriptWorldSubsystem>() != nullptr);
        CHECK(script->Session().BoundWorld() == world);
        REQUIRE(session.Step());
        session.RequestStop();
        REQUIRE(session.Step());
        CHECK(session.State() == TryoutState::Stopped);
    }

    // ScriptGame 없는 Tryout은 같은 catalog에서도 스크립트 서비스를 만들지 않는다(바깥 session
    // 없음).
    {
        TryoutSession session(env.allocator);
        TryoutStartArgs args = SessionArgs(8);
        args.settings = &settings.Context();
        args.game.moduleSubsystems = true;
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        REQUIRE(session.Start(Move(args), Move(body)));
        REQUIRE(session.GetEngine() != nullptr);
        REQUIRE(session.GetEngine()->WorldCount() == 1);
        CHECK(session.GetEngine()->WorldAt(0)->GetSubsystem<ScriptWorldSubsystem>() == nullptr);
        session.RequestStop();
        REQUIRE(session.Step());
        CHECK(session.State() == TryoutState::Stopped);
    }
}

// RunFrame 안에서 세션의 FindEngineSubsystem을 불러 결과를 남기는 시험 Engine Subsystem이다.
class TryoutFindProbeSubsystem final : public EngineSubsystem {
public:
    static EngineSubsystemType Type() noexcept {
        EngineSubsystemType type;
        type.key = SubsystemKeyOf<TryoutFindProbeSubsystem>();
        type.name = "TryoutFindProbe";
        type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
            auto created = UniquePtr<TryoutFindProbeSubsystem>::TryMake(allocator);
            if (!created) {
                return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
            }

            return Result<UniquePtr<EngineSubsystem>>::Success(
                UniquePtr<EngineSubsystem>(Move(created.Value())));
        };
        return type;
    }

    void OnFrameBegin(Engine&) noexcept override {
        if (session != nullptr) {
            auto found = session->FindEngineSubsystem<TryoutFindProbeSubsystem>();
            inFrame = found ? ErrorCode::None : found.Error();
            ++frames;
        }
    }

    // 프레임 안에서 부를 세션과 그 결과다(시험 한 개가 쓴다).
    inline static const TryoutSession* session = nullptr;
    inline static ErrorCode inFrame = ErrorCode::None;
    inline static uint32 frames = 0;
};

// 셸이 세션 Engine의 Subsystem을 찾는다(32.93절 f-D4): 시작 전 WrongContext, Running이면 찾음·없는
// 키 NotFound, RunFrame 안 Busy, 끝난 뒤 WrongContext.
TEST(TryoutSession_FindEngineSubsystem) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    TryoutSession session(env.allocator);
    auto early = session.FindEngineSubsystem<TryoutFindProbeSubsystem>();
    CHECK(!early && early.Error() == ErrorCode::WrongContext);

    const EngineSubsystemType engineSubsystems[] = {TryoutFindProbeSubsystem::Type()};
    TryoutStartArgs args = SessionArgs(10);
    args.subsystems = Span<const EngineSubsystemType>(engineSubsystems);
    TryoutLevelBody body(env.allocator);
    REQUIRE(scene.Copy(body));
    REQUIRE(session.Start(Move(args), Move(body)));
    auto found = session.FindEngineSubsystem<TryoutFindProbeSubsystem>();
    REQUIRE(found);
    CHECK(found.Value() == session.GetEngine()->GetSubsystem<TryoutFindProbeSubsystem>());
    auto missing = session.FindEngineSubsystem(SubsystemKeyOf<ScriptGameSubsystem>());
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);

    TryoutFindProbeSubsystem::session = &session;
    TryoutFindProbeSubsystem::inFrame = ErrorCode::None;
    TryoutFindProbeSubsystem::frames = 0;
    REQUIRE(session.Step());
    TryoutFindProbeSubsystem::session = nullptr;
    CHECK(TryoutFindProbeSubsystem::frames == 1);
    CHECK(TryoutFindProbeSubsystem::inFrame == ErrorCode::Busy);

    session.RequestStop();
    REQUIRE(session.Step());
    CHECK(session.State() == TryoutState::Stopped);
    auto late = session.FindEngineSubsystem<TryoutFindProbeSubsystem>();
    CHECK(!late && late.Error() == ErrorCode::WrongContext);
}

// 설정한 목록을 읽지 못하면 Tryout이 시작하지 않는다(ScriptGameSubsystem Initialize 실패 — e-D6,
// 32.93절 f-D1 "깨진 목록").
TEST(TryoutSession_BrokenSparksProgramFailsTheStart) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);
    TryoutSparksProgram program("broken", BrokenSparksProgram);
    REQUIRE(program.written);

    HostSettings settings(env.allocator);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.processDefault = false;
    REQUIRE(settings.Initialize(options));
    REQUIRE(settings.Context().AddAssignment(config::ConfigLayer::Session, "tryout-sparks-test",
                                             "script.program_file", program.File()));
    REQUIRE(settings.CompleteStartup());

    const EngineSubsystemType engineSubsystems[] = {ScriptGameSubsystem::Type()};
    TryoutSession session(env.allocator);
    TryoutStartArgs args = SessionArgs(9);
    args.settings = &settings.Context();
    args.subsystems = Span<const EngineSubsystemType>(engineSubsystems);
    args.game.moduleSubsystems = true;
    TryoutLevelBody body(env.allocator);
    REQUIRE(scene.Copy(body));
    CHECK(!session.Start(Move(args), Move(body)));
    CHECK(session.GetEngine() == nullptr);
    CHECK(session.State() != TryoutState::Running);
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
