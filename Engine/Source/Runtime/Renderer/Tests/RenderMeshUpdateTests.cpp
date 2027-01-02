#include "../../RenderBase/Tests/CapturedLogs.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"
#include "SplineMeshBench.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderLightmapAtlasTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Shared/GpuSceneLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 행을 유지하는 메시 교체의 시험이다(Docs/Design/Renderer 53.14절 FU14a): 행과 이전 변환이 남는다,
// 섹션 수가 늘고 준다, 뒤의 갱신은 새 메시에 견준다, 맞지 않는 갱신은 행을 뺀다, 라이트맵 행,
// 스킨의 이전 pose, 천, 묶음과 스플라인 메시의 상자, 할당 실패.
using namespace rocks;

namespace render_mesh_update_tests_file {

using render::NoGpuSceneRow;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderInstanceKind;
using render::RenderInstanceMeshUpdate;
using render::RenderInstanceTransform;
using render::RenderLightmapAtlasId;
using render::RenderMaterialId;
using render::RenderMeshId;
using render::RenderScene;
using render::RenderSkinBone;
using render::RenderSkinPose;
using render::RenderStaticLightingDesc;
using render::SceneChangeList;
using renderer_test::BoxMeshId;
using renderer_test::DrawMaterialId;
using renderer_test::DrawSectionMaterials;
using renderer_test::InstanceId;

namespace {

constexpr render::RenderSceneId Scene{14, 1, 0};
constexpr uint32 WideSections = 3;
constexpr RenderMeshId SmallMesh{SlotHandle{0, 1}};
constexpr RenderMeshId WideMesh{SlotHandle{1, 1}};
constexpr RenderMeshId TwoBoneMesh{SlotHandle{2, 1}};
constexpr RenderMeshId MorphMesh{SlotHandle{3, 1}};
constexpr RenderMeshId MissingMesh{SlotHandle{4, 1}};
constexpr RenderMaterialId SecondMaterial{SlotHandle{1, 1}};
constexpr uint32 LitTexCoord = 1;
constexpr double SmallExtent = 50.0;
constexpr double WideExtent = 80.0;

constexpr const char* RemovedTemplate =
    "Render scene removes instance {Index}:{Generation} because its mesh update is not valid: "
    "{Reason}";

RenderLightmapAtlasId Atlas(uint32 index) noexcept {
    return RenderLightmapAtlasId{SlotHandle{index, 1}};
}

// scale로 값을 알아보는 구운 조명이다.
RenderStaticLightingDesc Lighting(uint32 atlas, float scale) noexcept {
    RenderStaticLightingDesc lighting;
    lighting.atlas = Atlas(atlas);
    lighting.texCoordIndex = LitTexCoord;
    lighting.coordinateScaleBias = Vec4(scale, scale, 0.0f, 0.0f);
    return lighting;
}

RenderSkinBone BoneAt(float x) noexcept {
    RenderSkinBone bone;
    bone.columns[0][0] = 1.0f;
    bone.columns[1][1] = 1.0f;
    bone.columns[2][2] = 1.0f;
    bone.columns[0][3] = x;
    return bone;
}

template <typename T>
Span<const T> One(const T& value) noexcept {
    return Span<const T>(&value, 1);
}

bool Contains(Span<const uint32> rows, uint32 row) noexcept {
    uint32 found = 0;
    for (const uint32 value : rows) {
        found += value == row ? 1u : 0u;
    }

    return found == 1;
}

// 섹션 하나와 셋의 정적 메시, 본 둘의 스킨 메시, 본 셋과 morph 둘의 스킨 메시가 있는 장면이다.
// 장면의 할당만 실패시킬 수 있다.
struct MeshUpdateBench {
    MeshUpdateBench() noexcept
        : failing(allocator), small(SmallExtent), wide(WideExtent), twoBones(SmallExtent, 2),
          morph(WideExtent, 3), second(allocator, {}), meshes(allocator), materials(allocator),
          atlases(allocator), scene(failing, Scene), gpu(allocator, render::GpuSceneDesc{64, 2}) {
        for (uint32 section = 0; section < WideSections; ++section) {
            wideSections[section] = render::RenderMeshSection{section * 36, 36};
        }

        wideSections[1].disabled = true;
        wide.desc.sections = Span<const render::RenderMeshSection>(wideSections, WideSections);
        small.desc.texCoordCount = LitTexCoord + 1;
        wide.desc.texCoordCount = LitTexCoord + 1;
        morph.desc.vertexCount = 4;
        morph.desc.morphTargetCount = 2;
        morph.desc.morphOffsets.buffer = render::RenderBufferRef{SlotHandle{5, 1}};
        morph.desc.morphEntries.buffer = render::RenderBufferRef{SlotHandle{6, 1}};
        render::RenderLightmapAtlasDesc atlas;
        atlas.coefficients = render::RenderTextureRef{SlotHandle{7, 1}};
        atlas.width = 64;
        atlas.height = 64;
        ready = materials.ready && second.ready &&
                materials.table.Add(SecondMaterial, second.Desc()).IsOk() &&
                meshes.Add(SmallMesh, small.desc).IsOk() &&
                meshes.Add(WideMesh, wide.desc).IsOk() &&
                meshes.Add(TwoBoneMesh, twoBones.desc).IsOk() &&
                meshes.Add(MorphMesh, morph.desc).IsOk() && atlases.Add(Atlas(0), atlas).IsOk() &&
                atlases.Add(Atlas(1), atlas).IsOk();
        scene.SetLightmapAtlases(&atlases);
    }

    ~MeshUpdateBench() {
        failing.DisableFailure();
        scene.Clear(meshes, materials);
    }

    bool ApplyScene(const SceneChangeList& changes) noexcept {
        return scene.ApplyInstanceChanges(changes, meshes, materials, ++frame).IsOk();
    }

    bool Apply(const SceneChangeList& changes) noexcept {
        if (!ApplyScene(changes) || !gpu.Update(scene, meshes, frame)) {
            return false;
        }

        gpu.MarkUploaded();
        return true;
    }

    bool Add(const RenderInstanceAdd& add) noexcept {
        SceneChangeList changes;
        changes.adds = One(add);
        return Apply(changes);
    }

    bool Swap(const RenderInstanceMeshUpdate& update) noexcept {
        SceneChangeList changes;
        changes.meshUpdates = One(update);
        return Apply(changes);
    }

    bool Pose(const RenderSkinPose& pose) noexcept {
        SceneChangeList changes;
        changes.skinPoses = One(pose);
        return Apply(changes);
    }

    // 이번에 올린 GPU 행의 항목이다(올리지 않았으면 null).
    const shader::ShaderFloat4* Uploaded(uint32 gpuRow) const noexcept {
        for (const render::GpuSceneUploadRange& range : gpu.UploadRanges()) {
            if (gpuRow >= range.firstRow && gpuRow < range.firstRow + range.rowCount) {
                return gpu.UploadData().Data() + range.firstFloat4 +
                       (gpuRow - range.firstRow) * render::GpuSceneInstanceFloat4Count;
            }
        }

        return nullptr;
    }

    uint32 MaterialUsers(RenderMaterialId id) const noexcept {
        return materials.table.UserCount(id);
    }

    SystemAllocator allocator;
    test::NFailAllocator failing;
    renderer_test::BoxMesh small;
    renderer_test::BoxMesh wide;
    render::RenderMeshSection wideSections[WideSections];
    renderer_test::SkinnedBoxMesh twoBones;
    renderer_test::SkinnedBoxMesh morph;
    renderer_test::TestMaterial second;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderLightmapAtlasTable atlases;
    RenderScene scene;
    render::GpuScene gpu;
    uint64 frame = 0;
    bool ready = false;
};

constexpr RenderMaterialId WideMaterials[WideSections] = {DrawMaterialId, SecondMaterial,
                                                          DrawMaterialId};

RenderInstanceMeshUpdate ToWide(uint32 index = 0) noexcept {
    RenderInstanceMeshUpdate update;
    update.id = InstanceId(index);
    update.mesh = WideMesh;
    update.sectionMaterials = WideMaterials;
    update.flags = renderer_test::PlainInstanceFlags;
    return update;
}

RenderInstanceMeshUpdate ToSmall(uint32 index = 0) noexcept {
    RenderInstanceMeshUpdate update = ToWide(index);
    update.mesh = SmallMesh;
    update.sectionMaterials = DrawSectionMaterials;
    return update;
}

RenderInstanceAdd SkinnedAdd(uint32 index, RenderMeshId mesh) noexcept {
    RenderInstanceAdd add = renderer_test::InstanceAddOf(index, Mat4d::Identity());
    add.desc.kind = RenderInstanceKind::SkinnedMesh;
    add.desc.mesh = mesh;
    return add;
}

RenderInstanceMeshUpdate ToSkinned(RenderMeshId mesh) noexcept {
    RenderInstanceMeshUpdate update = ToSmall();
    update.mesh = mesh;
    return update;
}

} // namespace

// 움직이는 물체의 메시를 바꿔도 행, 세대, GPU 행이 그대로이고 이전 변환은 지난 프레임의 것이다.
// 옛 메시는 바로 지울 수 있다.
TEST(RenderMeshUpdate_KeepsTheRowAndThePreviousTransform) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd adds[] = {
        renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(500.0)),
        renderer_test::InstanceAddOf(1, Mat4d::Identity())};
    SceneChangeList added;
    added.adds = adds;
    REQUIRE(bench.Apply(added));
    const uint32 gpuRow = bench.gpu.GpuRowOf(1);
    REQUIRE(gpuRow != NoGpuSceneRow);
    const uint64 firstShape = bench.scene.ShapeFrame(1);

    RenderInstanceTransform moved;
    moved.id = InstanceId(1);
    moved.localToWorld = renderer_test::TranslationOf(10.0);
    const RenderInstanceMeshUpdate update = ToWide(1);
    SceneChangeList changes;
    changes.meshUpdates = One(update);
    changes.transforms = One(moved);
    CHECK(render::HasSceneChanges(changes));
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.IsAlive(InstanceId(1)) && bench.scene.Mesh(1) == WideMesh);
    CHECK(bench.scene.LiveCount() == 2 && bench.scene.RemovedRows().IsEmpty());
    CHECK(bench.scene.DirtyRows().Size() == 1 && Contains(bench.scene.DirtyRows(), 1));
    CHECK(bench.scene.ShapeFrame(1) > firstShape);
    CHECK(bench.gpu.GpuRowOf(1) == gpuRow && bench.gpu.QuarantinedCount() == 0);
    CHECK(bench.Uploaded(gpuRow) != nullptr);
    CHECK(bench.scene.PreviousLocalToWorld(1) == Mat4d::Identity());
    CHECK(render::IsInstanceMoving(bench.scene, 1));
    CHECK(bench.scene.LocalBounds(1).extent.x == WideExtent);
    CHECK(bench.scene.WorldBounds(1).boxExtent.x == WideExtent);
    CHECK(bench.scene.WorldBounds(1).origin.x == 10.0);
    CHECK(Contains(bench.scene.ChangedSectionRows(), 1));

    // 갱신이 없는 다음 프레임에는 이전 = 현재다.
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(!render::IsInstanceMoving(bench.scene, 1));

    // 서 있는 물체는 메시가 바뀌어도 움직인 것이 아니다.
    REQUIRE(bench.Swap(ToSmall(1)));
    CHECK(!render::IsInstanceMoving(bench.scene, 1));
    CHECK(bench.meshes.UserCount(SmallMesh) == 2 && bench.meshes.UserCount(WideMesh) == 0);
    CHECK(bench.meshes.Remove(WideMesh).IsOk());
    CHECK(bench.scene.ContractViolations() == 0);
}

// 섹션 수가 늘고 주는 교체다. 머티리얼 사용자 수, 메시가 끈 섹션, 숨긴 섹션, 플래그가 새 값이다.
TEST(RenderMeshUpdate_SectionsAndFlagsAreReplaced) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(renderer_test::InstanceAddOf(0, Mat4d::Identity())));
    CHECK(bench.MaterialUsers(DrawMaterialId) == 1);

    const uint8 lastHidden[WideSections] = {0, 0, render::RenderSectionHidden};
    RenderInstanceMeshUpdate wide = ToWide();
    wide.sectionStates = lastHidden;
    wide.flags = render::RenderInstanceVisible;
    REQUIRE(bench.Swap(wide));
    REQUIRE(bench.scene.SectionStates(0).Size() == WideSections);
    CHECK(bench.scene.SectionStates(0)[0].IsDrawn());
    CHECK(!bench.scene.SectionStates(0)[1].IsDrawn() && !bench.scene.SectionStates(0)[2].IsDrawn());
    CHECK(bench.scene.Flags(0) == render::RenderInstanceVisible);
    CHECK(bench.MaterialUsers(DrawMaterialId) == 2 && bench.MaterialUsers(SecondMaterial) == 1);
    REQUIRE(!bench.scene.DrawItems(0).IsEmpty());
    for (const render::DrawItemKey& item : bench.scene.DrawItems(0)) {
        CHECK(item.section == 0 && item.mesh == WideMesh);
    }

    REQUIRE(bench.Swap(ToSmall()));
    REQUIRE(bench.scene.SectionStates(0).Size() == 1);
    CHECK(bench.scene.SectionStates(0)[0].IsDrawn());
    CHECK(bench.scene.Flags(0) == renderer_test::PlainInstanceFlags);
    CHECK(bench.MaterialUsers(DrawMaterialId) == 1 && bench.MaterialUsers(SecondMaterial) == 0);
    for (const render::DrawItemKey& item : bench.scene.DrawItems(0)) {
        CHECK(item.section == 0 && item.mesh == SmallMesh);
    }

    // 같은 메시로 바꾸는 갱신과 한 목록의 두 갱신도 사용자 수를 지킨다. 마지막 것이 남는다.
    const RenderInstanceMeshUpdate twice[] = {ToWide(), ToSmall(), ToSmall()};
    SceneChangeList changes;
    changes.meshUpdates = twice;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.Mesh(0) == SmallMesh && bench.meshes.UserCount(SmallMesh) == 1);
    CHECK(bench.MaterialUsers(DrawMaterialId) == 1 && bench.MaterialUsers(SecondMaterial) == 0);
    CHECK(bench.scene.DirtyRows().Size() == 1 && bench.scene.ContractViolations() == 0);
    REQUIRE(bench.materials.table.Remove(SecondMaterial));
}

// 같은 변경 목록의 다른 갱신은 새 메시에 견준다. 이 프레임에 추가한 인스턴스의 메시도 바꾼다.
TEST(RenderMeshUpdate_LaterUpdatesSeeTheNewMesh) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd add = renderer_test::InstanceAddOf(0, Mat4d::Identity());
    const RenderInstanceMeshUpdate update = ToWide();
    const uint8 firstHidden[WideSections] = {render::RenderSectionHidden, 0, 0};
    const render::RenderInstanceSectionStates states{InstanceId(0), firstHidden};
    const render::RenderMaterialAssignment rebind{InstanceId(0), WideSections - 1, SecondMaterial};
    const render::RenderInstanceFlagsUpdate flags{InstanceId(0), render::RenderInstanceVisible};
    SceneChangeList changes;
    changes.adds = One(add);
    changes.meshUpdates = One(update);
    changes.sectionStateUpdates = One(states);
    changes.materialAssignments = One(rebind);
    changes.flagUpdates = One(flags);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ContractViolations() == 0);
    REQUIRE(bench.scene.SectionStates(0).Size() == WideSections);
    CHECK(!bench.scene.SectionStates(0)[0].IsDrawn() && bench.scene.SectionStates(0)[2].IsDrawn());
    CHECK(bench.scene.Flags(0) == render::RenderInstanceVisible);
    CHECK(bench.MaterialUsers(DrawMaterialId) == 1 && bench.MaterialUsers(SecondMaterial) == 2);
}

// 맞지 않는 갱신은 Error를 남기고 그 인스턴스를 뺀다. 옛 메시와 머티리얼을 놓으므로 바로 지울 수
// 있다. 다른 인스턴스는 그대로다.
TEST(RenderMeshUpdate_InvalidUpdatesRemoveTheInstance) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    constexpr RenderMaterialId MissingMaterials[] = {RenderMaterialId{SlotHandle{9, 1}}};
    constexpr uint8 UnknownState[] = {0x40};
    RenderInstanceMeshUpdate broken[9];
    for (RenderInstanceMeshUpdate& update : broken) {
        update = ToSmall();
    }

    broken[0].mesh = MissingMesh;
    broken[1].mesh = RenderMeshId{};
    broken[2].mesh = TwoBoneMesh;
    broken[3].sectionMaterials = WideMaterials;
    broken[4].sectionMaterials = MissingMaterials;
    broken[5].sectionStates = UnknownState;
    broken[6].staticLighting = Lighting(5, 1.0f);
    broken[7].staticLighting = Lighting(0, platform::PlatformMath::Infinity<float>());
    broken[8].unbuiltLightmap = {64, LitTexCoord + 1};
    uint32 generation = 1;
    REQUIRE(bench.Add(renderer_test::InstanceAddOf(1, Mat4d::Identity())));
    for (RenderInstanceMeshUpdate& update : broken) {
        RenderInstanceAdd add = renderer_test::InstanceAddOf(0, Mat4d::Identity());
        add.id = InstanceId(0, generation);
        add.desc.staticLighting = Lighting(0, 1.0f);
        REQUIRE(bench.Add(add));
        update.id = add.id;
        REQUIRE(bench.Swap(update));
        CHECK(!bench.scene.IsRowAlive(0) && bench.scene.IsAlive(InstanceId(1)));
        CHECK(bench.scene.ContractViolations() == generation);
        CHECK(bench.scene.RemovedRows().Size() == 1 && bench.scene.DirtyRows().IsEmpty());
        CHECK(bench.gpu.GpuRowOf(0) == NoGpuSceneRow);
        CHECK(bench.meshes.UserCount(SmallMesh) == 1 && bench.MaterialUsers(DrawMaterialId) == 1);
        CHECK(bench.atlases.UserCount(Atlas(0)) == 0 && !bench.scene.HasLightmapInstances());
        ++generation;
    }

    CHECK(logs.Count(LogLevel::Error, RemovedTemplate) == 9);

    // 살아 있지 않은 인스턴스의 갱신은 버리기만 한다.
    REQUIRE(bench.Swap(ToWide(1)));
    RenderInstanceMeshUpdate stale = ToSmall();
    REQUIRE(bench.Swap(stale));
    CHECK(bench.scene.LiveCount() == 1 && bench.scene.Mesh(1) == WideMesh);
    CHECK(bench.scene.ContractViolations() == generation);
    CHECK(logs.Count(LogLevel::Error, RemovedTemplate) == 9);
}

// 입자 물체는 메시가 없어 바꿀 수 없다. 정적 메시의 갱신을 스킨 인스턴스에 보내도 뺀다.
TEST(RenderMeshUpdate_KindMustMatchTheMesh) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    RenderInstanceAdd particles;
    particles.id = InstanceId(0);
    particles.desc.kind = RenderInstanceKind::Particles;
    particles.desc.localBounds.extent = Vec3d(1.0, 1.0, 1.0);
    const RenderInstanceAdd adds[] = {particles, SkinnedAdd(1, TwoBoneMesh)};
    SceneChangeList changes;
    changes.adds = adds;
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.scene.LiveCount() == 2);
    const RenderInstanceMeshUpdate updates[] = {ToSmall(0), ToSmall(1)};
    SceneChangeList swap;
    swap.meshUpdates = updates;
    REQUIRE(bench.Apply(swap));
    CHECK(bench.scene.LiveCount() == 0 && bench.scene.ContractViolations() == 2);
    CHECK(bench.meshes.UserCount(TwoBoneMesh) == 0 &&
          bench.scene.SkinSlot(1) == render::NoSkinSlot);
}

// 이번 적용이 지우고 다시 추가하거나 이미 바꾼 행을 빼도, 제거 행에는 한 번만 있고 변경 행에는
// 없다. 다른 변경 행은 남는다.
TEST(RenderMeshUpdate_RowTouchedInTheSameChangesCanBeRemoved) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd first[] = {renderer_test::InstanceAddOf(0, Mat4d::Identity()),
                                       renderer_test::InstanceAddOf(1, Mat4d::Identity()),
                                       renderer_test::InstanceAddOf(2, Mat4d::Identity())};
    SceneChangeList added;
    added.adds = first;
    REQUIRE(bench.Apply(added));

    const RenderInstanceId removed = InstanceId(0);
    RenderInstanceAdd again = first[0];
    again.id = InstanceId(0, 2);
    RenderInstanceMeshUpdate brokenAgain = ToSmall();
    brokenAgain.id = again.id;
    brokenAgain.mesh = MissingMesh;
    RenderInstanceMeshUpdate brokenOne = ToSmall(1);
    brokenOne.mesh = MissingMesh;
    const RenderInstanceMeshUpdate updates[] = {brokenAgain, ToWide(1), ToWide(2), brokenOne};
    SceneChangeList changes;
    changes.removes = One(removed);
    changes.adds = One(again);
    changes.meshUpdates = updates;
    REQUIRE(bench.Apply(changes));
    CHECK(!bench.scene.IsRowAlive(0) && !bench.scene.IsRowAlive(1) && bench.scene.IsRowAlive(2));
    CHECK(bench.scene.RemovedRows().Size() == 2 && Contains(bench.scene.RemovedRows(), 0) &&
          Contains(bench.scene.RemovedRows(), 1));
    CHECK(bench.scene.DirtyRows().Size() == 1 && Contains(bench.scene.DirtyRows(), 2));
    CHECK(bench.scene.LiveCount() == 1 && bench.meshes.UserCount(SmallMesh) == 0);
    CHECK(bench.gpu.GpuRowOf(0) == NoGpuSceneRow && bench.gpu.GpuRowOf(1) == NoGpuSceneRow);

    // 뺀 자리는 다시 쓸 수 있다.
    RenderInstanceAdd later = first[1];
    later.id = InstanceId(1, 2);
    REQUIRE(bench.Add(later));
    CHECK(bench.scene.IsAlive(later.id) && Contains(bench.scene.DirtyRows(), 1));
}

// 라이트맵이 있는 메시끼리 바꾸면 라이트맵 행도 새 값으로 다시 올린다. 라이트맵이 없어져도 두 행을
// 그대로 두므로, 다시 생겨도 자리가 바뀌지 않는다. 처음 생길 때만 새로 잡는다.
TEST(RenderMeshUpdate_LightmapRowsFollowTheMesh) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(renderer_test::InstanceAddOf(0, Mat4d::Identity())));
    CHECK(bench.gpu.LightmapRowOf(0) == NoGpuSceneRow);

    RenderInstanceMeshUpdate lit = ToWide();
    lit.staticLighting = Lighting(0, 0.25f);
    REQUIRE(bench.Swap(lit));
    const uint32 row = bench.gpu.GpuRowOf(0);
    REQUIRE(row != NoGpuSceneRow);
    CHECK(bench.gpu.LightmapRowOf(0) == row + 1 && bench.gpu.QuarantinedCount() == 1);
    CHECK(bench.scene.HasLightmapInstances() && bench.atlases.UserCount(Atlas(0)) == 1);

    RenderInstanceMeshUpdate other = ToSmall();
    other.staticLighting = Lighting(1, 0.5f);
    REQUIRE(bench.Swap(other));
    CHECK(bench.gpu.GpuRowOf(0) == row);
    REQUIRE(bench.Uploaded(row + 1) != nullptr);
    CHECK(bench.Uploaded(row + 1)[render::GpuSceneLightmapCoordinateFloat4].x == 0.5f);
    CHECK(bench.Uploaded(row + 1)[render::GpuSceneLightmapMeshFloat4].y == 1.0f);
    CHECK(bench.atlases.UserCount(Atlas(0)) == 0 && bench.atlases.UserCount(Atlas(1)) == 1);
    CHECK(bench.atlases.Remove(Atlas(0)).IsOk());

    // 라이트맵이 없는 메시다. 인스턴스 행의 표시만 꺼진다.
    REQUIRE(bench.Swap(ToWide()));
    CHECK(bench.gpu.GpuRowOf(0) == row && !bench.scene.HasLightmapInstances());
    REQUIRE(bench.Uploaded(row) != nullptr);
    const uint32 flags =
        static_cast<uint32>(bench.Uploaded(row)[render::GpuSceneCurrentPositionFloat4].w);
    CHECK((flags & (render::GpuSceneInstanceFlagLightmap |
                    render::GpuSceneInstanceFlagUnbuiltLightmap)) == 0);
    CHECK(bench.atlases.UserCount(Atlas(1)) == 0);

    // 굽기 전 해상도만 있는 메시도 그 자리를 쓴다.
    RenderInstanceMeshUpdate unbuilt = ToSmall();
    unbuilt.unbuiltLightmap = {32, LitTexCoord};
    REQUIRE(bench.Swap(unbuilt));
    CHECK(bench.gpu.GpuRowOf(0) == row);
    REQUIRE(bench.Uploaded(row + 1) != nullptr);
    CHECK(bench.Uploaded(row + 1)[render::GpuSceneLightmapCoordinateFloat4].x == 32.0f);
    // 처음 자리를 옮길 때 놓은 행은 이미 돌아왔고, 그 뒤로 놓은 행은 없다.
    CHECK(bench.gpu.QuarantinedCount() == 0);

    // 지우면 두 행을 모두 놓는다.
    const RenderInstanceId id = InstanceId(0);
    REQUIRE(bench.Swap(ToSmall()));
    SceneChangeList changes;
    changes.removes = One(id);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.gpu.QuarantinedCount() == 2);
}

// 올리지 못한 프레임에 바뀐 라이트맵 값도 다음 갱신이 모두 다시 올린다.
TEST(RenderMeshUpdate_MissedLightmapUploadIsRecovered) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    RenderInstanceAdd add = renderer_test::InstanceAddOf(0, Mat4d::Identity());
    add.desc.staticLighting = Lighting(0, 0.25f);
    REQUIRE(bench.Add(add));
    RenderInstanceMeshUpdate lit = ToWide();
    lit.staticLighting = Lighting(1, 0.5f);
    SceneChangeList changes;
    changes.meshUpdates = One(lit);
    REQUIRE(bench.ApplyScene(changes));
    REQUIRE(bench.gpu.Update(bench.scene, bench.meshes, bench.frame));
    REQUIRE(bench.gpu.NeedsResync());
    REQUIRE(bench.Apply(SceneChangeList{}));
    const uint32 lightmapRow = bench.gpu.LightmapRowOf(0);
    REQUIRE(lightmapRow != NoGpuSceneRow && bench.Uploaded(lightmapRow) != nullptr);
    CHECK(bench.Uploaded(lightmapRow)[render::GpuSceneLightmapCoordinateFloat4].x == 0.5f);
}

// 메시를 바꾼 프레임의 첫 pose에 이전 pose를 주면 본과 morph의 움직임이 이어진다. 비우면 그
// 프레임만 움직이지 않은 것이다.
TEST(RenderMeshUpdate_SkinPoseCarriesThePreviousPose) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(SkinnedAdd(0, TwoBoneMesh)));
    const RenderSkinBone two[] = {BoneAt(1.0f), BoneAt(2.0f)};
    REQUIRE(bench.Pose({InstanceId(0), two, false, {}}));
    const uint32 slot = bench.scene.SkinSlot(0);

    const RenderSkinBone before[] = {BoneAt(1.0f), BoneAt(2.0f), BoneAt(2.5f)};
    const RenderSkinBone now[] = {BoneAt(3.0f), BoneAt(4.0f), BoneAt(4.5f)};
    const float weightsBefore[] = {0.25f, 0.0f};
    const float weightsNow[] = {0.5f, 0.0f};
    const RenderInstanceMeshUpdate toMorph = ToSkinned(MorphMesh);
    const RenderSkinPose pose{InstanceId(0), now, false, weightsNow, before, weightsBefore};
    SceneChangeList changes;
    changes.meshUpdates = One(toMorph);
    changes.skinPoses = One(pose);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ContractViolations() == 0 && bench.scene.SkinSlot(0) == slot);
    REQUIRE(bench.scene.SkinBones(0).Size() == 3);
    CHECK(bench.scene.SkinBones(0)[2].columns[0][3] == 4.5f);
    REQUIRE(bench.scene.PreviousSkinBones(0, bench.frame).Size() == 3);
    CHECK(bench.scene.PreviousSkinBones(0, bench.frame)[2].columns[0][3] == 2.5f);
    REQUIRE(bench.scene.PreviousSkinMorphWeights(0, bench.frame).Size() == 2);
    CHECK(bench.scene.PreviousSkinMorphWeights(0, bench.frame)[0] == 0.25f);
    CHECK(bench.scene.IsSkinMoving(0));

    // 다음 프레임의 pose는 평소처럼 직전 현재를 이전으로 쓴다.
    REQUIRE(bench.Pose({InstanceId(0), before, false, weightsBefore}));
    CHECK(bench.scene.PreviousSkinBones(0, bench.frame)[0].columns[0][3] == 3.0f);

    // 이전 pose를 주지 않은 교체다.
    const RenderInstanceMeshUpdate toTwo = ToSkinned(TwoBoneMesh);
    const RenderSkinPose plain{InstanceId(0), two, false, {}};
    changes.meshUpdates = One(toTwo);
    changes.skinPoses = One(plain);
    REQUIRE(bench.Apply(changes));
    CHECK(!bench.scene.IsSkinMoving(0) && bench.scene.SkinBones(0).Size() == 2);
    CHECK(bench.scene.PreviousSkinBones(0, bench.frame)[1].columns[0][3] == 2.0f);

    // pose 없이 바꾸면 기준 자세다. 옛 메시의 본이 남지 않는다.
    REQUIRE(bench.Swap(toMorph));
    CHECK(bench.scene.SkinBones(0).IsEmpty() && bench.scene.SkinMorphWeights(0).IsEmpty());
    CHECK(bench.scene.PreviousSkinBones(0, bench.frame).IsEmpty() && !bench.scene.IsSkinMoving(0));
    CHECK(bench.scene.ContractViolations() == 0);
}

// 이전 pose는 메시를 바꾼 프레임의 첫 pose에만 준다. 수가 다르거나 유한하지 않으면 그 pose를
// 버린다.
TEST(RenderMeshUpdate_InvalidPreviousPosesAreIgnored) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(SkinnedAdd(0, TwoBoneMesh)));
    const RenderSkinBone two[] = {BoneAt(1.0f), BoneAt(2.0f)};
    const RenderSkinBone three[] = {BoneAt(3.0f), BoneAt(4.0f), BoneAt(5.0f)};
    RenderSkinBone notFinite[] = {BoneAt(1.0f), BoneAt(2.0f), BoneAt(3.0f)};
    notFinite[1].columns[2][3] = platform::PlatformMath::Infinity<float>();
    const float weights[] = {0.5f, 0.5f};
    const float oneWeight[] = {0.5f};
    // 메시를 바꾸지 않은 프레임이다.
    REQUIRE(bench.Pose({InstanceId(0), two, false, {}, two}));
    CHECK(bench.scene.ContractViolations() == 1 && bench.scene.SkinBones(0).IsEmpty());

    const RenderSkinPose broken[] = {
        {InstanceId(0), three, true, weights, three, weights},
        {InstanceId(0), three, false, weights, two, weights},
        {InstanceId(0), three, false, weights, notFinite, weights},
        {InstanceId(0), three, false, weights, three, oneWeight},
        {InstanceId(0), three, false, weights, {}, weights},
    };
    const RenderInstanceMeshUpdate toMorph = ToSkinned(MorphMesh);
    uint64 violations = 1;
    for (const RenderSkinPose& pose : broken) {
        SceneChangeList changes;
        changes.meshUpdates = One(toMorph);
        changes.skinPoses = One(pose);
        REQUIRE(bench.Apply(changes));
        CHECK(bench.scene.ContractViolations() == ++violations);
        CHECK(bench.scene.SkinBones(0).IsEmpty());
    }

    // 맞는 pose는 받는다. 그 프레임의 둘째 pose는 이전 pose를 줄 수 없다.
    const RenderSkinPose twice[] = {{InstanceId(0), three, false, weights, three, weights},
                                    {InstanceId(0), three, false, weights, three, weights}};
    SceneChangeList changes;
    changes.meshUpdates = One(toMorph);
    changes.skinPoses = twice;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ContractViolations() == ++violations && bench.scene.SkinBones(0).Size() == 3);

    // 바꾼 다음 프레임도 늦었다.
    REQUIRE(bench.Pose({InstanceId(0), three, false, weights, three, weights}));
    CHECK(bench.scene.ContractViolations() == ++violations);
}

// 묶음의 상자는 새 메시로 다시 구한다. 자리와 이전 행렬은 그대로다. 스플라인 메시의 상자는 곡선이
// 정하므로 바뀌지 않는다.
TEST(RenderMeshUpdate_GroupAndSplineBounds) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    constexpr uint32 Slots = 3;
    const RenderInstanceAdd adds[] = {
        renderer_test::GroupAddOf(0, Mat4d::Identity()),
        renderer_test::SplineAddOf(1, Mat4d::Identity(), renderer_test::BentSpline(400.0f))};
    const render::RenderInstanceGroupUpdate slots =
        renderer_test::AllSlots(InstanceId(0), renderer_test::GroupValues(Slots),
                                renderer_test::MakeLinePayload(bench.allocator, Slots, 100.0));
    SceneChangeList added;
    added.adds = adds;
    added.instanceGroupUpdates = One(slots);
    REQUIRE(bench.Apply(added));
    const uint32 firstRow = bench.gpu.GroupRowsOf(0).first;
    REQUIRE(bench.scene.InstanceGroup(0) != nullptr);
    CHECK(math::Abs(bench.scene.WorldBounds(0).boxExtent.x - (100.0 + SmallExtent)) < 1.0e-3);
    const double splineExtent = bench.scene.WorldBounds(1).boxExtent.x;

    const RenderInstanceMeshUpdate updates[] = {ToWide(0), ToWide(1)};
    SceneChangeList changes;
    changes.meshUpdates = updates;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ContractViolations() == 0);
    CHECK(math::Abs(bench.scene.WorldBounds(0).boxExtent.x - (100.0 + WideExtent)) < 1.0e-3);
    CHECK(bench.scene.InstanceGroup(0)->LiveCount() == Slots);
    CHECK(!bench.scene.InstanceGroup(0)->HasMoving());
    CHECK(bench.gpu.GroupRowsOf(0).first == firstRow && bench.Uploaded(firstRow) != nullptr);
    CHECK(bench.scene.Mesh(1) == WideMesh);
    CHECK(bench.scene.WorldBounds(1).boxExtent.x == splineExtent);
}

// 그리지 못하는 섹션의 로그는 메시를 바꿀 때마다 되풀이하지 않는다. 처음 보는 머티리얼만 남긴다.
TEST(RenderMeshUpdate_SectionLogsAreNotRepeated) {
    MeshUpdateBench bench;
    REQUIRE(bench.ready);
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    constexpr RenderMaterialId NullWide[WideSections] = {};
    RenderInstanceAdd add = renderer_test::InstanceAddOf(0, Mat4d::Identity());
    add.desc.sectionMaterials = renderer_test::NullSectionMaterials;
    REQUIRE(bench.Add(add));
    const uint32 lines = logs.CountAll(LogLevel::Error) + logs.CountAll(LogLevel::Warning) +
                         logs.CountAll(LogLevel::Info);
    CHECK(lines == 1);
    RenderInstanceMeshUpdate wide = ToWide();
    wide.sectionMaterials = NullWide;
    REQUIRE(bench.Swap(wide));
    RenderInstanceMeshUpdate small = ToSmall();
    small.sectionMaterials = renderer_test::NullSectionMaterials;
    REQUIRE(bench.Swap(small));
    CHECK(logs.CountAll(LogLevel::Error) + logs.CountAll(LogLevel::Warning) +
              logs.CountAll(LogLevel::Info) ==
          lines);
}

// 어느 할당이 실패해도 장면은 바뀌지 않고, 메모리가 돌아오면 같은 갱신이 된다.
TEST(RenderMeshUpdate_AllocationFailureKeepsTheScene) {
    const RenderSkinBone three[] = {BoneAt(3.0f), BoneAt(4.0f), BoneAt(5.0f)};
    const float weights[] = {0.5f, 0.5f};
    bool done = false;
    uint64 attempt = 1;
    for (; !done; ++attempt) {
        REQUIRE(attempt < 64);
        MeshUpdateBench bench;
        REQUIRE(bench.ready);
        const RenderInstanceAdd adds[] = {renderer_test::InstanceAddOf(0, Mat4d::Identity()),
                                          SkinnedAdd(1, TwoBoneMesh)};
        SceneChangeList added;
        added.adds = adds;
        REQUIRE(bench.ApplyScene(added));
        RenderInstanceMeshUpdate toMorph = ToSkinned(MorphMesh);
        toMorph.id = InstanceId(1);
        const RenderInstanceMeshUpdate updates[] = {ToWide(), toMorph};
        const RenderSkinPose pose{InstanceId(1), three, false, weights, three, weights};
        SceneChangeList changes;
        changes.meshUpdates = updates;
        changes.skinPoses = One(pose);
        bench.failing.FailOnAttempt(attempt);
        done = bench.ApplyScene(changes);
        bench.failing.DisableFailure();
        if (!done) {
            CHECK(bench.scene.Mesh(0) == SmallMesh && bench.scene.Mesh(1) == TwoBoneMesh);
            CHECK(bench.scene.SectionStates(0).Size() == 1 && bench.scene.SkinBones(1).IsEmpty());
            CHECK(bench.meshes.UserCount(SmallMesh) == 1 && bench.meshes.UserCount(WideMesh) == 0);
            CHECK(bench.MaterialUsers(DrawMaterialId) == 2 &&
                  bench.MaterialUsers(SecondMaterial) == 0);
            REQUIRE(bench.ApplyScene(changes));
        }

        CHECK(bench.scene.Mesh(0) == WideMesh && bench.scene.Mesh(1) == MorphMesh);
        CHECK(bench.scene.SkinBones(1).Size() == 3 && bench.scene.ContractViolations() == 0);
    }

    CHECK(attempt > 3);
}

} // namespace render_mesh_update_tests_file
