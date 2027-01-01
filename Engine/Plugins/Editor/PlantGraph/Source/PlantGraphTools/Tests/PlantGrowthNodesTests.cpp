// Grower와 설정 노드의 시험이다(Docs/Design/Foliage 16.7절, 16.11절 "노드").
#include "PlantGraphToolsTestEnv.h"
#include "PlantGrowingTestSupport.h"

#include <ObjectSerialization/StructRecord.h>
#include <PlantGraph/Growth/PlantFoliageSettings.generated.h>
#include <PlantGraph/Growth/PlantGrowerSettings.generated.h>
#include <PlantGraph/Growth/PlantGrowthSettings.generated.h>
#include <PlantGraph/Nodes/PlantAuxinNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantPhyllotaxyNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.generated.h>
#include <Task/WorkerScheduler.h>

namespace rocks::test {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;

// Grower 하나가 든 문서와 계산기다. 몇 해만 키운다.
struct GrowerBench {
    explicit GrowerBench(PlantToolsEnv& env)
        : document(env), runner(env.allocator), output(env.allocator) {
        grower = document.Add("Plant.Grower");
        SetGrower([](PlantGrowerSettings&) noexcept {});
    }

    // 노드의 설정을 적는다. 정하지 않은 것은 기본값이다.
    template <class Settings, class Fill>
    void Set(Guid node, Fill&& fill) noexcept {
        ObjectRegistry& objects = document.env.objects;
        const auto save = [&](Settings& settings) noexcept {
            fill(settings);
            auto lease =
                objects.Types().AcquireValueType(GeneratedType<Settings>::Id(), TypeKind::Struct);
            REQUIRE(lease);
            document.SetRecord(node,
                               SaveStructRecord(document.env.allocator, objects,
                                                objects.OwnerAccess(), lease.Value(), &settings));
        };
        if constexpr (requires(Settings& settings) { settings.HasDefaultCurves(); }) {
            Settings settings(objects.ObjectAllocator());
            save(settings);
        } else {
            Settings settings;
            save(settings);
        }
    }

    // Grower의 설정을 적는다. 해의 수는 늘 5다.
    template <class Fill>
    void SetGrower(Fill&& fill) noexcept {
        Set<PlantGrowerSettings>(grower, [&fill](PlantGrowerSettings& settings) noexcept {
            settings.growthCycles = 5;
            fill(settings);
        });
    }

    // 줄기나 가지에 거는 Phyllotaxy 노드를 더한다.
    Guid AddPhyllotaxy(bool isOnTrunk, bool isOnBranches, float axilAngle) noexcept {
        const Guid node = document.Add("Plant.Phyllotaxy");
        Set<PlantPhyllotaxyNodeSettings>(node, [&](PlantPhyllotaxyNodeSettings& place) noexcept {
            place.isOnTrunk = isOnTrunk;
            place.isOnBranches = isOnBranches;
            place.isOnLeaves = false;
            place.settings.axilAngle = axilAngle;
        });
        return node;
    }

    Result<void> Run(WorkerScheduler* scheduler = nullptr) noexcept {
        if (auto built = document.Build(grower); !built) {
            return built;
        }

        return runner.Run(document.plan, CancelToken(), output, scheduler);
    }

    // 키운 식물의 사본이다.
    PlantSkeleton Grown(WorkerScheduler* scheduler = nullptr) noexcept {
        PlantSkeleton copy(document.env.allocator);
        const bool isGrown = Run(scheduler).IsOk();
        CHECK(isGrown && output.values.Size() == 1 && output.problems.IsEmpty());
        if (isGrown) {
            CHECK(copy.CopyFrom(output.values[0].Skeleton()));
        }

        return copy;
    }

    PlantTestDocument document;
    PlantGraphRunner runner;
    PlantGraphRunner::Output output;
    Guid grower;
};

// 설정 묶음마다 기본값을 알아볼 값 하나다. 거는 곳이 있는 묶음은 모든 곳의 것이 든다.
struct LayerProbe {
    PlantPinType type;
    Array<float*> (*values)(PlantGrowerSettings& settings) noexcept;
};

template <class... Values>
Array<float*> ProbeValues(Values&... values) noexcept {
    Array<float*> all(plant_skeleton::TestAllocator());
    CHECK((all.TryPushBack(&values).IsOk() && ...));
    return all;
}

using Grow = PlantGrowerSettings;
constexpr LayerProbe LayerProbes[] = {
    {PlantPinType::Growth,
     [](Grow& to) noexcept { return ProbeValues(to.growth.segmentLength, to.growth.corymb); }},
    {PlantPinType::Phyllotaxy,
     [](Grow& to) noexcept {
         return ProbeValues(to.trunkPhyllotaxy.axilAngle, to.branchPhyllotaxy.axilAngle,
                            to.leafPhyllotaxy.axilAngle);
     }},
    {PlantPinType::Bifurcation,
     [](Grow& to) noexcept {
         return ProbeValues(to.trunkBifurcation.splitChance, to.branchBifurcation.splitChance);
     }},
    {PlantPinType::Auxin,
     [](Grow& to) noexcept { return ProbeValues(to.trunkAuxin.falloff, to.branchAuxin.falloff); }},
    {PlantPinType::Phototropism,
     [](Grow& to) noexcept {
         return ProbeValues(to.trunkPhototropism.apical, to.branchPhototropism.apical);
     }},
    {PlantPinType::Directional,
     [](Grow& to) noexcept {
         return ProbeValues(to.trunkDirectional.apicalRandomAngle,
                            to.branchDirectional.apicalRandomAngle);
     }},
    {PlantPinType::Gravity, [](Grow& to) noexcept { return ProbeValues(to.gravity.force); }},
    {PlantPinType::Foliage,
     [](Grow& to) noexcept { return ProbeValues(to.foliage.auxinRetention); }},
    {PlantPinType::AgeSenescence,
     [](Grow& to) noexcept { return ProbeValues(to.ageSenescence.degradation); }},
    {PlantPinType::LightSenescence,
     [](Grow& to) noexcept { return ProbeValues(to.lightSenescence.threshold); }},
};

// 기본값인 layer를 덮으면 그 묶음만 기본값으로 돌아온다.
void CheckLayerReachesOnlyItsGroup(const PlantGrowthLayer& layer) noexcept {
    constexpr float Changed = 0.123f;
    PlantGrowerSettings settings(plant_skeleton::TestAllocator());
    for (const LayerProbe& probe : LayerProbes) {
        for (float* const value : probe.values(settings)) {
            *value = Changed;
        }
    }

    REQUIRE(layer.ApplyTo(settings));
    bool isFound = false;
    for (const LayerProbe& probe : LayerProbes) {
        isFound |= probe.type == layer.Type();
        for (const float* const value : probe.values(settings)) {
            CHECK((*value == Changed) == (probe.type != layer.Type()));
        }
    }

    CHECK(isFound);
}

} // namespace

// 아무것도 잇지 않으면 원점의 씨앗 하나를 키운다. 씨앗 노드 둘을 이은 것과 같다.
TEST(PlantGrowerNode_StartsWithOneSeed) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GrowerBench bench(env);
    const PlantSkeleton alone = bench.Grown();
    CHECK(alone.points.Size() > 5 && alone.branches.Size() > 1);
    CHECK(alone.points[0].position == Vec3());

    const Guid scatter = bench.document.Add(PlantPointScatterNode);
    bench.document.SetFloat<PlantPointScatterSettings>(scatter, "radius", 0.0f);
    bench.document.SetInteger<PlantPointScatterSettings>(scatter, "count", 1);
    const Guid seeds = bench.document.AddAfter(scatter, PlantSeedGeneratorNode, "Seeds");
    bench.document.Connect(seeds, "Out", bench.grower, "Skeleton");
    CHECK(plant_growing::IsSamePlant(alone, bench.Grown()));
}

// 이은 뼈대가 비었으면 결과도 비어 있다. 성장 자료가 없는 뼈대는 문제다.
TEST(PlantGrowerNode_FollowsTheGivenSkeleton) {
    SystemAllocator allocator;
    const PlantNodeType* grower = nullptr;
    for (const PlantNodeType& type : PlantNodeTypes()) {
        grower = type.type == StringView("Plant.Grower") ? &type : grower;
    }

    PlantToolsEnv env;
    REQUIRE(env.isReady && grower != nullptr);
    auto work = grower->makeWork({allocator, env.objects, env.objects.OwnerAccess(), {}});
    REQUIRE(work);
    const auto run = [&](PlantSkeleton&& skeleton) noexcept {
        PlantSkeletonFault fault = PlantSkeletonFault::None;
        auto value = PlantValue::FromSkeleton(allocator, Move(skeleton), fault);
        CHECK(value);
        const PlantNodeInput input{0, value ? value.Value() : PlantValue()};
        Array<PlantGraphProblem> warnings(allocator);
        const CancelToken cancel;
        PlantNodeCall call{.allocator = allocator,
                           .inputs = Span<const PlantNodeInput>(&input, 1),
                           .cancel = cancel,
                           .warnings = warnings};
        return work.Value()->Run(call);
    };
    auto empty = run(PlantSkeleton(allocator));
    REQUIRE(empty);
    CHECK(empty.Value().Skeleton().points.IsEmpty());

    PlantSkeleton plain(allocator);
    plant_growing::PlantSeed(plain);
    plain.growth.Clear();
    auto refused = run(Move(plain));
    CHECK(!refused && refused.Error() == ErrorCode::NotReady);
}

// 설정 노드를 이은 것과 같은 값을 Grower에 적은 것의 결과가 같다.
TEST(PlantGrowerNode_SettingsNodesEqualItsOwnSettings) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GrowerBench bench(env);
    const PlantSkeleton plain = bench.Grown();

    bench.SetGrower([](PlantGrowerSettings& settings) noexcept {
        settings.growth.segmentLength = 40.0f;
        settings.isBranchAuxinSame = false;
        settings.branchAuxin.apicalDominance = 0.4f;
        settings.foliage.density = 0;
    });
    const PlantSkeleton inside = bench.Grown();
    CHECK(!plant_growing::IsSamePlant(plain, inside));

    bench.SetGrower([](PlantGrowerSettings&) noexcept {});
    PlantTestDocument& document = bench.document;
    const Guid growth = document.Add("Plant.Growth");
    document.SetFloat<PlantGrowthSettings>(growth, "segmentLength", 40.0f);
    document.Connect(growth, "Out", bench.grower, "Growth");
    const Guid foliage = document.Add("Plant.Foliage");
    document.SetInteger<PlantFoliageSettings>(foliage, "density", 0);
    document.Connect(foliage, "Out", bench.grower, "Foliage");
    const Guid auxin = document.Add("Plant.Auxin");
    bench.Set<PlantAuxinNodeSettings>(auxin, [](PlantAuxinNodeSettings& place) noexcept {
        place.isOnTrunk = false;
        place.settings.apicalDominance = 0.4f;
    });
    document.Connect(auxin, "Out", bench.grower, "Auxin");
    CHECK(plant_growing::IsSamePlant(inside, bench.Grown()));
}

// 설정 노드마다 받는 핀이 하나 있고, 그 값은 Grower의 같은 묶음만 덮는다.
TEST(PlantGrowerNode_EveryLayerReachesItsGroup) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    usize layers = 0;
    const PlantNodeType* grower = nullptr;
    for (const PlantNodeType& type : PlantNodeTypes()) {
        grower = type.type == StringView("Plant.Grower") ? &type : grower;
    }

    REQUIRE(grower != nullptr);
    for (const PlantNodeType& type : PlantNodeTypes()) {
        if (!IsPlantSettingsPin(type.output)) {
            continue;
        }

        ++layers;
        // 그 형식을 받는 핀이 꼭 하나다.
        usize pins = 0;
        for (const PlantNodePin& pin : grower->inputs) {
            pins += pin.type == type.output ? 1 : 0;
            CHECK(pin.isOptional);
        }

        CHECK(pins == 1 && type.inputs.IsEmpty());
        auto work = type.makeWork({env.allocator, env.objects, env.objects.OwnerAccess(), {}});
        REQUIRE(work);
        Array<PlantGraphProblem> warnings(env.allocator);
        const CancelToken cancel;
        PlantNodeCall call{
            .allocator = env.allocator, .inputs = {}, .cancel = cancel, .warnings = warnings};
        auto value = work.Value()->Run(call);
        REQUIRE(value && value.Value().Is(type.output));
        CHECK(!value.Value().Is(PlantPinType::Skeleton) && !value.Value().IsEmpty());
        CHECK(value.Value().ByteSize() > 0);
        CheckLayerReachesOnlyItsGroup(value.Value().Layer());
    }

    CHECK(layers == PlantPinTypeCount - 2);
}

// 거는 곳이 다른 둘은 함께 이을 수 있고, 잇는 차례는 결과를 바꾸지 않는다. 겹치면 문제다.
TEST(PlantGrowerNode_ManySettingsNodesShareAPin) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GrowerBench bench(env);
    bench.SetGrower([](PlantGrowerSettings& settings) noexcept {
        settings.isBranchPhyllotaxySame = false;
        settings.isLeafPhyllotaxySame = false;
        settings.trunkPhyllotaxy.axilAngle = 10.0f;
        settings.branchPhyllotaxy.axilAngle = 70.0f;
    });
    const PlantSkeleton inside = bench.Grown();
    bench.SetGrower([](PlantGrowerSettings&) noexcept {});

    const Guid trunk = bench.AddPhyllotaxy(true, false, 10.0f);
    const Guid branches = bench.AddPhyllotaxy(false, true, 70.0f);
    bench.document.Connect(trunk, "Out", bench.grower, "Phyllotaxy");
    bench.document.Connect(branches, "Out", bench.grower, "Phyllotaxy");
    CHECK(plant_growing::IsSamePlant(inside, bench.Grown()));
    const nodegraph::GraphEdge first = bench.document.Main().edges[0];
    bench.document.Main().edges[0] = bench.document.Main().edges[1];
    bench.document.Main().edges[1] = first;
    CHECK(plant_growing::IsSamePlant(inside, bench.Grown()));

    // 같은 노드가 재경유로 한 번 더 와도 겹침이 아니다.
    const Guid reroute = bench.document.Add("Graph.Reroute");
    bench.document.Connect(trunk, "Out", reroute, "In");
    bench.document.Connect(reroute, "Out", bench.grower, "Phyllotaxy");
    CHECK(plant_growing::IsSamePlant(inside, bench.Grown()));

    const Guid both = bench.AddPhyllotaxy(true, true, 20.0f);
    bench.document.Connect(both, "Out", bench.grower, "Phyllotaxy");
    CHECK(bench.document.FailsWith(bench.grower, PlantGraphProblemKind::SamePlace, bench.grower));
}

// 접힌 노드의 경계를 여럿이 지난다. 하나만 받는 핀에 여럿이 오면 문제다.
TEST(PlantGrowerNode_CollapsedNodesPassManySettings) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GrowerBench bench(env);
    const Guid trunk = bench.AddPhyllotaxy(true, false, 10.0f);
    const Guid branches = bench.AddPhyllotaxy(false, true, 70.0f);
    bench.document.Connect(trunk, "Out", bench.grower, "Phyllotaxy");
    bench.document.Connect(branches, "Out", bench.grower, "Phyllotaxy");
    const PlantSkeleton flat = bench.Grown();

    PlantTestDocument& document = bench.document;
    document.Main().edges.Clear();
    const Guid owner = document.Add(nodegraph::CollapsedNodeTypeName);
    const PlantTestDocument::Inside inside = document.AddInside(owner, "Phyllotaxy");
    document.document.graphs[inside.graph].inputs[0].maxEdges = nodegraph::UnlimitedEdges;
    const Guid grower = document.Add("Plant.Grower", inside.graph);
    bench.Set<PlantGrowerSettings>(
        grower, [](PlantGrowerSettings& settings) noexcept { settings.growthCycles = 5; });
    document.Connect(inside.entry, "Places", grower, "Phyllotaxy", inside.graph);
    document.Connect(grower, "Out", inside.exit, "Plants", inside.graph);
    document.Connect(trunk, "Out", owner, "Places");
    document.Connect(branches, "Out", owner, "Places");
    bench.grower = owner;
    CHECK(plant_growing::IsSamePlant(flat, bench.Grown()));

    const Guid growth = document.Add("Plant.Growth");
    const Guid other = document.Add("Plant.Growth");
    document.document.graphs[inside.graph].inputs[0].type = env.Intern("Growth");
    document.document.graphs[inside.graph].edges[0].toPin = env.Intern("Growth");
    document.Main().edges.Clear();
    document.Connect(growth, "Out", owner, "Places");
    document.Connect(other, "Out", owner, "Places");
    CHECK(document.FailsWith(owner, PlantGraphProblemKind::ManyConnections, grower));
}

// 설정 노드에는 보일 것이 없다. 재경유와 접힌 노드를 지나도 그렇다.
TEST(PlantGrowerNode_SettingsNodesHaveNothingToShow) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    PlantTestDocument document(env);
    const Guid auxin = document.Add("Plant.Auxin");
    CHECK(document.FailsWith(auxin, PlantGraphProblemKind::NoOutput, auxin));
    const Guid reroute = document.Add("Graph.Reroute");
    document.Connect(auxin, "Out", reroute, "In");
    CHECK(document.FailsWith(reroute, PlantGraphProblemKind::NoOutput, auxin));
    const Guid loose = document.Add("Graph.Reroute");
    CHECK(document.FailsWith(loose, PlantGraphProblemKind::MissingInput, loose));

    // 다른 묶음의 핀에는 이을 수 없다.
    const Guid grower = document.Add("Plant.Grower");
    document.Connect(auxin, "Out", grower, "Growth");
    CHECK(document.FailsWith(grower, PlantGraphProblemKind::BadConnection, grower));
}

// 설정을 잇거나 이은 설정을 고치면 다시 계산하고, 그대로면 기억한 것을 쓴다.
TEST(PlantGrowerNode_FingerprintFollowsTheLayers) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GrowerBench bench(env);
    (void)bench.Grown();
    CHECK(bench.output.computedSteps == 1);
    const Guid auxin = bench.document.Add("Plant.Auxin");
    bench.document.Connect(auxin, "Out", bench.grower, "Auxin");
    (void)bench.Grown();
    CHECK(bench.output.computedSteps == 2);
    (void)bench.Grown();
    CHECK(bench.output.computedSteps == 0);
    bench.Set<PlantAuxinNodeSettings>(auxin, [](PlantAuxinNodeSettings& place) noexcept {
        place.settings.apicalDominance = 0.5f;
    });
    (void)bench.Grown();
    CHECK(bench.output.computedSteps == 2);
}

// Grower를 이으면 성장이 이어지고, worker에 나눠도 결과가 같다.
TEST(PlantGrowerNode_GoesOnAndUsesWorkers) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GrowerBench bench(env);
    const Guid first = bench.grower;
    bench.grower = bench.document.AddAfter(first, "Plant.Grower");
    bench.SetGrower([](PlantGrowerSettings&) noexcept {});
    WorkerScheduler scheduler(env.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    const PlantSkeleton twice = bench.Grown(&scheduler);

    PlantGrowerSettings settings(env.allocator);
    settings.growthCycles = 5;
    PlantSkeleton direct(env.allocator);
    const Vec3 origin[] = {Vec3()};
    plant_growing::PlantSeedsAt(direct, origin, 0.1f);
    REQUIRE(GrowPlants(settings, {}, direct) && GrowPlants(settings, {}, direct));
    CHECK(plant_growing::IsSamePlant(direct, twice));
}

} // namespace rocks::test
