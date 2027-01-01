#include "RendererTestMaterials.h"

#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/VoxelRowTracker.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 섹션 상태 시험이다(Docs/Design/Renderer 49.10절 SP-RN2d): 숨긴 섹션과 메시가 끈 섹션은 그리기
// 항목이 없고 나머지 섹션 번호는 그대로다, 추가·갱신의 계약 검사, 숨김만 그림자 캐시를 무효로
// 한다, 숨긴 WPO 섹션은 bounds에 세지 않는다, 외곽선 bit는 선택 묶음에서만 뺀다.
using namespace rocks;

namespace render_section_state_tests_file {

using render::DrawItemKey;
using render::MeshPass;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderInstanceSectionStates;
using render::RenderMaterialId;
using render::RenderMeshId;
using render::RenderScene;
using render::RenderSceneId;
using render::SceneChangeList;

namespace {

constexpr RenderSceneId Scene{12, 1, 0};
constexpr uint32 SectionCount = 3;
constexpr RenderMeshId Mesh{SlotHandle{0, 1}};
constexpr RenderMeshId DisabledMesh{SlotHandle{1, 1}};
constexpr uint8 Hidden = render::RenderSectionHidden;
constexpr uint8 NotOutlined = render::RenderSectionNotOutlined;

RenderInstanceId Instance(uint32 index, uint32 generation = 1) noexcept {
    return RenderInstanceId{SlotHandle{index, generation}};
}

RenderMaterialId Material(uint32 index) noexcept {
    return RenderMaterialId{SlotHandle{index, 1}};
}

// 섹션 셋의 메시다. disabledSection은 쿠킹이 끈 섹션이다(음수면 없음).
struct SectionMesh {
    explicit SectionMesh(int32 disabledSection = -1) noexcept {
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        for (uint32 section = 0; section < SectionCount; ++section) {
            sections[section].firstIndex = section * 36;
            sections[section].indexCount = 36;
            sections[section].disabled = static_cast<int32>(section) == disabledSection;
        }

        desc.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        desc.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        desc.sections = Span<const render::RenderMeshSection>(sections, SectionCount);
        desc.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        desc.bounds.sphereRadius = 86.6;
    }

    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection sections[SectionCount];
    render::RenderMeshDesc desc;
};

// 메시 둘(보통, 섹션 1을 끈 것)과 머티리얼 둘(0 Unlit, 1 WPO 최대 20 cm)의 장면이다.
struct SectionBench {
    SectionBench() noexcept
        : waving(allocator, WavingOptions()), still(allocator, {}), meshes(allocator),
          materials(allocator), scene(allocator, Scene) {
        materials.SetContext(&context.context);
        ready = waving.ready && still.ready && meshes.Add(Mesh, mesh.desc).IsOk() &&
                meshes.Add(DisabledMesh, disabledMesh.desc).IsOk() &&
                materials.Add(Material(0), still.Desc()).IsOk() &&
                materials.Add(Material(1), waving.Desc()).IsOk();
    }

    ~SectionBench() {
        scene.Clear(meshes, materials);
    }

    static renderer_test::TestMaterialOptions WavingOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.usesWpo = true;
        options.maxWorldPositionOffset = 20.0f;
        return options;
    }

    bool Apply(const SceneChangeList& changes) noexcept {
        return scene.ApplyInstanceChanges(changes, meshes, materials, ++frame).IsOk();
    }

    bool Add(RenderInstanceId id, RenderMeshId meshId, Span<const RenderMaterialId> sections,
             Span<const uint8> states) noexcept {
        RenderInstanceAdd add;
        add.id = id;
        add.desc.mesh = meshId;
        add.desc.localToWorld = Mat4d::Identity();
        add.desc.sectionMaterials = sections;
        add.desc.sectionStates = states;
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        return Apply(changes);
    }

    bool Update(RenderInstanceId id, Span<const uint8> states) noexcept {
        const RenderInstanceSectionStates update{id, states};
        SceneChangeList changes;
        changes.sectionStateUpdates = Span<const RenderInstanceSectionStates>(&update, 1);
        return Apply(changes);
    }

    bool Remove(RenderInstanceId id) noexcept {
        SceneChangeList changes;
        changes.removes = Span<const RenderInstanceId>(&id, 1);
        return Apply(changes);
    }

    // 행의 그리기 항목이 있는 섹션의 bit 모음이다(pass를 가리지 않는다).
    uint32 DrawnSections(uint32 row) const noexcept {
        uint32 drawn = 0;
        for (const DrawItemKey& item : scene.DrawItems(row)) {
            drawn |= 1u << item.section;
        }

        return drawn;
    }

    SystemAllocator allocator;
    SectionMesh mesh;
    SectionMesh disabledMesh{1};
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial waving;
    renderer_test::TestMaterial still;
    render::RenderMeshTable meshes;
    render::RenderMaterialTable materials;
    RenderScene scene;
    uint64 frame = 0;
    bool ready = false;
};

uint32 CountOf(const Array<render::InstanceBatch>& batches, uint32 section) noexcept {
    uint32 count = 0;
    for (const render::InstanceBatch& batch : batches) {
        count += batch.section == section ? batch.count : 0u;
    }

    return count;
}

} // namespace

// 숨긴 섹션은 어떤 pass에도 항목이 없고 나머지 섹션 번호는 그대로다. 추가와 함께 준 상태는 첫
// 프레임부터 쓴다. 빈 목록은 상태를 지운다. 모두 숨기면 항목이 없다.
TEST(RenderSectionState_HiddenSectionsHaveNoDrawItems) {
    SectionBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId sections[] = {Material(0), Material(0), Material(0)};
    const uint8 middleHidden[] = {0, Hidden, 0};
    REQUIRE(bench.Add(Instance(0), Mesh, sections, middleHidden));
    REQUIRE(bench.scene.IsAlive(Instance(0)));
    CHECK(bench.DrawnSections(0) == 0b101u);
    CHECK(!bench.scene.SectionStates(0)[1].IsDrawn() && bench.scene.SectionStates(0)[2].IsDrawn());

    const uint8 firstHidden[] = {Hidden, 0, 0};
    REQUIRE(bench.Update(Instance(0), firstHidden));
    CHECK(bench.DrawnSections(0) == 0b110u);
    const uint8 allHidden[] = {Hidden, Hidden, Hidden};
    REQUIRE(bench.Update(Instance(0), allHidden));
    CHECK(bench.scene.DrawItems(0).IsEmpty());
    REQUIRE(bench.Update(Instance(0), {}));
    CHECK(bench.DrawnSections(0) == 0b111u);
    CHECK(bench.scene.ContractViolations() == 0);

    // 숨긴 동안 바꾼 머티리얼은 다시 보일 때 쓴다.
    REQUIRE(bench.Update(Instance(0), middleHidden));
    const render::RenderMaterialAssignment rebind{Instance(0), 1, Material(1)};
    SceneChangeList changes;
    changes.materialAssignments = Span<const render::RenderMaterialAssignment>(&rebind, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.DrawnSections(0) == 0b101u);
    CHECK(bench.materials.UserCount(Material(1)) == 1);
    REQUIRE(bench.Update(Instance(0), {}));
    CHECK(bench.DrawnSections(0) == 0b111u && bench.scene.WorldOffsetActive(0));
}

// 수가 다르거나 모르는 bit가 있으면 추가는 거부하고 갱신은 그것만 버린다. 없는 인스턴스의 갱신도
// 위반이다.
TEST(RenderSectionState_ContractViolations) {
    SectionBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId sections[] = {Material(0), Material(0), Material(0)};
    const uint8 two[] = {Hidden, 0};
    const uint8 unknown[] = {0, 1u << 2, 0};
    const uint8 meshBit[] = {0, RenderScene::SectionDisabledByMesh, 0};
    REQUIRE(bench.Add(Instance(0), Mesh, sections, two));
    REQUIRE(bench.Add(Instance(1), Mesh, sections, unknown));
    REQUIRE(bench.Add(Instance(2), Mesh, sections, meshBit));
    CHECK(!bench.scene.IsAlive(Instance(0)) && !bench.scene.IsAlive(Instance(1)) &&
          !bench.scene.IsAlive(Instance(2)));
    CHECK(bench.scene.ContractViolations() == 3);
    CHECK(bench.materials.UserCount(Material(0)) == 0);

    const uint8 lastHidden[] = {0, 0, Hidden};
    REQUIRE(bench.Add(Instance(3), Mesh, sections, lastHidden));
    REQUIRE(bench.Update(Instance(3), two));
    REQUIRE(bench.Update(Instance(3), unknown));
    REQUIRE(bench.Update(Instance(3), meshBit));
    REQUIRE(bench.Update(Instance(4), lastHidden));
    CHECK(bench.scene.ContractViolations() == 7);
    CHECK(bench.DrawnSections(3) == 0b011u);

    // 입자 물체는 섹션이 없어 상태를 받지 않는다.
    const uint8 one[] = {0};
    RenderInstanceAdd particles;
    particles.id = Instance(5);
    particles.desc.kind = render::RenderInstanceKind::Particles;
    particles.desc.localToWorld = Mat4d::Identity();
    particles.desc.localBounds.extent = Vec3d(10.0, 10.0, 10.0);
    particles.desc.localBounds.sphereRadius = 20.0;
    particles.desc.sectionStates = one;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&particles, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ContractViolations() == 8 && !bench.scene.IsAlive(Instance(5)));
    particles.desc.sectionStates = {};
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ContractViolations() == 8 && bench.scene.IsAlive(Instance(5)));
}

// 숨김이 바뀐 갱신만 항목을 다시 만들고 그림자 캐시(ShapeFrame)를 무효로 한다. 같은 값과 외곽선
// bit만 바뀐 갱신은 둘 다 하지 않는다.
TEST(RenderSectionState_OnlyHidingInvalidatesShadowCaches) {
    SectionBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId sections[] = {Material(0), Material(0), Material(0)};
    REQUIRE(bench.Add(Instance(0), Mesh, sections, {}));
    uint64 shape = bench.scene.ShapeFrame(0);
    uint64 rebuilds = bench.scene.DrawItemRebuilds();

    const uint8 outline[] = {NotOutlined, 0, NotOutlined};
    REQUIRE(bench.Update(Instance(0), outline));
    CHECK(bench.scene.ShapeFrame(0) == shape && bench.scene.DrawItemRebuilds() == rebuilds);
    CHECK((bench.scene.SectionStates(0)[0].flags & NotOutlined) != 0 &&
          (bench.scene.SectionStates(0)[1].flags & NotOutlined) == 0);
    CHECK(bench.DrawnSections(0) == 0b111u);

    const uint8 hidden[] = {static_cast<uint8>(NotOutlined | Hidden), 0, NotOutlined};
    REQUIRE(bench.Update(Instance(0), hidden));
    CHECK(bench.scene.ShapeFrame(0) == bench.frame && bench.scene.ShapeFrame(0) > shape);
    CHECK(bench.scene.DrawItemRebuilds() == rebuilds + 1);
    shape = bench.scene.ShapeFrame(0);
    rebuilds = bench.scene.DrawItemRebuilds();
    REQUIRE(bench.Update(Instance(0), hidden));
    CHECK(bench.scene.ShapeFrame(0) == shape && bench.scene.DrawItemRebuilds() == rebuilds);
    REQUIRE(bench.Update(Instance(0), {}));
    CHECK(bench.scene.ShapeFrame(0) == bench.frame &&
          bench.scene.DrawItemRebuilds() == rebuilds + 1);
}

// 숨긴 WPO 섹션은 최대 변위와 velocity에 세지 않고, 값이 바뀐 행은 GPU Scene에 다시 올린다.
TEST(RenderSectionState_HiddenWorldOffsetLeavesBounds) {
    SectionBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId sections[] = {Material(0), Material(1), Material(0)};
    REQUIRE(bench.Add(Instance(0), Mesh, sections, {}));
    CHECK(bench.scene.WorldOffsetActive(0) && bench.scene.WorldOffsetExtent(0) == 20.0f);
    CHECK(bench.scene.WorldBounds(0).boxExtent == Vec3d(70.0, 70.0, 70.0));
    const uint8 hidden[] = {0, Hidden, 0};
    REQUIRE(bench.Update(Instance(0), hidden));
    CHECK(!bench.scene.WorldOffsetActive(0) && bench.scene.WorldOffsetExtent(0) == 0.0f);
    CHECK(bench.scene.WorldBounds(0).boxExtent == Vec3d(50.0, 50.0, 50.0));
    CHECK(bench.scene.DirtyRows().Size() == 1 && bench.scene.DirtyRows()[0] == 0);
    REQUIRE(bench.Update(Instance(0), {}));
    CHECK(bench.scene.WorldOffsetExtent(0) == 20.0f);
}

// 화소의 모양이 달라지는 머티리얼을 쓰는 섹션이 하나라도 보이면 그림자를 늘 다시 그린다
// (Docs/Design/VirtualShadows 9.7절). 정점은 움직이지 않으므로 velocity와 bounds는 그대로다.
TEST(RenderSectionState_AnimatedShapesDeformTheShadow) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Masked;
    options.usesOpacityMask = true;
    options.animatesPixelShape = true;
    const renderer_test::TestMaterial blinking(allocator, options);
    SectionBench bench;
    REQUIRE(bench.ready && blinking.ready && bench.materials.Add(Material(2), blinking.Desc()));
    const RenderMaterialId plain[] = {Material(0), Material(0), Material(0)};
    const RenderMaterialId mixed[] = {Material(0), Material(2), Material(0)};
    REQUIRE(bench.Add(Instance(0), Mesh, plain, {}) && bench.Add(Instance(1), Mesh, mixed, {}));
    CHECK(!bench.scene.AnimatesPixelShape(0) && !render::ShadowCasterDeforms(bench.scene, 0));
    CHECK(bench.scene.AnimatesPixelShape(1) && render::ShadowCasterDeforms(bench.scene, 1));
    CHECK(render::ShadowCasterOftenMoving(bench.scene, 1));
    CHECK(!bench.scene.WorldOffsetActive(1) && !bench.scene.HasPixelAnimation(1));
    CHECK(bench.scene.WorldBounds(1).boxExtent == Vec3d(50.0, 50.0, 50.0));

    // 숨긴 섹션은 세지 않는다.
    const uint8 hidden[] = {0, Hidden, 0};
    REQUIRE(bench.Update(Instance(1), hidden));
    CHECK(!bench.scene.AnimatesPixelShape(1) && !render::ShadowCasterDeforms(bench.scene, 1));
    REQUIRE(bench.Update(Instance(1), {}));
    CHECK(bench.scene.AnimatesPixelShape(1));
}

// 섹션 숨김은 행을 GPU에 다시 올리지 않아도 voxel을 다시 만들게 한다(36.7.3절): 추적기가 행을 다시
// 보게 ShapeFrame이 오르고 section 해시가 달라진다. 외곽선 bit와 같은 값은 그대로다. 모두 숨기면
// voxel 대상이 아니다.
TEST(RenderSectionState_HidingChangesVoxelRows) {
    SectionBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId sections[] = {Material(0), Material(0), Material(0)};
    REQUIRE(bench.Add(Instance(0), Mesh, sections, {}));
    render::VoxelRowPose whole;
    REQUIRE(render::MakeVoxelRowPose(bench.scene, 0, nullptr, whole));
    render::VoxelRowPose pose;
    CHECK(!render::MakeVoxelRowPose(bench.scene, bench.scene.RowCount(), nullptr, pose));

    const uint64 shape = bench.scene.ShapeFrame(0);
    const uint8 outline[] = {NotOutlined, 0, 0};
    REQUIRE(bench.Update(Instance(0), outline));
    REQUIRE(render::MakeVoxelRowPose(bench.scene, 0, nullptr, pose));
    CHECK(pose.sectionKey == whole.sectionKey && bench.scene.ShapeFrame(0) == shape);
    const uint64 dirty = bench.scene.DirtyFrame(0);
    const uint8 hidden[] = {0, Hidden, 0};
    REQUIRE(bench.Update(Instance(0), hidden));
    CHECK(bench.scene.DirtyFrame(0) == dirty && bench.scene.ShapeFrame(0) == bench.frame);
    REQUIRE(render::MakeVoxelRowPose(bench.scene, 0, nullptr, pose));
    CHECK(pose.sectionKey != whole.sectionKey);

    const uint8 allHidden[] = {Hidden, Hidden, Hidden};
    REQUIRE(bench.Update(Instance(0), allHidden));
    CHECK(!render::MakeVoxelRowPose(bench.scene, 0, nullptr, pose));
    CHECK(bench.scene.ShapeFrame(0) == bench.frame);
    REQUIRE(bench.Update(Instance(0), {}));
    REQUIRE(render::MakeVoxelRowPose(bench.scene, 0, nullptr, pose));
    CHECK(pose.sectionKey == whole.sectionKey && bench.scene.ShapeFrame(0) == bench.frame);

    // 배정도 ShapeFrame을 올린다.
    const render::RenderMaterialAssignment assignment{Instance(0), 1, Material(1)};
    SceneChangeList changes;
    changes.materialAssignments = Span<const render::RenderMaterialAssignment>(&assignment, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ShapeFrame(0) == bench.frame);
}

// 추적기는 바뀐 것이 없는 행을 건너뛰고, 행의 프레임이 오르거나 머티리얼 상태가 바뀌면 다시 본다.
// 머티리얼 자신의 상태는 배정이 그대로여도 voxel화 section을 바꾼다.
TEST(RenderSectionState_VoxelTrackerSeesHiddenAndMaterialChanges) {
    SectionBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId sections[] = {Material(0), Material(0), Material(0)};
    REQUIRE(bench.Add(Instance(0), Mesh, sections, {}));
    render::VoxelClipmap clipmap(bench.allocator);
    render::VoxelRowTracker tracker(bench.allocator);
    render::VoxelRowPose pose;
    CHECK(tracker.NeedsTrack(bench.scene, 0, bench.frame, false));
    REQUIRE(render::MakeVoxelRowPose(bench.scene, 0, nullptr, pose));
    REQUIRE(tracker.Track(0, &pose, clipmap));
    CHECK(!tracker.NeedsTrack(bench.scene, 0, bench.frame, false));

    const uint64 seenFrame = bench.frame;
    const uint8 hidden[] = {0, Hidden, 0};
    REQUIRE(bench.Update(Instance(0), hidden));
    CHECK(tracker.NeedsTrack(bench.scene, 0, seenFrame, false));
    REQUIRE(render::MakeVoxelRowPose(bench.scene, 0, nullptr, pose));
    REQUIRE(tracker.Track(0, &pose, clipmap));
    CHECK(!tracker.NeedsTrack(bench.scene, 0, bench.frame, false));

    // 문맥을 잃으면 모든 머티리얼이 대기하고, 돌아오면 다시 그린다.
    uint64 revision = bench.materials.Revision();
    bench.materials.SetContext(nullptr);
    bench.scene.ApplyMaterialChanges(bench.materials, false);
    CHECK(!render::MakeVoxelRowPose(bench.scene, 0, nullptr, pose));
    CHECK(bench.materials.Revision() != revision);
    revision = bench.materials.Revision();
    bench.materials.SetContext(&bench.context.context);
    bench.scene.ApplyMaterialChanges(bench.materials, false);
    CHECK(render::MakeVoxelRowPose(bench.scene, 0, nullptr, pose));
    CHECK(tracker.NeedsTrack(bench.scene, 0, bench.frame, bench.materials.Revision() != revision));
}

// 메시가 끈 섹션(쿠킹 disabled)은 늘 빠지고 섹션 상태를 지워도 돌아오지 않는다. 행을 다시 쓰면 앞
// 인스턴스의 상태가 남지 않는다.
TEST(RenderSectionState_DisabledMeshSectionsAndRowReuse) {
    SectionBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId sections[] = {Material(0), Material(0), Material(0)};
    REQUIRE(bench.Add(Instance(0), DisabledMesh, sections, {}));
    CHECK(bench.DrawnSections(0) == 0b101u);
    const uint8 firstHidden[] = {Hidden, 0, 0};
    REQUIRE(bench.Update(Instance(0), firstHidden));
    CHECK(bench.DrawnSections(0) == 0b100u);
    REQUIRE(bench.Update(Instance(0), {}));
    CHECK(bench.DrawnSections(0) == 0b101u);

    REQUIRE(bench.Update(Instance(0), firstHidden));
    REQUIRE(bench.Remove(Instance(0)));
    REQUIRE(bench.Add(Instance(0, 2), Mesh, sections, {}));
    CHECK(bench.DrawnSections(0) == 0b111u);
    CHECK(bench.scene.ContractViolations() == 0);
}

// 외곽선에서 뺀 섹션은 선택 묶음에만 없고 picking 묶음에는 있다. 숨긴 섹션은 둘 다 없다.
TEST(RenderSectionState_OutlineBitSkipsOnlySelectionBatches) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial opaque(allocator, {});
    REQUIRE(opaque.ready);
    SectionMesh mesh;
    const RenderMaterialId sections[] = {Material(0), Material(0), Material(0)};
    const uint8 states[] = {NotOutlined, 0, Hidden};
    const render::RenderMaterialAdd materialAdd{Material(0), opaque.Desc()};
    const render::RenderMeshAdd meshAdd{Mesh, mesh.desc};
    RenderInstanceAdd add;
    add.id = Instance(0);
    add.desc.mesh = Mesh;
    add.desc.localToWorld = Mat4d::Translation(Vec3d(500.0, 0.0, 0.0));
    add.desc.actorWorldPosition = Vec3d(500.0, 0.0, 0.0);
    add.desc.flags |= render::RenderInstanceEditorSelected;
    add.desc.sectionMaterials = sections;
    add.desc.sectionStates = states;
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = IntVec2(64, 48);
    view.bufferSize = IntVec2(64, 48);
    view.editorView = true;
    render::EditorPickRequest pick;
    pick.view = view.id;
    pick.request = 1;
    pick.kind = render::EditorPickKind::Point;
    pick.point = IntVec2(32, 24);
    render::RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const render::ViewDesc>(&view, 1);
    packet.changes.materialAdds = Span<const render::RenderMaterialAdd>(&materialAdd, 1);
    packet.changes.meshAdds = Span<const render::RenderMeshAdd>(&meshAdd, 1);
    packet.changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    packet.editorPicks = Span<const render::EditorPickRequest>(&pick, 1);
    REQUIRE(renderer.ApplyFrame(packet, 1));
    REQUIRE(renderer.Views().Size() == 1);
    const render::RenderViewResult& result = renderer.Views()[0];
    CHECK(CountOf(result.hitProxyBatches, 0) == 1 && CountOf(result.hitProxyBatches, 1) == 1 &&
          CountOf(result.hitProxyBatches, 2) == 0);
    CHECK(result.editorSelection);
    CHECK(CountOf(result.selectionBatches, 0) == 0 && CountOf(result.selectionBatches, 1) == 1 &&
          CountOf(result.selectionBatches, 2) == 0);

    // 모든 섹션을 외곽선에서 빼면 선택 묶음이 없다(메시에 없는 섹션을 강조한 경우).
    const uint8 none[] = {NotOutlined, NotOutlined, NotOutlined};
    const RenderInstanceSectionStates update{Instance(0), none};
    packet.changes = SceneChangeList{};
    packet.changes.sectionStateUpdates = Span<const RenderInstanceSectionStates>(&update, 1);
    REQUIRE(renderer.ApplyFrame(packet, 2));
    CHECK(renderer.Views()[0].selectionBatches.IsEmpty());
    CHECK(CountOf(renderer.Views()[0].hitProxyBatches, 2) == 1);
}

} // namespace render_section_state_tests_file
