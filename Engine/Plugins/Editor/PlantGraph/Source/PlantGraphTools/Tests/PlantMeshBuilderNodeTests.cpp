// Mesh Builder와 그 설정 노드의 시험이다(Docs/Design/Foliage 17.10절 "노드").
#include "PlantBodyTestSupport.h"
#include "PlantNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraph/Body/PlantBranchRadiusSettings.generated.h>
#include <PlantGraph/Body/PlantMeshDetailSettings.generated.h>
#include <PlantGraph/Body/PlantShapingSettings.generated.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantMeshBuilderSettings.generated.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.generated.h>
#include <Task/WorkerScheduler.h>

namespace rocks::test {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;

// 몇 해 자란 식물에 Mesh Builder를 이은 문서다.
struct BuilderBench {
    explicit BuilderBench(PlantToolsEnv& env)
        : document(env), runner(env.allocator), output(env.allocator) {
        const Guid grower = document.Add("Plant.Grower");
        Set<PlantGrowerNodeSettings>(grower, [](PlantGrowerNodeSettings& settings) noexcept {
            settings.grower.growthCycles = 4;
        });
        builder = document.AddAfter(grower, "Plant.MeshBuilder");
    }

    template <class Settings, class Fill>
    void Set(Guid node, Fill&& fill) noexcept {
        SetPlantSettings<Settings>(document, node, fill);
    }

    // 설정 노드를 더해 Mesh Builder의 pin에 잇는다.
    template <class Settings, class Fill>
    void AddLayer(StringView type, StringView pin, Fill&& fill) noexcept {
        const Guid node = document.Add(type);
        Set<Settings>(node, fill);
        document.Connect(node, "Out", builder, pin);
    }

    Result<void> Run(WorkerScheduler* scheduler = nullptr,
                     const CancelToken& cancel = CancelToken()) noexcept {
        if (auto built = document.Build(builder); !built) {
            return built;
        }

        return runner.Run(document.plan, cancel, output, scheduler);
    }

    // 계산한 식물이다. 실패하면 빈 값이다.
    PlantValue Built(WorkerScheduler* scheduler = nullptr) noexcept {
        const bool isBuilt = Run(scheduler).IsOk() && output.values.Size() == 1 &&
                             output.problems.IsEmpty() && output.values[0].Is(PlantPinType::Mesh);
        CHECK(isBuilt);
        return isBuilt ? output.values[0] : PlantValue();
    }

    PlantTestDocument document;
    PlantGraphRunner runner;
    PlantGraphRunner::Output output;
    Guid builder;
};

void CoarseDetails(PlantMeshDetailSettings& details) noexcept {
    details.skeletonResolution = 2;
    details.maxDivisions = 8;
}

void ThickerBranches(PlantBranchRadiusSettings& radius) noexcept {
    CHECK(radius.generationScales.TryPushBack(3.0f));
    CHECK(radius.generationScales.TryPushBack(2.0f));
}

void CrookedBranches(PlantShapingSettings& shaping) noexcept {
    PlantShapingEntry entry;
    entry.noiseStrength = 8.0f;
    CHECK(shaping.entries.TryPushBack(entry));
}

} // namespace

// 값은 메시와 그 뼈대를 함께 지니고, 뼈대나 설정으로는 쓰이지 않는다.
TEST(PlantMeshBuilderNode_GivesAMesh) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    BuilderBench bench(env);
    const PlantValue value = bench.Built();
    REQUIRE(value.Is(PlantPinType::Mesh));
    CHECK(!value.IsEmpty() && !value.Is(PlantPinType::Skeleton) &&
          !value.Is(PlantPinType::MeshDetails));
    const PlantBody& body = value.Body();
    CHECK(!body.mesh.vertices.IsEmpty() && plant_body::HasGoodTriangles(body.mesh));
    CHECK(body.origins.Size() == body.skeleton.points.Size());
    CHECK(value.ByteSize() >= body.ByteSize());

    // 뼈대를 고치는 노드는 메시를 받지 않는다.
    const Guid scale = bench.document.AddAfter(bench.builder, "Plant.Scale");
    CHECK(bench.document.FailsWith(scale, PlantGraphProblemKind::BadConnection, scale));
}

// 묶음마다 노드로 꽂은 것이 안에 적은 것과 같다. 머티리얼처럼 꽂지 않은 묶음은 그대로다.
TEST(PlantMeshBuilderNode_SettingsNodesEqualItsOwnSettings) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    BuilderBench plain(env);
    BuilderBench inside(env);
    BuilderBench outside(env);
    const auto keepMaterials = [](PlantMeshBuilderSettings& settings) noexcept {
        REQUIRE(!settings.materials.layers.IsEmpty());
        settings.materials.layers[0].uOffset = 0.25f;
    };
    plain.Set<PlantMeshBuilderSettings>(plain.builder, keepMaterials);
    outside.Set<PlantMeshBuilderSettings>(outside.builder, keepMaterials);
    PlantValue last = plain.Built();
    for (uint32 layers = 1; layers <= 3; ++layers) {
        inside.Set<PlantMeshBuilderSettings>(inside.builder,
                                             [&](PlantMeshBuilderSettings& settings) noexcept {
                                                 keepMaterials(settings);
                                                 CoarseDetails(settings.details);
                                                 if (layers > 1) {
                                                     ThickerBranches(settings.radius);
                                                 }

                                                 if (layers > 2) {
                                                     CrookedBranches(settings.shaping);
                                                 }
                                             });
        if (layers == 1) {
            outside.AddLayer<PlantMeshDetailSettings>("Plant.MeshDetails", "MeshDetails",
                                                      CoarseDetails);
        } else if (layers == 2) {
            outside.AddLayer<PlantBranchRadiusSettings>("Plant.BranchRadius", "BranchRadius",
                                                        ThickerBranches);
        } else {
            outside.AddLayer<PlantShapingSettings>("Plant.SkeletonShaping", "SkeletonShaping",
                                                   CrookedBranches);
        }

        const PlantValue left = inside.Built();
        const PlantValue right = outside.Built();
        REQUIRE(left.Is(PlantPinType::Mesh) && right.Is(PlantPinType::Mesh) &&
                last.Is(PlantPinType::Mesh));
        CHECK(plant_body::IsSameMesh(left.Body().mesh, right.Body().mesh));
        CHECK(!plant_body::IsSameMesh(left.Body().mesh, last.Body().mesh));
        last = left;
    }
}

// 설정 노드마다 받는 핀이 하나 있고, Grower의 핀에는 이을 수 없다.
TEST(PlantMeshBuilderNode_EveryLayerHasAPin) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    const PlantNodeType* builder = nullptr;
    for (const PlantNodeType& type : PlantNodeTypes()) {
        builder = type.type == StringView("Plant.MeshBuilder") ? &type : builder;
    }

    REQUIRE(builder != nullptr);
    usize layers = 0;
    for (const PlantNodeType& type : PlantNodeTypes()) {
        if (!IsPlantBodySettingsPin(type.output)) {
            continue;
        }

        ++layers;
        usize pins = 0;
        for (const PlantNodePin& pin : builder->inputs) {
            pins += pin.type == type.output && pin.isOptional && !pin.allowsMany ? 1 : 0;
        }

        CHECK(pins == 1 && type.inputs.IsEmpty() && IsPlantSettingsPin(type.output));
        if (type.output == PlantPinType::PlantProfile || type.output == PlantPinType::BarkSheet) {
            // 에셋이 있어야 하는 노드다(PlantSurfaceNodeTests.cpp).
            continue;
        }

        auto work = type.makeWork({env.allocator, env.objects, env.objects.OwnerAccess(), {}});
        REQUIRE(work);
        Array<PlantGraphProblem> warnings(env.allocator);
        const CancelToken cancel;
        PlantNodeCall call{
            .allocator = env.allocator, .inputs = {}, .cancel = cancel, .warnings = warnings};
        auto value = work.Value()->Run(call);
        REQUIRE(value && value.Value().Is(type.output));
        CHECK(value.Value().BodyLayer().Type() == type.output && value.Value().ByteSize() > 0);
    }

    CHECK(layers == builder->inputs.Size() - 1);

    PlantTestDocument document(env);
    const Guid radius = document.Add("Plant.BranchRadius");
    CHECK(document.FailsWith(radius, PlantGraphProblemKind::NoOutput, radius));
    const Guid grower = document.Add("Plant.Grower");
    document.Connect(radius, "Out", grower, "Growth");
    CHECK(document.FailsWith(grower, PlantGraphProblemKind::BadConnection, grower));
}

// 자라지 않은 뼈대도 메시가 된다. 성장 자료를 읽는 설정이면 그 노드의 문제로 알린다.
TEST(PlantMeshBuilderNode_TellsWhenItNeedsGrowth) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    BuilderBench bench(env);
    PlantTestDocument& document = bench.document;
    const Guid scatter = document.Add("Plant.PointScatter");
    const Guid seeds = document.AddAfter(scatter, "Plant.SeedGenerator", "Seeds");
    bench.builder = document.AddAfter(seeds, "Plant.MeshBuilder");
    CHECK(!bench.Built().IsEmpty());

    // 씨앗의 줄기는 점이 둘뿐이고 성장 자료가 있다. 성장 자료를 버리는 노드는 없으므로 계산을 바로
    // 부른다.
    PlantMeshBuilderSettings settings(env.allocator);
    settings.radius.daVinciStrength = 0.5f;
    PlantSkeleton bare(env.allocator);
    plant_body::BuildPole(bare, 3);
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    auto input = PlantValue::FromSkeleton(env.allocator, Move(bare), fault);
    REQUIRE(input);
    bench.Set<PlantMeshBuilderSettings>(bench.builder, [](PlantMeshBuilderSettings& made) noexcept {
        made.radius.daVinciStrength = 0.5f;
    });
    const nodegraph::GraphNode& node = document.Main().nodes[document.Main().nodes.Size() - 1];
    const PlantNodeType* const type = env.nodes.Catalog().Find(node.type);
    REQUIRE(type != nullptr);
    auto work = type->makeWork(
        {env.allocator, env.objects, env.objects.OwnerAccess(), node.properties.bytes.View()});
    REQUIRE(work);
    Array<PlantGraphProblem> warnings(env.allocator);
    const PlantNodeInput inputs[] = {{0, input.Value()}};
    const CancelToken cancel;
    PlantNodeCall call{
        .allocator = env.allocator, .inputs = inputs, .cancel = cancel, .warnings = warnings};
    auto failed = work.Value()->Run(call);
    CHECK(!failed && failed.Error() == ErrorCode::NotReady &&
          call.fault == PlantSkeletonFault::None);
}

// 나눠 계산해도 결과가 같고, 설정이 그대로면 다시 계산하지 않고, 취소하면 멈춘다.
TEST(PlantMeshBuilderNode_UsesWorkersCacheAndCancel) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    BuilderBench alone(env);
    BuilderBench shared(env);
    WorkerScheduler scheduler(env.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    const PlantValue left = alone.Built();
    const PlantValue right = shared.Built(&scheduler);
    REQUIRE(left.Is(PlantPinType::Mesh) && right.Is(PlantPinType::Mesh));
    CHECK(plant_body::IsSameMesh(left.Body().mesh, right.Body().mesh));
    CHECK(shared.output.computedSteps == 2);
    (void)shared.Built(&scheduler);
    CHECK(shared.output.computedSteps == 0);
    shared.AddLayer<PlantMeshDetailSettings>("Plant.MeshDetails", "MeshDetails", CoarseDetails);
    (void)shared.Built(&scheduler);
    CHECK(shared.output.computedSteps == 2);

    auto source = CancelSource::Create(env.allocator);
    REQUIRE(source);
    source.Value().Cancel();
    BuilderBench stopped(env);
    auto run = stopped.Run(nullptr, source.Value().Token());
    CHECK(!run && run.Error() == ErrorCode::Cancelled);
}

} // namespace rocks::test
