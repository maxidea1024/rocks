// Bone Reduction 노드의 시험이다(Docs/Design/Foliage 18.8절 "노드").
#include "PlantBodyTestSupport.h"
#include "PlantNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraph/Nodes/PlantBoneReductionSettings.generated.h>
#include <PlantGraph/Nodes/PlantFoliagePaletteSettings.generated.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>

namespace rocks::test::plant_bone_node {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;

// 자란 식물의 메시에 본과 잎을 이을 수 있는 문서다.
struct NodeBench {
    explicit NodeBench(PlantToolsEnv& env) noexcept
        : document(env), runner(env.allocator), output(env.allocator) {
        document.meshes = &meshes;
        grower = document.Add("Plant.Grower");
        SetPlantSettings<PlantGrowerNodeSettings>(
            document, grower,
            [](PlantGrowerNodeSettings& settings) noexcept { settings.grower.growthCycles = 4; });
        builder = document.AddAfter(grower, "Plant.MeshBuilder");
        palette = document.Add("Plant.FoliagePalette");
        SetPlantSettings<PlantFoliagePaletteSettings>(
            document, palette, [](PlantFoliagePaletteSettings& settings) noexcept {
                PlantPaletteEntry entry(settings.entries.GetAllocator());
                CHECK(entry.mesh.TryAssign(SquareOf(1), StringView()));
                CHECK(settings.entries.TryPushBack(Move(entry)));
            });
    }

    Guid AddBones(Guid mesh, float strength) noexcept {
        const Guid added = document.AddAfter(mesh, "Plant.BoneReduction", "Mesh");
        SetStrength(added, strength);
        return added;
    }

    void SetStrength(Guid node, float strength) noexcept {
        SetPlantSettings<PlantBoneReductionSettings>(
            document, node,
            [&](PlantBoneReductionSettings& settings) noexcept { settings.strength = strength; });
    }

    Guid AddLeaves(Guid mesh) noexcept {
        const Guid added = document.AddAfter(mesh, "Plant.FoliageDistributor", "Mesh");
        document.Connect(palette, "Out", added, "FoliagePalette");
        return added;
    }

    // target의 값이다. 실패하면 빈 값이다.
    PlantValue Make(Guid target) noexcept {
        const CancelToken cancel;
        const bool isMade = document.Build(target).IsOk() &&
                            runner.Run(document.plan, cancel, output).IsOk() &&
                            output.values.Size() == 1 && output.problems.IsEmpty() &&
                            output.values[0].Is(PlantPinType::Mesh);
        CHECK(isMade);
        return isMade ? output.values[0] : PlantValue();
    }

    SquareMeshes meshes;
    PlantTestDocument document;
    PlantGraphRunner runner;
    PlantGraphRunner::Output output;
    Guid grower;
    Guid builder;
    Guid palette;
};

bool IsSameBones(const PlantValue& left, const PlantValue& right) noexcept {
    return left.Bones() != nullptr && right.Bones() != nullptr &&
           left.Bones()->bones == right.Bones()->bones &&
           left.Bones()->chains == right.Bones()->chains;
}

} // namespace

// 본은 값에 실리고, 나무는 복사하지 않고 나눠 쓴다.
TEST(PlantBoneNode_AddsBonesAndSharesTheBody) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    NodeBench bench(env);
    const Guid bones = bench.AddBones(bench.builder, 0.0f);
    const PlantValue plain = bench.Make(bench.builder);
    const PlantValue boned = bench.Make(bones);
    REQUIRE(plain.Is(PlantPinType::Mesh) && boned.Is(PlantPinType::Mesh));
    CHECK(plain.Bones() == nullptr);
    REQUIRE(boned.Bones() != nullptr);
    CHECK(boned.Bones()->bones.Size() > 1 &&
          boned.Bones()->chains.Size() == boned.Body().skeleton.branches.Size());
    CHECK(&boned.Body() == &plain.Body());
    CHECK(boned.ByteSize() > plain.ByteSize());

    // 고치지 않은 노드는 다시 계산하지 않고, 고치면 본만 바뀐다.
    CHECK(bench.Make(bones).Bones() == boned.Bones());
    bench.SetStrength(bones, 1.0f);
    const PlantValue fewer = bench.Make(bones);
    REQUIRE(fewer.Bones() != nullptr);
    CHECK(&fewer.Body() == &plain.Body());
    CHECK(fewer.Bones()->bones.Size() < boned.Bones()->bones.Size());

    // 뼈대를 고치는 노드는 메시를 받지 않고, 이 노드는 뼈대를 받지 않는다.
    const Guid scale = bench.document.AddAfter(bones, "Plant.Scale");
    CHECK(bench.document.FailsWith(scale, PlantGraphProblemKind::BadConnection, scale));
    const Guid wrong = bench.AddBones(bench.grower, 0.0f);
    CHECK(bench.document.FailsWith(wrong, PlantGraphProblemKind::BadConnection, wrong));
}

// 잎을 먼저 놓든 나중에 놓든 본과 잎이 같고 모두 남는다.
TEST(PlantBoneNode_OrderWithLeavesDoesNotMatter) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    NodeBench bench(env);
    const Guid bonesFirst = bench.AddBones(bench.builder, 0.5f);
    const Guid leavesAfter = bench.AddLeaves(bonesFirst);
    const Guid leavesFirst = bench.AddLeaves(bench.builder);
    const Guid bonesAfter = bench.AddBones(leavesFirst, 0.5f);
    const PlantValue boned = bench.Make(bonesFirst);
    const PlantValue left = bench.Make(leavesAfter);
    const PlantValue leafy = bench.Make(leavesFirst);
    const PlantValue right = bench.Make(bonesAfter);
    REQUIRE(left.Bones() != nullptr && left.Foliage() != nullptr);
    REQUIRE(right.Bones() != nullptr && right.Foliage() != nullptr);
    CHECK(!left.Foliage()->leaves.IsEmpty());
    CHECK(IsSameBones(left, right) && left.Foliage()->leaves == right.Foliage()->leaves);
    CHECK(left.Bones() == boned.Bones() && right.Foliage() == leafy.Foliage());
    CHECK(leafy.Bones() == nullptr);
}

// 둘을 이으면 뒤의 설정만 남는다.
TEST(PlantBoneNode_TheLastOneWins) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    NodeBench bench(env);
    const Guid few = bench.AddBones(bench.builder, 1.0f);
    const Guid again = bench.AddBones(few, 0.0f);
    const Guid alone = bench.AddBones(bench.builder, 0.0f);
    const PlantValue last = bench.Make(again);
    CHECK(IsSameBones(last, bench.Make(alone)));
    CHECK(!IsSameBones(last, bench.Make(few)));
}

// 본이 한도를 넘으면 너무 크다고 알린다.
TEST(PlantBoneNode_ReportsTooManyBones) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    const PlantNodeType* type = nullptr;
    for (const PlantNodeType& candidate : PlantNodeTypes()) {
        type = candidate.type == StringView("Plant.BoneReduction") ? &candidate : type;
    }

    REQUIRE(type != nullptr);
    PlantBody body(env.allocator);
    plant_body::BuildPole(body.skeleton, PlantBones::MaxBones);
    for (uint32 point = 0; point < body.skeleton.points.Size(); ++point) {
        REQUIRE(body.origins.TryPushBack({.point = point}));
    }

    REQUIRE(body.baseRadii.TryPushBack(2.0f) && body.mesh.parts.TryResize(1));
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    auto plant = PlantValue::FromBody(env.allocator, Move(body), fault);
    REQUIRE(plant);
    auto work = type->makeWork({env.allocator, env.objects, env.objects.OwnerAccess(), {}});
    REQUIRE(work);
    Array<PlantGraphProblem> warnings(env.allocator);
    const CancelToken cancel;
    const PlantNodeInput inputs[] = {{.pin = 0, .value = plant.Value()}};
    PlantNodeCall call{
        .allocator = env.allocator, .inputs = inputs, .cancel = cancel, .warnings = warnings};
    CHECK(work.Value()->Run(call).Error() == ErrorCode::CapacityExceeded);
    CHECK(call.fault == PlantSkeletonFault::TooLarge);
}

} // namespace rocks::test::plant_bone_node
