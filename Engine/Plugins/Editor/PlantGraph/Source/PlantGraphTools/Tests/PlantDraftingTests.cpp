// 내보낼 메시의 내용과 Export 노드의 시험이다(Docs/Design/Foliage 19.10절).
#include "../Private/Export/PlantSlotList.h"
#include "PlantBodyTestSupport.h"
#include "PlantNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <MeshSource/MeshSourceValidation.h>
#include <PlantGraph/Nodes/PlantExportSettings.generated.h>
#include <PlantGraphTools/Bones/PlantBoneBuilding.h>
#include <PlantGraphTools/Bones/PlantSkinning.h>
#include <PlantGraphTools/Export/PlantDrafting.h>

namespace rocks::test::plant_drafting {

namespace {

using namespace rocks::plant;
using namespace plant_body;

// 슬롯 하나에 삼각형 하나인 잎이다.
PlantLeafMesh TriangleLeaf(StringView name, uint32 uvChannels = 1) noexcept {
    PlantLeafMesh leaf(TestAllocator());
    CHECK(leaf.name.TryAssign(name));
    PlantLeafSlot slot(TestAllocator());
    CHECK(slot.name.TryAssign("Leaf"));
    CHECK(leaf.slots.TryPushBack(Move(slot)));
    PlantLeafGeometry& geometry = leaf.geometry;
    for (const Vec3& corner : {Vec3(), Vec3(0.0f, 0.0f, 10.0f), Vec3(5.0f, 0.0f, 0.0f)}) {
        CHECK(geometry.positions.TryPushBack(corner));
        CHECK(geometry.normals.TryPushBack(Vec3(0.0f, 1.0f, 0.0f)));
    }

    geometry.uvChannels = uvChannels;
    for (uint32 at = 0; at < uvChannels * 3; ++at) {
        CHECK(geometry.uvs.TryPushBack(Vec2(static_cast<float>(at), 0.5f)));
    }

    for (uint32 index = 0; index < 3; ++index) {
        CHECK(geometry.indices.TryPushBack(index));
    }

    CHECK(geometry.sections.TryPushBack({.firstIndex = 0, .indexCount = 3, .slot = 0}));
    return leaf;
}

// 가지 셋이 있는 작은 나무와 그 잎이다.
struct DraftBench {
    DraftBench() noexcept
        : body(TestAllocator()), tree(TestAllocator()), foliage(TestAllocator()),
          leafMeshes(TestAllocator()), settings(TestAllocator()), draft(TestAllocator()) {
        PlantSkeleton skeleton(TestAllocator());
        BuildSmallPlant(skeleton);
        CHECK(BuildPlantBody(PlainSettings(), skeleton, nullptr, body));
        PlantSkeletonFault fault = PlantSkeletonFault::None;
        CHECK(tree.Build(body.skeleton, fault));
    }

    void AddMesh(PlantLeafMesh&& mesh) noexcept {
        const AssetId id{Guid{1, leafMeshes.Size() + 1}};
        SoftObjectRef<StaticMesh> reference(TestAllocator());
        CHECK(reference.TryAssign(id, StringView()));
        CHECK(foliage.meshes.TryPushBack(Move(reference)));
        CHECK(leafMeshes.TryPushBack(Move(mesh)));
    }

    void AddLeaf(uint32 mesh, float scale = 2.0f) noexcept {
        PlantLeaf leaf;
        leaf.position = Vec3(10.0f, 20.0f, 30.0f);
        leaf.rotation = Quat::FromUnitAxisAngle(Vec3(0.0f, 0.0f, 1.0f), math::HalfPi<float>);
        leaf.scale = scale;
        leaf.mesh = mesh;
        leaf.branch = 1;
        CHECK(foliage.leaves.TryPushBack(leaf));
    }

    Result<void> TryBuild(const CancelToken& cancel = {}) noexcept {
        return BuildPlantExportDraft(
            settings,
            {.body = body, .tree = tree, .foliage = &foliage, .leafMeshes = leafMeshes.View()},
            nullptr, draft, problem, cancel);
    }

    void Build() noexcept {
        CHECK(TryBuild());
        CHECK(problem.fault == PlantExportFault::None);
        MeshValidateOptions options;
        options.boneCount =
            draft.bones.IsEmpty() ? MeshUnknownBoneCount : static_cast<uint32>(draft.bones.Size());
        CHECK(ValidateMeshSource(draft.mesh, options));
    }

    PlantBody body;
    PlantSkeletonTree tree;
    PlantFoliage foliage;
    Array<PlantLeafMesh> leafMeshes;
    PlantExportSettings settings;
    PlantExportDraft draft;
    PlantDraftProblem problem;
};

// 나무의 공간에서 본의 자세다.
Transform WorldOf(const PlantExportDraft& draft, uint32 bone) noexcept {
    Transform world = draft.bones[bone].pose;
    for (uint32 parent = draft.bones[bone].parent; parent != PlantExportBone::None;
         parent = draft.bones[parent].parent) {
        auto joined = Transform::TryMultiply(world, draft.bones[parent].pose);
        CHECK(joined);
        world = joined.Value();
    }

    return world;
}

bool IsClose(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() < 0.01;
}

} // namespace

// 줄기의 정점, 법선, UV, 삼각형의 감김이 그대로이고 가중치의 합이 맞는다.
TEST(PlantDrafting_CopiesTheTrunk) {
    DraftBench bench;
    bench.Build();
    const PlantTrunkMesh& trunk = bench.body.mesh;
    const MeshSource& mesh = bench.draft.mesh;
    REQUIRE(mesh.Count(MeshElement::Vertex) == trunk.vertices.Size());
    REQUIRE(mesh.Count(MeshElement::Triangle) * 3 == trunk.indices.Size());
    const uint32 normal = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
    const uint32 uv = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::TexCoord);
    const uint32 weight = mesh.FindAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights);
    REQUIRE(normal != MeshNoAttribute && uv != MeshNoAttribute && weight != MeshNoAttribute);
    CHECK(mesh.AttributeInfo(uv).channels == PlantTrunkVertex::UvCount);
    for (uint32 at = 0; at < trunk.vertices.Size(); ++at) {
        const PlantTrunkVertex& vertex = trunk.vertices[at];
        uint32 total = 0;
        for (const BoneInfluence& influence : mesh.Influences(weight, at)) {
            total += influence.weight;
            CHECK(influence.weight > 0);
        }

        CHECK(mesh.Positions()[at] == vertex.position && total == BoneWeightTotal);
        CHECK(mesh.GetVec3(normal, 0, at) == vertex.normal);
        CHECK(mesh.GetVec2(uv, 0, at) == vertex.uvs[0] && mesh.GetVec2(uv, 2, at) == vertex.uvs[2]);
    }

    for (usize triangle = 0; triangle < mesh.TriangleCorners().Size(); ++triangle) {
        for (usize corner = 0; corner < 3; ++corner) {
            CHECK(mesh.TriangleCorners()[triangle].corners[corner] ==
                  trunk.indices[triangle * 3 + corner]);
        }
    }
}

// 부모를 기준으로 한 자세를 이으면 본의 자리와 회전이 나온다. 이름은 겹치지 않는다.
TEST(PlantDrafting_BonesKeepTheirPlaces) {
    DraftBench bench;
    bench.Build();
    PlantBones bones(TestAllocator());
    REQUIRE(BuildPlantBones(PlantBoneReductionSettings(), bench.body, bench.tree, bones));
    REQUIRE(bench.draft.bones.Size() == bones.bones.Size() && bones.bones.Size() > 4);
    CHECK(bench.draft.bones[0].name.View() == StringView("Root"));
    CHECK(bench.draft.bones[1].name.View() == StringView("Branch1_0"));
    for (uint32 bone = 0; bone < bones.bones.Size(); ++bone) {
        const Transform world = WorldOf(bench.draft, bone);
        CHECK(IsClose(world.translation, Vec3d(bones.bones[bone].position)));
        CHECK(IsClose(world.TransformDirection(Vec3d(1.0, 0.0, 0.0)),
                      Vec3d(bones.bones[bone].rotation.GetAxisX())));
        for (uint32 other = 0; other < bone; ++other) {
            CHECK(!(bench.draft.bones[bone].name.View() == bench.draft.bones[other].name.View()));
        }
    }
}

// 정적 메시에는 본과 가중치가 없고, 정한 본이 있으면 그것을 쓴다.
TEST(PlantDrafting_FollowsTheMeshTypeAndTheGivenBones) {
    DraftBench bench;
    bench.settings.meshType = PlantExportMeshType::Static;
    bench.AddMesh(TriangleLeaf("Oak"));
    bench.AddLeaf(0);
    bench.Build();
    CHECK(bench.draft.bones.IsEmpty());
    CHECK(bench.draft.mesh.FindAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights) ==
          MeshNoAttribute);
    REQUIRE(bench.draft.attachments.Size() == 1);
    CHECK(bench.draft.attachments[0].bone == PlantExportBone::None);

    PlantBoneReductionSettings fewest;
    fewest.strength = 1.0f;
    PlantBones bones(TestAllocator());
    REQUIRE(BuildPlantBones(fewest, bench.body, bench.tree, bones));
    bench.settings.meshType = PlantExportMeshType::Skeletal;
    REQUIRE(BuildPlantExportDraft(bench.settings,
                                  {.body = bench.body, .tree = bench.tree, .bones = &bones},
                                  nullptr, bench.draft, bench.problem));
    CHECK(bench.draft.bones.Size() == bones.bones.Size());
}

// 보이는 잎만 붙이고, 쓰지 않는 잎 메시는 부품이 아니다.
TEST(PlantDrafting_AttachesLeaves) {
    DraftBench bench;
    bench.AddMesh(TriangleLeaf("Unused"));
    bench.AddMesh(TriangleLeaf("Oak"));
    bench.AddLeaf(1);
    bench.AddLeaf(1, 0.0f);
    bench.AddLeaf(0, 0.0001f);
    bench.Build();
    REQUIRE(bench.draft.parts.Size() == 1 && bench.draft.attachments.Size() == 1);
    CHECK(bench.draft.parts[0].leafMesh == 1);
    REQUIRE(bench.draft.parts[0].slots.Size() == 1 && bench.draft.slots.Size() == 2);
    CHECK(bench.draft.slots[bench.draft.parts[0].slots[0]].name.View() == StringView("Oak_Leaf"));
    const PlantExportAttachment& attached = bench.draft.attachments[0];
    CHECK(
        IsClose(attached.transform.TransformPoint(Vec3d(5.0, 0.0, 0.0)), Vec3d(10.0, 30.0, 30.0)));
    PlantBones bones(TestAllocator());
    REQUIRE(BuildPlantBones(PlantBoneReductionSettings(), bench.body, bench.tree, bones));
    CHECK(attached.bone == BoneOfPlantLeaf(bones, bench.foliage.leaves[0]));
    CHECK(bench.draft.mesh.Count(MeshElement::Vertex) == bench.body.mesh.vertices.Size());

    bench.settings.exportFoliage = false;
    bench.Build();
    CHECK(bench.draft.parts.IsEmpty() && bench.draft.attachments.IsEmpty());
    CHECK(bench.draft.slots.Size() == 1);
}

// 펼친 잎의 정점은 변환한 것과 같고 본 하나를 따른다. UV는 많은 쪽의 수이고 없는 색은 흰색이다.
TEST(PlantDrafting_ExpandsLeaves) {
    DraftBench bench;
    bench.AddMesh(TriangleLeaf("Plain"));
    bench.AddMesh(TriangleLeaf("Painted", 5));
    for (usize corner = 0; corner < 3; ++corner) {
        CHECK(bench.leafMeshes[1].geometry.colors.TryPushBack(Vec4(0.25f, 0.5f, 0.75f, 1.0f)));
    }

    bench.AddLeaf(1);
    bench.AddLeaf(0);
    bench.settings.createAssembly = false;
    bench.Build();
    const MeshSource& mesh = bench.draft.mesh;
    const auto trunk = static_cast<uint32>(bench.body.mesh.vertices.Size());
    REQUIRE(mesh.Count(MeshElement::Vertex) == trunk + 6);
    CHECK(mesh.Count(MeshElement::PolygonGroup) == 3);
    CHECK(bench.draft.parts.IsEmpty() && bench.draft.attachments.IsEmpty());
    // 잎 메시의 차례라 색이 없는 것이 먼저다.
    CHECK(IsClose(Vec3d(mesh.Positions()[trunk + 2]), Vec3d(10.0, 30.0, 30.0)));
    const uint32 normal = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
    CHECK(IsClose(Vec3d(mesh.GetVec3(normal, 0, trunk)), Vec3d(-1.0, 0.0, 0.0)));
    const uint32 uv = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::TexCoord);
    REQUIRE(mesh.AttributeInfo(uv).channels == 5);
    CHECK(mesh.GetVec2(uv, 4, trunk) == Vec2() && mesh.GetVec2(uv, 4, 0) == Vec2());
    CHECK(mesh.GetVec2(uv, 4, trunk + 4) == Vec2(13.0f, 0.5f));
    const uint32 color = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::Color);
    REQUIRE(color != MeshNoAttribute);
    CHECK(mesh.GetVec4(color, 0, trunk) == Vec4(1.0f, 1.0f, 1.0f, 1.0f));
    CHECK(mesh.GetVec4(color, 0, trunk + 3) == Vec4(0.25f, 0.5f, 0.75f, 1.0f));
    const uint32 weight = mesh.FindAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights);
    CHECK(mesh.Influences(weight, trunk).Size() == 1);
}

// 머티리얼이 같은 슬롯은 하나이고, 빈 것끼리는 합치지 않으며, 겹친 이름에는 번호가 붙는다.
TEST(PlantDrafting_MergesSlots) {
    DraftBench bench;
    const AssetId bark{Guid{2, 1}};
    REQUIRE(bench.body.materials.Size() == 1);
    REQUIRE(bench.body.materials[0].TryAssign(bark, StringView()));
    bench.AddMesh(TriangleLeaf("Oak"));
    bench.AddMesh(TriangleLeaf("oak"));
    bench.AddMesh(TriangleLeaf("Twig"));
    REQUIRE(bench.leafMeshes[2].slots[0].material.TryAssign(bark, StringView()));
    for (uint32 mesh = 0; mesh < 3; ++mesh) {
        bench.AddLeaf(mesh);
    }

    bench.Build();
    REQUIRE(bench.draft.slots.Size() == 3 && bench.draft.parts.Size() == 3);
    CHECK(bench.draft.slots[0].name.View() == StringView("Trunk"));
    CHECK(bench.draft.slots[0].material.asset == bark);
    CHECK(bench.draft.slots[1].name.View() == StringView("Oak_Leaf"));
    CHECK(bench.draft.slots[2].name.View() == StringView("oak_Leaf2"));
    CHECK(bench.draft.parts[2].slots[0] == 0);
}

// 캡슐은 본의 공간에서 되돌리면 가지 위에 있다. 정적 메시면 나무의 공간이다.
TEST(PlantDrafting_PlacesCapsules) {
    DraftBench bench;
    bench.settings.collision = PlantCollisionMode::AllGenerations;
    bench.Build();
    PlantExportDraft skeletal = Move(bench.draft);
    bench.draft = PlantExportDraft(TestAllocator());
    bench.settings.meshType = PlantExportMeshType::Static;
    bench.Build();
    REQUIRE(!skeletal.capsules.IsEmpty());
    REQUIRE(skeletal.capsules.Size() == bench.draft.capsules.Size());
    CHECK(skeletal.bodyCount > 0 && skeletal.bodyCount <= skeletal.capsules.Size());
    CHECK(bench.draft.bodyCount == 0);
    for (usize at = 0; at < skeletal.capsules.Size(); ++at) {
        const PlantExportCapsule& placed = skeletal.capsules[at];
        const PlantExportCapsule& plain = bench.draft.capsules[at];
        REQUIRE(placed.bone != PlantExportBone::None && plain.bone == PlantExportBone::None);
        const Transform bone = WorldOf(skeletal, placed.bone);
        CHECK(IsClose(bone.TransformPoint(Vec3d(placed.center)), Vec3d(plain.center)));
        CHECK(IsClose(bone.TransformDirection(Vec3d(placed.rotation.GetAxisZ())),
                      Vec3d(plain.rotation.GetAxisZ())));
        CHECK(placed.length == plain.length && placed.radius == plain.radius);
    }
}

// 내보낼 수 없으면 까닭과 수를 알리고 앞의 결과를 건드리지 않는다.
TEST(PlantDrafting_ReportsWhatDoesNotFit) {
    DraftBench bench;
    bench.Build();
    const usize bones = bench.draft.bones.Size();
    bench.AddMesh(TriangleLeaf("Oak"));
    bench.leafMeshes[0].attachmentCount = PlantExportDraft::MaxAttachments;
    bench.AddLeaf(0);
    bench.Build();
    bench.AddLeaf(0);
    CHECK(bench.TryBuild().Error() == ErrorCode::CapacityExceeded);
    CHECK(bench.problem.fault == PlantExportFault::TooManyAttachments);
    CHECK(bench.problem.count == 2 * PlantExportDraft::MaxAttachments);
    CHECK(bench.problem.limit == PlantExportDraft::MaxAttachments);
    CHECK(bench.draft.attachments.Size() == 1 && bench.draft.bones.Size() == bones);

    // 펼치면 붙임의 수를 보지 않는다.
    bench.settings.createAssembly = false;
    bench.Build();

    bench.body.mesh.indices.Clear();
    CHECK(bench.TryBuild().Error() == ErrorCode::InvalidArgument);
    CHECK(bench.problem.fault == PlantExportFault::EmptyTrunk);
    for (uint8 fault = 1; fault <= static_cast<uint8>(PlantExportFault::EmptyLeafMesh); ++fault) {
        CHECK(!PlantExportFaultMessage(static_cast<PlantExportFault>(fault)).IsEmpty());
    }
}

// 펼친 정점은 더하기 전에 센다. 삼각형이 없는 잎 메시는 쓸 때만 막는다.
TEST(PlantDrafting_ChecksLeavesBeforeExpanding) {
    DraftBench bench;
    bench.settings.createAssembly = false;
    bench.AddMesh(TriangleLeaf("Empty"));
    bench.leafMeshes[0].geometry.indices.Clear();
    bench.AddMesh(TriangleLeaf("Big"));
    PlantLeafGeometry& big = bench.leafMeshes[1].geometry;
    REQUIRE(big.positions.TryResize(PlantExportDraft::MaxVertices / 4));
    for (uint32 leaf = 0; leaf < 4; ++leaf) {
        bench.AddLeaf(1);
    }

    CHECK(bench.TryBuild().Error() == ErrorCode::CapacityExceeded);
    CHECK(bench.problem.fault == PlantExportFault::TooManyVertices);
    CHECK(bench.problem.count == PlantExportDraft::MaxVertices + bench.body.mesh.vertices.Size());

    bench.foliage.leaves.Clear();
    bench.AddLeaf(0, 0.0f);
    bench.Build();
    bench.AddLeaf(0);
    CHECK(bench.TryBuild().Error() == ErrorCode::InvalidArgument);
    CHECK(bench.problem.fault == PlantExportFault::EmptyLeafMesh && bench.problem.count == 0);
    bench.settings.createAssembly = true;
    bench.Build();
}

TEST(PlantSlotList_StopsAtTheLimit) {
    Array<PlantExportSlot> slots(TestAllocator());
    while (slots.Size() < PlantExportDraft::MaxSlots) {
        CHECK(slots.TryPushBack(PlantExportSlot(TestAllocator())));
    }

    SoftObjectRef<MaterialBase> bark(TestAllocator());
    REQUIRE(bark.TryAssign(AssetId{Guid{2, 1}}, StringView()));
    REQUIRE(slots[7].material.TryAssign(bark));
    PlantSlotList list(slots);
    const SoftObjectRef<MaterialBase> none(TestAllocator());
    CHECK(list.Add(none, "Leaf").Error() == ErrorCode::CapacityExceeded);
    // 이미 있는 머티리얼은 자리가 더 들지 않는다.
    CHECK(list.Add(bark, "Leaf").Value() == 7);
    CHECK(slots.Size() == PlantExportDraft::MaxSlots);
}

TEST(PlantDrafting_ReportsTooManyBones) {
    DraftBench bench;
    PlantSkeleton pole(TestAllocator());
    BuildPole(pole, PlantBones::MaxBones + 1, 10.0f);
    KeepSectionsWhole(pole);
    bench.body = PlantBody(TestAllocator());
    REQUIRE(BuildPlantBody(PlainSettings(), pole, nullptr, bench.body));
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    REQUIRE(bench.tree.Build(bench.body.skeleton, fault));
    bench.settings.exportFoliage = false;
    CHECK(bench.TryBuild().Error() == ErrorCode::CapacityExceeded);
    CHECK(bench.problem.fault == PlantExportFault::TooManyBones);
}

// 물리 에셋이 받는 수보다 많은 본에 캡슐이 들면 실패한다. 정적 메시는 그렇지 않다.
TEST(PlantDrafting_ReportsTooManyBodies) {
    DraftBench bench;
    PlantSkeleton comb(TestAllocator());
    constexpr uint32 Count = PlantExportDraft::MaxBodies + 2;
    BuildPole(comb, Count, 10.0f);
    for (uint32 at = 1; at + 1 < Count; ++at) {
        const Vec3 base = comb.points[at].position;
        const uint32 side[] = {at, AddPoint(comb, base + Vec3(100.0f, 0.0f, 0.0f), 10.0f)};
        AddBranch(comb, at + 1, 1, 1, 2, side);
    }

    bench.body = PlantBody(TestAllocator());
    REQUIRE(BuildPlantBody(PlainSettings(), comb, nullptr, bench.body));
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    REQUIRE(bench.tree.Build(bench.body.skeleton, fault));
    bench.settings.collision = PlantCollisionMode::AllGenerations;
    CHECK(bench.TryBuild().Error() == ErrorCode::CapacityExceeded);
    CHECK(bench.problem.fault == PlantExportFault::TooManyBodies);
    CHECK(bench.problem.count > PlantExportDraft::MaxBodies);
    bench.settings.meshType = PlantExportMeshType::Static;
    CHECK(bench.TryBuild());
}

TEST(PlantDrafting_StopsWhenCancelled) {
    DraftBench bench;
    auto source = CancelSource::Create(TestAllocator());
    REQUIRE(source);
    source.Value().Cancel();
    CHECK(bench.TryBuild(source.Value().Token()).Error() == ErrorCode::Cancelled);
    CHECK(bench.problem.fault == PlantExportFault::None && bench.draft.bones.IsEmpty());
}

// Export 노드는 받은 나무를 그대로 내고 출력 핀이 없다.
TEST(PlantExportNode_PassesThePlantOn) {
    plant_graph_tools::PlantToolsEnv env;
    REQUIRE(env.isReady);
    plant_graph_tools::PlantTestDocument document(env);
    const Guid grower = document.Add("Plant.Grower");
    const Guid builder = document.AddAfter(grower, "Plant.MeshBuilder");
    const Guid exported = document.AddAfter(builder, "Plant.Export", "Mesh");
    plant_graph_tools::SetPlantSettings<PlantExportSettings>(
        document, exported, [](PlantExportSettings& settings) noexcept {
            CHECK(settings.folder.TryAssign("/Game/Trees"));
            CHECK(settings.assetName.TryAssign("Oak"));
            settings.collision = PlantCollisionMode::TrunkOnly;
        });
    PlantGraphRunner runner(env.allocator);
    PlantGraphRunner::Output output(env.allocator);
    const CancelToken cancel;
    REQUIRE(document.Build(builder) && runner.Run(document.plan, cancel, output));
    const PlantValue plain = output.values[0];
    REQUIRE(document.Build(exported) && runner.Run(document.plan, cancel, output));
    CHECK(&output.values[0].Body() == &plain.Body());

    const Guid after = document.AddAfter(exported, "Plant.BoneReduction", "Mesh");
    CHECK(!document.Build(after));
}

} // namespace rocks::test::plant_drafting
