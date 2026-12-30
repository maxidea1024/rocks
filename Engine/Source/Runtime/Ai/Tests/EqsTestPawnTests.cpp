#include "AiCookedSceneSupport.h"
#include "EqsDrawTestSupport.h"

#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.generated.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/EqsDrawComponent.generated.h>
#include <Ai/Eqs/EqsDrawComponent.h>
#include <Ai/Eqs/EqsTestPawn.generated.h>
#include <Ai/Eqs/EqsTestPawn.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <TestSupport/Test.h>

// 레벨에 놓아 질의를 다듬는 Pawn의 시험이다(Docs/Design/AiRuntime 16장).
namespace rocks::eqs_test::test_pawn_file {

namespace {

namespace ai_cooked = test::ai_cooked;

constexpr uint64 ManagerContextHigh = 0x455153504157ull; // "EQSPAW"
constexpr uint64 CoverQuery = QueryIdBase + 560;
// 매니페스트에 없는 질의다.
constexpr uint64 MissingQuery = QueryIdBase + 561;
constexpr const char* LimitParam = "Limit";
constexpr const char* LimitKey = "LimitKey";
// 질의는 Pawn에서 x로 이만큼 떨어진 세 자리를 내고, 값이 하한보다 작은 자리를 거른다.
const Vec3d Offsets[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(200.0, 0.0, 0.0), Vec3d(300.0, 0.0, 0.0)};
const float ItemValues[] = {10.0f, 20.0f, 30.0f};
constexpr usize ItemCount = 3;
// 하한의 기본값과, 그때 지나는 자리의 수다.
constexpr float DefaultLimit = 15.0f;
constexpr usize DefaultValid = 2;
constexpr float HighLimit = 25.0f;
constexpr float LowLimit = 5.0f;
constexpr double PawnX = 1000.0;
// 시계를 읽을 때마다 가는 시간(초)과 프레임의 한도(ms)다. 프레임마다 자리 하나를 본다.
constexpr double SliceStep = 0.001;
constexpr float SliceLimitMs = 1.5f;
constexpr uint32 MaxFrames = 100;

constexpr const char* RequestFailed = "EQS test pawn query {Asset} could not be requested: {Error}";
constexpr const char* SubObjectPath =
    "EQS test pawn query {Asset} is not loaded: sub-object paths are not supported";
constexpr const char* KeyNotRead =
    "EQS test pawn can't read blackboard key {Key} for parameter {Param} of query [{Query}]; "
    "using its value";

using RecordRef = SharedPtr<const EnvQueryRecord>;

// 쿠킹한 질의 하나를 가진 AssetManager다.
struct CookedQuery {
    explicit CookedQuery(float limit = DefaultLimit, bool refreshable = false) noexcept
        : cooked(scene.env, ManagerContextHigh) {
        scene.packageKind = PackageKind::Cooked;
        cooked.refreshable = refreshable;
        const ObjectHandle query = scene.Query(CoverQuery - QueryIdBase);
        const ObjectHandle generator = scene.Points(query, Span<const Vec3d>(Offsets));
        auto* const points = scene.Get<ai_fixture::TestEqsGenerator>(generator);
        if (points == nullptr) {
            return;
        }

        points->around = GeneratedType<EnvQueryContextQuerier>::Id();
        const ObjectHandle option = scene.AddOption(query, generator);
        auto* const test = scene.TestData(scene.AddTest(
            query, option, EnvTestPurpose::FilterAndScore, Span<const float>(ItemValues)));
        if (test == nullptr || !test->floatValueMin.binding.Emplace<AiDataProviderQueryParams>(
                                   scene.registry.Types(), scene.env.allocator)) {
            return;
        }

        test->filterType = EnvTestFilterType::Minimum;
        test->floatValueMin.defaultValue = limit;
        test->floatValueMin.binding.Get<AiDataProviderQueryParams>()->paramName =
            scene.N(LimitParam);
        ready = cooked.Add(Move(scene.packages[0]), CoverQuery) && cooked.Publish();
    }

    EqsScene scene;
    ai_cooked::AiCookedScene cooked;
    bool ready = false;
};

struct PawnScene {
    explicit PawnScene(WorldKind kind = WorldKind::Editor, bool refreshable = false) noexcept
        : query(DefaultLimit, refreshable), world(kind) {
        ResetClock(0.0);
        if (!query.ready || !world.world) {
            return;
        }

        world.world->GetSubsystem<EnvQueryManager>()->SetTimeSource(&ClockSeconds);
        ready = world.world->GetSubsystem<ComponentAssetLoader>()
                    ->BindManager(*query.cooked.manager)
                    .IsOk();
    }

    // Pawn을 (PawnX, 0, 0)에 놓고 setup(EqsTestPawn&)을 부른다.
    template <class Setup>
    bool Spawn(Setup&& setup, uint64 asset = CoverQuery, StringView path = {}) noexcept {
        Transform at;
        at.translation = Vec3d(PawnX, 0.0, 0.0);
        auto spawned = world.world->SpawnActorDeferred<EqsTestPawn>(SpawnParams::At(at));
        if (!spawned) {
            return false;
        }

        pawn = spawned.Value();
        bool assigned = false;
        const auto set = world.world->With<EqsTestPawn>(pawn, [&](EqsTestPawn& value) noexcept {
            assigned = value.queryTemplate.TryAssign(asset_test::FixedId(asset), path).IsOk();
            draw = value.DrawComponentHandle();
            root = value.RootComponent();
            setup(value);
        });
        return set && assigned && world.world->FinishSpawning(pawn).IsOk();
    }

    bool Spawn() noexcept {
        return Spawn([](EqsTestPawn&) noexcept {});
    }

    // 질의가 로드되고 돌 때까지 돌린다.
    void Load() noexcept {
        world.Frame();
        CHECK(query.cooked.Settle());
        world.Frame();
    }

    template <class Function>
    void Edit(Function&& function) noexcept {
        CHECK(world.world->With<EqsTestPawn>(pawn, Forward<Function>(function)));
    }

    // Pawn의 하한을 limit으로 덮어쓴다. key가 비지 않으면 그 blackboard key에서 읽는다.
    void SetLimit(StringView name, float limit, StringView key = {}) noexcept {
        auto param = world.names.TryIntern(name);
        auto keyName = world.names.TryIntern(key.IsEmpty() ? StringView("Unused") : key);
        CHECK(param && keyName);
        Edit([&](EqsTestPawn& value) noexcept {
            value.queryConfig.Clear();
            auto added = value.queryConfig.TryEmplaceBack(world.allocator);
            CHECK(added);
            added.Value()->paramName = param.Value();
            added.Value()->value = limit;
            if (!key.IsEmpty()) {
                added.Value()->blackboardKey.selectedKeyName = keyName.Value();
            }
        });
    }

    void MoveTo(double x) noexcept {
        CHECK(world.world->With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
            CHECK(scene.SetRelativeLocation(Vec3d(x, 0.0, 0.0)));
        }));
    }

    // 지금 그리는 기록이다. 없으면 null이다.
    RecordRef Shown() noexcept {
        RecordRef record;
        CHECK(world.world->With<EqsDrawComponent>(
            draw, [&](EqsDrawComponent& value) noexcept { record = value.ShownRecord(); }));
        return record;
    }

    usize ValidCount() noexcept {
        const RecordRef record = Shown();
        return record ? record->validCount : 0;
    }

    // 첫 자리의 x다. 기록이 없으면 0이다.
    double FirstX() noexcept {
        const RecordRef record = Shown();
        if (!record || record->items.IsEmpty()) {
            return 0.0;
        }

        double first = 0.0;
        for (usize item = 0; item < record->items.Size(); ++item) {
            const Optional<Vec3d> at = record->ItemLocation(*world.world, item);
            CHECK(at.HasValue());
            if (at.HasValue() && (item == 0 || at.Value().x < first)) {
                first = at.Value().x;
            }
        }

        return first;
    }

    ai_bt_test::TreeLogs logs;
    LogInstallScope installed{logs.logs};
    // AssetManager가 World보다 오래 산다.
    CookedQuery query;
    DrawWorld world;
    ObjectHandle pawn;
    ObjectHandle draw;
    ObjectHandle root;
    bool ready = false;
};

} // namespace

// 게임을 시작하지 않아도 돌고, 고른 동안 그린다. 고르는 것만으로는 다시 돌지 않는다.
TEST(EqsPawn_RunsInTheEditor) {
    PawnScene s;
    REQUIRE(s.ready && s.Spawn());
    s.world.Frame();
    CHECK(!s.Shown());
    REQUIRE(s.query.cooked.Settle());
    s.world.Frame();
    const RecordRef record = s.Shown();
    REQUIRE(record);
    CHECK(record->validCount == DefaultValid && record->items.Size() == ItemCount);
    CHECK(record->testsRun == 1 && record->owner == s.pawn);
    CHECK(Near(s.FirstX(), PawnX + Offsets[0].x));
    CHECK(s.world.SphereCount() == 0);

    s.world.Select(s.root, true);
    s.world.Frame();
    CHECK(s.world.SphereCount() == ItemCount && s.world.LabelCount() == ItemCount);
    CHECK(s.Shown() == record);

    s.Edit([](EqsTestPawn& pawn) noexcept {
        pawn.drawLabels = false;
        pawn.drawFailedItems = false;
    });
    s.world.Frame();
    CHECK(s.world.SphereCount() == DefaultValid && s.world.LabelCount() == 0);
    // 그리는 방법만 바꾸면 다시 돌지 않는다.
    CHECK(s.Shown() == record);
}

// 무작위로 고르는 질의도 편집 World에서 끝난다.
TEST(EqsPawn_PicksARandomItemInTheEditor) {
    PawnScene s;
    REQUIRE(s.ready);
    CHECK(s.world.world->GetSubsystem<AiSystem>() != nullptr);
    REQUIRE(s.Spawn(
        [](EqsTestPawn& pawn) noexcept { pawn.queryingMode = EnvQueryRunMode::RandomBest25Pct; }));
    s.Load();
    const RecordRef record = s.Shown();
    REQUIRE(record);
    CHECK(record->singleResult && record->mode == EnvQueryRunMode::RandomBest25Pct);
    CHECK(record->testsRun == 1 && record->validCount > 0);
}

TEST(EqsPawn_OverridesParameters) {
    PawnScene s;
    REQUIRE(s.ready && s.Spawn());
    s.SetLimit(LimitParam, HighLimit);
    s.Load();
    CHECK(s.ValidCount() == 1);
    s.SetLimit(LimitParam, LowLimit);
    s.world.Frame();
    CHECK(s.ValidCount() == ItemCount);
    // 질의가 요구하지 않는 이름은 무시한다.
    s.SetLimit("Other", HighLimit);
    s.world.Frame();
    CHECK(s.ValidCount() == DefaultValid);
    s.Edit([](EqsTestPawn& pawn) noexcept { pawn.queryConfig.Clear(); });
    s.world.Frame();
    CHECK(s.ValidCount() == DefaultValid);
}

// key는 Pawn의 blackboard에서 읽는다. 읽을 수 없으면 알리고 값으로 돈다.
TEST(EqsPawn_ReadsBlackboardKeys) {
    PawnScene s;
    REQUIRE(s.ready && s.Spawn());
    s.SetLimit(LimitParam, LowLimit, LimitKey);
    s.Load();
    CHECK(s.ValidCount() == ItemCount);
    CHECK(s.logs.Count(LogLevel::Warning, KeyNotRead) == 1);

    ai_bt_test::TreeEnv boards;
    REQUIRE(boards.registered);
    const ObjectHandle board = boards.Board(7);
    REQUIRE(boards.AddKey(board, LimitKey, BlackboardKeyKind::Int));
    auto layout = BuildBlackboardLayout(boards.registry, boards.access, board, s.world.allocator);
    REQUIRE(layout);
    auto added = s.world.world->AddComponent<BlackboardComponent>(s.pawn);
    REQUIRE(added);
    REQUIRE(s.world.world->With<BlackboardComponent>(
        added.Value(), [&](BlackboardComponent& blackboard) noexcept {
            CHECK(blackboard.InitializeBlackboard(layout.Value()));
            CHECK(blackboard.SetValueAsInt(blackboard.KeyIdByText(LimitKey),
                                           static_cast<int32>(HighLimit)));
        }));
    // blackboard의 값이 바뀐 것은 다시 돌 까닭이 아니다. 옮기면 새 값으로 돈다.
    s.world.Frame();
    CHECK(s.ValidCount() == ItemCount);
    s.MoveTo(PawnX * 2.0);
    s.world.Frame();
    s.world.Frame();
    CHECK(s.ValidCount() == 1);
    CHECK(s.logs.Count(LogLevel::Warning, KeyNotRead) == 1);
}

TEST(EqsPawn_RerunsWhenSettingsChange) {
    PawnScene s;
    REQUIRE(s.ready && s.Spawn());
    s.Load();
    const RecordRef first = s.Shown();
    REQUIRE(first);
    s.world.Frame();
    CHECK(s.Shown() == first);
    s.Edit([](EqsTestPawn& pawn) noexcept { pawn.queryingMode = EnvQueryRunMode::SingleResult; });
    s.world.Frame();
    const RecordRef second = s.Shown();
    REQUIRE(second);
    CHECK(second != first && second->singleResult && !first->singleResult);
}

// 옮기는 동안에는 두고 멈추면 다시 돈다. rerunOnlyOnFinishedMove를 끄면 옮길 때마다 돈다.
TEST(EqsPawn_RerunsAfterAMove) {
    PawnScene s;
    REQUIRE(s.ready && s.Spawn());
    s.Load();
    const RecordRef first = s.Shown();
    REQUIRE(first);
    for (int32 step = 1; step <= 3; ++step) {
        s.MoveTo(PawnX + step);
        s.world.Frame();
        CHECK(s.Shown() == first);
    }

    s.world.Frame();
    CHECK(s.Shown() != first);
    CHECK(Near(s.FirstX(), PawnX + 3.0 + Offsets[0].x));

    s.Edit([](EqsTestPawn& pawn) noexcept { pawn.rerunOnlyOnFinishedMove = false; });
    s.MoveTo(PawnX * 2.0);
    s.world.Frame();
    CHECK(Near(s.FirstX(), PawnX * 2.0 + Offsets[0].x));
}

// 쉬는 편집 World에도 끝까지 갈 만큼만 프레임을 청한다(16.5절 9).
TEST(EqsPawn_AsksForEditorFrames) {
    PawnScene s;
    REQUIRE(s.ready && s.Spawn());
    s.Load();
    World& world = *s.world.world;
    const auto settle = [&s, &world]() noexcept {
        uint32 frames = 0;
        while (world.SubsystemsWantEditorFrame() && frames < MaxFrames) {
            s.world.Frame();
            ++frames;
        }

        return frames;
    };
    CHECK(settle() < MaxFrames);
    const RecordRef first = s.Shown();
    REQUIRE(first);
    CHECK(!world.HasPendingFrameUpdates());

    // 옮긴 것을 본 프레임 뒤에는 멈춘 것을 확인하고 돌릴 프레임과, 바뀐 그림을 낼 프레임이
    // 필요하다.
    s.MoveTo(PawnX + 1.0);
    s.world.Frame();
    CHECK(s.Shown() == first);
    CHECK(world.SubsystemsWantEditorFrame());
    CHECK(settle() == 2);
    CHECK(s.Shown() != first);

    // 그리는 방법만 바뀌어도 한 번 더 그린다.
    s.Edit([](EqsTestPawn& pawn) noexcept { pawn.drawLabels = !pawn.drawLabels; });
    s.world.Frame();
    CHECK(settle() == 1);

    // 시간이 모자라 덜 끝난 질의는 끝날 때까지다.
    ResetClock(SliceStep);
    s.Edit([](EqsTestPawn& pawn) noexcept { pawn.stepTimeLimitMs = SliceLimitMs; });
    s.world.Frame();
    const uint32 sliced = settle();
    CHECK(sliced > 2 && sliced < MaxFrames);
    REQUIRE(s.Shown());
    CHECK(s.Shown()->singleResult == first->singleResult);
}

TEST(EqsPawn_DrawsTheChosenStep) {
    PawnScene s;
    REQUIRE(s.ready);
    REQUIRE(s.Spawn([](EqsTestPawn& pawn) noexcept { pawn.stepToDraw = 0; }));
    s.Load();
    const RecordRef generated = s.Shown();
    REQUIRE(generated);
    CHECK(generated->testsRun == 0 && generated->validCount == ItemCount);
    s.world.Select(s.root, true);
    CHECK(s.world.SphereCount() == ItemCount && s.world.LabelCount() == 0);
    // 단계의 수보다 크면 마지막 단계다.
    s.Edit([](EqsTestPawn& pawn) noexcept { pawn.stepToDraw = 99; });
    s.world.Frame();
    const RecordRef last = s.Shown();
    REQUIRE(last);
    CHECK(last->testsRun == 1);
    s.Edit([](EqsTestPawn& pawn) noexcept { pawn.stepToDraw = -1; });
    s.world.Frame();
    CHECK(s.Shown() == last);
}

// 프레임마다 한도만큼만 돈다. 끝날 때까지는 마친 단계까지 그린다.
TEST(EqsPawn_SpreadsTheQueryOverFrames) {
    PawnScene s;
    REQUIRE(s.ready);
    REQUIRE(s.Spawn([](EqsTestPawn& pawn) noexcept { pawn.stepTimeLimitMs = SliceLimitMs; }));
    s.world.Frame();
    REQUIRE(s.query.cooked.Settle());
    ResetClock(SliceStep);
    uint32 frames = 0;
    bool sawGenerator = false;
    while (frames < MaxFrames) {
        s.world.Frame();
        ++frames;
        const RecordRef record = s.Shown();
        if (record && record->testsRun == 1) {
            break;
        }

        sawGenerator = sawGenerator || record;
    }

    CHECK(frames > 2 && frames < MaxFrames);
    CHECK(sawGenerator);
    CHECK(s.ValidCount() == DefaultValid);
}

// 다른 것을 고르면 다시 돌고, 이 Pawn을 고르지 않아도 그린다.
TEST(EqsPawn_RerunsWhenTheSelectionChanges) {
    PawnScene s;
    REQUIRE(s.ready);
    auto other = s.world.world->SpawnActor<Actor>();
    REQUIRE(other);
    auto otherRoot = s.world.world->AddComponent<SceneComponent>(other.Value());
    REQUIRE(otherRoot);
    REQUIRE(s.Spawn([](EqsTestPawn& pawn) noexcept { pawn.rerunOnSelectionChange = true; }));
    s.Load();
    const RecordRef first = s.Shown();
    REQUIRE(first);
    CHECK(s.world.SphereCount() == ItemCount);
    s.world.Select(otherRoot.Value(), true);
    s.world.Frame();
    const RecordRef second = s.Shown();
    CHECK(second != first);
    s.world.Select(otherRoot.Value(), false);
    s.world.Select(s.root, true);
    s.world.Frame();
    CHECK(s.Shown() == second);

    s.Edit([](EqsTestPawn& pawn) noexcept { pawn.rerunOnSelectionChange = false; });
    s.world.Select(s.root, false);
    s.world.Frame();
    CHECK(s.Shown() == second && s.world.SphereCount() == 0);
}

// 게임 World에서는 runInGame을 켠 동안만 로드하고 돈다.
TEST(EqsPawn_RunsInGameWhenAsked) {
    PawnScene s(WorldKind::Game);
    REQUIRE(s.ready && s.Spawn());
    auto* const loader = s.world.world->GetSubsystem<ComponentAssetLoader>();
    s.world.Frame();
    CHECK(!loader->IsPending(s.pawn, ComponentEnvQueryAssetSlot));
    CHECK(!s.Shown());
    s.Edit([](EqsTestPawn& pawn) noexcept { pawn.runInGame = true; });
    s.world.Frame();
    CHECK(loader->IsPending(s.pawn, ComponentEnvQueryAssetSlot));
    REQUIRE(s.query.cooked.Settle());
    s.world.Frame();
    CHECK(s.ValidCount() == DefaultValid);
    CHECK(s.world.SphereCount() == ItemCount);
    s.Edit([](EqsTestPawn& pawn) noexcept { pawn.runInGame = false; });
    s.world.Frame();
    CHECK(!s.Shown() && s.world.SphereCount() == 0);
}

TEST(EqsPawn_ClearsTheDrawingWithoutAQuery) {
    PawnScene s;
    REQUIRE(s.ready && s.Spawn());
    s.Load();
    CHECK(s.Shown());
    s.Edit([](EqsTestPawn& pawn) noexcept { CHECK(pawn.queryTemplate.TryAssign({}, "")); });
    s.world.Frame();
    CHECK(!s.Shown());
    // 다시 고르면 다시 로드해 돈다.
    s.Edit([](EqsTestPawn& pawn) noexcept {
        CHECK(pawn.queryTemplate.TryAssign(asset_test::FixedId(CoverQuery), ""));
    });
    s.Load();
    CHECK(s.ValidCount() == DefaultValid);
}

// 질의 에셋을 다시 저장하면 새 내용으로 다시 돈다.
TEST(EqsPawn_RerunsASavedQuery) {
    CookedQuery saved(HighLimit);
    REQUIRE(saved.ready);
    PawnScene s(WorldKind::Editor, true);
    REQUIRE(s.ready && s.Spawn());
    s.Load();
    CHECK(s.ValidCount() == DefaultValid);
    REQUIRE(s.query.cooked.Save(saved.cooked, CoverQuery));
    // 게임에서는 렌더 장면이 프레임마다 부른다.
    s.world.world->GetSubsystem<ComponentAssetLoader>()->RequestChangedAssets();
    REQUIRE(s.query.cooked.Settle());
    s.world.Frame();
    CHECK(s.ValidCount() == 1);
}

// 편집기 도구처럼 RunQuery로 시작한 질의도 편집 프레임에 끝난다.
TEST(EqsPawn_QueuedQueriesFinishInTheEditor) {
    // World의 기록이 질의를 쥐므로 World보다 오래 산다.
    EqsScene scene;
    PawnScene s;
    REQUIRE(s.ready && s.Spawn());
    // 로드를 남기면 AssetManager가 쥔 통지가 World의 할당기보다 오래 산다.
    s.Load();
    const ObjectHandle query = scene.Query(570, "Queued");
    REQUIRE(!scene.AddOption(query, scene.Points(query, Span<const Vec3d>(Offsets))).IsNull());
    const auto built = scene.BuildQuery(query);
    REQUIRE(built);
    usize found = 0;
    auto* const manager = s.world.world->GetSubsystem<EnvQueryManager>();
    const EnvQueryRequest request(s.world.allocator, built.Value(), s.pawn);
    const int32 id =
        manager->RunQuery(request, EnvQueryRunMode::AllMatching,
                          EnvQueryFinishedDelegate::CreateLambda(
                              [&found](const SharedPtr<EnvQueryResult>& result) noexcept {
                                  found = result ? result->items.Size() : 0;
                              }));
    CHECK(id != EnvQueryInvalidId);
    s.world.Frame();
    s.world.Frame();
    CHECK(found == ItemCount && manager->FindQuery(id) == nullptr);
}

// 로드할 수 없는 질의는 한 번 알린다.
TEST(EqsPawn_ReportsQueriesItCantLoad) {
    PawnScene s;
    REQUIRE(s.ready && s.Spawn([](EqsTestPawn&) noexcept {}, MissingQuery));
    s.world.Frame();
    s.world.Frame();
    CHECK(s.logs.Count(LogLevel::Warning, RequestFailed) == 1);
    s.Edit([](EqsTestPawn& pawn) noexcept {
        CHECK(pawn.queryTemplate.TryAssign(asset_test::FixedId(CoverQuery), "Part"));
    });
    s.world.Frame();
    s.world.Frame();
    CHECK(s.logs.Count(LogLevel::Warning, SubObjectPath) == 1);
    CHECK(!s.Shown());
}

// 로드하는 중이거나 도는 중에 없애도 된다. World가 먼저 닫혀도 된다.
TEST(EqsPawn_StopsWithThePawn) {
    PawnScene s;
    REQUIRE(s.ready && s.Spawn());
    s.world.Frame();
    REQUIRE(s.world.world->DestroyActor(s.pawn));
    REQUIRE(s.world.world->Settle());
    s.world.Frame();
    REQUIRE(s.query.cooked.Settle());
    s.world.Frame();

    REQUIRE(s.Spawn([](EqsTestPawn& pawn) noexcept { pawn.stepTimeLimitMs = SliceLimitMs; }));
    ResetClock(SliceStep);
    s.Load();
    s.world.Select(s.root, true);
    REQUIRE(s.world.world->DestroyActor(s.pawn));
    REQUIRE(s.world.world->Settle());
    s.world.Frame();
    CHECK(s.world.SphereCount() == 0);

    REQUIRE(s.Spawn([](EqsTestPawn& pawn) noexcept { pawn.stepTimeLimitMs = SliceLimitMs; }));
    s.Load();
}

} // namespace rocks::eqs_test::test_pawn_file
