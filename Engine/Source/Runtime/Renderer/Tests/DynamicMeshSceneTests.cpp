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
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 정점이 바뀌는 메시의 장면 시험이다(Docs/Design/DynamicMesh 4.4절): bounds 갱신을 받는 행, section
// 끄고 켜기, 계약 위반.
using namespace rocks;

namespace dynamic_mesh_scene_tests_file {

using render::RendererFramePacket;
using render::RenderInstanceBoundsUpdate;
using render::RenderInstanceId;
using render::RenderLocalBounds;
using render::RenderMeshId;
using render::RenderScene;
using render::RenderSectionVisibilityUpdate;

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

    // hidden은 인스턴스 0에서 처음부터 끈 section이다.
    bool Begin(Span<const uint32> hidden = {}) noexcept {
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

        adds[0].desc.hiddenSections = hidden;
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

    bool Show(Span<const RenderSectionVisibilityUpdate> updates) noexcept {
        RendererFramePacket packet;
        packet.changes.sectionVisibility = updates;
        return Apply(packet);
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

// 끈 section은 모든 pass에서 빠지고, 켜면 처음의 그리기 항목으로 돌아온다. 정점이 바뀌지 않는
// 메시도 끌 수 있다.
TEST(RenderScene_HiddenSectionsAreNotDrawn) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    CHECK(rig.Drawn(0) == 0b111 && rig.Drawn(1) == 0b111);
    const usize items = rig.scene->DrawItems(0).Size();
    const uint64 rebuilds = rig.scene->DrawItemRebuilds();

    const RenderSectionVisibilityUpdate hide[] = {{Instance(0), 0, false},
                                                  {Instance(0), 1, true},
                                                  {Instance(0), 2, false},
                                                  {Instance(1), 1, false}};
    REQUIRE(rig.Show(hide));
    CHECK(rig.Drawn(0) == 0b010 && rig.Drawn(1) == 0b101);
    CHECK(rig.scene->DrawItems(0).Size() * 3 == items);
    CHECK(rig.scene->ShapeFrame(0) == rig.renderer.FrameNumber());
    // 인스턴스마다 한 번만 다시 만든다.
    CHECK(rig.scene->DrawItemRebuilds() == rebuilds + 2);

    // 이미 그 상태면 아무것도 다시 만들지 않는다.
    REQUIRE(rig.Show(hide));
    CHECK(rig.scene->DrawItemRebuilds() == rebuilds + 2);
    CHECK(rig.scene->ShapeFrame(0) != rig.renderer.FrameNumber());

    // 꺼 둔 동안 머티리얼을 바꾸거나 거울로 뒤집어도 꺼져 있다.
    const render::RenderMaterialAssignment assignments[] = {
        {Instance(0), 2, renderer_test::DrawMaterialId}};
    const render::RenderInstanceTransform mirrored[] = {
        {Instance(0), Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)), Vec3d(), false}};
    RendererFramePacket packet;
    packet.changes.materialAssignments = assignments;
    packet.changes.transforms = mirrored;
    REQUIRE(rig.Apply(packet));
    CHECK(rig.scene->NegativeDeterminant(0) && rig.Drawn(0) == 0b010);

    const RenderSectionVisibilityUpdate show[] = {{Instance(0), 2, true}, {Instance(0), 0, true}};
    REQUIRE(rig.Show(show));
    CHECK(rig.Drawn(0) == 0b111 && rig.scene->DrawItems(0).Size() == items);
    CHECK(rig.scene->ContractViolations() == 0);
}

TEST(RenderScene_InstancesStartWithHiddenSections) {
    SceneRig rig;
    const uint32 hidden[] = {1, 2};
    REQUIRE(rig.Begin(hidden));
    CHECK(rig.Drawn(0) == 0b001 && rig.Drawn(1) == 0b111);
    const RenderSectionVisibilityUpdate show[] = {{Instance(0), 1, true}};
    REQUIRE(rig.Show(show));
    CHECK(rig.Drawn(0) == 0b011);

    // 없는 section을 끈 추가는 받지 않는다.
    SceneRig broken;
    const uint32 outside[] = {TestMesh::SectionCount};
    REQUIRE(broken.Begin(outside));
    CHECK(broken.scene->ContractViolations() == 1);
    CHECK(!broken.scene->IsRowAlive(0) && broken.scene->IsRowAlive(1));
}

// 잘못된 갱신은 그 명령만 무시한다. 같은 인스턴스의 나머지와 다른 인스턴스의 것은 적용한다.
TEST(RenderScene_SectionVisibilityViolationsAreIgnored) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const RenderSectionVisibilityUpdate updates[] = {{Instance(0), 0, false},
                                                     {Instance(0), TestMesh::SectionCount, false},
                                                     {Instance(0, 7), 1, false},
                                                     {Instance(5), 0, false},
                                                     {Instance(1), 2, false}};
    REQUIRE(rig.Show(updates));
    CHECK(rig.scene->ContractViolations() == 3);
    CHECK(rig.Drawn(0) == 0b110 && rig.Drawn(1) == 0b011);
}

// 미리 구운 모양이나 본이 있는 메시는 정점을 바꿀 수 없다.
TEST(RenderMeshDesc_DynamicVerticesNeedAPlainMesh) {
    TestMesh mesh(true);
    CHECK(render::ValidateRenderMeshDesc(mesh.desc).IsOk());
    const render::RenderMeshCardsDesc cards;
    mesh.desc.cards = &cards;
    CHECK(render::ValidateRenderMeshDesc(mesh.desc).Error() == ErrorCode::InvalidArgument);
    mesh.desc.cards = nullptr;
    const render::RenderMeshDistanceFieldDesc distanceField;
    mesh.desc.distanceField = &distanceField;
    CHECK(render::ValidateRenderMeshDesc(mesh.desc).Error() == ErrorCode::InvalidArgument);
}

} // namespace dynamic_mesh_scene_tests_file
