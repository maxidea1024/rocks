#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/AiControllerFunctions.h>
#include <Ai/AiTypes.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Composites/BtSimpleParallel.generated.h>
#include <Ai/BehaviorTree/Composites/BtSimpleParallel.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorBlackboard.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorBlackboard.h>
#include <Ai/BehaviorTree/Services/BtServiceRunEqs.generated.h>
#include <Ai/BehaviorTree/Services/BtServiceRunEqs.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.h>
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
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryResult.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorActorsOfClass.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorActorsOfClass.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorComposite.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorComposite.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorOnCircle.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorOnCircle.h>
#include <Ai/Tasks/AiTaskRunEqs.h>
#include <AiTestFixtures/TestDecorator.generated.h>
#include <AiTestFixtures/TestDecorator.h>
#include <AiTestFixtures/TestTask.generated.h>
#include <AiTestFixtures/TestTask.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiMessage.h>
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
constexpr const char* CantRun = "AiTaskRunEqs can't run: {Reason}";
constexpr const char* RunningCleanup =
    "Behavior tree ({Asset}) node ({Node}) memory was cleaned up with a running query #{Query}; "
    "aborting it";
constexpr const char* NotWaiting =
    "Behavior tree ({Asset}) node ({Node}) got a finished query #{Query} while it isn't waiting "
    "for it";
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
// 질의를 두 단계(생성·시험)로 만드는 시험 값이다. Filter 기본 범위(Range 0–0) 밖이라 Filter로 쓰면
// 질의가 결과 없이 끝난다.
const float SlowValue[] = {1.0f};
// 정한 시계의 읽기마다 걸음(초)이다 — manager 시간 한도(0.01초)보다 커서 한 Tick에 한 단계만 돈다.
constexpr double SliceClockStep = 1.0;
// 시계가 멈춘 걸음이다 — 시간 한도가 줄지 않아 한 Tick에 남은 단계를 모두(breadth로 번갈아) 돈다.
constexpr double FrozenClockStep = 0.0;
// 컨트롤러 파괴 뒤 남은 일을 흘려 보내는 frame 수다.
constexpr int SettleFrames = 4;
// 재귀 하위 트리 시험의 instance 수다(바깥·안).
constexpr usize RecursiveInstances = 2;
// 재귀 하위 트리 시험이 기다리는 질의 번호다 — 두 service가 각자 여러 번 질의한 뒤다.
constexpr int32 RecursiveQueryCount = 6;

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

    // key에 결과를 쓰는 RunEqsQuery task 노드다(실패면 null).
    ObjectHandle RunEqsNode(ObjectHandle tree, const char* name, const char* key,
                            ObjectHandle query) noexcept {
        const ObjectHandle node = scene.Node<BtTaskRunEqsQuery>(tree, name);
        auto* data = scene.Get<BtTaskRunEqsQuery>(node);
        if (data == nullptr) {
            return {};
        }

        data->blackboardKey.selectedKeyName = scene.N(key);
        const bool referenced = asset_test::WithBorrow<BtTaskRunEqsQuery>(
            scene.registry, node, [&](BtTaskRunEqsQuery& value) noexcept {
                return scene.registry
                    .SetReference(scene.access, node, value.eqsRequest.queryTemplate, query)
                    .IsOk();
            });
        return referenced ? node : ObjectHandle{};
    }

    // ai blackboard의 Vector key 값이다.
    Vec3d VectorKey(const char* key) noexcept {
        Vec3d value = AiInvalidLocation;
        const Name name = scene.N(key);
        (void)OnBoard([&](BlackboardComponent& blackboard) noexcept {
            value = blackboard.GetValueAsVector(name);
        });
        return value;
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
    // 첫 task가 질의 0번을 썼다 — 이 task의 질의 1번이 돌고 있다.
    REQUIRE(setup.world.Manager().FindQuery(1) != nullptr);
    CHECK(!setup.world.Manager().FindQuery(1)->IsFinished());
    aborted.Value()->EndTask();
    CHECK(aborted.Value()->IsFinished());
    REQUIRE(setup.world.Manager().FindQuery(1) != nullptr);
    CHECK(setup.world.Manager().FindQuery(1)->IsAborted());
    for (int frame = 0; frame < 2; ++frame) {
        CHECK(setup.world.engine->RunFrame());
    }

    CHECK(abortedNotified == 0);
    CHECK(setup.logs.Count(LogLevel::Error, "{Task} OnDestroy called on a finished task") == 0);

    // 질의가 없으면 Warning 뒤 끝난다.
    auto empty = AiTaskRunEqs::RunEqs(current, setup.ai, made.Value());
    REQUIRE(empty);
    empty.Value()->SetQueryTemplate(SharedPtr<const EnvQueryTemplate>());
    empty.Value()->ReadyForActivation();
    CHECK(empty.Value()->IsFinished());
    CHECK(setup.logs.Count(LogLevel::Warning, CantRun) == 1);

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

// 13.7절·M-2: 저장한 key를 관찰하는 decorator가 질의 끝의 저장에서 다시 실행을 요청한다(BT →
// blackboard → 관찰자가 다시 BT를 빌리는 중첩 — 관찰을 잃지 않는다).
TEST(EqsBt_StoredKeyWakesObserver) {
    Setup setup;
    REQUIRE(setup.ready);
    const Vec3d point[] = {Vec3d(30.0, 0.0, 0.0)};
    const ObjectHandle query = setup.MakeQuery(9, Span<const Vec3d>(point, 1), {});
    // Root(selector) [Found(decorator Target Set, LowerPriority), Search(sequence)[Query, Wait]]
    const ObjectHandle tree = setup.scene.Tree(9);
    const ObjectHandle root = setup.scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle found = setup.scene.Node<ai_fixture::TestTask>(tree, "Found");
    setup.scene.control.For("Found").result = BtNodeResult::InProgress;
    const ObjectHandle watch = setup.scene.Node<BtDecoratorBlackboard>(tree, "Watch");
    auto* watchData = setup.scene.Get<BtDecoratorBlackboard>(watch);
    REQUIRE(watchData != nullptr);
    watchData->blackboardKey.selectedKeyName = setup.scene.N("Target");
    watchData->basicOperation = BasicKeyOperation::Set;
    watchData->flowAbortMode = BtFlowAbortMode::LowerPriority;
    const ObjectHandle search = setup.scene.Node<BtSequence>(tree, "Search");
    const ObjectHandle runEqs = setup.scene.Node<BtTaskRunEqsQuery>(tree, "Query");
    auto* runData = setup.scene.Get<BtTaskRunEqsQuery>(runEqs);
    REQUIRE(runData != nullptr);
    runData->blackboardKey.selectedKeyName = setup.scene.N("Target");
    REQUIRE(asset_test::WithBorrow<BtTaskRunEqsQuery>(
        setup.scene.registry, runEqs, [&](BtTaskRunEqsQuery& value) noexcept {
            return setup.scene.registry
                .SetReference(setup.scene.access, runEqs, value.eqsRequest.queryTemplate, query)
                .IsOk();
        }));
    const ObjectHandle wait = setup.scene.Node<ai_fixture::TestTask>(tree, "Wait");
    setup.scene.control.For("Wait").result = BtNodeResult::InProgress;
    REQUIRE(setup.scene.SetRoot(tree, root));
    REQUIRE(setup.scene.AddChild(root, found));
    REQUIRE(setup.scene.AddDecorator<BtTaskNode>(found, watch));
    REQUIRE(setup.scene.AddChild(root, search));
    REQUIRE(setup.scene.AddChild(search, runEqs));
    REQUIRE(setup.scene.AddChild(search, wait));
    REQUIRE(setup.scene.SetBoard(tree, setup.MakeBoard(9)));
    auto built = setup.scene.Build(tree);
    REQUIRE(built);

    REQUIRE(RunBehaviorTree(setup.world.Current(), setup.ai, built.Value()));
    CHECK(setup.RunUntil([&]() noexcept {
        return setup.scene.events.CountOf("Found", ai_fixture::TestEventKind::Execute) >= 1;
    }));
    CHECK(setup.Target() == point[0]);
    CHECK(setup.logs.Count(LogLevel::Error, NotWaiting) == 0);
}

// 13.8절·M-2: 질의 중인 task를 StopTree(Forced)로 멈추면 질의가 중단되고 memory 정리 Error가 없다.
TEST(EqsBt_ForcedStopAbortsQuery) {
    Setup setup;
    REQUIRE(setup.ready);
    const Vec3d point[] = {Vec3d(40.0, 0.0, 0.0)};
    const ObjectHandle query =
        setup.MakeQuery(10, Span<const Vec3d>(point, 1), Span<const float>(SlowValue, 1));
    const ObjectHandle tree = setup.MakeTaskTree(10, setup.MakeBoard(10), query);
    REQUIRE(!tree.IsNull());
    auto built = setup.scene.Build(tree);
    REQUIRE(built);
    World& current = setup.world.Current();

    // task가 질의 0번을 내고 끝나기 전에 멈춘다(한 Tick에 한 단계 — 생성 뒤 시험이 남는다).
    ResetClock(SliceClockStep);
    REQUIRE(RunBehaviorTree(current, setup.ai, built.Value()));
    REQUIRE(
        setup.RunUntil([&]() noexcept { return setup.world.Manager().FindQuery(0) != nullptr; }));
    REQUIRE(!setup.world.Manager().FindQuery(0)->IsFinished());
    auto brain = current.With<AiController>(
        setup.ai, [](AiController& value) noexcept { return value.Brain(); });
    REQUIRE(brain);
    REQUIRE(current.With<BehaviorTreeComponent>(
        brain.Value(),
        [](BehaviorTreeComponent& value) noexcept { value.StopTree(BtStopMode::Forced); }));
    REQUIRE(setup.world.Manager().FindQuery(0) != nullptr);
    CHECK(setup.world.Manager().FindQuery(0)->IsAborted());
    for (int frame = 0; frame < 2; ++frame) {
        CHECK(setup.world.engine->RunFrame());
    }

    CHECK(setup.Target() == AiInvalidLocation);
    CHECK(setup.logs.Count(LogLevel::Error, RunningCleanup) == 0);
    CHECK(setup.logs.Count(LogLevel::Error, NotWaiting) == 0);
}

// 13.13절·M-2: 질의 중 querier Pawn이 파괴되면 OwnerLost로 실패해 key를 지우고 task는 Failed다.
TEST(EqsBt_QuerierLostFails) {
    Setup setup;
    REQUIRE(setup.ready);
    const Vec3d point[] = {Vec3d(50.0, 0.0, 0.0)};
    const ObjectHandle query =
        setup.MakeQuery(11, Span<const Vec3d>(point, 1), Span<const float>(SlowValue, 1));
    const ObjectHandle tree = setup.MakeTaskTree(11, setup.MakeBoard(11), query);
    REQUIRE(!tree.IsNull());
    auto built = setup.scene.Build(tree);
    REQUIRE(built);
    World& current = setup.world.Current();

    ResetClock(SliceClockStep);
    REQUIRE(RunBehaviorTree(current, setup.ai, built.Value()));
    const Name target = setup.scene.N("Target");
    REQUIRE(setup.OnBoard([&](BlackboardComponent& blackboard) noexcept {
        return blackboard.SetValueAsVector(target, Vec3d(1.0, 2.0, 3.0));
    }));
    REQUIRE(
        setup.RunUntil([&]() noexcept { return setup.world.Manager().FindQuery(0) != nullptr; }));
    REQUIRE(!setup.world.Manager().FindQuery(0)->IsFinished());
    REQUIRE(current.DestroyActor(setup.pawn));
    CHECK(setup.RunUntil([&]() noexcept { return setup.Target() == AiInvalidLocation; }));
    CHECK(setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) == 0);
}

// 13.5절(L-5): Composite 자식(ObjectRefArray 갈래), Int 기본값은 float 값, Bool은 ±1.
TEST(EqsBt_CollectCompositeIntBool) {
    Setup setup;
    REQUIRE(setup.ready);
    Allocator& allocator = setup.scene.env.allocator;
    TypeRegistry& types = setup.scene.registry.Types();
    const ObjectHandle query = setup.scene.Query(12);
    const ObjectHandle composite = setup.scene.Node<EnvQueryGeneratorComposite>(query);
    const ObjectHandle circle = setup.scene.Node<EnvQueryGeneratorOnCircle>(query);
    REQUIRE(asset_test::WithBorrow<EnvQueryGeneratorComposite>(
        setup.scene.registry, composite, [&](EnvQueryGeneratorComposite& value) noexcept {
            return setup.scene.registry
                .AddReference(setup.scene.access, composite, value.generators, circle)
                .IsOk();
        }));
    auto* circleData = setup.scene.Get<EnvQueryGeneratorOnCircle>(circle);
    REQUIRE(circleData != nullptr);
    const Name count = setup.scene.N("Count");
    circleData->numberOfPoints.defaultValue = 12;
    REQUIRE(
        circleData->numberOfPoints.binding.Emplace<AiDataProviderQueryParams>(types, allocator));
    circleData->numberOfPoints.binding.Get<AiDataProviderQueryParams>()->paramName = count;
    const ObjectHandle option = setup.scene.AddOption(query, composite);
    const float one[] = {1.0f};
    const ObjectHandle test =
        setup.scene.AddTest(query, option, EnvTestPurpose::Filter, Span<const float>(one, 1));
    auto* testData = setup.scene.TestData(test);
    REQUIRE(testData != nullptr);
    const Name flag = setup.scene.N("Flag");
    testData->boolValue.defaultValue = false;
    REQUIRE(testData->boolValue.binding.Emplace<AiDataProviderQueryParams>(types, allocator));
    testData->boolValue.binding.Get<AiDataProviderQueryParams>()->paramName = flag;

    Array<AiDynamicParam> params(allocator);
    REQUIRE(CollectEnvQueryParams(setup.scene.registry, setup.scene.access, query, params));
    const AiDynamicParam* counted = FindParam(params, count);
    REQUIRE(counted != nullptr);
    CHECK(counted->paramType == AiParamType::Int);
    CHECK(counted->value == 12.0f);
    const AiDynamicParam* flagged = FindParam(params, flag);
    REQUIRE(flagged != nullptr);
    CHECK(flagged->paramType == AiParamType::Bool);
    CHECK(flagged->value == -1.0f);
    CHECK(flagged->blackboardKey.allowedTypes.Size() == 1);
}

// 13.13절: SimpleParallel의 main·배경 가지가 각자 질의 task를 돌려 각자 끝을 받는다(첫 질의 id 0
// — 요청 id는 0 + 1이라 와일드카드와 겹치지 않는다). 배경 질의(성공)가 main 질의(결과 없음)보다
// 먼저 끝나게 해서, main task가 배경 질의의 끝 메시지를 받으면 성공해 After가 돌고, 제 끝을 받으면
// 실패해 Fallback이 돈다.
TEST(EqsBt_ParallelQueryTasks) {
    Setup setup;
    REQUIRE(setup.ready);
    const Vec3d mainPoint[] = {Vec3d(60.0, 0.0, 0.0)};
    const Vec3d backPoint[] = {Vec3d(0.0, 70.0, 0.0)};
    // main 질의는 네 단계(생성·점수 시험 둘·통과 못 하는 Filter)라 결과 없이 끝나고, 배경 질의는 한
    // 단계(생성)다.
    const ObjectHandle mainQuery = setup.scene.Query(13);
    const ObjectHandle mainOption = setup.scene.AddOption(
        mainQuery, setup.scene.Points(mainQuery, Span<const Vec3d>(mainPoint, 1)));
    REQUIRE(!mainOption.IsNull());
    REQUIRE(
        !setup.scene
             .AddTest(mainQuery, mainOption, EnvTestPurpose::Score, Span<const float>(SlowValue, 1))
             .IsNull());
    REQUIRE(
        !setup.scene
             .AddTest(mainQuery, mainOption, EnvTestPurpose::Score, Span<const float>(SlowValue, 1))
             .IsNull());
    REQUIRE(!setup.scene
                 .AddTest(mainQuery, mainOption, EnvTestPurpose::Filter,
                          Span<const float>(SlowValue, 1))
                 .IsNull());
    const ObjectHandle backQuery = setup.MakeQuery(14, Span<const Vec3d>(backPoint, 1), {});
    const ObjectHandle board = setup.MakeBoard(13);
    REQUIRE(setup.scene.AddKey(board, "Other", BlackboardKeyKind::Vector));
    // Root(selector) [Run(sequence) [P(parallel, 배경 기다림)[Main(Target),
    // Back(sequence)[BackQuery(Other)]], After], Fallback].
    const ObjectHandle tree = setup.scene.Tree(13);
    const ObjectHandle root = setup.scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle run = setup.scene.Node<BtSequence>(tree, "Run");
    const ObjectHandle parallel = setup.scene.Node<BtSimpleParallel>(tree, "P");
    const ObjectHandle main = setup.RunEqsNode(tree, "Main", "Target", mainQuery);
    const ObjectHandle back = setup.scene.Node<BtSequence>(tree, "Back");
    const ObjectHandle backTask = setup.RunEqsNode(tree, "BackQuery", "Other", backQuery);
    REQUIRE((!main.IsNull() && !backTask.IsNull()));
    setup.scene.Get<BtSimpleParallel>(parallel)->finishMode = BtParallelMode::WaitForBackground;
    REQUIRE(setup.scene.SetRoot(tree, root));
    REQUIRE(setup.scene.AddChild(root, run));
    REQUIRE(setup.scene.AddChild(run, parallel));
    REQUIRE(setup.scene.AddChild(parallel, main));
    REQUIRE(setup.scene.AddChild(parallel, back));
    REQUIRE(setup.scene.AddChild(back, backTask));
    REQUIRE(setup.scene.AddChild(run, setup.scene.Node<ai_fixture::TestTask>(tree, "After")));
    REQUIRE(setup.scene.AddChild(root, setup.scene.Node<ai_fixture::TestTask>(tree, "Fallback")));
    REQUIRE(setup.scene.SetBoard(tree, board));
    auto built = setup.scene.Build(tree);
    REQUIRE(built);

    // 시간 조각으로 배경 가지가 질의 1번을 낼 때까지 main 질의(0번)를 붙잡는다 — main이 배경 가지
    // 시작 전에 끝나면 배경 가지는 돌지 않는다(UE와 같다).
    ResetClock(SliceClockStep);
    REQUIRE(RunBehaviorTree(setup.world.Current(), setup.ai, built.Value()));
    REQUIRE(
        setup.RunUntil([&]() noexcept { return setup.world.Manager().FindQuery(1) != nullptr; }));
    const EnvQueryInstance* const mainInstance = setup.world.Manager().FindQuery(0);
    REQUIRE((mainInstance != nullptr && !mainInstance->IsFinished()));
    // 멈춘 Tick은 main 단계부터 돈다 — main에 단계가 둘 이상 남아야(지금 시험 번호 ≤ 1, 시험 셋)
    // 배경 질의가 먼저 끝난다. 아니면 main이 제 끝을 먼저 받아 시험이 가려내지 못한다.
    constexpr int32 LatestFreezeTest = 1;
    REQUIRE(mainInstance->CurrentTest() <= LatestFreezeTest);

    // 시계를 멈추면 다음 Tick이 두 질의를 번갈아 돌려 배경 질의가 먼저 끝난다.
    ResetClock(FrozenClockStep);
    CHECK(setup.RunUntil([&]() noexcept {
        return setup.scene.events.CountOf("Fallback", ai_fixture::TestEventKind::Execute) >= 1 ||
               setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) >= 1;
    }));
    CHECK(setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) == 0);
    CHECK(setup.scene.events.CountOf("Fallback", ai_fixture::TestEventKind::Execute) == 1);
    CHECK(setup.VectorKey("Other") == backPoint[0]);
    CHECK(setup.VectorKey("Target") == AiInvalidLocation);
}

// 13.9절: Actor item 결과는 Object key에 그 Actor를 쓴다.
TEST(EqsBt_ActorItemStoresObjectKey) {
    Setup setup;
    REQUIRE(setup.ready);
    // 찾는 클래스(AiController)의 Actor는 AI 컨트롤러 하나뿐이다 — 질의 주인(Pawn)이나 더 가까운
    // 다른 Actor를 쓰면 틀린다.
    World& current = setup.world.Current();
    REQUIRE(!setup.world.ActorAt(Vec3d(50.0, 0.0, 0.0)).IsNull());
    const ObjectHandle query = setup.scene.Query(15);
    const ObjectHandle actors = setup.scene.Node<EnvQueryGeneratorActorsOfClass>(query);
    auto* generator = setup.scene.Get<EnvQueryGeneratorActorsOfClass>(actors);
    REQUIRE(generator != nullptr);
    generator->searchedActorClass = TypeIdOf<AiController>();
    generator->generateOnlyActorsInRadius.defaultValue = false;
    REQUIRE(!setup.scene.AddOption(query, actors).IsNull());
    const ObjectHandle board = setup.MakeBoard(15);
    REQUIRE(setup.scene.AddKey(board, "Goal", BlackboardKeyKind::Object));
    const ObjectHandle tree = setup.scene.Tree(15);
    const ObjectHandle root = setup.scene.Node<BtSequence>(tree, "Root");
    const ObjectHandle runEqs = setup.RunEqsNode(tree, "Query", "Goal", query);
    REQUIRE(!runEqs.IsNull());
    REQUIRE(setup.scene.SetRoot(tree, root));
    REQUIRE(setup.scene.AddChild(root, runEqs));
    REQUIRE(setup.scene.AddChild(root, setup.scene.Node<ai_fixture::TestTask>(tree, "After")));
    REQUIRE(setup.scene.SetBoard(tree, board));
    auto built = setup.scene.Build(tree);
    REQUIRE(built);

    REQUIRE(RunBehaviorTree(current, setup.ai, built.Value()));
    CHECK(setup.RunUntil([&]() noexcept {
        return setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) >= 1;
    }));
    ObjectHandle stored;
    const Name goal = setup.scene.N("Goal");
    REQUIRE(setup.OnBoard([&](BlackboardComponent& blackboard) noexcept {
        stored = blackboard.GetValueAsObject(goal);
    }));
    CHECK(stored == setup.ai);
}

// 13.13절(manager 정리): 질의 중 AI 컨트롤러(BT component의 주인)가 파괴되면 파괴 정리가 질의를
// 중단하고 manager가 다음 Tick에 뺀다(죽은 component에 완료가 닿지 않는다).
TEST(EqsBt_ControllerDestroyedWhileQuerying) {
    Setup setup;
    REQUIRE(setup.ready);
    const Vec3d point[] = {Vec3d(80.0, 0.0, 0.0)};
    const ObjectHandle query =
        setup.MakeQuery(16, Span<const Vec3d>(point, 1), Span<const float>(SlowValue, 1));
    const ObjectHandle tree = setup.MakeTaskTree(16, setup.MakeBoard(16), query);
    REQUIRE(!tree.IsNull());
    auto built = setup.scene.Build(tree);
    REQUIRE(built);
    World& current = setup.world.Current();

    ResetClock(SliceClockStep);
    REQUIRE(RunBehaviorTree(current, setup.ai, built.Value()));
    REQUIRE(
        setup.RunUntil([&]() noexcept { return setup.world.Manager().FindQuery(0) != nullptr; }));
    REQUIRE(!setup.world.Manager().FindQuery(0)->IsFinished());
    // 파괴 정리(Settle)가 task를 중단해 질의를 중단한다 — manager Tick 전이라 질의는 아직 목록에
    // 있고 스스로 끝날 수 없다.
    REQUIRE(current.DestroyActor(setup.ai));
    REQUIRE(current.Settle());
    const EnvQueryInstance* const instance = setup.world.Manager().FindQuery(0);
    REQUIRE(instance != nullptr);
    CHECK(instance->IsAborted());
    for (int frame = 0; frame < SettleFrames; ++frame) {
        CHECK(setup.world.engine->RunFrame());
    }

    CHECK(setup.world.Manager().FindQuery(0) == nullptr);
    CHECK(setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) == 0);
}

// 13.13절(차이 5): 질의 중 다른 Controller가 Pawn을 가져도 결과는 질의를 시작한 트리(component)에
// 간다 — UE는 결과 주인 Pawn의 Controller에서 component를 찾아 엉뚱한 트리에 보낸다.
TEST(EqsBt_OtherControllerTakesPawn) {
    Setup setup;
    REQUIRE(setup.ready);
    World& current = setup.world.Current();
    REQUIRE(current.With<AiController>(
        setup.ai, [](AiController& value) noexcept { value.SetStopAiLogicOnUnpossess(false); }));
    const Vec3d point[] = {Vec3d(90.0, 0.0, 0.0)};
    ObjectHandle test;
    const ObjectHandle query =
        setup.MakeQuery(17, Span<const Vec3d>(point, 1), Span<const float>(SlowValue, 1), &test);
    auto* testData = setup.scene.TestData(test);
    REQUIRE(testData != nullptr);
    testData->filterType = EnvTestFilterType::Minimum;
    const ObjectHandle tree = setup.MakeTaskTree(17, setup.MakeBoard(17), query);
    REQUIRE(!tree.IsNull());
    auto built = setup.scene.Build(tree);
    REQUIRE(built);

    ResetClock(SliceClockStep);
    REQUIRE(RunBehaviorTree(current, setup.ai, built.Value()));
    REQUIRE(
        setup.RunUntil([&]() noexcept { return setup.world.Manager().FindQuery(0) != nullptr; }));
    REQUIRE(!setup.world.Manager().FindQuery(0)->IsFinished());
    auto other = current.SpawnActor<AiController>();
    REQUIRE(other);
    REQUIRE(current.With<Controller>(
        other.Value(), [&](Controller& value) noexcept { return value.Possess(setup.pawn); }));
    auto aiPawn = current.With<Controller>(
        setup.ai, [](Controller& value) noexcept { return value.PawnHandle(); });
    REQUIRE(aiPawn);
    REQUIRE(aiPawn.Value().IsNull());

    CHECK(setup.RunUntil([&]() noexcept {
        return setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) >= 1;
    }));
    CHECK(setup.Target() == point[0]);
}

// 13.13절: 중단된 task의 질의 끝 메시지(옛 요청 id)가 다시 시작한 task가 기다리는 동안 brain에
// 닿아도 그 task를 끝내지 않는다 — 다시 시작한 task는 제 질의(1번)가 끝나야 끝난다. BT Tick은
// 메시지를 실행 요청보다 먼저 처리하므로(UE와 같다) 대기열의 진짜 끝 메시지는 옛 task가 받는다 —
// 낡은 메시지는 직접 넣는다.
TEST(EqsBt_StaleFinishMessageIgnored) {
    Setup setup;
    REQUIRE(setup.ready);
    World& current = setup.world.Current();
    const Vec3d point[] = {Vec3d(110.0, 0.0, 0.0)};
    ObjectHandle test;
    const ObjectHandle query =
        setup.MakeQuery(18, Span<const Vec3d>(point, 1), Span<const float>(SlowValue, 1), &test);
    auto* testData = setup.scene.TestData(test);
    REQUIRE(testData != nullptr);
    testData->filterType = EnvTestFilterType::Minimum;
    const ObjectHandle tree = setup.MakeTaskTree(18, setup.MakeBoard(18), query);
    REQUIRE(!tree.IsNull());
    auto built = setup.scene.Build(tree);
    REQUIRE(built);

    // 질의 0번이 도는 중에 트리를 다시 시작하면 task가 중단되고(질의 0번 중단) 다시 실행돼 질의
    // 1번을 낸다.
    ResetClock(SliceClockStep);
    REQUIRE(RunBehaviorTree(current, setup.ai, built.Value()));
    REQUIRE(
        setup.RunUntil([&]() noexcept { return setup.world.Manager().FindQuery(0) != nullptr; }));
    REQUIRE(!setup.world.Manager().FindQuery(0)->IsFinished());
    auto brain = current.With<AiController>(
        setup.ai, [](AiController& value) noexcept { return value.Brain(); });
    REQUIRE(brain);
    REQUIRE(current.With<BehaviorTreeComponent>(
        brain.Value(), [](BehaviorTreeComponent& value) noexcept {
            value.RestartTree(BtRestartMode::ForceReevaluateRootNode);
        }));
    REQUIRE(setup.RunUntil([&]() noexcept {
        const EnvQueryInstance* const restarted = setup.world.Manager().FindQuery(1);
        return restarted != nullptr && !restarted->IsFinished();
    }));
    REQUIRE(setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) == 0);

    // 옛 요청 id의 성공 메시지를 넣는다. 중단된 task의 관찰자가 남았거나 요청 id를 거르지 못하면
    // 다시 시작한 task가 다음 Tick에 끝나 질의 1번이 도는 중에 After가 돈다.
    NamePool* const names = current.Objects().Names();
    REQUIRE(names != nullptr);
    auto finishedName = names->TryIntern(AiMessageNames::QueryFinished);
    REQUIRE(finishedName);
    SendAiMessage(current, brain.Value(),
                  AiMessage(finishedName.Value(), brain.Value(), EqsQueryRequestId(0),
                            AiMessageStatus::Success));
    CHECK(setup.world.engine->RunFrame());
    CHECK(setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) == 0);

    CHECK(setup.RunUntil([&]() noexcept {
        return setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) >= 1;
    }));
    CHECK(setup.Target() == point[0]);
}

// 13.7절: service의 relevant가 질의 중에 끝나면 질의를 중단하고 key는 그대로 두며, 다시 relevant가
// 되면 새 질의를 내 key에 쓴다(중단으로 id가 풀려 있어야 다시 질의한다).
TEST(EqsBt_ServiceRelevantAgain) {
    Setup setup;
    REQUIRE(setup.ready);
    World& current = setup.world.Current();
    const Vec3d point[] = {Vec3d(-70.0, 20.0, 0.0)};
    ObjectHandle test;
    const ObjectHandle query =
        setup.MakeQuery(19, Span<const Vec3d>(point, 1), Span<const float>(SlowValue, 1), &test);
    auto* testData = setup.scene.TestData(test);
    REQUIRE(testData != nullptr);
    testData->filterType = EnvTestFilterType::Minimum;
    // Root(selector) [Branch(sequence, decorator Flag Set — Both, service)[Wait], Idle]
    const ObjectHandle tree = setup.scene.Tree(19);
    const ObjectHandle root = setup.scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle branch = setup.scene.Node<BtSequence>(tree, "Branch");
    const ObjectHandle gate = setup.scene.Node<BtDecoratorBlackboard>(tree, "Gate");
    auto* gateData = setup.scene.Get<BtDecoratorBlackboard>(gate);
    REQUIRE(gateData != nullptr);
    gateData->blackboardKey.selectedKeyName = setup.scene.N("Flag");
    gateData->basicOperation = BasicKeyOperation::Set;
    gateData->flowAbortMode = BtFlowAbortMode::Both;
    const ObjectHandle service = setup.scene.Node<BtServiceRunEqs>(tree, "Service");
    auto* serviceData = setup.scene.Get<BtServiceRunEqs>(service);
    REQUIRE(serviceData != nullptr);
    serviceData->blackboardKey.selectedKeyName = setup.scene.N("Target");
    REQUIRE(asset_test::WithBorrow<BtServiceRunEqs>(
        setup.scene.registry, service, [&](BtServiceRunEqs& value) noexcept {
            return setup.scene.registry
                .SetReference(setup.scene.access, service, value.eqsRequest.queryTemplate, query)
                .IsOk();
        }));
    const ObjectHandle wait = setup.scene.Node<ai_fixture::TestTask>(tree, "Wait");
    setup.scene.control.For("Wait").result = BtNodeResult::InProgress;
    const ObjectHandle idle = setup.scene.Node<ai_fixture::TestTask>(tree, "Idle");
    setup.scene.control.For("Idle").result = BtNodeResult::InProgress;
    REQUIRE(setup.scene.SetRoot(tree, root));
    REQUIRE(setup.scene.AddChild(root, branch));
    REQUIRE(setup.scene.AddDecorator<BtCompositeNode>(branch, gate));
    REQUIRE(setup.scene.AddService<BtCompositeNode>(branch, service));
    REQUIRE(setup.scene.AddChild(branch, wait));
    REQUIRE(setup.scene.AddChild(root, idle));
    REQUIRE(setup.scene.SetBoard(tree, setup.MakeBoard(19)));
    auto built = setup.scene.Build(tree);
    REQUIRE(built);
    const Name flag = setup.scene.N("Flag");

    ResetClock(SliceClockStep);
    REQUIRE(RunBehaviorTree(current, setup.ai, built.Value()));
    REQUIRE(setup.OnBoard([&](BlackboardComponent& blackboard) noexcept {
        (void)blackboard.SetValueAsBool(flag, true);
    }));
    REQUIRE(
        setup.RunUntil([&]() noexcept { return setup.world.Manager().FindQuery(0) != nullptr; }));
    REQUIRE(!setup.world.Manager().FindQuery(0)->IsFinished());

    // relevant가 끝나면(가지 중단) 질의 0번이 중단되고 key는 그대로다. Idle은 처음(Flag 거짓)에
    // 이미 한 번 돌았다.
    const usize idleBefore = setup.scene.events.CountOf("Idle", ai_fixture::TestEventKind::Execute);
    REQUIRE(setup.OnBoard([&](BlackboardComponent& blackboard) noexcept {
        (void)blackboard.SetValueAsBool(flag, false);
    }));
    CHECK(setup.RunUntil([&]() noexcept {
        return setup.scene.events.CountOf("Idle", ai_fixture::TestEventKind::Execute) > idleBefore;
    }));
    // 세 확인이 서로 보완한다: 중단된 질의는 그 Tick에 빠지므로 null이 정상 경로다. 중단이 빠져
    // 질의가 끝까지 돌면 저장(아래 Target 확인)이나, id만 비운 변형이면 늦은 완료의 대기 아님
    // Error(끝의 NotWaiting 확인 — 이 트리엔 service가 있다)가 잡는다.
    const EnvQueryInstance* const ceased = setup.world.Manager().FindQuery(0);
    CHECK((ceased == nullptr || ceased->IsAborted()));
    CHECK(setup.Target() == AiInvalidLocation);

    // 다시 relevant가 되면 새 질의(1번)가 key에 쓴다.
    REQUIRE(setup.OnBoard([&](BlackboardComponent& blackboard) noexcept {
        (void)blackboard.SetValueAsBool(flag, true);
    }));
    CHECK(setup.RunUntil([&]() noexcept { return setup.Target() == point[0]; }));
    CHECK(setup.scene.events.CountOf("Wait", ai_fixture::TestEventKind::Execute) == 2);
    CHECK(setup.logs.Count(LogLevel::Error, RunningCleanup) == 0);
    CHECK(setup.logs.Count(LogLevel::Error, NotWaiting) == 0);
}

// 13.12절(차이 10): 같은 트리를 재귀 하위 트리로 돌리면 service 노드를 담은 instance가 둘이다 —
// 질의 끝은 id가 같은 instance의 memory를 찾는다. UE처럼 첫 instance만 보면 둘째 instance의 끝은
// 대기 아님 Error가 나고 그 service는 다시 질의하지 못한다.
TEST(EqsBt_RecursiveSubtreeService) {
    Setup setup;
    REQUIRE(setup.ready);
    World& current = setup.world.Current();
    const Vec3d point[] = {Vec3d(-40.0, -30.0, 0.0)};
    // 질의는 세 단계(생성·점수 시험·통과하는 Filter)다 — 새 질의가 나는 frame에 앞 질의가 끝나지
    // 않아 frame 사이에 두 instance의 질의가 함께 보인다.
    const ObjectHandle query = setup.scene.Query(20);
    const ObjectHandle option =
        setup.scene.AddOption(query, setup.scene.Points(query, Span<const Vec3d>(point, 1)));
    REQUIRE(!option.IsNull());
    REQUIRE(
        !setup.scene.AddTest(query, option, EnvTestPurpose::Score, Span<const float>(SlowValue, 1))
             .IsNull());
    const ObjectHandle filter =
        setup.scene.AddTest(query, option, EnvTestPurpose::Filter, Span<const float>(SlowValue, 1));
    auto* filterData = setup.scene.TestData(filter);
    REQUIRE(filterData != nullptr);
    filterData->filterType = EnvTestFilterType::Minimum;
    // T: Root(selector, service → Target) [Deeper(→ T, decorator Gate), Wait]
    const ObjectHandle tree = setup.scene.Tree(20);
    const ObjectHandle root = setup.scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle service = setup.scene.Node<BtServiceRunEqs>(tree, "Service");
    auto* serviceData = setup.scene.Get<BtServiceRunEqs>(service);
    REQUIRE(serviceData != nullptr);
    serviceData->blackboardKey.selectedKeyName = setup.scene.N("Target");
    // frame마다 tick해 앞 질의가 끝나면 바로 다시 질의한다 — manager가 Tick에 한 단계만 돌리므로
    // 두 instance의 질의가 함께 기다리는 frame이 생긴다.
    serviceData->interval = static_cast<float>(FrameSeconds);
    serviceData->randomDeviation = 0.0f;
    REQUIRE(asset_test::WithBorrow<BtServiceRunEqs>(
        setup.scene.registry, service, [&](BtServiceRunEqs& value) noexcept {
            return setup.scene.registry
                .SetReference(setup.scene.access, service, value.eqsRequest.queryTemplate, query)
                .IsOk();
        }));
    const ObjectHandle deeper = setup.scene.Node<BtTaskRunBehavior>(tree, "Deeper");
    const ObjectHandle gate = setup.scene.Node<ai_fixture::TestDecorator>(tree, "Gate");
    const ObjectHandle wait = setup.scene.Node<ai_fixture::TestTask>(tree, "Wait");
    setup.scene.control.For("Wait").result = BtNodeResult::InProgress;
    REQUIRE(setup.scene.SetRoot(tree, root));
    REQUIRE(setup.scene.AddService<BtCompositeNode>(root, service));
    REQUIRE(setup.scene.AddChild(root, deeper));
    REQUIRE(setup.scene.AddDecorator<BtTaskNode>(deeper, gate));
    REQUIRE(setup.scene.SetSubtree(deeper, tree));
    REQUIRE(setup.scene.AddChild(root, wait));
    REQUIRE(setup.scene.SetBoard(tree, setup.MakeBoard(20)));
    auto built = setup.scene.Build(tree);
    REQUIRE(built);

    // 둘째 instance가 올라오면 Gate를 닫아 재귀를 둘에서 멈춘다(둘째 instance는 Wait로 간다).
    ResetClock(SliceClockStep);
    REQUIRE(RunBehaviorTree(current, setup.ai, built.Value()));
    auto brain = current.With<AiController>(
        setup.ai, [](AiController& value) noexcept { return value.Brain(); });
    REQUIRE(brain);
    auto stackSize = [&]() noexcept {
        auto size = current.With<BehaviorTreeComponent>(
            brain.Value(),
            [](BehaviorTreeComponent& value) noexcept { return value.InstanceStackSize(); });
        return size ? size.Value() : usize{0};
    };
    REQUIRE(setup.RunUntil([&]() noexcept { return stackSize() >= RecursiveInstances; }));
    setup.scene.control.For("Gate").condition = false;
    REQUIRE(setup.RunUntil([&]() noexcept {
        return setup.scene.events.CountOf("Wait", ai_fixture::TestEventKind::Execute) >= 1;
    }));
    REQUIRE(stackSize() == RecursiveInstances);

    // 두 instance의 service가 각자 질의한다 — 끝나지 않은 질의 둘이 함께 있는 frame이 있다. 질의
    // id는 0부터 차례로 나므로 그 frame은 RecursiveQueryCount 안에 온다(앞 단계가 질의를 더 내면
    // 범위를 넓힌다 — 놓치면 거짓 통과가 아니라 실패다).
    CHECK(setup.RunUntil([&]() noexcept {
        usize running = 0;
        for (int32 id = 0; id <= RecursiveQueryCount; ++id) {
            const EnvQueryInstance* const instance = setup.world.Manager().FindQuery(id);
            if (instance != nullptr && !instance->IsFinished()) {
                ++running;
            }
        }

        return running >= RecursiveInstances;
    }));

    // 두 instance의 service가 여러 번 질의해 끝을 받는다 — 둘째 instance의 끝도 제 memory를 찾는다.
    CHECK(setup.RunUntil([&]() noexcept {
        return setup.world.Manager().FindQuery(RecursiveQueryCount) != nullptr;
    }));
    CHECK(setup.Target() == point[0]);
    CHECK(stackSize() == RecursiveInstances);
    CHECK(setup.logs.Count(LogLevel::Error, NotWaiting) == 0);
}

// 13.13절(manager 정리): 질의 중 World가 끝나도 Error·실행 없이 끝난다(끝내기 연기 시험). 정리
// 순서(Actor 정리 — BT 멈춤·질의 중단 — 가 Subsystem 정리보다 앞)는 World::Shutdown이 정한다 —
// 이 시험은 그 순서를 가려내지 못한다(거꾸로여도 task 완료는 Error 경로가 없다).
TEST(EqsBt_WorldShutdownWhileQuerying) {
    Setup setup;
    REQUIRE(setup.ready);
    const Vec3d point[] = {Vec3d(120.0, 0.0, 0.0)};
    const ObjectHandle query =
        setup.MakeQuery(21, Span<const Vec3d>(point, 1), Span<const float>(SlowValue, 1));
    const ObjectHandle tree = setup.MakeTaskTree(21, setup.MakeBoard(21), query);
    REQUIRE(!tree.IsNull());
    auto built = setup.scene.Build(tree);
    REQUIRE(built);

    ResetClock(SliceClockStep);
    REQUIRE(RunBehaviorTree(setup.world.Current(), setup.ai, built.Value()));
    REQUIRE(
        setup.RunUntil([&]() noexcept { return setup.world.Manager().FindQuery(0) != nullptr; }));
    REQUIRE(!setup.world.Manager().FindQuery(0)->IsFinished());
    CHECK(setup.world.engine->Shutdown().IsOk());
    setup.world.engine.Reset();

    (void)setup.logs.logs.Pump();
    // 기록 상한에 닿으면 뒤의 Error를 놓친다.
    CHECK(setup.logs.capture.count < ai_bt_test::TreeLogCapture::MaxRecords);
    uint32 errors = 0;
    for (uint32 index = 0; index < setup.logs.capture.count; ++index) {
        if (setup.logs.capture.levels[index] == LogLevel::Error) {
            ++errors;
        }
    }

    CHECK(errors == 0);
    CHECK(setup.scene.events.CountOf("After", ai_fixture::TestEventKind::Execute) == 0);
}

} // namespace rocks::eqs_test::behavior_tree_file
