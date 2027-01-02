// 식물 그래프 계산기의 시험이다(Docs/Design/Foliage 15.5절, 15.6절).
#include "PlantEditTestSupport.h"
#include "PlantGraphToolsTestEnv.h"

#include <Base/InitializerList.h>
#include <ObjectSerialization/StructRecord.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.generated.h>
#include <PlantGraph/Nodes/PlantRadiusSettings.generated.h>
#include <PlantGraph/Nodes/PlantScaleSettings.generated.h>
#include <Platform/Thread.h>

namespace rocks::test::plant_graph_runner_file {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;

// 씨앗 일곱에서 Gravity까지 넷을 이은 문서와 계산기다.
struct Bench {
    explicit Bench(PlantToolsEnv& env, usize cacheBytes = PlantGraphRunner::DefaultCacheBytes)
        : document(env), runner(env.allocator, cacheBytes), output(env.allocator) {
        scatter = document.Add(PlantPointScatterNode);
        seeds = document.AddAfter(scatter, PlantSeedGeneratorNode, "Seeds");
        scale = document.AddAfter(seeds, "Plant.Scale");
        gravity = document.AddAfter(scale, "Plant.Gravity");
        document.SetInteger<PlantPointScatterSettings>(scatter, "count", 7);
    }

    Result<void> Run(Guid target, const CancelToken& cancel = CancelToken()) noexcept {
        if (auto built = document.Build(target); !built) {
            return built;
        }

        return runner.Run(document.plan, cancel, output);
    }

    PlantTestDocument document;
    PlantGraphRunner runner;
    PlantGraphRunner::Output output;
    Guid scatter;
    Guid seeds;
    Guid scale;
    Guid gravity;
};

} // namespace

TEST(PlantGraphRunner_ComputesTheTargets) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Bench bench(env);
    bench.document.SetFloat<PlantScaleSettings>(bench.scale, "scale", 3.0f);
    const Guid targets[] = {bench.gravity, bench.scatter};
    REQUIRE(bench.document.Build(targets));
    REQUIRE(bench.runner.Run(bench.document.plan, CancelToken(), bench.output));
    REQUIRE(bench.output.values.Size() == 2 && bench.output.computedSteps == 4);
    const PlantValue& plants = bench.output.values[0];
    const PlantValue& seeds = bench.output.values[1];
    REQUIRE(plants.Is(PlantPinType::Skeleton) && seeds.Is(PlantPinType::Seeds));
    CHECK(plants.Skeleton().branches.Size() == 7 && seeds.Seeds().points.Size() == 7);
    CHECK(plants.Tree().Order().Size() == 7);
    CHECK(plant_skeleton::IsNear(plants.Skeleton().points[0].radius,
                                 3.0f * seeds.Seeds().points[0].radius));
}

TEST(PlantGraphRunner_RunsEveryNode) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    for (const PlantNodeType& type : PlantNodeTypes()) {
        Bench bench(env);
        // 팔레트까지 이어야 하는 노드는 그 노드의 시험이 본다.
        if (type.inputs.IsEmpty() || type.inputs[0].key != StringView("Skeleton") ||
            (type.inputs.Size() > 1 && !type.inputs[1].isOptional)) {
            continue;
        }

        const Guid node = bench.document.AddAfter(bench.seeds, type.type);
        REQUIRE(bench.Run(node));
        if (type.output == PlantPinType::Mesh) {
            CHECK(bench.output.values[0].Body().mesh.parts.Size() == 7);
            CHECK(bench.output.problems.IsEmpty());
            continue;
        }

        // Grower는 가지를 더한다.
        const usize branches = bench.output.values[0].Skeleton().branches.Size();
        CHECK(type.type == StringView("Plant.Grower") ? branches >= 7 : branches == 7);
        CHECK(bench.output.problems.IsEmpty());
    }
}

// 배열이 있는 설정은 객체 Registry의 메모리에서 계획의 메모리로 옮겨 담는다.
TEST(PlantGraphRunner_ReadsTheCurvesOfTheSettings) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Bench bench(env);
    const Guid radius = bench.document.AddAfter(bench.seeds, "Plant.RecomputeRadius");
    PlantRadiusSettings settings(env.objects.ObjectAllocator());
    settings.trunkRadius = 8.0f;
    REQUIRE(settings.taperProfile.TryUpdateOrAddKey(0.0f, 0.5f) &&
            settings.taperProfile.TryUpdateOrAddKey(1.0f, 0.5f));
    auto lease =
        env.types.AcquireValueType(GeneratedType<PlantRadiusSettings>::Id(), TypeKind::Struct);
    REQUIRE(lease);
    bench.document.SetRecord(radius,
                             SaveStructRecord(env.allocator, env.objects, env.objects.OwnerAccess(),
                                              lease.Value(), &settings));
    REQUIRE(bench.document.isReady && bench.Run(radius));
    for (const PlantPoint& point : bench.output.values[0].Skeleton().points) {
        CHECK(plant_skeleton::IsNear(point.radius, 4.0f));
    }
}

TEST(PlantGraphRunner_RecomputesOnlyWhatChanged) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Bench bench(env);
    REQUIRE(bench.Run(bench.gravity));
    CHECK(bench.output.computedSteps == 4);
    REQUIRE(bench.Run(bench.gravity));
    CHECK(bench.output.computedSteps == 0 && bench.output.values.Size() == 1);

    bench.document.SetFloat<PlantScaleSettings>(bench.scale, "scale", 2.0f);
    REQUIRE(bench.Run(bench.gravity));
    CHECK(bench.output.computedSteps == 2);

    // 앞의 설정으로 돌아가면 다시 계산하지 않는다.
    bench.document.SetFloat<PlantScaleSettings>(bench.scale, "scale", 4.0f);
    REQUIRE(bench.Run(bench.gravity));
    bench.document.SetFloat<PlantScaleSettings>(bench.scale, "scale", 2.0f);
    REQUIRE(bench.Run(bench.gravity));
    CHECK(bench.output.computedSteps == 0);

    bench.runner.ClearCache();
    REQUIRE(bench.Run(bench.gravity));
    CHECK(bench.output.computedSteps == 4);
}

TEST(PlantGraphRunner_KeepsTheWarningsOfRememberedNodes) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Bench bench(env);
    // 반지름 0인 자리에 간격을 두면 하나만 놓인다.
    nodegraph::NodePropertyWriter writer(env.allocator,
                                         GeneratedType<PlantPointScatterSettings>::Schema());
    REQUIRE(writer.WriteInteger("count", 5) && writer.WriteFloat("radius", 0.0f) &&
            writer.WriteFloat("minSpacing", 10.0f));
    bench.document.SetRecord(bench.scatter, writer.Finish());
    for (const uint32 computed : {4u, 0u}) {
        REQUIRE(bench.Run(bench.gravity));
        CHECK(bench.output.computedSteps == computed);
        REQUIRE(bench.output.problems.Size() == 1);
        const PlantGraphProblem& problem = bench.output.problems[0];
        CHECK(problem.IsWarning() && problem.kind == PlantGraphProblemKind::FewerSeeds);
        CHECK(problem.node == bench.scatter && problem.graph == PlantMainGraphId);
        CHECK(problem.count == 4);
    }
}

// 기억할 자리가 마지막 결과만큼뿐이어도, 그것이 있으면 그 앞을 다시 계산하지 않는다. 앞의 경고는
// 그대로 나온다.
TEST(PlantGraphRunner_NeedsOnlyTheLastResult) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Bench full(env);
    REQUIRE(full.Run(full.gravity));
    Bench bench(env, full.output.values[0].ByteSize() * 3 / 2);
    nodegraph::NodePropertyWriter writer(env.allocator,
                                         GeneratedType<PlantPointScatterSettings>::Schema());
    REQUIRE(writer.WriteInteger("count", 7) && writer.WriteFloat("radius", 400.0f) &&
            writer.WriteFloat("minSpacing", 390.0f));
    bench.document.SetRecord(bench.scatter, writer.Finish());
    REQUIRE(bench.Run(bench.gravity));
    CHECK(bench.output.computedSteps == 4 && bench.output.problems.Size() == 1);
    REQUIRE(bench.Run(bench.gravity));
    CHECK(bench.output.computedSteps == 0);
    REQUIRE(bench.output.problems.Size() == 1);
    CHECK(bench.output.problems[0].node == bench.scatter);
}

// 경고한 노드를 두 갈래로 읽어도 경고는 하나이고, 설정이 같은 두 노드는 저마다 알린다.
TEST(PlantGraphRunner_TellsEachWarningOnce) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Bench bench(env);
    const auto crowd = [&](Guid scatter) noexcept {
        nodegraph::NodePropertyWriter writer(env.allocator,
                                             GeneratedType<PlantPointScatterSettings>::Schema());
        REQUIRE(writer.WriteInteger("count", 5) && writer.WriteFloat("radius", 0.0f) &&
                writer.WriteFloat("minSpacing", 10.0f));
        bench.document.SetRecord(scatter, writer.Finish());
    };
    crowd(bench.scatter);
    const Guid twin = bench.document.Add(PlantPointScatterNode);
    crowd(twin);
    const Guid targets[] = {bench.gravity, bench.scale, bench.gravity, twin};
    for (uint32 pass = 0; pass < 2; ++pass) {
        REQUIRE(bench.document.Build(targets));
        REQUIRE(bench.runner.Run(bench.document.plan, CancelToken(), bench.output));
        CHECK(bench.output.values.Size() == 4 && bench.output.problems.Size() == 2);
        // 쌍둥이는 지문이 같아 한 번만 계산한다.
        CHECK(bench.output.computedSteps == (pass == 0 ? 4u : 0u));
    }

    CHECK(bench.output.problems[0].node == bench.scatter);
    CHECK(bench.output.problems[1].node == twin);
}

TEST(PlantGraphRunner_StopsWhenCancelled) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Bench bench(env);
    auto source = CancelSource::Create(env.allocator);
    REQUIRE(source);
    source.Value().Cancel();
    auto ran = bench.Run(bench.gravity, source.Value().Token());
    CHECK(!ran && ran.Error() == ErrorCode::Cancelled);
    CHECK(bench.output.values.IsEmpty() && bench.output.computedSteps == 0);
    CHECK(bench.Run(bench.gravity));
}

TEST(PlantGraphRunner_WorksWithoutRoomToRemember) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Bench bench(env, 0);
    for (uint32 pass = 0; pass < 2; ++pass) {
        REQUIRE(bench.Run(bench.gravity));
        CHECK(bench.output.computedSteps == 4 && bench.output.values.Size() == 1);
    }
}

TEST(PlantGraphRunner_GivesTheSameResultOnAnotherThread) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Bench bench(env);
    REQUIRE(bench.Run(bench.gravity));
    const PlantValue here = bench.output.values[0];

    PlantGraphRunner runner(env.allocator);
    PlantGraphRunner::Output output(env.allocator);
    struct Job {
        PlantGraphRunner& runner;
        const PlantGraphPlan& plan;
        PlantGraphRunner::Output& output;
        bool isDone = false;
    } job{runner, bench.document.plan, output};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* data) noexcept {
                    Job& work = *static_cast<Job*>(data);
                    work.isDone = work.runner.Run(work.plan, CancelToken(), work.output).IsOk();
                },
                &job) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    REQUIRE(job.isDone && output.values.Size() == 1);
    CHECK(plant_skeleton::IsSameSkeleton(here.Skeleton(), output.values[0].Skeleton()));
}

TEST(PlantValue_RefusesABrokenSkeleton) {
    Allocator& allocator = plant_skeleton::TestAllocator();
    PlantSkeleton skeleton(allocator);
    plant_skeleton::BuildSmallPlant(skeleton);
    skeleton.points[2].budNumber = skeleton.points[1].budNumber;
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    CHECK(!PlantValue::FromSkeleton(allocator, Move(skeleton), fault));
    CHECK(fault == PlantSkeletonFault::BadNumber);
}

TEST(PlantValueCache_KeepsALimitedNumberOfResults) {
    Allocator& allocator = plant_skeleton::TestAllocator();
    PlantValueCache cache(allocator, 1024 * 1024);
    auto value = PlantValue::FromSeeds(allocator, PlantSeeds(allocator));
    REQUIRE(value);
    const auto keyOf = [](usize index) noexcept {
        ContentHash key;
        key.bytes[0] = static_cast<uint8>(index);
        key.bytes[1] = static_cast<uint8>(index >> 8);
        return key;
    };
    for (usize index = 0; index <= PlantValueCache::MaxEntries; ++index) {
        cache.Store(keyOf(index), value.Value(), {});
    }

    CHECK(cache.Find(keyOf(0)) == nullptr);
    CHECK(cache.Find(keyOf(1)) != nullptr && cache.Find(keyOf(PlantValueCache::MaxEntries)));
    CHECK(cache.ByteSize() == value.Value().ByteSize() * PlantValueCache::MaxEntries);
}

TEST(PlantValueCache_DropsTheOldestFirst) {
    Allocator& allocator = plant_skeleton::TestAllocator();
    const auto makeValue = [&allocator]() noexcept {
        PlantSeeds seeds(allocator);
        CHECK(seeds.points.TryResize(64));
        auto value = PlantValue::FromSeeds(allocator, Move(seeds));
        CHECK(value);
        return value ? value.Value() : PlantValue();
    };
    const PlantValue value = makeValue();
    PlantValueCache cache(allocator, value.ByteSize() * 2);
    const auto keyOf = [](uint8 index) noexcept {
        ContentHash key;
        key.bytes[0] = index;
        return key;
    };
    cache.Store(keyOf(1), value, {});
    cache.Store(keyOf(2), value, {});
    CHECK(cache.Find(keyOf(1)) != nullptr);
    cache.Store(keyOf(3), value, {});
    CHECK(cache.Find(keyOf(1)) != nullptr && cache.Find(keyOf(2)) == nullptr);
    CHECK(cache.Find(keyOf(3)) != nullptr && cache.ByteSize() == value.ByteSize() * 2);
}

} // namespace rocks::test::plant_graph_runner_file
