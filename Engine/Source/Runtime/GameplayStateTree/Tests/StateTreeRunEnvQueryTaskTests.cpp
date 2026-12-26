#include "StateTreeTaskTestSupport.h"

#include <Ai/DataProviders/AiDataProviderQueryParams.generated.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorActorsOfClass.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorActorsOfClass.h>
#include <Ai/Tests/EqsTestSupport.h>
#include <Base/InitializerList.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <GameplayStateTree/Tasks/StateTreeRunEnvQueryTask.generated.h>
#include <GameplayStateTree/Tasks/StateTreeRunEnvQueryTask.h>
#include <GameplayStateTree/Tasks/StateTreeRunEnvQueryTaskInstanceData.generated.h>

// EQS 질의 task의 시험이다(Docs/Design/StateTree 12.8절, SR6d): 결과 형식 넷, 찾지 못함, 매개변수,
// 나가면 멈추기.
namespace rocks::test {

namespace state_tree_run_env_query_task_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using ai_fixture::TestEqsGenerator;
using ai_fixture::TestEqsTest;
using eqs_test::EqsWorld;
using state_tree_parameter_test::ValueName;
using QueryData = StateTreeRunEnvQueryTaskInstanceData;

constexpr int FrameLimit = 30;
const Vec3d Near(100.0, 0.0, 0.0);
const Vec3d Far(500.0, 0.0, 0.0);
const Vec3d Points[] = {Near, Far};
// 점마다의 시험 값과, Far만 넘는 하한이다.
constexpr float Values[] = {1.0f, 5.0f};
constexpr float Limit = 3.0f;

constexpr const char* NoQueryWarning = "State Tree ({Asset}) node ({Node}) has no query to run";
constexpr const char* KeyWarning =
    "State Tree ({Asset}) node ({Node}) query parameter {Param} has a blackboard key; a State Tree "
    "uses its value";
constexpr const char* WantsActorsWarning =
    "State Tree ({Asset}) node ({Node}) wants actors but its query finds locations";

struct QueryTree : TaskTree<StateTreeRunEnvQueryTask> {
    QueryTree() noexcept : TaskTree(GeneratedType<StateTreeComponentSchema>::Id()) {
    }

    // generator 하나를 쓰는 질의를 만들어 task에 둔다.
    bool Use(ObjectHandle query, ObjectHandle generator) noexcept {
        option = scene.Sub<EnvQueryOption>(query);
        return !option.IsNull() && !generator.IsNull() &&
               asset_test::WithBorrow<EnvQuery>(
                   scene.registry, query,
                   [&](EnvQuery& data) noexcept {
                       return scene.registry.AddReference(scene.access, query, data.options, option)
                           .IsOk();
                   }) &&
               asset_test::WithBorrow<EnvQueryOption>(
                   scene.registry, option,
                   [&](EnvQueryOption& data) noexcept {
                       return scene.registry
                           .SetReference(scene.access, option, data.generator, generator)
                           .IsOk();
                   }) &&
               asset_test::WithBorrow<StateTreeRunEnvQueryTask>(
                   scene.registry, subject, [&](StateTreeRunEnvQueryTask& data) noexcept {
                       return scene.registry
                           .SetReference(scene.access, subject, data.queryTemplate, query)
                           .IsOk();
                   });
    }

    bool UsePoints(Span<const Vec3d> points) noexcept {
        const ObjectHandle query = scene.Sub<EnvQuery>(tree);
        const ObjectHandle generator = scene.Sub<TestEqsGenerator>(query);
        auto* const data = Get<TestEqsGenerator>(generator);
        if (data == nullptr || !data->points.TryAppend(points)) {
            return false;
        }

        data->clock = &eqs_test::Clock().now;
        return Use(query, generator);
    }

    // 클래스가 actorClass인 Actor를 모두 찾는다.
    bool UseActors(TypeId actorClass) noexcept {
        const ObjectHandle query = scene.Sub<EnvQuery>(tree);
        const ObjectHandle generator = scene.Sub<EnvQueryGeneratorActorsOfClass>(query);
        auto* const data = Get<EnvQueryGeneratorActorsOfClass>(generator);
        if (data == nullptr) {
            return false;
        }

        data->searchedActorClass = actorClass;
        data->generateOnlyActorsInRadius.defaultValue = false;
        return Use(query, generator);
    }

    // 결과를 형식이 member인 전역 매개변수 Value에 쓰게 한다.
    bool WriteTo(const BagMember& member) noexcept {
        const BagMember members[] = {member};
        PropertyBag bag;
        return MakeBag(scene.registry.Types(), scene.env.allocator, members, bag) &&
               FeedBag<QueryData>(*this, task->id, "result", Move(bag));
    }

    // 결과를 initial이던 위치 매개변수 Value에 쓰게 한다.
    bool WriteOver(const Vec3d& initial) noexcept {
        return FeedInput<QueryData>(*this, task->id, "result", initial);
    }

    // 점마다 Values를 주는 질의 시험을 더한다.
    TestEqsTest* AddTest(EnvTestPurpose purpose) noexcept {
        const ObjectHandle test = scene.Sub<TestEqsTest>(option);
        auto* const data = Get<TestEqsTest>(test);
        const bool added =
            data != nullptr && data->values.TryAppend(Span<const float>(Values)) &&
            asset_test::WithBorrow<EnvQueryOption>(
                scene.registry, option, [&](EnvQueryOption& value) noexcept {
                    return scene.registry.AddReference(scene.access, option, value.tests, test)
                        .IsOk();
                });
        if (!added) {
            return nullptr;
        }

        data->testPurpose = purpose;
        return data;
    }

    ObjectHandle option;
};

BagMember LocationMember(PropertyBagContainerType container = {}) noexcept {
    return {"Value", PropertyBagPropertyType::Struct, GeneratedType<Vec3d>::Id(), container};
}

BagMember ActorMember(PropertyBagContainerType container = {}) noexcept {
    return {"Value", PropertyBagPropertyType::Object, GeneratedType<Actor>::Id(), container};
}

// 원점의 Actor가 tree를 돌리는 장면이다. tree가 이것보다 오래 산다.
struct QueryScene {
    QueryScene() noexcept {
        eqs_test::ResetClock(0.0);
    }

    bool Run(QueryTree& tree, bool automatic = true) noexcept {
        if (!world.engine && !world.Start()) {
            return false;
        }

        brain = AttachTree<StateTreeComponent>(world.Current(), world.ActorAt(Vec3d()),
                                               tree.Build(), automatic);
        return !brain.IsNull();
    }

    bool Reaches(StringView state) noexcept {
        for (int frame = 0; frame < FrameLimit; ++frame) {
            if (StateIs(world.Current(), brain, state)) {
                return true;
            }

            CHECK(world.engine->RunFrame());
        }

        return StateIs(world.Current(), brain, state);
    }

    // read(전역 매개변수)의 답이다.
    template <class Read>
    bool Result(Read&& read) noexcept {
        auto answer = world.Current().With<StateTreeComponent>(
            brain, [&](StateTreeComponent& component) noexcept {
                return read(component.InstanceData().GlobalParameters());
            });
        return answer && answer.Value();
    }

    // 도는 질의의 번호다.
    int32 QueryId(const QueryTree& tree) noexcept {
        auto id = world.Current().With<StateTreeComponent>(
            brain, [&](StateTreeComponent& component) noexcept {
                // 읽기만 한다.
                auto& data = const_cast<StateTreeInstanceData&>(component.InstanceData());
                const auto* value = static_cast<const QueryData*>(
                    data.GetMutable(state_tree_binding_test::NodeOf(*data.Template(), tree.task->id)
                                        .InstanceDataHandle()));
                return value != nullptr ? value->queryId : EnvQueryInvalidId;
            });
        return id ? id.Value() : EnvQueryInvalidId;
    }

    bool LocationIs(const Vec3d& expected) noexcept {
        return Result([&](const PropertyBag& bag) noexcept {
            auto value = bag.GetStruct(ValueName, GeneratedType<Vec3d>::Id());
            return value && *static_cast<const Vec3d*>(value.Value()) == expected;
        });
    }

    void Do(void (*action)(StateTreeComponent& component) noexcept) noexcept {
        CHECK(world.Current().With<StateTreeComponent>(brain, action));
    }

    EqsWorld world;
    ObjectHandle brain;
};

} // namespace

TEST(StateTreeRunEnvQueryTask_WritesTheBestLocation) {
    QueryTree tree;
    REQUIRE(tree.ready && tree.UsePoints(Points) && tree.WriteTo(LocationMember()) &&
            tree.AddTest(EnvTestPurpose::Score) != nullptr);
    QueryScene scene;
    REQUIRE(scene.Run(tree));
    CHECK(scene.Reaches("Done") && scene.LocationIs(Far));
}

TEST(StateTreeRunEnvQueryTask_WritesAllLocations) {
    QueryTree tree;
    REQUIRE(tree.ready && tree.UsePoints(Points) &&
            tree.WriteTo(LocationMember(PropertyBagContainerType::Array)));
    tree.task->instance.runMode = EnvQueryRunMode::AllMatching;
    QueryScene scene;
    REQUIRE(scene.Run(tree));
    CHECK(scene.Reaches("Done"));
    CHECK(scene.Result([](const PropertyBag& bag) noexcept {
        auto array = bag.GetArray(ValueName);
        if (!array || array.Value().Num() != 2) {
            return false;
        }

        double sum = 0.0;
        for (usize index = 0; index < 2; ++index) {
            auto item = array.Value().GetStruct(index, GeneratedType<Vec3d>::Id());
            sum += item ? static_cast<const Vec3d*>(item.Value())->x : 0.0;
        }

        return sum == Near.x + Far.x;
    }));
}

TEST(StateTreeRunEnvQueryTask_WritesActors) {
    for (const PropertyBagContainerType container :
         {PropertyBagContainerType::None, PropertyBagContainerType::Array}) {
        QueryTree tree;
        REQUIRE(tree.ready && tree.UseActors(GeneratedType<AiController>::Id()) &&
                tree.WriteTo(ActorMember(container)));
        tree.task->instance.runMode = EnvQueryRunMode::AllMatching;
        QueryScene scene;
        REQUIRE(scene.world.Start());
        auto wanted = scene.world.Current().SpawnActor<AiController>();
        REQUIRE(wanted && scene.Run(tree));
        CHECK(scene.Reaches("Done"));
        CHECK(scene.Result([&](const PropertyBag& bag) noexcept {
            FieldValue value(scene.world.allocator);
            if (container == PropertyBagContainerType::None) {
                return bag.GetValue(ValueName, value).IsOk() && value.reference == wanted.Value();
            }

            auto array = bag.GetArray(ValueName);
            return array && array.Value().Num() == 1 && array.Value().GetValue(0, value).IsOk() &&
                   value.reference == wanted.Value();
        }));
    }
}

// 위치를 찾는 질의의 결과는 Actor에 쓸 수 없다.
TEST(StateTreeRunEnvQueryTask_LocationsAreNotActors) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    QueryTree tree;
    REQUIRE(tree.ready && tree.UsePoints(Points) && tree.WriteTo(ActorMember()));
    QueryScene scene;
    REQUIRE(scene.Run(tree));
    CHECK(scene.Reaches("Failed"));
    CHECK(logs.Count(LogLevel::Warning, WantsActorsWarning) == 1);
}

TEST(StateTreeRunEnvQueryTask_FindsNothing) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    QueryTree empty;
    REQUIRE(empty.ready && empty.UsePoints({}) && empty.WriteOver(Near));
    QueryTree missing;
    REQUIRE(missing.ready && missing.WriteTo(LocationMember()));
    QueryScene scene;
    REQUIRE(scene.Run(empty));
    CHECK(scene.Reaches("Failed") && scene.LocationIs(Near));
    CHECK(logs.Count(LogLevel::Warning, NoQueryWarning) == 0);
    REQUIRE(scene.Run(missing));
    CHECK(logs.Count(LogLevel::Warning, NoQueryWarning) == 1);
    CHECK(scene.Reaches("Failed"));

    // EQS가 없는 World다.
    GameWorld plain;
    REQUIRE(plain.Start());
    const ObjectHandle brain =
        AttachTree<StateTreeComponent>(plain.Current(), plain.Spawn<Actor>(), empty.Build());
    REQUIRE(!brain.IsNull() && plain.engine->RunFrame() && plain.engine->RunFrame());
    CHECK(StateIs(plain.Current(), brain, "Failed"));
}

// 질의의 하한을 매개변수로 준다. blackboard key가 있어도 값을 쓴다.
TEST(StateTreeRunEnvQueryTask_PassesParameters) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    QueryTree tree;
    REQUIRE(tree.ready && tree.UsePoints(Points) && tree.WriteTo(LocationMember()));
    auto* const data = tree.AddTest(EnvTestPurpose::Filter);
    Allocator& allocator = tree.scene.env.allocator;
    REQUIRE(data != nullptr && data->floatValueMin.binding.Emplace<AiDataProviderQueryParams>(
                                   tree.scene.registry.Types(), allocator));
    const Name limit = tree.scene.N("Limit");
    data->floatValueMin.binding.Get<AiDataProviderQueryParams>()->paramName = limit;
    data->filterType = EnvTestFilterType::Minimum;
    AiDynamicParam param(allocator);
    param.paramName = limit;
    param.value = Limit;
    param.blackboardKey.selectedKeyName = tree.scene.N("Key");
    REQUIRE(tree.task->instance.queryConfig.TryPushBack(Move(param)));
    QueryScene scene;
    REQUIRE(scene.Run(tree));
    CHECK(logs.Count(LogLevel::Warning, KeyWarning) == 1);
    CHECK(scene.Reaches("Done") && scene.LocationIs(Far));
}

// 나가면 질의도 바로 멈추고, 다시 시작하면 새 질의로 끝난다.
TEST(StateTreeRunEnvQueryTask_ExitStopsTheQuery) {
    QueryTree tree;
    REQUIRE(tree.ready && tree.UsePoints(Points) && tree.WriteTo(LocationMember()));
    QueryScene scene;
    REQUIRE(scene.Run(tree, false));
    REQUIRE(scene.world.engine->RunFrame());
    EnvQueryManager& manager = scene.world.Manager();
    scene.Do([](StateTreeComponent& component) noexcept { component.StartLogic(); });
    CHECK(StateIs(scene.world.Current(), scene.brain, "Act"));
    CHECK(manager.RunningQueryCount() == 1);
    const EnvQueryInstance* const query = manager.FindQuery(scene.QueryId(tree));
    REQUIRE(query != nullptr && !query->IsFinished());
    // 멈춘 질의는 다음 Tick까지 목록에 남는다.
    scene.Do([](StateTreeComponent& component) noexcept { component.StopLogic("test"); });
    CHECK(manager.RunningQueryCount() == 1 && query->IsAborted());
    CHECK(scene.world.engine->RunFrame() && manager.RunningQueryCount() == 0);

    scene.Do([](StateTreeComponent& component) noexcept { component.StartLogic(); });
    scene.Do([](StateTreeComponent& component) noexcept { component.StartLogic(); });
    CHECK(StateIs(scene.world.Current(), scene.brain, "Act"));
    CHECK(scene.Reaches("Done"));
}

// 유지 전환으로 바로 다시 들어가면 멈춘 앞 질의의 결과로 끝나지 않는다.
TEST(StateTreeRunEnvQueryTask_Reenters) {
    QueryTree tree;
    REQUIRE(tree.ready && tree.UsePoints(Points) && tree.WriteTo(LocationMember()) &&
            tree.ReenterOnEvent());
    QueryScene scene;
    REQUIRE(scene.Run(tree, false) && scene.world.engine->RunFrame());
    World& world = scene.world.Current();
    scene.Do([](StateTreeComponent& component) noexcept { component.StartLogic(); });
    const int32 first = scene.QueryId(tree);
    REQUIRE(first != EnvQueryInvalidId && SendReenter(world, scene.world.allocator, scene.brain));
    // tree가 EQS보다 먼저 돌므로 첫 질의는 아직 돌고 있다.
    REQUIRE(scene.world.engine->RunFrame());
    CHECK(StateIs(world, scene.brain, "Act") && scene.QueryId(tree) != first);
    CHECK(scene.Reaches("Done"));
}

} // namespace state_tree_run_env_query_task_tests_file

} // namespace rocks::test
