#include "../Private/Tryout/TryoutCellSource.h"
#include "EditorLevelSessionTestSupport.h"
#include "TryoutSessionTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <Engine/Engine.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <World/SceneComponent.generated.h>
#include <World/Streaming/IStreamingSourceProvider.h>
#include <World/Streaming/StreamingSource.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

// Tryout World의 셀 스트리밍 시험이다(Docs/Design/WorldStreaming 4.12절·5.5절 WS6): 세션이
// 스트리밍 레벨을 셀로 나눠 플레이어 둘레부터 읽고, 한 프레임에 한 셀만 해석하고, 시작한 뒤의
// 편집이 섞이지 않고, 스크립트를 다시 읽으면 셀을 다시 뜨고, 끄면 레벨을 통째로 편입한다.
#if ROCKS_WITH_EDITOR_DATA
namespace rocks::tryout_streaming_tests_file {

using namespace editor_level_session_test;
using editor::TryoutPlaySettings;
using editor::TryoutSession;
using editor::TryoutStartArgs;
using editor::TryoutState;
using tryout_session_test::EngineGroupHold;
using tryout_session_test::SessionArgs;

namespace {

constexpr int32 TestCellSize = 1000;
constexpr int32 TestLoadingRange = 1500;
// 플레이어는 원점에서 시작한다. 멀리 있는 셋은 원점의 로드 범위 밖이다.
constexpr double HomeX = 100.0;
constexpr double FarX[] = {20100.0, 21100.0, 22100.0};
constexpr uint32 FarCells = 3;
constexpr uint32 AllCells = FarCells + 1;
constexpr int32 HomeScore = 100;
constexpr int32 FirstFarScore = 1;
constexpr int32 AlwaysScore = 50;
constexpr int32 LaterScore = 900;

class PointSource final : public IStreamingSourceProvider {
public:
    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override {
        StreamingSource source(out.GetAllocator());
        source.location = location;
        return out.TryPushBack(Move(source));
    }

    ObjectHandle StreamingSourceOwner() const noexcept override {
        return {};
    }

    bool ReplacesPlayerViews() const noexcept override {
        return replacesPlayers;
    }

    Vec3d location{FarX[1], 0.0, 0.0};
    bool replacesPlayers = false;
};

// 게임 World를 만들 때마다 source를 등록하는 호스트다(게임 화면이 하는 일).
class SourceHooks final : public EngineLoopHooks {
public:
    explicit SourceHooks(PointSource& source) noexcept : source_(source) {
    }

    void OnWorldCreated(Engine&, World& world) noexcept override {
        CHECK(world.AddStreamingSourceProvider(source_));
    }

private:
    PointSource& source_;
};

// 스트리밍 레벨 하나를 연 편집기와 그 Tryout 세션이다. Actor는 원점 셀 하나, 먼 셀 셋, 늘 읽는
// 것 하나다.
struct StreamedTryout {
    explicit StreamedTryout(AssetEnv& env) noexcept
        : editor(env), body(env.allocator), session(env.allocator) {
        if (!group.held || !editor.Start(env) || !editor.levels->Open(FixedId(MainLevelId))) {
            return;
        }

        World& world = *editor.levels->GetWorld();
        auto enabled = world.With<WorldSettings>(
            world.LevelWorldSettings(editor.levels->Level()), [](WorldSettings& value) noexcept {
                value.streaming.enabled = true;
                value.streaming.mainGrid.cellSize = TestCellSize;
                value.streaming.mainGrid.loadingRange = TestLoadingRange;
            });
        home = Place(HomeX, HomeScore);
        for (uint32 index = 0; index < FarCells; ++index) {
            distant[index] = Place(FarX[index], FirstFarScore + static_cast<int32>(index));
        }

        const ObjectHandle always = editor.Spawn();
        ready = enabled.IsOk() && !home.IsNull() && !distant[0].IsNull() && !distant[1].IsNull() &&
                !distant[2].IsNull() && !always.IsNull() && editor.SetScore(always, AlwaysScore);
    }

    ~StreamedTryout() {
        if (attached) {
            CHECK(GameWorld()->RemoveStreamingSourceProvider(source));
        }

        if (session.State() == TryoutState::Running) {
            session.RequestStop();
            CHECK(session.Step());
        }
    }

    ObjectHandle Place(double x, int32 score) noexcept {
        const ObjectHandle actor = editor.Spawn();
        const ObjectHandle root = actor.IsNull() ? ObjectHandle{} : editor.GiveRoot(actor);
        if (root.IsNull() || !editor.SetScore(actor, score)) {
            return {};
        }

        auto moved = editor.levels->GetWorld()->With<SceneComponent>(
            root, [x](SceneComponent& value) noexcept {
                return value.SetRelativeLocation(Vec3d(x, 0.0, 0.0));
            });
        return moved ? actor : ObjectHandle{};
    }

    // 셸처럼 뜬다. streamed가 거짓이면 설정을 끈 것이다.
    bool Encode(bool streamed) noexcept {
        World& world = *editor.levels->GetWorld();
        const ObjectHandle level = editor.levels->Level();
        if (!SyncLevelsForTryout(world) ||
            !EncodeLevelForTryout(editor.allocator, world, level, body)) {
            return false;
        }

        return !streamed ||
               EncodeLevelStreamingForTryout(editor.allocator, world, level, editor.base.hooks,
                                             editor.base.session.Packages(), body);
    }

    // 조명 등록부는 늘 있다(에디터에서는 모듈이 넣는다). withSubsystem은 스트리밍할 Subsystem이다.
    bool Play(bool withSubsystem, EngineLoopHooks* hooks = nullptr) noexcept {
        static const WorldSubsystemType types[] = {
            LevelLightingRegistry::Type(), LevelLoader::Type(), WorldStreamingSubsystem::Type()};
        TryoutStartArgs args = SessionArgs(1);
        args.hooks = hooks;
        args.game.worldSubsystems = Span<const WorldSubsystemType>(types, withSubsystem ? 3 : 1);

        if (!session.Start(Move(args), Move(body))) {
            return false;
        }

        streaming = GameWorld()->GetSubsystem<WorldStreamingSubsystem>();
        return (streaming != nullptr) == withSubsystem;
    }

    bool Attach() noexcept {
        attached = GameWorld()->AddStreamingSourceProvider(source).IsOk();
        return attached;
    }

    World* GameWorld() const noexcept {
        return session.GetEngine()->WorldAt(0);
    }

    // x가 든 칸의 셀이다(없으면 셀 수).
    uint32 CellAt(double x) const noexcept {
        const Span<const StreamingCellInfo> cells = streaming->Cells();
        uint32 cell = 0;
        while (cell < cells.Size() &&
               (cells[cell].cellBounds.min.x > x || cells[cell].cellBounds.max.x <= x)) {
            ++cell;
        }

        return cell;
    }

    StreamingCellState StateAt(double x) const noexcept {
        return streaming->CellState(CellAt(x));
    }

    // 먼 셀 가운데 상태가 state인 것의 수다.
    uint32 CountFar(StreamingCellState state) const noexcept {
        uint32 count = 0;
        for (const double x : FarX) {
            count += StateAt(x) == state ? 1 : 0;
        }

        return count;
    }

    // 게임 World에 있는 score의 Actor 수다.
    uint32 CountScore(int32 score) const noexcept {
        World& world = *GameWorld();
        uint32 count = 0;
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            auto value =
                world.With<SaveActor>(actor, [](SaveActor& saved) noexcept { return saved.score; });
            count += value && value.Value() == score ? 1 : 0;
        });
        return count;
    }

    EngineGroupHold group;
    LevelScene editor;
    TryoutLevelBody body;
    PointSource source;
    SourceHooks sourceHooks{source};
    TryoutSession session;
    WorldStreamingSubsystem* streaming = nullptr;
    ObjectHandle home;
    ObjectHandle distant[FarCells];
    bool attached = false;
    bool ready = false;
};

// cell을 그 자리에서 준비하고 놓는다. 준비의 오류를 낸다.
ErrorCode PrepareNow(StreamingCellSource& source, uint32 cell) noexcept {
    if (auto started = source.StartPrepare(cell, LoadPriority::Normal); !started) {
        return started.Error();
    }

    if (auto finished = source.FinishPrepare(cell); !finished) {
        return finished.Error();
    }

    auto prepared = Result<PreparedLevel>::Failure(ErrorCode::NotReady);
    CHECK(source.TakePrepared(cell, prepared));
    return prepared ? ErrorCode::None : prepared.Error();
}

} // namespace

// 시작할 때 플레이어 둘레의 셀까지 읽고, 나머지는 한 프레임에 하나씩 가까운 것부터 읽는다.
TEST(TryoutStreaming_LoadsCellsAroundPlayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StreamedTryout tryout(env);
    REQUIRE(tryout.ready && tryout.Encode(true) && tryout.Play(true));
    CHECK(tryout.streaming->State() == WorldStreamingState::Running);
    REQUIRE(tryout.streaming->Cells().Size() == AllCells);
    // BeginPlay 전에 기다렸다.
    CHECK(tryout.StateAt(HomeX) == StreamingCellState::Activated);
    CHECK(tryout.CountScore(HomeScore) == 1 && tryout.CountScore(AlwaysScore) == 1);
    CHECK(tryout.CountFar(StreamingCellState::Unloaded) == FarCells);
    CHECK(tryout.CountScore(FirstFarScore) == 0);

    REQUIRE(tryout.Attach());
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Loading) == FarCells);
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Loading) == FarCells - 1);
    CHECK(tryout.StateAt(FarX[1]) == StreamingCellState::Activated);
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Loading) == FarCells - 2);
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Loading) == 0);
    // 편입은 프레임 시간 한도를 따르므로 마지막 셀은 다음 프레임일 수 있다.
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Activated) == FarCells);
    for (uint32 index = 0; index < FarCells; ++index) {
        CHECK(tryout.CountScore(FirstFarScore + static_cast<int32>(index)) == 1);
    }

    // 플레이어는 그대로라 원점 셀도 남는다. 소스를 떼면 먼 셀만 내린다.
    CHECK(tryout.StateAt(HomeX) == StreamingCellState::Activated);
    tryout.attached = false;
    REQUIRE(tryout.GameWorld()->RemoveStreamingSourceProvider(tryout.source));
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Unloaded) == FarCells);
    CHECK(tryout.StateAt(HomeX) == StreamingCellState::Activated);
}

// 조종을 놓은 화면으로 시작하면(RocksStrata 54장 STD397) 플레이어가 아니라 그 카메라 둘레의 셀을
// 기다린 뒤 시작한다. 잡으면 플레이어 둘레의 셀도 읽는다.
TEST(TryoutStreaming_StartsAroundTheReplacingView) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StreamedTryout tryout(env);
    tryout.source.replacesPlayers = true;
    REQUIRE(tryout.ready && tryout.Encode(true) && tryout.Play(true, &tryout.sourceHooks));
    CHECK(tryout.CountFar(StreamingCellState::Activated) == FarCells);
    CHECK(tryout.StateAt(HomeX) == StreamingCellState::Unloaded);
    CHECK(tryout.CountScore(HomeScore) == 0 && tryout.CountScore(AlwaysScore) == 1);

    tryout.source.replacesPlayers = false;
    tryout.GameWorld()->RequestStreamingBlock(StreamingBlockScope::AllCells);
    REQUIRE(tryout.session.Step());
    CHECK(tryout.StateAt(HomeX) == StreamingCellState::Activated);
    CHECK(tryout.CountFar(StreamingCellState::Activated) == FarCells);
}

// 걸린 셀을 그 자리에서 기다릴 수 있고, 벗어난 셀은 거둔다.
TEST(TryoutStreaming_BlocksAndCancels) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StreamedTryout tryout(env);
    REQUIRE(tryout.ready && tryout.Encode(true) && tryout.Play(true) && tryout.Attach());
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Loading) == FarCells);
    tryout.source.location = Vec3d(HomeX, 0.0, 0.0);
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Unloaded) == FarCells);
    CHECK(tryout.streaming->Stats().cancelledPrepares == FarCells);

    tryout.source.location = Vec3d(FarX[1], 0.0, 0.0);
    tryout.GameWorld()->RequestStreamingBlock(StreamingBlockScope::AllCells);
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Activated) == FarCells);
}

// 시작한 뒤 편집한 값은 나중에 읽는 셀에도 섞이지 않는다.
TEST(TryoutStreaming_KeepsLevelFromStart) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StreamedTryout tryout(env);
    REQUIRE(tryout.ready && tryout.Encode(true) && tryout.Play(true));
    REQUIRE(tryout.editor.SetScore(tryout.distant[1], LaterScore));
    REQUIRE(tryout.Attach());
    tryout.GameWorld()->RequestStreamingBlock(StreamingBlockScope::AllCells);
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Activated) == FarCells);
    CHECK(tryout.CountScore(FirstFarScore + 1) == 1);
    CHECK(tryout.CountScore(LaterScore) == 0);
}

// 스크립트를 다시 읽으면 준비한 셀을 놓고, 셀 본문을 다시 떠서 이어 읽는다.
TEST(TryoutStreaming_RereadsCellsAfterReload) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StreamedTryout tryout(env);
    REQUIRE(tryout.ready && tryout.Encode(true) && tryout.Play(true) && tryout.Attach());
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Loading) == FarCells);
    REQUIRE(tryout.GameWorld()->NotifyRegenerationPrepare());
    // 편입한 셀은 그대로다.
    CHECK(tryout.StateAt(HomeX) == StreamingCellState::Activated);
    tryout.GameWorld()->RequestStreamingBlock(StreamingBlockScope::AllCells);
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Activated) == FarCells);
    CHECK(tryout.streaming->Stats().failedCells == 0);
    for (uint32 index = 0; index < FarCells; ++index) {
        CHECK(tryout.CountScore(FirstFarScore + static_cast<int32>(index)) == 1);
    }
}

// 셀 본문은 스크립트를 다시 읽을 때만 다시 뜬다. 다시 뜨지 못하면 모든 셀이 실패하고, 다음에 다시
// 읽을 때 또 해 본다.
TEST(TryoutStreaming_RecapturesCellsOnlyAfterReload) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StreamedTryout tryout(env);
    REQUIRE(tryout.ready && tryout.Encode(false) && tryout.Play(false));
    REQUIRE(tryout.Encode(true));
    World& world = *tryout.GameWorld();
    TryoutLevelCells cells(env.allocator);
    TryoutLevelAdoption report;
    REQUIRE(PrepareTryoutStreamingLevel(env.allocator, world, tryout.body, cells, report, nullptr));
    auto made = editor::TryoutCellSource::Create(env.allocator, world, tryout.body, Move(cells));
    REQUIRE(made);
    StreamingCellSource& source = *made.Value();
    CHECK(PrepareNow(source, 0) == ErrorCode::None);

    // 편집 본문을 읽을 수 없게 해도 떠 둔 셀은 그대로다.
    Array<uint8> bytes = Move(tryout.body.bytes);
    tryout.body.bytes.Clear();
    CHECK(PrepareNow(source, 0) == ErrorCode::None);

    REQUIRE(world.NotifyRegenerationPrepare());
    const ErrorCode failure = PrepareNow(source, 0);
    CHECK(failure != ErrorCode::None);
    CHECK(PrepareNow(source, 1) == failure);

    tryout.body.bytes = Move(bytes);
    CHECK(PrepareNow(source, 1) == failure);
    REQUIRE(world.NotifyRegenerationPrepare());
    for (uint32 cell = 0; cell < AllCells; ++cell) {
        CHECK(PrepareNow(source, cell) == ErrorCode::None);
    }
}

// 설정을 끄거나 스트리밍할 Subsystem이 없으면 레벨을 통째로 편입한다.
TEST(TryoutStreaming_LoadsWholeLevelWhenOff) {
    CHECK(TryoutPlaySettings{}.worldStreaming);
    for (const bool withSubsystem : {true, false}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        StreamedTryout tryout(env);
        REQUIRE(tryout.ready && tryout.Encode(!withSubsystem) && tryout.Play(withSubsystem));
        REQUIRE(tryout.session.Step());
        if (withSubsystem) {
            CHECK(tryout.streaming->State() == WorldStreamingState::Idle);
            CHECK(tryout.streaming->Cells().IsEmpty());
        }

        CHECK(tryout.CountScore(HomeScore) == 1 && tryout.CountScore(AlwaysScore) == 1);
        for (uint32 index = 0; index < FarCells; ++index) {
            CHECK(tryout.CountScore(FirstFarScore + static_cast<int32>(index)) == 1);
        }
    }
}

// 본문에 합친 레벨 인스턴스를 조명 등록부에 알린다. 스트리밍할 Subsystem이 없어 통째로 올려도
// 본문은 합친 것이다. 스트리밍을 끈 레벨에는 합친 것이 없다.
TEST(TryoutStreaming_TellsLightingEmbeddedInstances) {
    constexpr Guid Instance{0x54525949ull, 0x1ull};
    struct Case {
        bool isStreamed = false;
        bool hasSubsystem = false;
    };

    for (const auto [streamed, hasSubsystem] :
         {Case{true, true}, Case{true, false}, Case{false, true}}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        StreamedTryout tryout(env);
        REQUIRE(tryout.ready && tryout.Encode(streamed));
        if (streamed) {
            REQUIRE(tryout.body.streaming.embeddedInstances.TryPushBack(Instance));
        }

        REQUIRE(tryout.Play(hasSubsystem));
        auto* lighting = tryout.GameWorld()->GetSubsystem<LevelLightingRegistry>();
        REQUIRE(lighting != nullptr);
        REQUIRE(lighting->EmbeddedInstances().Size() == (streamed ? 1u : 0u));
        CHECK((!streamed || lighting->EmbeddedInstances()[0] == Instance));
    }
}

// 셀을 읽는 도중에 끝내도 남는 것이 없다.
TEST(TryoutStreaming_StopsWhileLoading) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StreamedTryout tryout(env);
    REQUIRE(tryout.ready && tryout.Encode(true) && tryout.Play(true) && tryout.Attach());
    REQUIRE(tryout.session.Step());
    CHECK(tryout.CountFar(StreamingCellState::Loading) == FarCells);
    tryout.attached = false;
    REQUIRE(tryout.GameWorld()->RemoveStreamingSourceProvider(tryout.source));
    tryout.session.RequestStop();
    REQUIRE(tryout.session.Step());
    CHECK(tryout.session.State() == TryoutState::Stopped);
}

} // namespace rocks::tryout_streaming_tests_file
#endif
