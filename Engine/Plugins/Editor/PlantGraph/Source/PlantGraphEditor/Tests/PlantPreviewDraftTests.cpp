// 결과를 화면의 모양으로 바꾸는 시험이다(Docs/Design/Foliage 21.12절).
#include "../../PlantGraphTools/Tests/PlantSkeletonTestSupport.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <PlantGraphEditor/Private/Preview/PlantPreviewDraft.h>
#include <PlantGraphEditor/Private/Preview/PlantPreviewDrawing.h>
#include <PlantGraphEditor/Private/Preview/PlantPreviewValue.h>
#include <PlantGraphEditor/Private/Preview/PlantScaleFigure.h>
#include <RenderData/RenderSimpleElements.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Body/PlantFoliage.h>
#include <PlantGraphTools/Bones/PlantBones.h>

namespace rocks::test::plant_preview_draft_file {

namespace {

using namespace rocks::plant;
using plant_skeleton::TestAllocator;

// 앞면의 법선이 정점의 법선과 같은 쪽인지다.
bool FacesOutward(const ProceduralMeshSection& section) noexcept {
    for (usize index = 0; index + 2 < section.indices.Size(); index += 3) {
        const ProceduralMeshVertex& a = section.vertices[section.indices[index]];
        const ProceduralMeshVertex& b = section.vertices[section.indices[index + 1]];
        const ProceduralMeshVertex& c = section.vertices[section.indices[index + 2]];
        const Vec3 face = Cross(c.position - a.position, b.position - a.position);
        if (!(Dot(face, a.normal + b.normal + c.normal) > 0.0f)) {
            return false;
        }
    }

    return true;
}

// 작은 나무다. 가지 둘씩 슬롯 하나를 쓰고, 셋째 슬롯은 비었다.
PlantBody MakeBody() noexcept {
    PlantBody body(TestAllocator());
    plant_skeleton::BuildSmallPlant(body.skeleton);
    CHECK(body.origins.TryResize(body.skeleton.points.Size()));
    for (uint32 point = 0; point < body.origins.Size(); ++point) {
        body.origins[point].point = point;
    }

    CHECK(body.baseRadii.TryResize(body.skeleton.branches.Size()));
    for (uint32 part = 0; part < 4; ++part) {
        PlantTrunkPart added{.firstVertex = part * 3,
                             .vertexCount = 3,
                             .firstIndex = part * 3,
                             .indexCount = 3,
                             .slot = part % 2};
        CHECK(body.mesh.parts.TryPushBack(added));
        const float height = static_cast<float>(part) * 10.0f;
        const Vec3 corners[] = {Vec3(0.0f, 0.0f, height), Vec3(0.0f, 1.0f, height),
                                Vec3(1.0f, 0.0f, height)};
        for (uint32 corner = 0; corner < 3; ++corner) {
            PlantTrunkVertex vertex;
            vertex.position = corners[corner];
            vertex.normal = Vec3::Up();
            vertex.uvs[0] = Vec2(corners[corner].x, corners[corner].y);
            vertex.uvs[2] = Vec2(height, 0.0f);
            CHECK(body.mesh.vertices.TryPushBack(vertex));
            CHECK(body.mesh.indices.TryPushBack(part * 3 + corner));
        }
    }

    for (uint64 slot = 1; slot <= 3; ++slot) {
        SoftObjectRef<MaterialBase> material(TestAllocator());
        CHECK(material.TryAssign(AssetId{Guid{7, slot}}, StringView()));
        CHECK(body.materials.TryPushBack(Move(material)));
    }

    return body;
}

PlantValue ValueOf(PlantBody&& body) noexcept {
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    auto value = PlantValue::FromBody(TestAllocator(), Move(body), fault);
    CHECK(value);
    return value ? Move(value.Value()) : PlantValue();
}

} // namespace

TEST(PlantPreviewDraft_DrawsASkeletonAsTubes) {
    PlantSkeleton skeleton(TestAllocator());
    plant_skeleton::BuildSmallPlant(skeleton);
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    auto value = PlantValue::FromSkeleton(TestAllocator(), Move(skeleton), fault);
    REQUIRE(value);
    PlantPreviewDraft draft(TestAllocator());
    REQUIRE(BuildPlantPreview(value.Value(), {}, draft));
    REQUIRE(draft.trunks.Size() == 1);
    const ProceduralMeshSection& section = draft.trunks[0].section;
    // 점 넷, 셋, 둘, 둘인 가지다.
    CHECK(section.vertices.Size() == 11 * 6);
    CHECK(section.indices.Size() == 7 * 6 * 6);
    CHECK(FacesOutward(section));
    CHECK(draft.counts == (PlantPreviewCounts{.points = 8, .branches = 4, .trunkTriangles = 84}));
    CHECK(draft.bounds.min == Vec3(0.0f, 0.0f, 0.0f));
    CHECK(draft.bounds.max == Vec3(100.0f, 50.0f, 300.0f));
    CHECK(draft.leaves.IsEmpty() && draft.seeds.IsEmpty() && !draft.isTooLarge);
    // 이웃한 점마다 선 하나다.
    CHECK(draft.branches.Size() == 7 && draft.bones.IsEmpty() && !draft.hasTooManyLines);
    CHECK(draft.branches[0].end == draft.branches[1].start);
    // 선마다 끝점의 값이다. 자라지 않은 뼈대에는 나이가 없다.
    REQUIRE(draft.values.Size() == 7 && !draft.hasGrowth);
    CHECK(draft.directions.IsEmpty());
    constexpr auto Generation = static_cast<usize>(PlantPreviewValue::Generation);
    CHECK(draft.values[0].amounts[Generation] == 1.0f && draft.least.amounts[Generation] == 1.0f);
    CHECK(draft.most.amounts[Generation] > 1.0f);
    // 옆 가지의 첫 고리는 부모의 굵기가 아니라 자기 굵기다.
    const Vec3 offset = section.vertices[4 * 6].position - Vec3(0.0f, 0.0f, 100.0f);
    CHECK(math::IsNearlyEqual(offset.Length(), 2.0f, 1.0e-3f));
}

TEST(PlantPreviewDraft_GathersTheTrunkByMaterial) {
    PlantPreviewDraft draft(TestAllocator());
    REQUIRE(BuildPlantPreview(ValueOf(MakeBody()), {}, draft));
    REQUIRE(draft.trunks.Size() == 2);
    for (usize slot = 0; slot < 2; ++slot) {
        const PlantPreviewTrunk& trunk = draft.trunks[slot];
        CHECK(trunk.material.asset.value.low == slot + 1);
        REQUIRE(trunk.section.vertices.Size() == 6 && trunk.section.indices.Size() == 6);
        CHECK(FacesOutward(trunk.section));
        // 둘째 가지의 번호는 모은 정점을 가리킨다.
        CHECK(trunk.section.indices[3] == 3 && trunk.section.indices[5] == 5);
        const ProceduralMeshVertex& vertex = trunk.section.vertices[3];
        CHECK(vertex.position.z == static_cast<float>(slot + 2) * 10.0f);
        CHECK(vertex.uv2.x == vertex.position.z);
        CHECK(Dot(vertex.tangent.direction, Vec3(1.0f, 0.0f, 0.0f)) > 0.99f);
    }

    CHECK(draft.counts.trunkTriangles == 4 && draft.counts.leaves == 0);
}

TEST(PlantPreviewDraft_GathersLeavesByMesh) {
    PlantFoliage foliage(TestAllocator());
    for (uint64 mesh = 1; mesh <= 3; ++mesh) {
        SoftObjectRef<StaticMesh> reference(TestAllocator());
        CHECK(reference.TryAssign(AssetId{Guid{8, mesh}}, StringView()));
        CHECK(foliage.meshes.TryPushBack(Move(reference)));
    }

    // 첫 메시의 잎은 내보내기가 빼는 크기다.
    for (uint32 index = 0; index < 5; ++index) {
        PlantLeaf leaf;
        leaf.position = Vec3(0.0f, 0.0f, 400.0f + static_cast<float>(index));
        leaf.mesh = index == 0 ? 0 : 1 + index % 2;
        leaf.scale = index == 0 ? 0.0f : static_cast<float>(index);
        CHECK(foliage.leaves.TryPushBack(leaf));
    }

    auto value = ValueOf(MakeBody()).WithFoliage(TestAllocator(), Move(foliage));
    REQUIRE(value);
    PlantPreviewDraft draft(TestAllocator());
    REQUIRE(BuildPlantPreview(value.Value(), {}, draft));
    REQUIRE(draft.leaves.Size() == 2);
    CHECK(draft.leaves[0].mesh.asset.value.low == 2 && draft.leaves[1].mesh.asset.value.low == 3);
    REQUIRE(draft.leaves[0].transforms.Size() == 2 && draft.leaves[1].transforms.Size() == 2);
    CHECK(draft.leaves[1].transforms[0].translation == Vec3d(0.0, 0.0, 401.0));
    CHECK(draft.leaves[1].transforms[1].scale == Vec3d(3.0, 3.0, 3.0));
    CHECK(draft.counts.leaves == 4 && draft.bounds.max.z == 404.0f);
}

TEST(PlantPreviewDraft_JoinsEveryBoneToItsParent) {
    PlantBones bones(TestAllocator());
    constexpr uint32 Parents[] = {PlantBone::None, 0, 1, 1};
    for (uint32 index = 0; index < 4; ++index) {
        PlantBone bone;
        bone.parent = Parents[index];
        bone.branch = index == 0 ? PlantBone::None : index - 1;
        bone.position = Vec3(static_cast<float>(index), 0.0f, 0.0f);
        CHECK(bones.bones.TryPushBack(bone));
    }

    auto value = ValueOf(MakeBody()).WithBones(TestAllocator(), Move(bones));
    REQUIRE(value);
    PlantPreviewDraft draft(TestAllocator());
    REQUIRE(BuildPlantPreview(value.Value(), {}, draft));
    // 뿌리 본에는 선이 없다.
    REQUIRE(draft.counts.bones == 4 && draft.bones.Size() == 3);
    CHECK(draft.bones[0] == (PlantPreviewLine{Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f)}));
    CHECK(draft.bones[2] == (PlantPreviewLine{Vec3(1.0f, 0.0f, 0.0f), Vec3(3.0f, 0.0f, 0.0f)}));
    CHECK(draft.branches.Size() == 7);
}

TEST(PlantPreviewDraft_StopsAndLeavesOtherValuesEmpty) {
    PlantPreviewDraft empty(TestAllocator());
    REQUIRE(BuildPlantPreview(PlantValue(), {}, empty));
    CHECK(empty.trunks.IsEmpty() && empty.bounds.IsEmpty());

    PlantSeeds seeds(TestAllocator());
    CHECK(seeds.points.TryPushBack(PlantSeedPoint{.position = Vec3(5.0f, 0.0f, 0.0f)}));
    auto value = PlantValue::FromSeeds(TestAllocator(), Move(seeds));
    REQUIRE(value);
    PlantPreviewDraft places(TestAllocator());
    REQUIRE(BuildPlantPreview(value.Value(), {}, places));
    CHECK(places.seeds.Size() == 1 && places.bounds.min.x == 5.0f && places.counts.points == 1);

    auto cancel = CancelSource::Create(TestAllocator());
    REQUIRE(cancel);
    cancel.Value().Cancel();
    PlantPreviewDraft cancelled(TestAllocator());
    CHECK(BuildPlantPreview(ValueOf(MakeBody()), cancel.Value().Token(), cancelled).Error() ==
          ErrorCode::Cancelled);
}

TEST(PlantPreview_ColorsValuesFromBlueToRed) {
    CHECK(PlantValueColor(0.0f) == render::RenderSimpleColor(50, 90, 255));
    CHECK(PlantValueColor(0.5f) == render::RenderSimpleColor(70, 220, 90));
    CHECK(PlantValueColor(1.0f) == render::RenderSimpleColor(250, 70, 50));
    CHECK(PlantValueColor(9.0f) == PlantValueColor(1.0f));
    CHECK(PlantValueColor(-1.0f) == PlantValueColor(0.0f));
    CHECK(PlantValueColor(math::Sqrt(-1.0f)) == PlantValueColor(0.0f));
}

TEST(PlantPreview_PersonStandsOnTheGround) {
    ProceduralMeshSection person(TestAllocator());
    REQUIRE(BuildPlantScaleFigure(person));
    Box<float> bounds = Box<float>::Empty();
    for (const ProceduralMeshVertex& vertex : person.vertices) {
        bounds = bounds.ExpandedToInclude(vertex.position);
    }

    CHECK(FacesOutward(person));
    CHECK(math::IsNearlyEqual(bounds.min.z, 0.0f, 0.1f));
    CHECK(math::IsNearlyEqual(bounds.max.z, PlantScaleFigureHeight, 0.1f));
    CHECK(math::IsNearlyEqual(bounds.min.y, -bounds.max.y, 1.0e-3f));
    const Box<double> plant(Vec3d(-100.0, -200.0, 0.0), Vec3d(100.0, 200.0, 900.0));
    CHECK(PlantScaleFigurePlace(plant).y + static_cast<double>(bounds.max.y) < plant.min.y);
}

TEST(PlantPreview_RulerMarksSuitThePlant) {
    const auto step = [](double height) noexcept {
        return PlantRulerStep(Box<double>(Vec3d(), Vec3d(1.0, 1.0, height)));
    };
    CHECK(step(12.0) == 1.0 && step(150.0) == 10.0 && step(1200.0) == 100.0);
    CHECK(step(1.0e9) == 1000.0);
}

} // namespace rocks::test::plant_preview_draft_file
