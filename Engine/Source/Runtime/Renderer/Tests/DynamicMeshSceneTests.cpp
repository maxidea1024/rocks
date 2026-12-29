#include "MeshDistanceFieldTestData.h"
#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/VoxelRowTracker.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 정점이 바뀌는 메시의 장면 시험이다(Docs/Design/DynamicMesh 4.4절): bounds 갱신을 받는 행, 한
// packet의 차례, voxel. 섹션 끄고 켜기는 RenderSectionStateTests.cpp가 본다.
using namespace rocks;

namespace dynamic_mesh_scene_tests_file {

using render::RendererFramePacket;
using render::RenderInstanceBoundsUpdate;
using render::RenderInstanceId;
using render::RenderLocalBounds;
using render::RenderMeshId;
using render::RenderScene;

constexpr render::RenderSceneId Scene{11, 1, 0};

RenderInstanceId Instance(uint32 index, uint32 generation = 1) noexcept {
    return RenderInstanceId{SlotHandle{index, generation}};
}

RenderMeshId MeshId(uint32 index) noexcept {
    return RenderMeshId{SlotHandle{index, 1}};
}

// section 셋인 메시다.
struct TestMesh {
    static constexpr uint32 SectionCount = 3;

    explicit TestMesh(bool isDynamic) noexcept {
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        for (uint32 section = 0; section < SectionCount; ++section) {
            sections[section] = render::RenderMeshSection{section * 6, 6};
        }

        desc.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        desc.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        desc.sections = Span<const render::RenderMeshSection>(sections);
        desc.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        desc.bounds.sphereRadius = 86.6;
        desc.hasDynamicVertices = isDynamic;
    }

    TestMesh(const TestMesh&) = delete;
    TestMesh& operator=(const TestMesh&) = delete;

    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection sections[SectionCount];
    render::RenderMeshDesc desc;
};

// 메시 0은 정점이 바뀌고 1은 바뀌지 않는다. 인스턴스 0·1이 저마다 하나씩 쓴다.
struct SceneRig {
    SceneRig() noexcept
        : scheduler(allocator), renderer(allocator, {&scheduler, render::DefaultFrameSlots}),
          material(allocator, {}) {
        renderer.SetMaterialContext(&context.context);
    }

    bool Begin() noexcept {
        const TestMesh moving(true);
        const TestMesh fixed(false);
        const render::RenderMaterialAdd materialAdds[] = {
            {renderer_test::DrawMaterialId, material.Desc()}};
        const render::RenderMeshAdd meshAdds[] = {{MeshId(0), moving.desc},
                                                  {MeshId(1), fixed.desc}};
        const render::RenderMaterialId materials[] = {renderer_test::DrawMaterialId,
                                                      renderer_test::DrawMaterialId,
                                                      renderer_test::DrawMaterialId};
        render::RenderInstanceAdd adds[2];
        for (uint32 index = 0; index < 2; ++index) {
            adds[index].id = Instance(index);
            adds[index].desc.mesh = MeshId(index);
            adds[index].desc.localToWorld = Mat4d::Translation(Vec3d(100.0, 0.0, 0.0));
            adds[index].desc.actorWorldPosition = Vec3d(100.0, 0.0, 0.0);
            adds[index].desc.sectionMaterials = materials;
        }

        RendererFramePacket packet;
        packet.changes.materialAdds = materialAdds;
        packet.changes.meshAdds = meshAdds;
        packet.changes.adds = adds;
        return material.ready && Apply(packet) && scene != nullptr;
    }

    bool Apply(RendererFramePacket& packet) noexcept {
        packet.scene = Scene;
        const bool applied = renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
        scene = renderer.FindScene(Scene);
        return applied;
    }

    // 행 row가 그리는 section들이다(section 번호의 bit).
    uint32 Drawn(uint32 row) const noexcept {
        uint32 sections = 0;
        for (const render::DrawItemKey& item : scene->DrawItems(row)) {
            sections |= 1u << item.section;
        }

        return sections;
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    render::Renderer renderer;
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial material;
    const RenderScene* scene = nullptr;
};

RenderLocalBounds Bounds(const Vec3d& center, double extent) noexcept {
    RenderLocalBounds bounds;
    bounds.center = center;
    bounds.extent = Vec3d::Splat(extent);
    bounds.sphereRadius = extent * 1.8;
    return bounds;
}

// 정점이 바뀌는 메시의 행만 bounds 갱신을 받고, 그 프레임을 모양이 바뀐 프레임으로 적는다. 같은
// bounds라도 정점이 바뀌었다는 뜻이라 그림자를 다시 그린다.
TEST(RenderScene_DynamicMeshRowsTakeBounds) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const RenderInstanceBoundsUpdate updates[] = {
        {Instance(0), Bounds(Vec3d(0.0, 0.0, 30.0), 80.0)}, {Instance(1), Bounds(Vec3d(), 80.0)}};
    for (uint32 repeat = 0; repeat < 2; ++repeat) {
        RendererFramePacket packet;
        packet.changes.boundsUpdates = updates;
        REQUIRE(rig.Apply(packet));
        CHECK(rig.scene->ShapeFrame(0) == rig.renderer.FrameNumber());
        CHECK(rig.scene->ShapeFrame(1) != rig.renderer.FrameNumber());
        CHECK(rig.scene->ContractViolations() == repeat + 1);
    }

    CHECK(rig.scene->WorldBounds(0).origin == Vec3d(100.0, 0.0, 30.0));
    CHECK(rig.scene->WorldBounds(0).boxExtent == Vec3d(80.0, 80.0, 80.0));
    CHECK(rig.scene->WorldBounds(1).boxExtent == Vec3d(50.0, 50.0, 50.0));

    RenderInstanceBoundsUpdate broken[] = {{Instance(0), Bounds(Vec3d(), 10.0)}};
    broken[0].localBounds.extent.x = -1.0;
    RendererFramePacket packet;
    packet.changes.boundsUpdates = broken;
    REQUIRE(rig.Apply(packet));
    CHECK(rig.scene->ContractViolations() == 3);
    CHECK(rig.scene->WorldBounds(0).boxExtent == Vec3d(80.0, 80.0, 80.0));
}

// 꺼 둔 동안 머티리얼을 바꾸거나 거울로 뒤집어도 꺼져 있다.
TEST(RenderScene_HiddenSectionsStayHiddenAcrossRebuilds) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const uint8 states[] = {render::RenderSectionHidden, 0, render::RenderSectionHidden};
    const render::RenderInstanceSectionStates hide[] = {{Instance(0), states}};
    RendererFramePacket hiding;
    hiding.changes.sectionStateUpdates = hide;
    REQUIRE(rig.Apply(hiding));
    CHECK(rig.Drawn(0) == 0b010);

    const render::RenderMaterialAssignment assignments[] = {
        {Instance(0), 2, renderer_test::DrawMaterialId}};
    const render::RenderInstanceTransform mirrored[] = {
        {Instance(0), Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)), Vec3d(), false}};
    RendererFramePacket packet;
    packet.changes.materialAssignments = assignments;
    packet.changes.transforms = mirrored;
    REQUIRE(rig.Apply(packet));
    CHECK(rig.scene->NegativeDeterminant(0) && rig.Drawn(0) == 0b010);
}

// 미리 구운 모양이나 본이 있는 메시는 정점을 바꿀 수 없다.
TEST(RenderMeshDesc_DynamicVerticesNeedAPlainMesh) {
    TestMesh mesh(true);
    CHECK(render::ValidateRenderMeshDesc(mesh.desc).IsOk());
    SystemAllocator allocator;
    distance_field_test::Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 1));
    const render::RenderMeshDistanceFieldDesc distanceField = field.Desc(nullptr);
    mesh.desc.distanceField = &distanceField;
    CHECK(render::ValidateRenderMeshDesc(mesh.desc).Error() == ErrorCode::InvalidArgument);
    mesh.desc.distanceField = nullptr;
    // 삼각형 묶음의 상자도 구운 것이다.
    const render::RenderMeshCluster clusters[TestMesh::SectionCount] = {};
    mesh.desc.clusters = clusters;
    CHECK(render::ValidateRenderMeshDesc(mesh.desc).Error() == ErrorCode::InvalidArgument);
    mesh.desc.hasDynamicVertices = false;
    CHECK(render::ValidateRenderMeshDesc(mesh.desc).IsOk());
    mesh.desc.clusters = {};
    // 정점이 바뀌지 않는 메시면 같은 거리장을 가질 수 있다.
    mesh.desc.distanceField = &distanceField;
    CHECK(render::ValidateRenderMeshDesc(mesh.desc).IsOk());
}

// 한 packet에 실린 추가, 변환, bounds, 섹션 상태가 차례로 적용된다.
TEST(RenderScene_OnePacketCarriesEveryDynamicMeshChange) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const render::RenderMaterialId materials[] = {renderer_test::DrawMaterialId,
                                                  renderer_test::DrawMaterialId,
                                                  renderer_test::DrawMaterialId};
    render::RenderInstanceAdd adds[1];
    adds[0].id = Instance(2);
    adds[0].desc.mesh = MeshId(0);
    adds[0].desc.sectionMaterials = materials;
    const uint8 first[] = {render::RenderSectionHidden, 0, 0};
    adds[0].desc.sectionStates = first;
    const render::RenderInstanceTransform transforms[] = {
        {Instance(0), Mat4d::Translation(Vec3d(0.0, 500.0, 0.0)), Vec3d(0.0, 500.0, 0.0), false}};
    const RenderInstanceBoundsUpdate bounds[] = {
        {Instance(0), Bounds(Vec3d(0.0, 0.0, 30.0), 80.0)},
        {Instance(2), Bounds(Vec3d(0.0, 0.0, -20.0), 10.0)}};
    const uint8 second[] = {0, render::RenderSectionHidden, 0};
    const render::RenderInstanceSectionStates states[] = {{Instance(2), second}};
    RendererFramePacket packet;
    packet.changes.adds = adds;
    packet.changes.transforms = transforms;
    packet.changes.boundsUpdates = bounds;
    packet.changes.sectionStateUpdates = states;
    REQUIRE(rig.Apply(packet));
    CHECK(rig.scene->ContractViolations() == 0);
    CHECK(rig.scene->WorldBounds(0).origin == Vec3d(0.0, 500.0, 30.0));
    CHECK(rig.scene->WorldBounds(0).boxExtent == Vec3d(80.0, 80.0, 80.0));
    CHECK(rig.scene->WorldBounds(2).origin == Vec3d(0.0, 0.0, -20.0));
    CHECK(rig.Drawn(2) == 0b101);
}

// voxel 간접광은 정점이 바뀐 행을 다시 만든다. bounds가 같아도 안의 모양이 다를 수 있다.
TEST(RenderScene_DynamicVerticesMakeNewVoxels) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const auto read = [&](uint32 row) noexcept {
        render::VoxelRowPose pose;
        const render::RenderMesh* const mesh = rig.renderer.Meshes().Find(rig.scene->Mesh(row));
        CHECK(mesh != nullptr && render::MakeVoxelRowPose(*rig.scene, row, nullptr, pose));
        if (mesh != nullptr) {
            render::FillVoxelRowMesh(*rig.scene, row, *mesh, pose);
        }

        return pose;
    };
    const render::VoxelRowPose moving = read(0);
    CHECK(moving.local.extent == Vec3d(50.0, 50.0, 50.0));
    CHECK(moving.vertexFrame != 0 && read(1).vertexFrame == 0);

    RendererFramePacket nothing;
    REQUIRE(rig.Apply(nothing));
    CHECK(read(0).vertexFrame == moving.vertexFrame);

    const RenderInstanceBoundsUpdate same[] = {{Instance(0), Bounds(Vec3d(), 50.0)}};
    uint64 last = moving.vertexFrame;
    for (uint32 repeat = 0; repeat < 2; ++repeat) {
        const uint64 seenFrame = rig.scene->LastFrame();
        RendererFramePacket packet;
        packet.changes.boundsUpdates = same;
        REQUIRE(rig.Apply(packet));
        const render::VoxelRowPose next = read(0);
        CHECK(next.vertexFrame > last && read(1).vertexFrame == 0);
        CHECK(next.localToWorld == moving.localToWorld);
        // 렌더러는 이 프레임에 행을 다시 본다.
        CHECK(rig.scene->ShapeFrame(0) > seenFrame && rig.scene->ShapeFrame(1) <= seenFrame);
        last = next.vertexFrame;
    }
}

} // namespace dynamic_mesh_scene_tests_file
