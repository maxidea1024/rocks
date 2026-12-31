#include "EditorAssetSessionTestSupport.h"
#include "TryoutSessionTestSupport.h"
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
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
#include <Tags/NativeTag.h>
#include <Tags/TagDictionaryBuilder.h>
#include <TestSupport/Test.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Tryout 세션 시험이다(Docs/Design/RocksStrata/35-Tryout.ko.md 35.8절 ST10b2·ST10c — 전체 계획
// 22.6절 PI02·PI06). 편집 World의 레벨 본문으로 세션을 시작하면 Engine 하나가 Tryout World를 열고
// 편입하며, Step이 프레임을 돌리고 Stop이 Engine을 끝낸다. pause 중 한 프레임 진행은 게임 시간을
// 정확히 한 step만 옮긴다. 시작 실패는 Failed와 정리, Play/Stop 반복 뒤 Engine이 남지 않는다.
#if ROCKS_WITH_EDITOR_DATA
namespace rocks::tryout_session_tests_file {

using namespace rocks::tryout_session_test;
using asset_test::AssetEnv;
using editor::TryoutSession;
using editor::TryoutStartArgs;
using editor::TryoutState;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

namespace {

// 시작 뒤 돌릴 프레임 수다.
constexpr uint32 SessionFrames = 5;
// Play/Stop 반복 수다(PI06).
constexpr uint32 PlayStopRounds = 1000;

// WorldSettings(Level마다 하나 — Docs/Design/WorldSettings 2.3절)를 뺀 Actor 수다.
uint32 CountActors(World& world) noexcept {
    uint32 count = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (!world.Resolve<WorldSettings>(actor)) {
            ++count;
        }
    });
    return count;
}

} // namespace
} // namespace rocks::tryout_session_tests_file

using namespace rocks;
using namespace rocks::tryout_session_tests_file;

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
    // 복제 본문의 WorldSettings 하나가 더 편입된다.
    CHECK(session.Adoption().adopted.actors == SessionActors + 1);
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
    CHECK(!session.WillStop());
    session.RequestStop();
    CHECK(session.State() == TryoutState::Running && session.WillStop());
    REQUIRE(session.Step());
    CHECK(session.State() == TryoutState::Stopped && !session.WillStop());
    CHECK(session.GetEngine() == nullptr);
    CHECK(session.Step());
    CHECK(session.SetPaused(true).Error() == ErrorCode::InvalidArgument);
}

// 셸 태그 사전(Docs/Design/RocksStrata 40.12절 SN1b): TryoutStartArgs::tags를 Engine이 빌려
// Tryout World까지 같은 사전이고, 세션이 끝나도 결합은 셸 몫으로 남는다.
TEST(TryoutSession_BorrowsShellTagDictionary) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    tags::TagDictionaryBuilder builder(env.allocator);
    REQUIRE(builder.TryAddRegisteredNatives());
    REQUIRE(builder.TryAddText(R"({ tags: [ { name: "Shell.Only" } ] })", "Shell.json5"));
    tags::TagDictionary dictionary(env.allocator);
    StringBuilder<256> report(env.allocator);
    REQUIRE(builder.TryBuild(dictionary, report));
    // REQUIRE로 일찍 끝나도 결합을 푼다(전역 결합 목록에 해제된 사전이 남지 않게).
    struct TryoutTagBindGuard {
        ~TryoutTagBindGuard() noexcept {
            tags::UnbindNativeTags(dictionary);
        }

        const tags::TagDictionary& dictionary;
    } guard{dictionary};
    REQUIRE(tags::BindNativeTags(dictionary).bound);
    {
        TryoutSession session(env.allocator);
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        TryoutStartArgs args = SessionArgs(3);
        args.tags = &dictionary;
        REQUIRE(session.Start(Move(args), Move(body)));
        REQUIRE(session.GetEngine() != nullptr);
        CHECK(&session.GetEngine()->Tags() == &dictionary);
        World* world = session.GetEngine()->WorldAt(0);
        REQUIRE(world != nullptr);
        CHECK(world->Tags() == &dictionary);
        session.RequestStop();
        REQUIRE(session.Step());
        CHECK(session.GetEngine() == nullptr);
    }

    CHECK(tags::IsNativeTagsBound(dictionary));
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

// 주 Level 본문의 prepare·populate(Docs/Design/WorldSettings 4.4절 7 — WT3, Strata 40.20절 TRP1):
// 본문이 편집 World의 주 Level이면 세션이 PrepareTryoutLevel로 준비해 주 예약하므로 Director 선택이
// 복제 본문 WorldSettings의 directorOverride를 본다 — GameDirector가 아닌 override는 시작이
// InvalidArgument로 실패하고 Engine을 정리한다. override가 비면 주 Level로 편입되어 그
// WorldSettings가 유효 것이다. 주가 아닌 본문은 prepare 없이 바로 편입하므로 override를 쓰지
// 않는다.
TEST(TryoutSession_MainLevelOverrideDecidesDirector) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);
    const usize users = test::ProcessModules().EngineGroupUsers();
    ObjectHandle level;
    scene.edit->ForEachLevel([&](ObjectHandle candidate) noexcept {
        if (candidate != scene.edit->PersistentLevel()) {
            level = candidate;
        }
    });
    REQUIRE(!level.IsNull());
    const ObjectHandle settings = scene.edit->LevelWorldSettings(level);
    REQUIRE(!settings.IsNull());
    const auto encode = [&](TypeId director, bool main, TryoutLevelBody& body) noexcept {
        auto written =
            scene.edit->With<WorldSettings>(settings, [director](WorldSettings& value) noexcept {
                value.directorOverride = ClassRef<Actor>(director);
            });
        // 편집 World의 주 Level이었는지는 복사 표시다(시험 편집 레벨은 CreateLevel이라 주가
        // 아니다).
        const bool encoded = written && SyncLevelsForTryout(*scene.edit) &&
                             EncodeLevelForTryout(env.allocator, *scene.edit, level, body);
        body.main = main;
        return encoded;
    };

    // 주 Level 본문 + GameDirector 아닌 override: Director 선택이 맵 값을 보고 거부한다.
    {
        TryoutSession session(env.allocator);
        TryoutLevelBody body(env.allocator);
        REQUIRE(encode(ObjectTypeIdOf<SaveActor>(), true, body));
        CHECK(session.Start(SessionArgs(6), Move(body)).Error() == ErrorCode::InvalidArgument);
        CHECK(session.State() == TryoutState::Failed && session.GetEngine() == nullptr);
    }

    // 주가 아닌 본문은 prepare 없이 편입한다 — override를 쓰지 않아 시작한다.
    {
        TryoutSession session(env.allocator);
        TryoutLevelBody body(env.allocator);
        REQUIRE(encode(ObjectTypeIdOf<SaveActor>(), false, body));
        REQUIRE(session.Start(SessionArgs(7), Move(body)));
        World* world = session.GetEngine()->WorldAt(0);
        REQUIRE(world != nullptr);
        CHECK(world->MainLevel().IsNull());
        CHECK(session.Adoption().adopted.actors == SessionActors + 1);
        session.RequestStop();
        REQUIRE(session.Step());
        CHECK(session.State() == TryoutState::Stopped);
    }

    // 주 Level 본문 + 빈 override: prepare가 준비하고 populate가 주 Level로 편입한다(제거 수는
    // prepare가, 편입 수는 populate가 채운다).
    {
        TryoutSession session(env.allocator);
        TryoutLevelBody body(env.allocator);
        REQUIRE(encode(TypeId{}, true, body));
        REQUIRE(session.Start(SessionArgs(8), Move(body)));
        World* world = session.GetEngine()->WorldAt(0);
        REQUIRE(world != nullptr);
        const ObjectHandle adopted = session.Adoption().adopted.level;
        CHECK(!adopted.IsNull() && world->MainLevel() == adopted);
        CHECK(world->WorldSettingsActor() == world->LevelWorldSettings(adopted));
        CHECK(world->ReservedMainLevel().IsNull());
        CHECK(session.Adoption().adopted.actors == SessionActors + 1);
        CHECK(session.Adoption().removedActors == 1);
        session.RequestStop();
        REQUIRE(session.Step());
        CHECK(session.State() == TryoutState::Stopped);
    }

    CHECK(test::ProcessModules().EngineGroupUsers() == users);
}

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
        // 셸처럼 설정 pool을 Engine이 빌린다(Docs/Design/RocksStrata 40.12절 SN1a).
        args.names = settings.Context().Names();
        args.subsystems = Span<const EngineSubsystemType>(engineSubsystems);
        args.game.moduleSubsystems = true;
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        REQUIRE(session.Start(Move(args), Move(body)));
        Engine* engine = session.GetEngine();
        REQUIRE(engine != nullptr);
        CHECK(&engine->Names() == settings.Context().Names());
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

    Result<void> Initialize(Engine&) noexcept override {
        if (stopping != nullptr) {
            stopping->RequestStop();
        }

        return Result<void>::Success();
    }

    void OnFrameBegin(Engine&) noexcept override {
        if (session != nullptr) {
            auto found = session->FindEngineSubsystem<TryoutFindProbeSubsystem>();
            inFrame = found ? ErrorCode::None : found.Error();
            ++frames;
        }
    }

    // 프레임 안에서 부를 세션과 그 결과다(시험 한 개가 쓴다).
    inline static TryoutSession* session = nullptr;
    // 시작하는 가운데 끝내기를 요청할 세션이다.
    inline static TryoutSession* stopping = nullptr;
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

// 시작하는 가운데 온 끝내기 요청은 시작을 마친 뒤 첫 Step이 처리한다. 프레임은 돌지 않는다. 시작
// 전의 요청은 남지 않는다.
TEST(TryoutSession_StopRequestedWhileStarting) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);
    const EngineSubsystemType engineSubsystems[] = {TryoutFindProbeSubsystem::Type()};
    for (const bool during : {false, true}) {
        TryoutSession session(env.allocator);
        session.RequestStop();
        TryoutStartArgs args = SessionArgs(11);
        args.subsystems = Span<const EngineSubsystemType>(engineSubsystems);
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        TryoutFindProbeSubsystem::stopping = during ? &session : nullptr;
        const bool started = static_cast<bool>(session.Start(Move(args), Move(body)));
        TryoutFindProbeSubsystem::stopping = nullptr;
        REQUIRE(started);
        CHECK(session.State() == TryoutState::Running);
        REQUIRE(session.Step());
        CHECK(session.State() == (during ? TryoutState::Stopped : TryoutState::Running));
        CHECK(session.Frames() == (during ? 0u : 1u));
        if (!during) {
            session.RequestStop();
            REQUIRE(session.Step());
            CHECK(session.State() == TryoutState::Stopped);
        }
    }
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
    CHECK(session.State() == TryoutState::Running && session.WillStop());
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
