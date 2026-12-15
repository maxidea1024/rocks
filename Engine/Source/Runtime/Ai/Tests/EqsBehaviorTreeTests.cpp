#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/AiControllerFunctions.h>
#include <Ai/AiTypes.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Services/BtServiceRunEqs.generated.h>
#include <Ai/BehaviorTree/Services/BtServiceRunEqs.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunEqsQuery.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunEqsQuery.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.generated.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.h>
#include <Ai/DataProviders/AiDataProviderRandom.generated.h>
#include <Ai/DataProviders/AiDataProviderRandom.h>
#include <Ai/Eqs/AiDynamicParam.generated.h>
#include <Ai/Eqs/AiDynamicParam.h>
#include <Ai/Eqs/EnvQueryParamCollect.h>
#include <Ai/Eqs/EnvQueryParametrizedRequest.generated.h>
#include <Ai/Eqs/EnvQueryResult.h>
#include <Ai/Tasks/AiTaskRunEqs.h>
#include <AiTestFixtures/TestTask.generated.h>
#include <AiTestFixtures/TestTask.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <TestSupport/Test.h>

// EQS 실행 연결 시험이다(Docs/Design/AiRuntime 13.13절, AI8c): 매개변수 요청(blackboard key 읽기·
// 변환), 매개변수 수집, 질의 요청 id, RunEqs task·service, AI task.
namespace rocks::eqs_test::behavior_tree_file {

namespace {

constexpr const char* MissingQuery =
    "Behavior tree ({Tree}) node ({Node}) has no EQS query; it fails at run time";
constexpr const char* NoSearchTick =
    "Behavior tree ({Asset}) service ({Node}) can't tick on search start; ignoring it";
constexpr const char* NoBlackboardKey =
    "Behavior tree ({Tree}) node ({Node}): dynamic param {Param} doesn't allow a blackboard key "
    "but has one; using its value";
constexpr const char* WrongKeyKind =
    "Behavior tree ({Tree}) node ({Node}): dynamic param {Param} can't read blackboard key {Key} "
    "of that type; using its value";
// 시험이 기다리는 frame 상한이다.
constexpr int FrameLimit = 240;
// 매개변수 질의의 Int key 값이다(값 30인 x = 200 점만 남긴다).
constexpr int32 LimitFromKey = 25;

const Vec3d FourPoints[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(200.0, 0.0, 0.0), Vec3d(300.0, 0.0, 0.0),
                            Vec3d(400.0, 0.0, 0.0)};
const float RankValues[] = {10.0f, 30.0f, 20.0f, 0.0f};

struct Setup {
    Setup() noexcept {
        ResetClock(0.0);
        ready = scene.registered && world.Start().IsOk();
        if (!ready) {
            return;
        }

        World& current = world.Current();
        auto spawnedAi = current.SpawnActor<AiController>();
        auto spawnedPawn = current.SpawnActor<Pawn>();
        ready = spawnedAi && spawnedPawn;
        if (!ready) {
            return;
        }

        ai = spawnedAi.Value();
        pawn = spawnedPawn.Value();
        ready = current
                    .With<Controller>(
                        ai, [&](Controller& value) noexcept { return value.Possess(pawn); })
                    .IsOk();
    }

    // done이 참이 될 때까지 frame을 돌린다(상한이면 거짓).
    template <class Predicate>
    bool RunUntil(Predicate&& done) noexcept {
        for (int frame = 0; frame < FrameLimit; ++frame) {
            if (done()) {
                return true;
            }

            CHECK(world.engine->RunFrame());
        }

        return done();
    }

    // 점 생성기(points)와 시험(values가 있으면 Filter)의 질의다.
    ObjectHandle MakeQuery(uint64 id, Span<const Vec3d> points, Span<const float> values,
                           ObjectHandle* testOut = nullptr) noexcept {
        const ObjectHandle query = scene.Query(id);
        const ObjectHandle option = scene.AddOption(query, scene.Points(query, points));
        if (!values.IsEmpty()) {
            const ObjectHandle test = scene.AddTest(query, option, EnvTestPurpose::Filter, values);
            if (testOut != nullptr) {
                *testOut = test;
            }
        }

        return query;
    }

    // SelfActor·Target(Vector)·Limit(Int)·Flag(Bool) key의 blackboard다.
    ObjectHandle MakeBoard(uint64 id) noexcept {
        const ObjectHandle board = scene.Board(id);
        const bool added =
            scene.AddKey(board, BlackboardData::SelfKeyName, BlackboardKeyKind::Object) &&
            scene.AddKey(board, "Target", BlackboardKeyKind::Vector) &&
            scene.AddKey(board, "Limit", BlackboardKeyKind::Int) &&
            scene.AddKey(board, "Flag", BlackboardKeyKind::Bool);
        return added ? board : ObjectHandle{};
    }

    // Root(sequence) [RunEqsQuery(Target), After] 트리다.
    ObjectHandle MakeTaskTree(uint64 id, ObjectHandle board, ObjectHandle query) noexcept {
        const ObjectHandle tree = scene.Tree(id);
        const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
        runEqs = scene.Node<BtTaskRunEqsQuery>(tree, "Query");
        auto* data = scene.Get<BtTaskRunEqsQuery>(runEqs);
        if (data == nullptr) {
            return {};
        }

        data->blackboardKey.selectedKeyName = scene.N("Target");
        if (!query.IsNull() && !asset_test::WithBorrow<BtTaskRunEqsQuery>(
                                   scene.registry, runEqs, [&](BtTaskRunEqsQuery& value) noexcept {
                                       return scene.registry
                                           .SetReference(scene.access, runEqs,
                                                         value.eqsRequest.queryTemplate, query)
                                           .IsOk();
                                   })) {
            return {};
        }

        const bool built = scene.SetRoot(tree, root) && scene.AddChild(root, runEqs) &&
                           scene.AddChild(root, scene.Node<ai_fixture::TestTask>(tree, "After")) &&
                           scene.SetBoard(tree, board);
        return built ? tree : ObjectHandle{};
    }

    // ai blackboard의 Target 값이다.
    Vec3d Target() noexcept {
        Vec3d value = AiInvalidLocation;
        World& current = world.Current();
        auto board = current.With<AiController>(
            ai, [](AiController& controller) noexcept { return controller.Blackboard(); });
        if (board) {
            (void)current.With<BlackboardComponent>(
                board.Value(), [&](BlackboardComponent& blackboard) noexcept {
                    value = blackboard.GetValueAsVector(scene.N("Target"));
                });
        }

        return value;
    }

    // ai blackboard에 function(BlackboardComponent&)을 부른다.
    template <class Function>
    bool OnBoard(Function&& function) noexcept {
        World& current = world.Current();
        auto board = current.With<AiController>(
            ai, [](AiController& controller) noexcept { return controller.Blackboard(); });
        return board &&
               current.With<BlackboardComponent>(board.Value(), Forward<Function>(function)).IsOk();
    }

    ai_bt_test::TreeLogs logs;
    LogInstallScope installed{logs.logs};
    EqsScene scene;
    EqsWorld world;
    ObjectHandle ai;
    ObjectHandle pawn;
    ObjectHandle runEqs;
    bool ready = false;
};

// 요구 매개변수(이름·형식·값)를 담은 테이블에서 이름을 찾는다(없으면 null).
const AiDynamicParam* FindParam(const Array<AiDynamicParam>& params, Name name) noexcept {
    for (const AiDynamicParam& param : params) {
        if (param.paramName == name) {
            return &param;
        }
    }

    return nullptr;
}

} // namespace

// 13.6절: 질의 id → 요청 id는 + 1(0이 와일드카드와 겹치지 않는다), 다음 질의 id는 최댓값 뒤 0이다.
TEST(EqsBt_QueryRequestIds) {
    static_assert(EqsQueryRequestId(0) == AiRequestId::FromValue(1));
    static_assert(EqsQueryRequestId(NumericLimits<int32>::Max()) ==
                  AiRequestId::FromValue(static_cast<uint32>(NumericLimits<int32>::Max()) + 1u));
    static_assert(EqsQueryRequestId(EnvQueryInvalidId) == AiRequestId::Invalid());
    static_assert(NextEnvQueryId(0) == 1);
    static_assert(NextEnvQueryId(NumericLimits<int32>::Max()) == 0);
    static_assert(NextEnvQueryId(-5) == 0);
    CHECK(EqsQueryRequestId(0).IsValid());
    CHECK(!EqsQueryRequestId(0).IsEquivalent(EqsQueryRequestId(1)));
}

// 13.2절: 형식마다 filter, None 허용.
TEST(EqsBt_DynamicParamFilters) {
    SystemAllocator allocator;
    AiDynamicParam param(allocator);
    CHECK(param.blackboardKey.noneIsAllowedValue);
    REQUIRE(param.ConfigureBlackboardKey());
    CHECK(param.blackboardKey.allowedTypes.Size() == 2);
    param.paramType = AiParamType::Bool;
    REQUIRE(param.ConfigureBlackboardKey());
    REQUIRE(param.blackboardKey.allowedTypes.Size() == 1);
    CHECK(param.blackboardKey.allowedTypes[0].kind == BlackboardKeyKind::Bool);
}

// 13.8절: task가 결과 0번 item을 Vector key에 쓰고 Succeeded로 끝난다(뒤 task가 돈다).
TEST(EqsBt_TaskStoresResult) {
    Setup setup;
    REQUIRE(setup.ready);
    const Vec3d point[] = {Vec3d(10.0, 20.0, 30.0)};
    const ObjectHandle query = setup.MakeQuery(1, Span<const Vec3d>(point, 1), {});
    const ObjectHandle tree = setup.MakeTaskTree(1, setup.MakeBoard(1), query);
    REQUIRE(!tree.IsNull());
    auto built = setup.scene.Build(tree);
    REQUIRE(built);

    REQUIRE(RunBehaviorTree(setup.world.Current(), setup.ai, built.Value()));
    CHECK(setup.RunUntil([&]() noexcept {
        return setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) >= 1;
    }));
    CHECK(setup.Target() == point[0]);
}

// 13.8절: 결과가 없으면 Failed이고 updateBlackboardOnFail이면 key를 지운다.
TEST(EqsBt_TaskFailureClearsKey) {
    Setup setup;
    REQUIRE(setup.ready);
    const ObjectHandle query = setup.MakeQuery(2, {}, {});
    const ObjectHandle tree = setup.MakeTaskTree(2, setup.MakeBoard(2), query);
    REQUIRE(!tree.IsNull());
    auto built = setup.scene.Build(tree);
    REQUIRE(built);

    REQUIRE(RunBehaviorTree(setup.world.Current(), setup.ai, built.Value()));
    const Name target = setup.scene.N("Target");
    REQUIRE(setup.OnBoard([&](BlackboardComponent& blackboard) noexcept {
        return blackboard.SetValueAsVector(target, Vec3d(1.0, 2.0, 3.0));
    }));
    CHECK(setup.RunUntil([&]() noexcept { return setup.Target() == AiInvalidLocation; }));
    CHECK(setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) == 0);
}

// 13.3절: Int key의 값을 Float 매개변수로 바꿔 읽는다(UE는 0 — 차이 1).
TEST(EqsBt_ParamFromIntKey) {
    Setup setup;
    REQUIRE(setup.ready);
    ObjectHandle test;
    const ObjectHandle query = setup.MakeQuery(3, Span<const Vec3d>(FourPoints, 4),
                                               Span<const float>(RankValues, 4), &test);
    auto* data = setup.scene.TestData(test);
    REQUIRE(data != nullptr);
    REQUIRE(data->floatValueMin.binding.Emplace<AiDataProviderQueryParams>(
        setup.scene.registry.Types(), setup.scene.env.allocator));
    const Name limit = setup.scene.N("Limit");
    data->floatValueMin.binding.Get<AiDataProviderQueryParams>()->paramName = limit;
    data->filterType = EnvTestFilterType::Minimum;
    const ObjectHandle tree = setup.MakeTaskTree(3, setup.MakeBoard(3), query);
    REQUIRE(!tree.IsNull());
    auto* node = setup.scene.Get<BtTaskRunEqsQuery>(setup.runEqs);
    REQUIRE(node != nullptr);
    AiDynamicParam param(setup.scene.env.allocator);
    param.paramName = limit;
    param.blackboardKey.selectedKeyName = limit;
    REQUIRE(node->eqsRequest.queryConfig.TryPushBack(Move(param)));
    auto built = setup.scene.Build(tree);
    REQUIRE(built);
    CHECK(setup.logs.Count(LogLevel::Warning, WrongKeyKind) == 0);

    REQUIRE(RunBehaviorTree(setup.world.Current(), setup.ai, built.Value()));
    REQUIRE(setup.OnBoard([&](BlackboardComponent& blackboard) noexcept {
        return blackboard.SetValueAsInt(limit, LimitFromKey);
    }));
    // 반복하는 트리의 다음 실행이 key 값 25를 읽어 값 30인 x = 200만 남긴다.
    CHECK(setup.RunUntil([&]() noexcept { return setup.Target() == FourPoints[1]; }));
}

// 13.3절: key 허용이 거짓인데 이름이 있거나 형식 밖 key면 만들 때 Warning 뒤 값을 쓴다.
TEST(EqsBt_ParamKeyWarnings) {
    Setup setup;
    REQUIRE(setup.ready);
    const Vec3d point[] = {Vec3d(10.0, 0.0, 0.0)};
    const ObjectHandle query = setup.MakeQuery(4, Span<const Vec3d>(point, 1), {});
    const ObjectHandle tree = setup.MakeTaskTree(4, setup.MakeBoard(4), query);
    REQUIRE(!tree.IsNull());
    auto* node = setup.scene.Get<BtTaskRunEqsQuery>(setup.runEqs);
    REQUIRE(node != nullptr);
    AiDynamicParam disallowed(setup.scene.env.allocator);
    disallowed.paramName = setup.scene.N("Radius");
    disallowed.allowBlackboardKey = false;
    disallowed.blackboardKey.selectedKeyName = setup.scene.N("Limit");
    REQUIRE(node->eqsRequest.queryConfig.TryPushBack(Move(disallowed)));
    AiDynamicParam wrongKind(setup.scene.env.allocator);
    wrongKind.paramName = setup.scene.N("Enabled");
    wrongKind.paramType = AiParamType::Bool;
    wrongKind.blackboardKey.selectedKeyName = setup.scene.N("Limit");
    REQUIRE(node->eqsRequest.queryConfig.TryPushBack(Move(wrongKind)));

    auto built = setup.scene.Build(tree);
    REQUIRE(built);
    CHECK(setup.logs.Count(LogLevel::Warning, NoBlackboardKey) == 1);
    CHECK(setup.logs.Count(LogLevel::Warning, WrongKeyKind) == 1);
}

// 13.3절: 질의 없는 노드는 만들 때 Warning, 실행하면 Failed다.
TEST(EqsBt_TaskWithoutQueryFails) {
    Setup setup;
    REQUIRE(setup.ready);
    const ObjectHandle tree = setup.MakeTaskTree(5, setup.MakeBoard(5), ObjectHandle{});
    REQUIRE(!tree.IsNull());
    auto built = setup.scene.Build(tree);
    REQUIRE(built);
    CHECK(setup.logs.Count(LogLevel::Warning, MissingQuery) == 1);

    REQUIRE(RunBehaviorTree(setup.world.Current(), setup.ai, built.Value()));
    for (int frame = 0; frame < 4; ++frame) {
        CHECK(setup.world.engine->RunFrame());
    }

    CHECK(setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) == 0);
}

// 13.7절: service가 주기로 질의해 key에 쓴다. 탐색 시작 tick은 Warning 뒤 끈다.
TEST(EqsBt_ServiceStoresResult) {
    Setup setup;
    REQUIRE(setup.ready);
    const Vec3d point[] = {Vec3d(-50.0, 5.0, 0.0)};
    const ObjectHandle query = setup.MakeQuery(6, Span<const Vec3d>(point, 1), {});
    const ObjectHandle tree = setup.scene.Tree(6);
    const ObjectHandle root = setup.scene.Node<BtSequence>(tree, "Root");
    const ObjectHandle service = setup.scene.Node<BtServiceRunEqs>(tree, "Service");
    auto* data = setup.scene.Get<BtServiceRunEqs>(service);
    REQUIRE(data != nullptr);
    data->blackboardKey.selectedKeyName = setup.scene.N("Target");
    data->callTickOnSearchStart = true;
    REQUIRE(asset_test::WithBorrow<BtServiceRunEqs>(
        setup.scene.registry, service, [&](BtServiceRunEqs& value) noexcept {
            return setup.scene.registry
                .SetReference(setup.scene.access, service, value.eqsRequest.queryTemplate, query)
                .IsOk();
        }));
    const ObjectHandle wait = setup.scene.Node<ai_fixture::TestTask>(tree, "Wait");
    setup.scene.control.For("Wait").result = BtNodeResult::InProgress;
    REQUIRE(setup.scene.SetRoot(tree, root));
    REQUIRE(setup.scene.AddService<BtCompositeNode>(root, service));
    REQUIRE(setup.scene.AddChild(root, wait));
    REQUIRE(setup.scene.SetBoard(tree, setup.MakeBoard(6)));
    auto built = setup.scene.Build(tree);
    REQUIRE(built);
    CHECK(setup.logs.Count(LogLevel::Warning, NoSearchTick) == 1);

    REQUIRE(RunBehaviorTree(setup.world.Current(), setup.ai, built.Value()));
    CHECK(setup.RunUntil([&]() noexcept { return setup.Target() == point[0]; }));
}

// 13.5절: 수집 — 형식이 바뀐 이름은 새 기본값, 필요 없는 이름은 빠지고, Random(QueryParams 파생)도
// 모으며, 생성기 없는 option의 시험은 건너뛴다. null 질의는 비운다.
TEST(EqsBt_CollectParams) {
    Setup setup;
    REQUIRE(setup.ready);
    ObjectHandle test;
    const ObjectHandle query = setup.MakeQuery(7, Span<const Vec3d>(FourPoints, 4),
                                               Span<const float>(RankValues, 4), &test);
    auto* data = setup.scene.TestData(test);
    REQUIRE(data != nullptr);
    Allocator& allocator = setup.scene.env.allocator;
    TypeRegistry& types = setup.scene.registry.Types();
    const Name limit = setup.scene.N("Limit");
    const Name other = setup.scene.N("Other");
    const Name stale = setup.scene.N("Stale");
    data->floatValueMin.defaultValue = 3.0f;
    REQUIRE(data->floatValueMin.binding.Emplace<AiDataProviderQueryParams>(types, allocator));
    data->floatValueMin.binding.Get<AiDataProviderQueryParams>()->paramName = limit;
    REQUIRE(data->floatValueMax.binding.Emplace<AiDataProviderRandom>(types, allocator));
    data->floatValueMax.binding.Get<AiDataProviderRandom>()->paramName = other;
    // 생성기 없는 option의 시험은 모으지 않는다(UE continue).
    const ObjectHandle empty = setup.scene.AddOption(query, ObjectHandle{});
    const float one[] = {1.0f};
    const ObjectHandle skipped =
        setup.scene.AddTest(query, empty, EnvTestPurpose::Filter, Span<const float>(one, 1));
    auto* skippedData = setup.scene.TestData(skipped);
    REQUIRE(skippedData != nullptr);
    REQUIRE(
        skippedData->floatValueMin.binding.Emplace<AiDataProviderQueryParams>(types, allocator));
    skippedData->floatValueMin.binding.Get<AiDataProviderQueryParams>()->paramName =
        setup.scene.N("Skipped");

    Array<AiDynamicParam> params(allocator);
    AiDynamicParam old(allocator);
    old.paramName = stale;
    REQUIRE(params.TryPushBack(Move(old)));
    AiDynamicParam changed(allocator);
    changed.paramName = limit;
    changed.paramType = AiParamType::Int;
    changed.value = 7.0f;
    REQUIRE(params.TryPushBack(Move(changed)));

    REQUIRE(CollectEnvQueryParams(setup.scene.registry, setup.scene.access, query, params));
    REQUIRE(params.Size() == 2);
    CHECK(params[0].paramName == limit);
    CHECK(params[0].paramType == AiParamType::Float);
    CHECK(params[0].value == 3.0f);
    CHECK(params[0].blackboardKey.allowedTypes.Size() == 2);
    CHECK(params[1].paramName == other);
    CHECK(FindParam(params, stale) == nullptr);
    CHECK(FindParam(params, setup.scene.N("Skipped")) == nullptr);

    // 같은 질의를 다시 모으면 편집한 값을 둔다.
    params[1].value = 9.0f;
    REQUIRE(CollectEnvQueryParams(setup.scene.registry, setup.scene.access, query, params));
    REQUIRE(params.Size() == 2);
    CHECK(params[1].value == 9.0f);

    REQUIRE(
        CollectEnvQueryParams(setup.scene.registry, setup.scene.access, ObjectHandle{}, params));
    CHECK(params.IsEmpty());
}

// 13.9절: AI task가 결과·알림 뒤 끝나고, Pawn이 없으면 Warning 뒤 바로 끝난다.
TEST(EqsBt_AiTaskRunsQuery) {
    Setup setup;
    REQUIRE(setup.ready);
    const Vec3d point[] = {Vec3d(7.0, 8.0, 9.0)};
    auto made = setup.scene.BuildQuery(setup.MakeQuery(8, Span<const Vec3d>(point, 1), {}));
    REQUIRE(made);
    World& current = setup.world.Current();

    auto none = AiTaskRunEqs::RunEqs(current, setup.ai, SharedPtr<const EnvQueryTemplate>());
    CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
    auto notAi = AiTaskRunEqs::RunEqs(current, setup.pawn, made.Value());
    CHECK(!notAi && notAi.Error() == ErrorCode::InvalidArgument);

    auto task = AiTaskRunEqs::RunEqs(current, setup.ai, made.Value());
    REQUIRE(task);
    int32 notified = 0;
    task.Value()->SetNotificationDelegate(EnvQueryFinishedDelegate::CreateLambda(
        [&notified](const SharedPtr<EnvQueryResult>& result) noexcept {
            notified += result ? 1 : 0;
        }));
    task.Value()->ReadyForActivation();
    CHECK(setup.RunUntil([&]() noexcept { return task.Value()->IsFinished(); }));
    CHECK(notified == 1);
    REQUIRE(task.Value()->QueryResult());
    CHECK(task.Value()->QueryResult()->IsSuccessful());

    // 끝나기 전에 끝내면 질의를 중단한다(알림 없음).
    auto aborted = AiTaskRunEqs::RunEqs(current, setup.ai, made.Value());
    REQUIRE(aborted);
    int32 abortedNotified = 0;
    aborted.Value()->SetNotificationDelegate(EnvQueryFinishedDelegate::CreateLambda(
        [&abortedNotified](const SharedPtr<EnvQueryResult>&) noexcept { ++abortedNotified; }));
    aborted.Value()->ReadyForActivation();
    aborted.Value()->EndTask();
    CHECK(aborted.Value()->IsFinished());
    for (int frame = 0; frame < 2; ++frame) {
        CHECK(setup.world.engine->RunFrame());
    }

    CHECK(abortedNotified == 0);
    CHECK(setup.logs.Count(LogLevel::Error, "{Task} OnDestroy called on a finished task") == 0);

    // Pawn이 없으면 끝난다(UE는 끝나지 않는다). AiController의 task component는 Pawn에 있어
    // UnPossess 뒤에는 활성화 전에 끝난다 — Activate의 Warning 갈래는 오지 않는다.
    REQUIRE(
        current.With<Controller>(setup.ai, [](Controller& value) noexcept { value.UnPossess(); }));
    auto unpossessed = AiTaskRunEqs::RunEqs(current, setup.ai, made.Value());
    REQUIRE(unpossessed);
    unpossessed.Value()->ReadyForActivation();
    CHECK(unpossessed.Value()->IsFinished());
    CHECK(unpossessed.Value()->QueryResult() == nullptr);
}

} // namespace rocks::eqs_test::behavior_tree_file
