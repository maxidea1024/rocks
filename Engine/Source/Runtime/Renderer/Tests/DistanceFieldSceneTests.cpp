#include "MeshDistanceFieldTestData.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"
#include "TerrainFieldTestDesc.h"

#include <Base/InitializerList.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderBase/RenderHandle.h>
#include <Renderer/DistanceFieldScene.h>
#include <Renderer/GpuScene.h>
#include <Renderer/MeshDistanceFieldStreaming.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererDistanceFields.h>
#include <Shared/DistanceFieldSceneLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 장면 거리장 객체 표와 켜고 끄기 시험이다(Docs/Design/Renderer 37.5b절 4): 넣는 조건, 번호 옮김,
// 다시 훑기, 바뀐 상자, 원하는 mip 수, 객체 칸 값, 렌더러의 소스 수명.
using namespace rocks;
using namespace rocks::render;

namespace distance_field_scene_tests_file {

using distance_field_test::Field;
using distance_field_test::FieldSource;
using renderer_test::BoxMesh;
using renderer_test::BoxMeshId;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::TranslationOf;

constexpr RenderSceneId Scene{11, 1, 0};
constexpr uint32 FrameSlots = 2;
// 반 크기 50 cm 구 메시 0(거리장 있음)과 메시 1(거리장 없음)이 있는 장면이다.
struct Bench {
    explicit Bench(uint32 capacity = 64) noexcept
        : field(allocator), source(allocator, field), mesh(50.0), meshes(allocator),
          materials(allocator), scene(allocator, Scene),
          gpu(allocator, GpuSceneDesc{capacity, FrameSlots}), streaming(allocator),
          objects(allocator) {
        streaming.SetAtlasDepthLimit(32);
        ready = materials.ready && field.BuildSphere(50.0, 0.8, 4, 3) &&
                meshes.Add(BoxMeshId(), mesh.desc).IsOk() &&
                meshes.Add(BoxMeshId(1), mesh.desc).IsOk() &&
                streaming.Track(0, field.Desc(&source)).IsOk();
    }

    ~Bench() {
        source.CompleteAll();
        objects.Clear(streaming);
        scene.Clear(meshes, materials);
    }

    // 장면만 적용한다.
    bool ApplyScene(const SceneChangeList& changes) noexcept {
        ++frame;
        if (!scene.ApplyInstanceChanges(changes, meshes, materials, frame) ||
            !gpu.Update(scene, meshes, frame)) {
            return false;
        }

        gpu.MarkUploaded();
        return true;
    }

    bool Apply(const SceneChangeList& changes) noexcept {
        if (!ApplyScene(changes)) {
            return false;
        }

        DistanceFieldSceneInput input;
        input.views = views;
        input.surfaceExpand = surfaceExpand;
        return objects.Update(scene, gpu, streaming, input).IsOk();
    }

    bool Add(Span<const RenderInstanceAdd> adds) noexcept {
        SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes);
    }

    bool Remove(uint32 index) noexcept {
        const RenderInstanceId id = InstanceId(index);
        SceneChangeList changes;
        changes.removes = Span<const RenderInstanceId>(&id, 1);
        return Apply(changes);
    }

    bool Move(uint32 index, const Mat4d& localToWorld) noexcept {
        RenderInstanceTransform transform;
        transform.id = InstanceId(index);
        transform.localToWorld = localToWorld;
        transform.actorWorldPosition = localToWorld.GetTranslation();
        SceneChangeList changes;
        changes.transforms = Span<const RenderInstanceTransform>(&transform, 1);
        return Apply(changes);
    }

    // 객체 하나의 칸이다.
    Span<const shader::ShaderFloat4> RowOf(uint32 object) const noexcept {
        return objects.Rows().Slice(usize{object} * DistanceFieldObjectFloat4Count,
                                    DistanceFieldObjectFloat4Count);
    }

    SystemAllocator allocator;
    Field field;
    FieldSource source;
    BoxMesh mesh;
    RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    RenderScene scene;
    GpuScene gpu;
    MeshDistanceFieldStreaming streaming;
    DistanceFieldScene objects;
    Span<const DistanceFieldViewRange> views;
    float surfaceExpand = 0.25f;
    uint64 frame = 0;
    bool ready = false;
};

// 넣는 조건 표다(37.5b절 1·3.2).
TEST(DistanceFieldScene_IncludesContributingRows) {
    struct Case {
        uint32 flags;
        bool included;
    };
    const Case cases[] = {
        {PlainInstanceFlags, true},
        {RenderInstanceVisible, true},
        {RenderInstanceVisible | RenderInstanceNoDynamicIndirect, false},
        {PlainInstanceFlags | RenderInstanceNoDynamicIndirect, true},
        {PlainInstanceFlags | RenderInstanceNoDistanceField, false},
        {RenderInstanceCastShadow, true},
        {0, false},
        {RenderInstanceIndirectWhileHidden, true},
        {RenderInstanceIndirectWhileHidden | RenderInstanceNoDynamicIndirect, false},
        {RenderInstanceVisible | RenderInstanceNoDynamicIndirect |
             RenderInstanceIndirectWhileHidden,
         false}};
    Bench bench;
    REQUIRE(bench.ready);
    Array<RenderInstanceAdd> adds(bench.allocator);
    uint32 row = 0;
    for (const Case& entry : cases) {
        REQUIRE(adds.TryPushBack(InstanceAddOf(row, TranslationOf(row * 200.0), entry.flags)));
        ++row;
    }

    const uint32 first = row;
    // 축 하나가 너무 납작함, 경계 반지름이 너무 큼, 그 바로 안쪽, 거리장이 없는 메시다.
    const double radius = bench.mesh.desc.bounds.sphereRadius;
    REQUIRE(adds.TryPushBack(
        InstanceAddOf(row++, Mat4d::Scale(Vec3d(1.0, 1.0, 0.5 * DistanceFieldMinObjectScale)))));
    REQUIRE(adds.TryPushBack(InstanceAddOf(
        row++, Mat4d::Scale(Vec3d::Splat(1.001 * DistanceFieldMaxObjectRadius / radius)))));
    REQUIRE(adds.TryPushBack(InstanceAddOf(
        row++, Mat4d::Scale(Vec3d::Splat(0.999 * DistanceFieldMaxObjectRadius / radius)))));
    REQUIRE(adds.TryPushBack(
        InstanceAddOf(row++, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(1))));
    REQUIRE(bench.Add(adds.View()));

    for (uint32 index = 0; index < first; ++index) {
        CHECK((bench.objects.ObjectOf(index) != NoDistanceFieldObject) == cases[index].included);
    }

    CHECK(bench.objects.ObjectOf(first) == NoDistanceFieldObject);
    CHECK(bench.objects.ObjectOf(first + 1) == NoDistanceFieldObject);
    CHECK(bench.objects.ObjectOf(first + 2) != NoDistanceFieldObject);
    CHECK(bench.objects.ObjectOf(first + 3) == NoDistanceFieldObject);

    // 플래그가 바뀌면 다시 본다.
    const RenderInstanceFlagsUpdate updates[] = {{InstanceId(0), 0},
                                                 {InstanceId(6), PlainInstanceFlags}};
    SceneChangeList changes;
    changes.flagUpdates = updates;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.objects.ObjectOf(0) == NoDistanceFieldObject);
    REQUIRE(bench.objects.ObjectOf(6) != NoDistanceFieldObject);
    CHECK(bench.RowOf(bench.objects.ObjectOf(6))[DistanceFieldObjectCenterHigh].w ==
          static_cast<float>(DistanceFieldObjectCastShadow | DistanceFieldObjectVisible));
}

// 불투명 section이 없거나 하늘 머티리얼이 있으면 뺀다.
TEST(DistanceFieldScene_MaterialsDecideTheRows) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions translucentOptions;
    translucentOptions.blendMode = BlendMode::Translucent;
    renderer_test::TestMaterialOptions maskedOptions;
    maskedOptions.blendMode = BlendMode::Masked;
    maskedOptions.usesOpacityMask = true;
    renderer_test::TestMaterialOptions skyOptions;
    skyOptions.isSky = true;
    renderer_test::TestMaterial translucent(bench.allocator, translucentOptions);
    renderer_test::TestMaterial masked(bench.allocator, maskedOptions);
    renderer_test::TestMaterial sky(bench.allocator, skyOptions);
    REQUIRE(translucent.ready && masked.ready && sky.ready);
    const RenderMaterialId ids[] = {RenderMaterialId{SlotHandle{1, 1}},
                                    RenderMaterialId{SlotHandle{2, 1}},
                                    RenderMaterialId{SlotHandle{3, 1}}};
    REQUIRE(bench.materials.table.Add(ids[0], translucent.Desc()));
    REQUIRE(bench.materials.table.Add(ids[1], masked.Desc()));
    REQUIRE(bench.materials.table.Add(ids[2], sky.Desc()));
    RenderInstanceAdd adds[3];
    for (uint32 index = 0; index < 3; ++index) {
        adds[index] = InstanceAddOf(index, TranslationOf(index * 200.0));
        adds[index].desc.sectionMaterials = Span<const RenderMaterialId>(&ids[index], 1);
    }

    REQUIRE(bench.Add(adds));
    CHECK(bench.objects.ObjectOf(0) == NoDistanceFieldObject);
    CHECK(bench.objects.ObjectOf(1) != NoDistanceFieldObject);
    CHECK(bench.objects.ObjectOf(2) == NoDistanceFieldObject);

    // 머티리얼을 바꾸면 다시 본다.
    RenderMaterialAssignment assignment;
    assignment.instance = InstanceId(0);
    assignment.material = ids[1];
    SceneChangeList changes;
    changes.materialAssignments = Span<const RenderMaterialAssignment>(&assignment, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.objects.ObjectOf(0) != NoDistanceFieldObject);
}

// GPU Scene 행의 표는 객체 번호를 따라가고, 바뀐 행만 다시 올린다.
TEST(DistanceFieldScene_GpuRowTableFollowsTheObjects) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0)),
                                      InstanceAddOf(1, TranslationOf(300.0)),
                                      InstanceAddOf(2, TranslationOf(600.0))};
    REQUIRE(bench.Add(adds));
    const auto matches = [&]() noexcept {
        const Span<const uint32> table = bench.objects.GpuRowObjects();
        uint32 listed = 0;
        for (uint32 gpuRow = 0; gpuRow < table.Size(); ++gpuRow) {
            if (table[gpuRow] != NoDistanceFieldObject) {
                ++listed;
                const uint32 sceneRow = table[gpuRow] < bench.objects.ObjectCount()
                                            ? bench.objects.SceneRowOf(table[gpuRow])
                                            : NoGpuSceneRow;
                if (bench.gpu.GpuRowOf(sceneRow) != gpuRow) {
                    return false;
                }
            }
        }

        return listed == bench.objects.ObjectCount();
    };
    CHECK(matches() && bench.objects.GpuRowObjectsStale());
    bench.objects.MarkUploaded();
    CHECK(!bench.objects.GpuRowObjectsStale() && bench.objects.DirtyGpuRowObjects().IsEmpty());

    // 빼면 뺀 행이 비고, 옮겨 온 마지막 객체의 행이 새 번호를 가리킨다.
    REQUIRE(bench.Remove(0));
    CHECK(matches());
    uint32 dirty = 0;
    for (const ElementRange& range : bench.objects.DirtyGpuRowObjects()) {
        dirty += range.count;
    }

    CHECK(dirty == 2);
    bench.objects.MarkUploaded();
    REQUIRE(bench.Remove(1));
    CHECK(matches());

    // 처음부터 다시 훑으면 전체를 올린다.
    bench.objects.Clear(bench.streaming);
    CHECK(bench.objects.GpuRowObjects().IsEmpty() && bench.objects.GpuRowObjectsStale());
}

// 빼면 마지막 객체가 그 자리로 오고, 그 자리만 다시 올린다.
TEST(DistanceFieldScene_RemovalMovesTheLastObject) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0)),
                                      InstanceAddOf(1, TranslationOf(300.0)),
                                      InstanceAddOf(2, TranslationOf(600.0))};
    REQUIRE(bench.Add(adds));
    CHECK(bench.objects.ObjectCount() == 3 && bench.objects.EverythingChanged());
    REQUIRE(bench.objects.DirtyRows().Size() == 1);
    CHECK(bench.objects.DirtyRows()[0] == (ElementRange{0, 3}));
    bench.objects.MarkUploaded();
    CHECK(bench.objects.DirtyRows().IsEmpty());

    shader::ShaderFloat4 last[DistanceFieldObjectFloat4Count];
    platform::MemoryCopy(last, bench.RowOf(2).Data(), sizeof(last));
    REQUIRE(bench.Remove(0));
    CHECK(bench.objects.ObjectCount() == 2 && !bench.objects.EverythingChanged());
    CHECK(bench.objects.ObjectOf(0) == NoDistanceFieldObject && bench.objects.ObjectOf(1) == 1 &&
          bench.objects.ObjectOf(2) == 0 && bench.objects.SceneRowOf(0) == 2);
    CHECK(platform::MemoryEquals(last, bench.RowOf(0).Data(), sizeof(last)));
    REQUIRE(bench.objects.DirtyRows().Size() == 1);
    CHECK(bench.objects.DirtyRows()[0] == (ElementRange{0, 1}));
    bench.objects.MarkUploaded();

    // 마지막을 빼면 올릴 것이 없다.
    REQUIRE(bench.Remove(1));
    CHECK(bench.objects.ObjectCount() == 1 && bench.objects.DirtyRows().IsEmpty());
    CHECK(bench.streaming.Stats().activeAssets == 1);
    REQUIRE(bench.Remove(2));
    CHECK(bench.objects.ObjectCount() == 0 && bench.streaming.Stats().activeAssets == 0);
}

// 적용을 건너뛰었거나 표면 넓힘·그리기 거리 배율이 바뀌면 장면 전체를 다시 훑는다.
TEST(DistanceFieldScene_ResyncsAfterMissedApplies) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd first[] = {InstanceAddOf(0, TranslationOf(0.0)),
                                       InstanceAddOf(1, TranslationOf(300.0))};
    REQUIRE(bench.Add(first));
    bench.objects.MarkUploaded();
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(!bench.objects.EverythingChanged() && bench.objects.DirtyRows().IsEmpty());

    // 끈 동안 하나를 빼고 하나를 넣는다.
    const RenderInstanceId removed = InstanceId(0);
    const RenderInstanceAdd added = InstanceAddOf(2, TranslationOf(900.0));
    SceneChangeList missed;
    missed.removes = Span<const RenderInstanceId>(&removed, 1);
    missed.adds = Span<const RenderInstanceAdd>(&added, 1);
    REQUIRE(bench.ApplyScene(missed));
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.objects.EverythingChanged() && bench.objects.ObjectCount() == 2);
    CHECK(bench.objects.ModifiedStaticBounds().IsEmpty());
    CHECK(bench.objects.ObjectOf(0) == NoDistanceFieldObject &&
          bench.objects.ObjectOf(2) != NoDistanceFieldObject);
    CHECK(bench.streaming.Stats().activeAssets == 1);
    bench.objects.MarkUploaded();

    const float before = bench.RowOf(0)[DistanceFieldObjectVolumeExtent].w;
    bench.surfaceExpand = 0.5f;
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.objects.EverythingChanged());
    CHECK(math::Abs(bench.RowOf(0)[DistanceFieldObjectVolumeExtent].w - 2.0f * before) < 1.0e-6f);

    bench.scene.SetViewDistanceScale(0.5);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.objects.EverythingChanged());
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(!bench.objects.EverythingChanged());
}

bool SameBox(const Box<double>& box, const Vec3d& center, const Vec3d& extent) noexcept {
    return (box.Center() - center).Length() < 1.0e-6 &&
           (box.HalfExtents() - extent).Length() < 1.0e-6;
}

// 바뀐 상자: 추가·제거는 그 상자, 가까운 이동은 합친 상자, 먼 이동은 둘, 아주 작은 이동은 없다.
TEST(DistanceFieldScene_ReportsModifiedBounds) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Apply(SceneChangeList{}));
    const Vec3d half = Vec3d::Splat(50.0);
    const RenderInstanceAdd adds[] = {
        InstanceAddOf(0, TranslationOf(0.0)),
        InstanceAddOf(1, TranslationOf(1000.0), PlainInstanceFlags | RenderInstanceMovable)};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.objects.ModifiedStaticBounds().Size() == 1 &&
            bench.objects.ModifiedMovingBounds().Size() == 1);
    CHECK(SameBox(bench.objects.ModifiedStaticBounds()[0], Vec3d(), half));
    CHECK(SameBox(bench.objects.ModifiedMovingBounds()[0], Vec3d(1000.0, 0.0, 0.0), half));

    REQUIRE(bench.Move(1, TranslationOf(1040.0)));
    CHECK(bench.objects.ModifiedStaticBounds().IsEmpty());
    REQUIRE(bench.objects.ModifiedMovingBounds().Size() == 1);
    CHECK(SameBox(bench.objects.ModifiedMovingBounds()[0], Vec3d(1020.0, 0.0, 0.0),
                  Vec3d(70.0, 50.0, 50.0)));

    REQUIRE(bench.Move(1, TranslationOf(5000.0)));
    REQUIRE(bench.objects.ModifiedMovingBounds().Size() == 2);
    CHECK(SameBox(bench.objects.ModifiedMovingBounds()[0], Vec3d(1040.0, 0.0, 0.0), half));
    CHECK(SameBox(bench.objects.ModifiedMovingBounds()[1], Vec3d(5000.0, 0.0, 0.0), half));

    // 작은 이동은 모이면 알린다(마지막으로 알린 자리와 견준다).
    REQUIRE(bench.Move(1, TranslationOf(5000.006)));
    CHECK(bench.objects.ModifiedMovingBounds().IsEmpty());
    REQUIRE(bench.Move(1, TranslationOf(5000.012)));
    CHECK(bench.objects.ModifiedMovingBounds().Size() == 1);

    REQUIRE(bench.Remove(0));
    REQUIRE(bench.objects.ModifiedStaticBounds().Size() == 1);
    CHECK(SameBox(bench.objects.ModifiedStaticBounds()[0], Vec3d(), half));

    // 발광 광원이 되면 같은 자리라도 다시 합친다.
    const RenderInstanceFlagsUpdate emissive{InstanceId(1), PlainInstanceFlags |
                                                                RenderInstanceMovable |
                                                                RenderInstanceEmissiveLightSource};
    SceneChangeList lit;
    lit.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&emissive, 1);
    REQUIRE(bench.Apply(lit));
    CHECK(bench.objects.ModifiedMovingBounds().Size() == 1);
    const uint32 lights = static_cast<uint32>(bench.RowOf(0)[DistanceFieldObjectCenterHigh].w);
    CHECK((lights & DistanceFieldObjectEmissiveLight) != 0);

    // 움직임 여부가 바뀌면 두 목록 모두에 나온다.
    const RenderInstanceFlagsUpdate update{InstanceId(1), PlainInstanceFlags};
    SceneChangeList changes;
    changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.objects.ModifiedStaticBounds().Size() == 1 &&
          bench.objects.ModifiedMovingBounds().Size() == 1);
}

// 원하는 mip 수는 상자가 view 둘레 상자에 닿는지로 정하고 view들의 최댓값이다.
TEST(DistanceFieldScene_RefinedBoundsFollowTheStreamedMips) {
    Bench bench;
    REQUIRE(bench.ready);
    const DistanceFieldViewRange view{};
    bench.views = Span<const DistanceFieldViewRange>(&view, 1);
    const uint32 movingFlags = PlainInstanceFlags | RenderInstanceMovable;
    // 넷째는 숨어 있어 전역 거리장에 들어가지 않는다.
    const RenderInstanceAdd adds[] = {
        InstanceAddOf(0, TranslationOf(0.0)), InstanceAddOf(1, TranslationOf(300.0), movingFlags),
        InstanceAddOf(2, TranslationOf(600.0)),
        InstanceAddOf(3, TranslationOf(900.0), RenderInstanceCastShadow)};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.streaming.Update());
    bench.streaming.MarkUploaded();
    // 첫 객체를 빼면 마지막 객체의 번호가 바뀐다. 에셋의 객체 목록도 따라간다.
    REQUIRE(bench.Remove(0));
    CHECK(bench.objects.RefinedStaticBounds().IsEmpty() &&
          bench.objects.RefinedMovingBounds().IsEmpty() && !bench.objects.RefinedEverything());

    REQUIRE(bench.streaming.Update());
    bench.source.CompleteAll();
    bench.streaming.MarkUploaded();
    REQUIRE(bench.streaming.Update());
    bench.streaming.MarkUploaded();
    REQUIRE(bench.streaming.ResidentChangeCount() == 1);
    REQUIRE(bench.Apply(SceneChangeList{}));
    const Vec3d half = Vec3d::Splat(50.0);
    REQUIRE(bench.objects.RefinedStaticBounds().Size() == 1 &&
            bench.objects.RefinedMovingBounds().Size() == 1);
    CHECK(SameBox(bench.objects.RefinedStaticBounds()[0], Vec3d(600.0, 0.0, 0.0), half));
    CHECK(SameBox(bench.objects.RefinedMovingBounds()[0], Vec3d(300.0, 0.0, 0.0), half));
    CHECK(bench.objects.ModifiedStaticBounds().IsEmpty() && !bench.objects.EverythingChanged());

    // 이미 본 기록은 다시 내지 않는다.
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.objects.RefinedStaticBounds().IsEmpty() &&
          bench.objects.RefinedMovingBounds().IsEmpty());

    // 보임이 바뀌면 그 자리가 바뀐 자리로 나온다.
    const RenderInstanceFlagsUpdate update{InstanceId(3), PlainInstanceFlags};
    SceneChangeList changes;
    changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.objects.ModifiedStaticBounds().Size() == 1);
    CHECK(SameBox(bench.objects.ModifiedStaticBounds()[0], Vec3d(900.0, 0.0, 0.0), half));
}

TEST(DistanceFieldScene_WantedMipsFollowTheViews) {
    DistanceFieldViewRange views[2];
    views[1].origin = Vec3d(100000.0, 0.0, 0.0);
    const auto boxAt = [](double x) noexcept {
        Box<double> box;
        box.min = Vec3d(x - 50.0, -50.0, -50.0);
        box.max = Vec3d(x + 50.0, 50.0, 50.0);
        return box;
    };
    const Span<const DistanceFieldViewRange> one(views, 1);
    CHECK(DistanceFieldWantedMips(boxAt(0.0), one) == 3);
    CHECK(DistanceFieldWantedMips(boxAt(5050.0), one) == 3);
    CHECK(DistanceFieldWantedMips(boxAt(5051.0), one) == 2);
    CHECK(DistanceFieldWantedMips(boxAt(-20050.0), one) == 2);
    CHECK(DistanceFieldWantedMips(boxAt(-20051.0), one) == 1);
    CHECK(DistanceFieldWantedMips(boxAt(100000.0), one) == 1);
    CHECK(DistanceFieldWantedMips(boxAt(100000.0), views) == 3);
    CHECK(DistanceFieldWantedMips(boxAt(85000.0), views) == 2);

    // 새 객체와 움직인 객체는 바로, 나머지는 나눠 훑는다.
    constexpr uint32 Count = 6000;
    Bench bench(8192);
    REQUIRE(bench.ready);
    Array<RenderInstanceAdd> adds(bench.allocator);
    for (uint32 index = 0; index < Count; ++index) {
        REQUIRE(adds.TryPushBack(InstanceAddOf(index, TranslationOf(0.0))));
    }

    bench.views = one;
    REQUIRE(bench.Add(adds.View()));
    const auto wanting = [&](uint32 mips) noexcept {
        uint32 count = 0;
        for (uint32 object = 0; object < bench.objects.ObjectCount(); ++object) {
            count += bench.objects.WantedMipsOf(object) == mips ? 1u : 0u;
        }

        return count;
    };
    CHECK(wanting(3) == Count);
    views[0].origin = Vec3d(0.0, 90000.0, 0.0);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(wanting(1) == 4096 && wanting(3) == Count - 4096);
    // view가 없는 적용은 그대로 둔다.
    bench.views = {};
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(wanting(1) == 4096);
    bench.views = one;
    REQUIRE(bench.Move(0, TranslationOf(10.0)));
    CHECK(bench.objects.WantedMipsOf(bench.objects.ObjectOf(0)) == 1 && wanting(1) == Count);
}

// GPU Scene 행을 늦게 받은 객체는 받은 적용에 다시 올린다.
TEST(DistanceFieldScene_FillsLateGpuRows) {
    Bench bench(1);
    REQUIRE(bench.ready);
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0)),
                                      InstanceAddOf(1, TranslationOf(300.0))};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.objects.ObjectCount() == 2);
    CHECK(bench.RowOf(0)[DistanceFieldObjectExtent].w == 0.0f &&
          bench.RowOf(1)[DistanceFieldObjectExtent].w == -1.0f);
    bench.objects.MarkUploaded();
    REQUIRE(bench.Remove(0));
    bool filled = false;
    for (uint32 step = 0; step < 8 && !filled; ++step) {
        bench.objects.MarkUploaded();
        REQUIRE(bench.Apply(SceneChangeList{}));
        filled = bench.RowOf(0)[DistanceFieldObjectExtent].w == 0.0f;
        CHECK(bench.objects.DirtyRows().IsEmpty() != filled);
        // 행을 받으면 전역 거리장이 그 자리를 다시 합친다.
        CHECK(bench.objects.ModifiedStaticBounds().Size() == (filled ? 1u : 0u));
    }

    CHECK(filled);
}

// 객체 칸의 변환과 거리가 큰 좌표·비균일 배율·거울상에서 맞는다.
TEST(DistanceFieldScene_ObjectRowsKeepPrecision) {
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7);
    struct Case {
        Mat4d matrix;
        double tolerance;
    };
    const Vec3d farPosition(12345678.25, -8765432.5, 54321.0);
    const Case cases[] = {
        {MakeRotation(turn) * Mat4d::Translation(Vec3d(10.0, 20.0, 30.0)), 1.0e-4},
        {Mat4d::Scale(Vec3d(3.0, 0.5, 1.5)) * MakeRotation(turn) * Mat4d::Translation(farPosition),
         1.0e-3},
        {Mat4d::Scale(Vec3d(-2.0, 1.0, 1.0)) * MakeRotation(turn) *
             Mat4d::Translation(-farPosition),
         1.0e-3}};
    for (const Case& entry : cases) {
        Bench bench;
        REQUIRE(bench.ready);
        RenderInstanceAdd add = InstanceAddOf(0, entry.matrix);
        add.desc.maxDrawDistance = 3000.0;
        add.desc.minDrawDistance = 20.0;
        add.desc.distanceFieldSelfShadowBias = 7.5f;
        REQUIRE(bench.Add(Span<const RenderInstanceAdd>(&add, 1)));
        REQUIRE(bench.objects.ObjectCount() == 1);
        const Span<const shader::ShaderFloat4> row = bench.RowOf(0);

        // 상자 공간 위치 → world → 상자 공간이 제자리다.
        bool same = true;
        for (const Vec3d& volume :
             {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, -1.0, 1.0), Vec3d(-0.3, 0.8, -0.9)}) {
            const Vec3d world = entry.matrix.TransformPoint(volume * 50.0);
            const Vec3d back = DistanceFieldVolumePosition(row, world);
            same = same && (back - volume).Length() < entry.tolerance;
        }

        CHECK(same);
        CHECK(row[DistanceFieldObjectVolumeExtent].x == 1.0f &&
              row[DistanceFieldObjectVolumeExtent].w > 0.0f);
        CHECK(row[DistanceFieldObjectDrawDistance].x == 400.0f &&
              row[DistanceFieldObjectDrawDistance].y == 9000000.0f &&
              row[DistanceFieldObjectDrawDistance].z == 0.0f &&
              row[DistanceFieldObjectDrawDistance].w == 7.5f);
        const shader::ShaderFloat4& scale = row[DistanceFieldObjectVolumeScale];
        CHECK(math::Abs(scale.w - math::Min(math::Min(scale.x, scale.y), scale.z)) < 1.0e-4f);

        // 축마다의 배율이 거리에 곱해진다: 구 밖의 점은 실제보다 멀다고 하지 않는다.
        const Vec3d center = entry.matrix.GetTranslation();
        const double value = DistanceToObjectSurface(row, bench.field.Views(), 3, center, 1.0e6);
        CHECK(value < 0.0);
        CHECK(DistanceToObjectSurface(row, bench.field.Views(), 0, center, 1.0e6) == 1.0e6);
    }

    // 균일 배율이면 구까지의 해석 거리와 같다. 상자 밖은 상자까지의 거리만큼 크게 나올 수 있다.
    Bench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd add = InstanceAddOf(
        0, Mat4d::Scale(Vec3d::Splat(4.0)) * MakeRotation(turn) * Mat4d::Translation(farPosition));
    REQUIRE(bench.Add(Span<const RenderInstanceAdd>(&add, 1)));
    const double voxel = bench.field.VoxelSize(0) * 200.0;
    for (const double distance : {130.0, 155.0, 160.0, 170.0}) {
        const Vec3d world = farPosition + Vec3d(distance, 0.0, 0.0);
        const double value =
            DistanceToObjectSurface(bench.RowOf(0), bench.field.Views(), 3, world, 1.0e6);
        CHECK(math::Abs(value - (distance - 160.0)) < 0.3 * voxel);
    }

    const Vec3d outside = farPosition + Vec3d(0.0, 0.0, 900.0);
    CHECK(DistanceToObjectSurface(bench.RowOf(0), bench.field.Views(), 3, outside, 1.0e6) >=
          740.0 - voxel);
    CHECK(DistanceToObjectSurface(bench.RowOf(0), bench.field.Views(), 3, outside, 100.0) == 100.0);
}

// 렌더러가 갖는 거리장이다: 요청이 있을 때 켜고, 요청이 없어진 뒤 300 프레임 동안 유지한다.
struct RendererBench {
    RendererBench() noexcept
        : scheduler(allocator), field(allocator), source(allocator, field), mesh(50.0),
          material(allocator, {}), renderer(allocator, RendererDesc{&scheduler, FrameSlots}) {
        renderer.SetMaterialContext(&context.context);
        ready = material.ready && field.BuildSphere(50.0, 0.8, 4, 2);
        fieldDesc = field.Desc(&source);
        mesh.desc.distanceField = &fieldDesc;
    }

    void Set(bool keep, bool enabled = true) noexcept {
        RendererSystemSettings settings;
        settings.distanceFields.keepScene = keep;
        settings.distanceFields.enabled = enabled;
        renderer.SetSystemSettings(settings);
    }

    // 이 view들을 그리는 프레임이다.
    bool ViewFrame(Span<const ViewDesc> views) noexcept {
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.views = views;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    }

    bool Frame(const SceneChangeList& changes = {}) noexcept {
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    renderer_test::TestMaterialContext context;
    Field field;
    // 렌더러가 소멸할 때 소스를 놓으므로 소스가 먼저다.
    FieldSource source;
    BoxMesh mesh;
    renderer_test::TestMaterial material;
    RenderMeshDistanceFieldDesc fieldDesc;
    Renderer renderer;
    bool ready = false;
};

TEST(RendererDistanceFields_ActiveOnlyWhileRequested) {
    RendererBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, bench.material.Desc()}};
    const RenderMeshAdd meshAdds[] = {{BoxMeshId(), bench.mesh.desc}};
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0))};
    SceneChangeList changes;
    changes.materialAdds = materialAdds;
    changes.meshAdds = meshAdds;
    changes.adds = adds;
    // 장치가 지원하지 않으면 켜지 않는다.
    bench.Set(true);
    REQUIRE(bench.Frame(changes));
    RendererDistanceFields& fields = bench.renderer.DistanceFields();
    CHECK(!fields.IsActive() && fields.FindScene(Scene) == nullptr);

    bench.renderer.SetDistanceFieldCaps(DistanceFieldCaps{true, 32});
    REQUIRE(bench.Frame());
    REQUIRE(fields.IsActive() && fields.FindScene(Scene) != nullptr);
    CHECK(fields.FindScene(Scene)->ObjectCount() == 1);
    REQUIRE(fields.Streaming().Update());
    CHECK(fields.Streaming().Stats().bricks != 0);
    fields.Streaming().MarkUploaded();

    bench.Set(false);
    for (uint64 frame = 0; frame < DistanceFieldKeepFrames; ++frame) {
        REQUIRE(bench.Frame());
    }

    CHECK(fields.IsActive());
    REQUIRE(bench.Frame());
    CHECK(!fields.IsActive() && fields.FindScene(Scene) == nullptr);
    CHECK(fields.Streaming().Stats().activeAssets == 0 && fields.Streaming().Stats().bricks == 0);

    // 다시 켜면 장면 전체를 훑고, 끄면 바로 놓는다.
    bench.Set(true);
    REQUIRE(bench.Frame());
    REQUIRE(fields.IsActive() && fields.FindScene(Scene) != nullptr);
    CHECK(fields.FindScene(Scene)->ObjectCount() == 1);
    bench.Set(true, false);
    REQUIRE(bench.Frame());
    CHECK(!fields.IsActive());

    // 장면을 지우면 객체가 없어지고, 메시를 지우면 소스를 놓는다.
    bench.Set(true);
    REQUIRE(bench.Frame());
    REQUIRE(bench.renderer.RemoveScene(Scene));
    CHECK(fields.FindScene(Scene) == nullptr && bench.source.releases == 0);
    const RenderMeshId removed[] = {BoxMeshId()};
    SceneChangeList removal;
    removal.meshRemoves = removed;
    REQUIRE(bench.Frame(removal));
    bench.source.CompleteAll();
    REQUIRE(fields.Streaming().Update());
    fields.Streaming().MarkUploaded();
    fields.Streaming().CollectReleased();
    CHECK(bench.source.releases == 1);
}

// 전역 거리장을 요청한 view마다 clipmap 상태가 생기고, 그리지 않은 지 300 프레임이면 없어진다.
TEST(RendererDistanceFields_GlobalViewsFollowTheRequests) {
    RendererBench bench;
    REQUIRE(bench.ready);
    const auto viewOf = [](uint32 index) noexcept {
        ViewDesc view;
        view.id = ViewId{SlotHandle{index, 1}};
        view.renderSize = IntVec2(64, 64);
        view.bufferSize = view.renderSize;
        view.outputSize = view.renderSize;
        view.nearPlane = 10.0f;
        view.cameraLocation = Vec3d(0.0, 0.0, 100.0 * index);
        return view;
    };
    const ViewDesc views[] = {viewOf(1), viewOf(2)};
    const auto set = [&](bool keep) noexcept {
        RendererSystemSettings settings;
        settings.distanceFields.global.keep = keep;
        bench.renderer.SetSystemSettings(settings);
    };
    set(true);
    // 장치가 쓰기 view로 읽지 못하면 장면 거리장만 있다.
    bench.renderer.SetDistanceFieldCaps(DistanceFieldCaps{true, 32, false});
    REQUIRE(bench.ViewFrame(views));
    RendererDistanceFields& fields = bench.renderer.DistanceFields();
    CHECK(fields.IsActive() && fields.GlobalViews().IsEmpty());

    bench.renderer.SetDistanceFieldCaps(DistanceFieldCaps{true, 32, true});
    REQUIRE(bench.ViewFrame(views));
    REQUIRE(fields.GlobalViews().Size() == 2);
    GlobalDistanceFieldViewState* second = fields.FindGlobalView(Scene, views[1].id);
    REQUIRE(second != nullptr);
    CHECK(second->clipmaps.IsValid() && second->clipmaps.Resets());
    CHECK(second->cameraLocation.z == 200.0 &&
          second->updatedFrame == bench.renderer.FrameNumber());
    second->clipmaps.MarkBuilt();

    // 첫 view만 그린다. 둘째는 남아 있다가 없어진다.
    const Span<const ViewDesc> first(views, 1);
    for (uint64 frame = 0; frame < DistanceFieldKeepFrames; ++frame) {
        REQUIRE(bench.ViewFrame(first));
    }

    CHECK(fields.GlobalViews().Size() == 2);
    REQUIRE(bench.ViewFrame(first));
    CHECK(fields.GlobalViews().Size() == 1 && fields.FindGlobalView(Scene, views[1].id) == nullptr);

    // 요청이 없어지면 거리장 전체와 함께 없어진다.
    set(false);
    REQUIRE(bench.ViewFrame(first));
    CHECK(fields.IsActive() && fields.GlobalViews().Size() == 1);
    for (uint64 frame = 0; frame < DistanceFieldKeepFrames; ++frame) {
        REQUIRE(bench.ViewFrame(first));
    }

    CHECK(!fields.IsActive() && fields.GlobalViews().IsEmpty());

    set(true);
    REQUIRE(bench.ViewFrame(first));
    CHECK(fields.GlobalViews().Size() == 1);
    REQUIRE(bench.renderer.RemoveScene(Scene));
    CHECK(fields.GlobalViews().IsEmpty());
}

// 지형은 메시가 없어도 전역 거리장의 바뀐 자리를 낸다. 설정을 끄면 빠진다.
TEST(RendererDistanceFields_TerrainsFollowTheScene) {
    RendererBench bench;
    REQUIRE(bench.ready);
    const auto set = [&](bool terrain) noexcept {
        RendererSystemSettings settings;
        settings.distanceFields.global.keep = true;
        settings.distanceFields.global.terrain = terrain;
        bench.renderer.SetSystemSettings(settings);
    };
    set(true);
    bench.renderer.SetDistanceFieldCaps(DistanceFieldCaps{true, 32, true});
    RenderHandleTable handles(bench.allocator);
    auto texture = handles.Reserve(RenderResourceKind::Texture);
    REQUIRE(texture);
    REQUIRE(handles.BindTexture(texture.Value(), graphics::TextureHandle{SlotHandle{1, 1}}));
    const RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, bench.material.Desc()}};
    const RenderTerrainAdd adds[] = {
        {terrain_field_test::TerrainId(0),
         terrain_field_test::DescAt(0, RenderTextureRef{texture.Value().slot})}};
    SceneChangeList changes;
    changes.materialAdds = materialAdds;
    changes.terrainAdds = adds;
    ViewDesc view;
    view.id = ViewId{SlotHandle{1, 1}};
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = view.renderSize;
    view.outputSize = view.renderSize;
    view.nearPlane = 10.0f;
    const auto frame = [&](const SceneChangeList& list) noexcept {
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.views = Span<const ViewDesc>(&view, 1);
        packet.changes = list;
        return bench.renderer.ApplyFrame(packet, bench.renderer.FrameNumber() + 1).IsOk();
    };
    REQUIRE(frame(changes));
    RendererDistanceFields& fields = bench.renderer.DistanceFields();
    TerrainFieldScene* terrains = fields.FindTerrains(Scene);
    REQUIRE(terrains != nullptr);
    CHECK(fields.HasTerrains() && terrains->WaitingCount() == 1);
    terrains->UpdateReadiness(handles);
    GlobalDistanceFieldViewState* state = fields.FindGlobalView(Scene, view.id);
    REQUIRE(state != nullptr);
    state->clipmaps.MarkBuilt();
    REQUIRE(frame({}));
    CHECK(terrains->Entries().Size() == 1 && terrains->ModifiedBounds().Size() == 1);

    set(false);
    REQUIRE(frame({}));
    CHECK(!fields.HasTerrains() && terrains->ModifiedBounds().Size() == 1);
    REQUIRE(bench.renderer.RemoveScene(Scene));
    CHECK(fields.FindTerrains(Scene) == nullptr);
}

// 시각화를 켠 view가 필요한 거리장만 만들고, 끄면 놓는다.
TEST(RendererDistanceFields_VisualizationRequestsTheFields) {
    RendererBench bench;
    REQUIRE(bench.ready);
    bench.renderer.SetDistanceFieldCaps(DistanceFieldCaps{true, 32, true});
    ViewDesc views[2];
    for (uint32 index = 0; index < 2; ++index) {
        views[index].id = ViewId{SlotHandle{index + 1, 1}};
        views[index].renderSize = IntVec2(64, 64);
        views[index].bufferSize = views[index].renderSize;
        views[index].outputSize = views[index].renderSize;
        views[index].nearPlane = 10.0f;
    }

    RendererDistanceFields& fields = bench.renderer.DistanceFields();
    REQUIRE(bench.ViewFrame(views));
    CHECK(!fields.IsActive());

    // 메시 시각화는 장면 거리장만 쓴다.
    views[0].distanceFieldVisualization = DistanceFieldVisualization::Mesh;
    REQUIRE(bench.ViewFrame(views));
    CHECK(fields.IsActive() && fields.GlobalViews().IsEmpty());

    // 전역 시각화는 그것을 켠 view만 전역 거리장을 갖는다.
    views[1].distanceFieldVisualization = DistanceFieldVisualization::Global;
    REQUIRE(bench.ViewFrame(views));
    CHECK(fields.GlobalViews().Size() == 1);
    CHECK(fields.FindGlobalView(Scene, views[0].id) == nullptr);
    CHECK(fields.FindGlobalView(Scene, views[1].id) != nullptr);

    // 끄면 한동안 두었다가 놓는다.
    views[0].distanceFieldVisualization = DistanceFieldVisualization::None;
    views[1].distanceFieldVisualization = DistanceFieldVisualization::None;
    for (uint64 frame = 0; frame < DistanceFieldKeepFrames; ++frame) {
        REQUIRE(bench.ViewFrame(views));
    }

    CHECK(fields.IsActive() && fields.GlobalViews().Size() == 1);
    REQUIRE(bench.ViewFrame(views));
    CHECK(!fields.IsActive() && fields.GlobalViews().IsEmpty());

    // 거리장을 끈 설정은 시각화보다 앞선다.
    RendererSystemSettings settings;
    settings.distanceFields.enabled = false;
    bench.renderer.SetSystemSettings(settings);
    views[0].distanceFieldVisualization = DistanceFieldVisualization::Global;
    REQUIRE(bench.ViewFrame(views));
    CHECK(!fields.IsActive() && fields.GlobalViews().IsEmpty());

    views[0].distanceFieldVisualization =
        static_cast<DistanceFieldVisualization>(LastDistanceFieldVisualization + 1);
    CHECK(ValidateViewDesc(views[0]) != nullptr);
}

// 거부한 메시 추가의 소스는 바로 놓는다.
TEST(RendererDistanceFields_RejectedMeshesReleaseTheSource) {
    RendererBench bench;
    REQUIRE(bench.ready);
    const RenderMeshAdd first[] = {{BoxMeshId(), bench.mesh.desc}};
    SceneChangeList changes;
    changes.meshAdds = first;
    REQUIRE(bench.Frame(changes));
    CHECK(bench.source.releases == 0);

    // 이미 있는 id다.
    FieldSource duplicate(bench.allocator, bench.field);
    RenderMeshDistanceFieldDesc duplicateField = bench.field.Desc(&duplicate);
    RenderMeshAdd second[] = {{BoxMeshId(), bench.mesh.desc}};
    second[0].desc.distanceField = &duplicateField;
    changes.meshAdds = second;
    REQUIRE(bench.Frame(changes));
    CHECK(duplicate.releases == 1 && bench.source.releases == 0);

    // 거리장이 틀리면 메시 추가 전체를 거부한다.
    FieldSource broken(bench.allocator, bench.field);
    RenderMeshDistanceFieldDesc brokenField = bench.field.Desc(&broken);
    brokenField.extent.x = 0.0;
    RenderMeshAdd third[] = {{BoxMeshId(4), bench.mesh.desc}};
    third[0].desc.distanceField = &brokenField;
    changes.meshAdds = third;
    REQUIRE(bench.Frame(changes));
    CHECK(broken.releases == 1);
    CHECK(bench.renderer.DistanceFields().Streaming().AssetOf(4) == NoDistanceFieldAsset);

    // 뼈가 있는 메시는 거리장을 가질 수 없다.
    RenderMeshTable meshes(bench.allocator);
    RenderMeshDesc bones = bench.mesh.desc;
    bones.boneCount = 1;
    CHECK(meshes.Add(BoxMeshId(), bones).Error() == ErrorCode::InvalidArgument);
}

} // namespace distance_field_scene_tests_file
