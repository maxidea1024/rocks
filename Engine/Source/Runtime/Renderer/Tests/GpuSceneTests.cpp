#include "../../../../Shaders/Shared/GpuSceneLayout.h"
#include "../../RenderBase/Tests/RecordingDevice.h"
#include "RendererTestMaterials.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Hash/Crc32.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// RS0a2c 시험이다(Docs/Design/Renderer 22.7절, 22.11절 (c)): GPU 행은 장면 행과 따로 배정되고 해제
// 행은 프레임 slot 수만큼 격리된 뒤에만 다시 배정된다(같은 프레임 제거 → 재추가는 다른 행), 용량
// 초과 대기 목록, 항목 배치(21.7절 — double-float 상위·상대 행렬 열·이전 판·bounds·actor·표시
// 비트), 변경 행만 올리는 업로드 구간과 기록 장치의 버퍼 갱신(offset·크기·내용), InstanceIndices
// 묶음.
using namespace rocks;

namespace gpu_scene_tests_file {

using render::GpuScene;
using render::GpuSceneDesc;
using render::NoGpuSceneRow;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderMeshId;
using render::RenderScene;
using render::SceneChangeList;
using render::testing::RecordingDevice;

constexpr render::RenderSceneId Scene{9, 1, 0};
constexpr uint32 FrameSlots = 2;

RenderMeshId MeshId(uint32 index = 0) noexcept {
    return RenderMeshId{SlotHandle{index, 1}};
}

RenderInstanceId Instance(uint32 index, uint32 generation = 1) noexcept {
    return RenderInstanceId{SlotHandle{index, generation}};
}

struct TestMesh {
    TestMesh() noexcept {
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        desc.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        desc.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        desc.sections = Span<const render::RenderMeshSection>(&section, 1);
        desc.bounds.center = Vec3d(1.0, 2.0, 3.0);
        desc.bounds.extent = Vec3d(10.0, 20.0, 30.0);
        desc.bounds.sphereRadius = 40.0;
    }

    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc desc;
};

render::RenderInstanceDesc InstanceAt(const Mat4d& localToWorld,
                                      RenderMeshId mesh = MeshId()) noexcept {
    render::RenderInstanceDesc desc;
    desc.mesh = mesh;
    desc.localToWorld = localToWorld;
    desc.actorWorldPosition = localToWorld.GetTranslation();
    // Draw 머티리얼 section 하나(23.4절 — 묶음 시험이 그리기 항목을 본다).
    desc.sectionMaterials = renderer_test::DrawSectionMaterials;
    return desc;
}

// 장면·메시 표·GPU Scene 묶음이다(프레임마다 Apply → Update).
struct Bench {
    explicit Bench(uint32 capacity = 64) noexcept
        : meshes(allocator), materials(allocator), scene(allocator, Scene),
          gpu(allocator, GpuSceneDesc{capacity, FrameSlots}) {
        (void)meshes.Add(MeshId(), mesh.desc);
        (void)meshes.Add(MeshId(1), mesh.desc);
    }

    ~Bench() {
        scene.Clear(meshes, materials);
    }

    bool Apply(const SceneChangeList& changes) noexcept {
        ++frame;
        return scene.ApplyInstanceChanges(changes, meshes, materials, frame).IsOk() &&
               gpu.Update(scene, meshes, frame).IsOk() && Uploaded();
    }

    // 장치 업로드를 흉내 낸다(시험이 장치 없이 구간만 본다 — 올리지 않으면 다음 Update가
    // 재동기화한다).
    bool Uploaded() noexcept {
        if (markUploads) {
            gpu.MarkUploaded();
        }

        return true;
    }

    bool Add(Span<const RenderInstanceAdd> adds) noexcept {
        SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes);
    }

    SystemAllocator allocator;
    TestMesh mesh;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    RenderScene scene;
    GpuScene gpu;
    uint64 frame = 0;
    bool markUploads = true;
};

// 시험 1(22.11절 (c)): 지운 GPU 행은 해제 프레임 + slot 수 이후 프레임에서만 다시 배정된다. 같은
// 프레임 제거 → 재추가는 다른 행을 받는다. 해제 행은 해제 표시 항목으로 올라간다.
TEST(GpuScene_QuarantineDelaysRowReuse) {
    Bench bench;
    const RenderInstanceAdd first[] = {{Instance(0), InstanceAt(Mat4d::Identity())},
                                       {Instance(1), InstanceAt(Mat4d::Identity())},
                                       {Instance(2), InstanceAt(Mat4d::Identity())}};
    REQUIRE(bench.Add(first));
    CHECK(bench.gpu.GpuRowOf(0) == 0 && bench.gpu.GpuRowOf(1) == 1 && bench.gpu.GpuRowOf(2) == 2);
    CHECK(bench.gpu.InstanceCount() == 3);

    // 프레임 2: 장면 행 1 제거 + 장면 행 0 제거·재추가 + 장면 행 3 추가.
    const RenderInstanceId removes[] = {Instance(1), Instance(0)};
    const RenderInstanceAdd adds[] = {{Instance(0, 2), InstanceAt(Mat4d::Identity())},
                                      {Instance(3), InstanceAt(Mat4d::Identity())}};
    SceneChangeList second;
    second.removes = removes;
    second.adds = adds;
    REQUIRE(bench.Apply(second));
    CHECK(bench.gpu.GpuRowOf(0) == 3 && bench.gpu.GpuRowOf(3) == 4);
    CHECK(bench.gpu.GpuRowOf(1) == NoGpuSceneRow);
    CHECK(bench.gpu.QuarantinedCount() == 2);
    // 올린 행: 0(해제), 1(해제), 3, 4 — 구간 [0, 2)와 [3, 5).
    REQUIRE(bench.gpu.UploadRanges().Size() == 2);
    CHECK(bench.gpu.UploadRanges()[0].firstRow == 0 && bench.gpu.UploadRanges()[0].rowCount == 2);
    CHECK(bench.gpu.UploadRanges()[1].firstRow == 3 && bench.gpu.UploadRanges()[1].rowCount == 2);
    CHECK(bench.gpu.UploadData()[render::GpuSceneCurrentPositionFloat4].w ==
          static_cast<float>(render::GpuSceneInstanceFlagFree));

    // 프레임 3: 격리 중(2 + 2 > 3)이라 새 행 5를 받는다.
    const RenderInstanceAdd third[] = {{Instance(4), InstanceAt(Mat4d::Identity())}};
    REQUIRE(bench.Add(third));
    CHECK(bench.gpu.GpuRowOf(4) == 5);

    // 프레임 4: 격리가 끝나(2 + 2 ≤ 4) 작은 번호부터 0, 1을 다시 받는다.
    const RenderInstanceAdd fourth[] = {{Instance(5), InstanceAt(Mat4d::Identity())},
                                        {Instance(6), InstanceAt(Mat4d::Identity())}};
    REQUIRE(bench.Add(fourth));
    CHECK(bench.gpu.GpuRowOf(5) == 0 && bench.gpu.GpuRowOf(6) == 1);
    CHECK(bench.gpu.QuarantinedCount() == 0);
    CHECK(bench.gpu.InstanceCount() == 6);
}

// 시험 2: 용량을 넘은 인스턴스는 장면에 남고 대기 목록에서 행이 생기면(격리가 끝난 뒤) 배정된다.
TEST(GpuScene_CapacityWaitList) {
    Bench bench(2);
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceAt(Mat4d::Identity())},
                                      {Instance(1), InstanceAt(Mat4d::Identity())},
                                      {Instance(2), InstanceAt(Mat4d::Identity())}};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.gpu.WaitingRows().Size() == 1);
    CHECK(bench.gpu.WaitingRows()[0] == 2);
    CHECK(bench.gpu.GpuRowOf(2) == NoGpuSceneRow);

    const RenderInstanceId removes[] = {Instance(0)};
    SceneChangeList removal;
    removal.removes = removes;
    REQUIRE(bench.Apply(removal));
    CHECK(bench.gpu.WaitingRows().Size() == 1);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.gpu.WaitingRows().Size() == 1);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.gpu.WaitingRows().IsEmpty());
    CHECK(bench.gpu.GpuRowOf(2) == 0);
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);
    CHECK(bench.gpu.UploadRanges()[0].firstRow == 0);

    // 대기 중에 지운 인스턴스는 배정되지 않는다.
    const RenderInstanceAdd more[] = {{Instance(3), InstanceAt(Mat4d::Identity())}};
    REQUIRE(bench.Add(more));
    CHECK(bench.gpu.WaitingRows().Size() == 1);
    const RenderInstanceId removeWaiting[] = {Instance(3)};
    SceneChangeList dropWaiting;
    dropWaiting.removes = removeWaiting;
    REQUIRE(bench.Apply(dropWaiting));
    CHECK(bench.gpu.WaitingRows().IsEmpty());
}

// 시험 3(21.7절): 항목 배치 — 2^24 cm 밖 위치의 double-float 상위·상대 행렬 열, 음수 행렬식 표시
// 비트(정수값 float), 이전 판(이동 프레임), local bounds·구 반지름, actor 상대 위치. 변경 없는
// 프레임은 올리지 않는다.
TEST(GpuScene_EntryLayoutAndDirtyOnlyUpload) {
    Bench bench;
    const Vec3d at(16777216.25, -3.0, 5.5);
    const Mat4d placed = Mat4d::Scale(Vec3d(-2.0, 1.0, 1.0)) * Mat4d::Translation(at);
    RenderInstanceAdd adds[] = {{Instance(0), InstanceAt(placed)}};
    adds[0].desc.actorWorldPosition = at + Vec3d(0.5, 0.0, 0.0);
    adds[0].desc.wireframeColor = Color(1, 2, 3, 4);
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);
    const shader::ShaderFloat4* entry = bench.gpu.UploadData().Data();
    const shader::ShaderFloat4& position = entry[render::GpuSceneCurrentPositionFloat4];
    CHECK(position.x == 16777216.0f && position.y == -3.0f && position.z == 5.5f);
    CHECK(position.w == static_cast<float>(render::GpuSceneInstanceFlagNegativeDeterminant));
    // 열 0 = (M00, M10, M20, M30 − 상위 x) = (−2, 0, 0, 0.25).
    const shader::ShaderFloat4& column0 = entry[render::GpuSceneCurrentMatrixFloat4];
    CHECK(column0.x == -2.0f && column0.y == 0.0f && column0.z == 0.0f && column0.w == 0.25f);
    CHECK(entry[render::GpuScenePreviousPositionFloat4].w == 40.0f);
    CHECK(entry[render::GpuSceneBoundsCenterFloat4].z == 3.0f);
    CHECK(entry[render::GpuSceneBoundsExtentFloat4].y == 20.0f);
    CHECK(entry[render::GpuSceneActorFloat4].x == 0.75f);
    // 편집 Wireframe 색은 actor w의 정수값 float r + g·256 + b·65536이다(42.5c절 RN6c — alpha는
    // 싣지 않는다).
    CHECK(entry[render::GpuSceneActorFloat4].w == 1.0f + 2.0f * 256.0f + 3.0f * 65536.0f);

    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.gpu.UploadRanges().IsEmpty());

    // 이동: 이번 항목은 이전 = 이동 전, 다음 프레임(갱신 없음)은 이전 = 현재로 다시 올라간다.
    const Mat4d moved = Mat4d::Translation(Vec3d(100.0, 0.0, 0.0));
    const render::RenderInstanceTransform transforms[] = {{Instance(0), moved, Vec3d(), false}};
    SceneChangeList moving;
    moving.transforms = transforms;
    REQUIRE(bench.Apply(moving));
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);
    CHECK(bench.gpu.UploadData()[render::GpuSceneCurrentPositionFloat4].x == 100.0f);
    CHECK(bench.gpu.UploadData()[render::GpuScenePreviousPositionFloat4].x == 16777216.0f);
    REQUIRE(bench.Apply(SceneChangeList{}));
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);
    CHECK(bench.gpu.UploadData()[render::GpuScenePreviousPositionFloat4].x == 100.0f);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.gpu.UploadRanges().IsEmpty());
}

// 시험 4: UploadGpuScene은 구간마다 UpdateBuffer를 부른다(offset = 첫 행 × 항목 byte, 크기·내용
// 일치).
TEST(GpuScene_UploadRecordsBufferUpdates) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceAt(Mat4d::Identity())},
                                      {Instance(1), InstanceAt(Mat4d::Identity())},
                                      {Instance(2), InstanceAt(Mat4d::Identity())}};
    REQUIRE(bench.Add(adds));
    const RenderInstanceId removes[] = {Instance(1)};
    const render::RenderInstanceTransform transforms[] = {
        {Instance(2), Mat4d::Translation(Vec3d(1.0, 0.0, 0.0)), Vec3d(), false}};
    SceneChangeList changes;
    changes.removes = removes;
    changes.transforms = transforms;
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);

    SystemAllocator allocator;
    RecordingDevice device(allocator);
    graphics::BufferDesc desc;
    desc.size = 64 * render::GpuSceneInstanceFloat4Count * sizeof(shader::ShaderFloat4);
    desc.usage = graphics::BufferUsage::ShaderRead;
    Array<uint8> zeros(allocator);
    REQUIRE(zeros.TryResize(desc.size));
    auto buffer = device.CreateBuffer(desc, zeros.View());
    REQUIRE(buffer);
    REQUIRE(render::UploadGpuScene(device, buffer.Value(), bench.gpu));
    REQUIRE(device.BufferUpdates().Size() == 1);
    const RecordingDevice::BufferUpdateCall& update = device.BufferUpdates()[0];
    constexpr uint64 EntryBytes =
        render::GpuSceneInstanceFloat4Count * sizeof(shader::ShaderFloat4);
    CHECK(update.buffer == buffer.Value());
    CHECK(update.offset == 1 * EntryBytes && update.bytes == 2 * EntryBytes);
    const auto* bytes = reinterpret_cast<const uint8*>(bench.gpu.UploadData().Data());
    CHECK(update.crc == Crc32(Span<const uint8>(bytes, 2 * EntryBytes)));
}

// 시험 5: InstanceIndices 묶음 — (메시, 컬 방향) 키 순, 묶음 안 장면 행 순, GPU 행 없는(대기) 행
// 제외, 상한에 닿은 목록에는 더 넣지 않는다.
TEST(GpuScene_InstanceBatchesGroupByKey) {
    Bench bench(3);
    const Mat4d mirrored = Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0));
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceAt(Mat4d::Identity(), MeshId(1))},
                                      {Instance(1), InstanceAt(Mat4d::Identity())},
                                      {Instance(2), InstanceAt(mirrored)},
                                      {Instance(3), InstanceAt(Mat4d::Identity())}};
    REQUIRE(bench.Add(adds));
    // 장면 행 3은 용량 3을 넘어 대기 중이다.
    CHECK(bench.gpu.GpuRowOf(3) == NoGpuSceneRow);

    const uint32 visible[] = {0, 1, 2, 3};
    Array<uint32> indices(bench.allocator);
    Array<render::InstanceBatch> batches(bench.allocator);
    auto skipped = render::AppendInstanceBatches(bench.scene, bench.gpu, visible,
                                                 render::MeshPass::PositionDepth, 64,
                                                 bench.allocator, indices, batches);
    REQUIRE(skipped && skipped.Value() == 0);
    // 묶음: (메시 0, Back) = 행 1, (메시 0, Front) = 행 2, (메시 1, Back) = 행 0.
    REQUIRE(batches.Size() == 3);
    CHECK(batches[0].mesh == MeshId() && batches[0].cull == graphics::CullMode::Back &&
          batches[0].count == 1);
    CHECK(batches[1].mesh == MeshId() && batches[1].cull == graphics::CullMode::Front);
    CHECK(batches[2].mesh == MeshId(1) && batches[2].offset == 2);
    REQUIRE(indices.Size() == 3);
    CHECK(indices[0] == bench.gpu.GpuRowOf(1) && indices[1] == bench.gpu.GpuRowOf(2) &&
          indices[2] == bench.gpu.GpuRowOf(0));

    // 상한 2: 이미 3개가 있어 새 묶음의 인스턴스 셋을 모두 그리지 못한다.
    auto limited =
        render::AppendInstanceBatches(bench.scene, bench.gpu, visible, render::MeshPass::Velocity,
                                      2, bench.allocator, indices, batches);
    REQUIRE(limited && limited.Value() == 3);
    CHECK(batches.Size() == 3 && indices.Size() == 3);
}

// 크기 한도가 있으면 화면 반경²이 한도보다 작은 행을 뺀다(51.6.7절 PP3c). 후보 번호는 visibleRows
// 안 번호 그대로다. 정사영은 거리와 상관없이 크기만 본다.
TEST(GpuScene_InstanceBatchesSkipSmallRows) {
    Bench bench;
    // local bounds는 중심 (1, 2, 3), 반지름 40이다. 카메라(원점)에서 100·1000·100 cm다.
    const RenderInstanceAdd adds[] = {
        {Instance(0), InstanceAt(Mat4d::Translation(Vec3d(-1.0, -2.0, 97.0)))},
        {Instance(1), InstanceAt(Mat4d::Translation(Vec3d(-1.0, -2.0, 997.0)))},
        {Instance(2), InstanceAt(Mat4d::Translation(Vec3d(-1.0, 98.0, -3.0)))}};
    REQUIRE(bench.Add(adds));
    const uint32 visible[] = {0, 1, 2};
    render::InstanceScreenSizeLimit limit;
    limit.viewToClip = Mat4d::Identity();
    limit.viewToClip.At(2, 3) = 1.0;
    limit.viewToClip.At(3, 3) = 0.0;
    // 화면 반경 = 0.5 × 40 ÷ 거리: 0.2, 0.02, 0.2다.
    limit.minScreenRadiusSquared = 0.1f * 0.1f;

    Array<uint32> indices(bench.allocator);
    Array<uint32> candidates(bench.allocator);
    Array<render::InstanceBatch> batches(bench.allocator);
    REQUIRE(render::AppendInstanceBatches(bench.scene, bench.gpu, visible,
                                          render::MeshPass::PositionDepth, 64, bench.allocator,
                                          indices, batches, false, &candidates, 0, &limit)
                .IsOk());
    REQUIRE(indices.Size() == 2 && candidates.Size() == 2);
    CHECK(indices[0] == bench.gpu.GpuRowOf(0) && indices[1] == bench.gpu.GpuRowOf(2));
    CHECK(candidates[0] == 0 && candidates[1] == 2);

    limit.viewToClip = Mat4d::Identity();
    indices.Clear();
    batches.Clear();
    REQUIRE(render::AppendInstanceBatches(bench.scene, bench.gpu, visible,
                                          render::MeshPass::PositionDepth, 64, bench.allocator,
                                          indices, batches, false, nullptr, 0, &limit)
                .IsOk());
    CHECK(indices.Size() == 3);
}

// 시험 6: 매 프레임 제거가 이어져도 격리 목록은 프레임 slot 수 안의 항목만 남는다(누적 제거 수만큼
// 자라지 않는다). 해제 항목은 11 float4가 모두 0이고 표시 비트만 Free다.
TEST(GpuScene_QuarantineStaysBoundedUnderContinuousRemoval) {
    Bench bench;
    const RenderInstanceAdd first[] = {{Instance(0), InstanceAt(Mat4d::Identity())}};
    REQUIRE(bench.Add(first));
    for (uint32 step = 1; step < 20; ++step) {
        const RenderInstanceId removes[] = {Instance(step - 1)};
        const RenderInstanceAdd adds[] = {{Instance(step), InstanceAt(Mat4d::Identity())}};
        SceneChangeList changes;
        changes.removes = removes;
        changes.adds = adds;
        REQUIRE(bench.Apply(changes));
        CHECK(bench.gpu.QuarantinedCount() <= FrameSlots);
    }

    // 행은 slot 수 + 1개만 돌려 쓴다.
    CHECK(bench.gpu.InstanceCount() == FrameSlots + 1);
    // 이번 업로드는 해제 행과 새 행 둘이다 — 새 행이 아닌 쪽이 해제 항목이다.
    usize freedIndex = NumericLimits<usize>::Max();
    usize dataIndex = 0;
    for (const render::GpuSceneUploadRange& range : bench.gpu.UploadRanges()) {
        for (uint32 offset = 0; offset < range.rowCount; ++offset, ++dataIndex) {
            if (range.firstRow + offset != bench.gpu.GpuRowOf(19)) {
                freedIndex = dataIndex;
            }
        }
    }

    REQUIRE(dataIndex == 2 && freedIndex < 2);
    const shader::ShaderFloat4* data =
        bench.gpu.UploadData().Data() + freedIndex * render::GpuSceneInstanceFloat4Count;
    bool zero = true;
    for (uint32 float4 = 0; float4 < render::GpuSceneInstanceFloat4Count; ++float4) {
        const bool flagSlot = float4 == render::GpuSceneCurrentPositionFloat4;
        zero = zero && data[float4].x == 0.0f && data[float4].y == 0.0f && data[float4].z == 0.0f &&
               (flagSlot || data[float4].w == 0.0f);
    }

    CHECK(zero);
    CHECK(data[render::GpuSceneCurrentPositionFloat4].w ==
          static_cast<float>(render::GpuSceneInstanceFlagFree));
}

// 시험 7: 대기 행이 같은 프레임 변경 행(플래그 갱신)으로도 오면 한 번만 후보가 된다. 대기 여럿
// 가운데 행이 생긴 만큼만 장면 행 순으로 배정되고 나머지는 순서대로 남는다.
TEST(GpuScene_WaitingMergeAndPartialAssignment) {
    Bench bench(2);
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceAt(Mat4d::Identity())},
                                      {Instance(1), InstanceAt(Mat4d::Identity())},
                                      {Instance(2), InstanceAt(Mat4d::Identity())},
                                      {Instance(3), InstanceAt(Mat4d::Identity())},
                                      {Instance(4), InstanceAt(Mat4d::Identity())}};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.gpu.WaitingRows().Size() == 3);

    // 대기 중인 행 2에 플래그 갱신, 행 0·1 제거 → 격리 뒤 두 행이 생기면 2·3이 받고 4는 남는다.
    const RenderInstanceId removes[] = {Instance(0), Instance(1)};
    const render::RenderInstanceFlagsUpdate flags[] = {
        {Instance(2), render::RenderInstanceVisible}};
    SceneChangeList changes;
    changes.removes = removes;
    changes.flagUpdates = flags;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.gpu.WaitingRows().Size() == 3);
    REQUIRE(bench.Apply(SceneChangeList{}));
    REQUIRE(bench.Apply(SceneChangeList{}));
    REQUIRE(bench.gpu.WaitingRows().Size() == 1);
    CHECK(bench.gpu.WaitingRows()[0] == 4);
    CHECK(bench.gpu.GpuRowOf(2) == 0 && bench.gpu.GpuRowOf(3) == 1);
}

// 시험 8: Update가 할당 실패하면 매핑은 그대로이고 재동기화 표지가 선다. 다음 Update는 그 프레임에
// 잃은 제거·추가를 전체 행으로 맞춘다(죽은 행의 GPU 행 격리, 새 행 배정, 남은 행 다시 올림).
TEST(GpuScene_ResyncAfterAllocationFailure) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    TestMesh mesh;
    render::RenderMeshTable meshes(system);
    REQUIRE(meshes.Add(MeshId(), mesh.desc));
    renderer_test::ReadyMaterials materials(system);
    REQUIRE(materials.ready);
    RenderScene scene(system, Scene);
    GpuScene gpu(failing, GpuSceneDesc{256, FrameSlots});

    const RenderInstanceAdd first[] = {{Instance(0), InstanceAt(Mat4d::Identity())},
                                       {Instance(1), InstanceAt(Mat4d::Identity())}};
    SceneChangeList firstChanges;
    firstChanges.adds = first;
    REQUIRE(scene.ApplyInstanceChanges(firstChanges, meshes, materials, 1));
    REQUIRE(gpu.Update(scene, meshes, 1));
    gpu.MarkUploaded();

    // 프레임 2: 행 0 제거, 행 2–99 추가(배열이 커져야 한다) — GPU Scene 할당 실패.
    Array<RenderInstanceAdd> adds(system);
    for (uint32 row = 2; row < 100; ++row) {
        REQUIRE(adds.TryPushBack(RenderInstanceAdd{Instance(row), InstanceAt(Mat4d::Identity())}));
    }

    const RenderInstanceId removes[] = {Instance(0)};
    SceneChangeList secondChanges;
    secondChanges.adds = adds.View();
    secondChanges.removes = removes;
    REQUIRE(scene.ApplyInstanceChanges(secondChanges, meshes, materials, 2));
    failing.FailOnAttempt(1);
    CHECK(gpu.Update(scene, meshes, 2).Error() == ErrorCode::OutOfMemory);
    CHECK(gpu.NeedsResync());
    CHECK(gpu.GpuRowOf(0) == 0 && gpu.GpuRowOf(50) == NoGpuSceneRow);

    // 프레임 3: 변경 목록이 비어도 재동기화가 맞춘다.
    failing.DisableFailure();
    REQUIRE(scene.ApplyInstanceChanges(SceneChangeList{}, meshes, materials, 3));
    REQUIRE(gpu.Update(scene, meshes, 3));
    gpu.MarkUploaded();
    CHECK(!gpu.NeedsResync());
    CHECK(gpu.GpuRowOf(0) == NoGpuSceneRow && gpu.QuarantinedCount() == 1);
    CHECK(gpu.GpuRowOf(1) == 1);
    bool allAssigned = true;
    for (uint32 row = 2; row < 100; ++row) {
        allAssigned = allAssigned && gpu.GpuRowOf(row) != NoGpuSceneRow && gpu.GpuRowOf(row) != 0;
    }

    CHECK(allAssigned);
    // 해제 행 0, 행 1(다시 올림), 새 행 2–99 → 구간 하나 [0, 100).
    REQUIRE(gpu.UploadRanges().Size() == 1);
    CHECK(gpu.UploadRanges()[0].firstRow == 0 && gpu.UploadRanges()[0].rowCount == 100);
    scene.Clear(meshes, materials);
}

// 시험 9: 이전 행렬 열의 w는 이전 위치 상위 기준이다(큰 월드 이동 프레임).
TEST(GpuScene_PreviousColumnsRelativeToPreviousHigh) {
    Bench bench;
    const Vec3d start(16777216.25, 0.0, 0.0);
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceAt(Mat4d::Translation(start))}};
    REQUIRE(bench.Add(adds));
    const render::RenderInstanceTransform transforms[] = {
        {Instance(0), Mat4d::Translation(Vec3d(33554432.5, 0.0, 0.0)), Vec3d(), false}};
    SceneChangeList moving;
    moving.transforms = transforms;
    REQUIRE(bench.Apply(moving));
    const shader::ShaderFloat4* entry = bench.gpu.UploadData().Data();
    CHECK(entry[render::GpuSceneCurrentPositionFloat4].x == 33554432.0f);
    CHECK(entry[render::GpuSceneCurrentMatrixFloat4].w == 0.5f);
    CHECK(entry[render::GpuScenePreviousPositionFloat4].x == 16777216.0f);
    CHECK(entry[render::GpuScenePreviousMatrixFloat4].w == 0.25f);
}

// 시험 10: 상한을 넘는 묶음은 들어가는 데까지 자르고, 그리지 못한 인스턴스를 센다(키 순서라
// 결정적).
TEST(GpuScene_InstanceBatchesCutAtTheLimit) {
    Bench bench;
    REQUIRE(bench.meshes.Add(RenderMeshId{SlotHandle{2, 1}}, bench.mesh.desc));
    const RenderInstanceAdd adds[] = {
        {Instance(0), InstanceAt(Mat4d::Identity())},
        {Instance(1), InstanceAt(Mat4d::Identity())},
        {Instance(2), InstanceAt(Mat4d::Identity())},
        {Instance(3), InstanceAt(Mat4d::Identity(), RenderMeshId{SlotHandle{2, 1}})}};
    REQUIRE(bench.Add(adds));
    const uint32 visible[] = {0, 1, 2, 3};
    Array<uint32> indices(bench.allocator);
    Array<render::InstanceBatch> batches(bench.allocator);
    // 상한 2: 메시 0 묶음(3개)에서 둘을 그리고, 그 하나와 메시 2 묶음(1개)이 남는다.
    auto undrawn = render::AppendInstanceBatches(bench.scene, bench.gpu, visible,
                                                 render::MeshPass::PositionDepth, 2,
                                                 bench.allocator, indices, batches);
    REQUIRE(undrawn && undrawn.Value() == 2);
    REQUIRE(batches.Size() == 1);
    CHECK(batches[0].mesh == MeshId() && batches[0].count == 2 && indices.Size() == 2);
}

// 시험 11(22.11절 (c) 업로드 관찰): 격리가 끝난 프레임에 다시 배정된 행이 기록 장치의 UpdateBuffer
// offset으로 나온다(구간 여럿).
TEST(GpuScene_ReassignedRowAppearsInBufferUpdates) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceAt(Mat4d::Identity())},
                                      {Instance(1), InstanceAt(Mat4d::Identity())},
                                      {Instance(2), InstanceAt(Mat4d::Identity())},
                                      {Instance(3), InstanceAt(Mat4d::Identity())}};
    REQUIRE(bench.Add(adds));
    const RenderInstanceId removes[] = {Instance(1)};
    SceneChangeList removal;
    removal.removes = removes;
    REQUIRE(bench.Apply(removal));
    REQUIRE(bench.Apply(SceneChangeList{}));
    // 격리가 끝난 프레임: 새 인스턴스는 행 1을, 행 3 갱신은 그대로 행 3을 쓴다(구간 둘).
    const RenderInstanceAdd readd[] = {{Instance(4), InstanceAt(Mat4d::Identity())}};
    const render::RenderInstanceTransform transforms[] = {
        {Instance(3), Mat4d::Translation(Vec3d(1.0, 0.0, 0.0)), Vec3d(), false}};
    SceneChangeList changes;
    changes.adds = readd;
    changes.transforms = transforms;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.gpu.GpuRowOf(4) == 1);

    SystemAllocator allocator;
    RecordingDevice device(allocator);
    graphics::BufferDesc desc;
    desc.size = 8 * render::GpuSceneInstanceFloat4Count * sizeof(shader::ShaderFloat4);
    desc.usage = graphics::BufferUsage::ShaderRead;
    Array<uint8> zeros(allocator);
    REQUIRE(zeros.TryResize(desc.size));
    auto buffer = device.CreateBuffer(desc, zeros.View());
    REQUIRE(buffer);
    REQUIRE(render::UploadGpuScene(device, buffer.Value(), bench.gpu));
    constexpr uint64 EntryBytes =
        render::GpuSceneInstanceFloat4Count * sizeof(shader::ShaderFloat4);
    REQUIRE(device.BufferUpdates().Size() == 2);
    CHECK(device.BufferUpdates()[0].offset == 1 * EntryBytes &&
          device.BufferUpdates()[0].bytes == EntryBytes);
    CHECK(device.BufferUpdates()[1].offset == 3 * EntryBytes);
}

// 시험 12: Renderer 통합 — 장면마다 GPU Scene, Scene 상수 instanceCount, view 둘의 묶음(위치 전용
// depth·base pass) offset이 InstanceIndices 안에서 이어진다. 앞 장면을 버려도 뒤 장면의 GPU Scene
// 짝이 맞다.
TEST(Renderer_GpuSceneAndInstanceIndices) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, FrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial material(allocator, {});
    REQUIRE(material.ready);
    const render::RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, material.Desc()}};
    TestMesh mesh;
    const render::RenderMeshAdd meshAdds[] = {{MeshId(), mesh.desc}};
    const RenderInstanceAdd adds[] = {
        {Instance(0), InstanceAt(Mat4d::Translation(Vec3d(500.0, 0.0, 0.0)))},
        {Instance(1), InstanceAt(Mat4d::Translation(Vec3d(600.0, 0.0, 0.0)))}};
    render::ViewDesc views[2];
    for (uint32 index = 0; index < 2; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].renderSize = IntVec2(64, 64);
        views[index].bufferSize = IntVec2(64, 64);
    }

    render::RendererFramePacket other;
    other.scene = render::RenderSceneId{9, 2, 0};
    other.changes.materialAdds = materialAdds;
    other.changes.meshAdds = meshAdds;
    other.changes.adds = Span<const RenderInstanceAdd>(adds, 1);
    REQUIRE(renderer.ApplyFrame(other, renderer.FrameNumber() + 1));

    render::RendererFramePacket packet;
    packet.scene = Scene;
    packet.changes.adds = adds;
    packet.views = views;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.LastSceneConstants().instanceCount == 2);
    REQUIRE(renderer.Views().Size() == 2);
    REQUIRE(renderer.Views()[0].batches.Size() == 1 && renderer.Views()[1].batches.Size() == 1);
    // view마다 위치 전용 depth 묶음, 그다음 base pass 묶음(23.5절 개정 33 — 머티리얼 depth는 없다:
    // 마스크·WPO·PDO가 없는 머티리얼).
    REQUIRE(renderer.Views()[0].baseBatches.Size() == 1 &&
            renderer.Views()[1].baseBatches.Size() == 1);
    CHECK(renderer.Views()[0].materialDepthBatches.IsEmpty() &&
          renderer.Views()[1].materialDepthBatches.IsEmpty());
    CHECK(renderer.Views()[0].batches[0].offset == 0 && renderer.Views()[0].batches[0].count == 2);
    CHECK(renderer.Views()[0].baseBatches[0].offset == 2 &&
          renderer.Views()[0].baseBatches[0].count == 2 &&
          renderer.Views()[0].baseBatches[0].pass == render::MeshPass::BasePass);
    CHECK(renderer.Views()[1].batches[0].offset == 4);
    CHECK(renderer.Views()[1].baseBatches[0].offset == 6);
    CHECK(renderer.InstanceIndices().Size() == 8);

    REQUIRE(renderer.RemoveScene(other.scene));
    const GpuScene* gpu = renderer.FindGpuScene(Scene);
    REQUIRE(gpu != nullptr);
    CHECK(gpu->InstanceCount() == 2 && gpu->GpuRowOf(1) == 1);
    CHECK(renderer.FindGpuScene(other.scene) == nullptr);
}

// 시험 13(22.9.2절 개정 28): 업로드 구간을 올리지 않고 다음 Update가 오면(그리지 않은 프레임) 그
// Update는 재동기화로 배정된 행 전부를 다시 올린다. 올렸으면 바뀐 행만 올린다.
TEST(GpuScene_UnuploadedRangesAreRecovered) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceAt(Mat4d::Identity())},
                                      {Instance(1), InstanceAt(Mat4d::Identity())},
                                      {Instance(2), InstanceAt(Mat4d::Identity())}};
    bench.markUploads = false;
    REQUIRE(bench.Add(adds));
    CHECK(bench.gpu.NeedsResync());
    bench.markUploads = true;
    REQUIRE(bench.Apply(SceneChangeList{}));
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);
    CHECK(bench.gpu.UploadRanges()[0].firstRow == 0 && bench.gpu.UploadRanges()[0].rowCount == 3);
    CHECK(!bench.gpu.NeedsResync());
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.gpu.UploadRanges().IsEmpty());
}

// WPO 끄기 값(53.5절 FU5)이다: 평가를 끈 인스턴스는 플래그 비트, 끄기 거리는 배율을 곱한 제곱이다.
// 배율이 바뀌면 끄기 거리가 있는 행만 다시 올라간다.
TEST(GpuScene_WorldOffsetEntryFollowsScale) {
    Bench bench;
    RenderInstanceAdd adds[] = {{Instance(0), InstanceAt(Mat4d::Identity())},
                                {Instance(1), InstanceAt(Mat4d::Identity())}};
    adds[0].desc.worldPositionOffsetDisableDistance = 100.0;
    adds[1].desc.evaluateWorldPositionOffset = false;
    adds[1].desc.flags |= render::RenderInstanceSingleSampleStationaryShadow;
    REQUIRE(bench.Add(adds));
    const uint32 stride = render::GpuSceneInstanceFloat4Count;
    const shader::ShaderFloat4* data = bench.gpu.UploadData().Data();
    CHECK(data[render::GpuSceneWorldOffsetFloat4].x == 0.0f);
    CHECK(data[render::GpuSceneWorldOffsetFloat4].y == 10000.0f);
    CHECK(data[render::GpuSceneCurrentPositionFloat4].w == 0.0f);
    CHECK(data[stride + render::GpuSceneWorldOffsetFloat4].y == 0.0f);
    CHECK(data[stride + render::GpuSceneCurrentPositionFloat4].w ==
          static_cast<float>(render::GpuSceneInstanceFlagWorldOffsetOff |
                             render::GpuSceneInstanceFlagSingleSampleShadow));

    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.gpu.UploadRanges().IsEmpty());
    bench.scene.SetViewDistanceScale(0.5);
    REQUIRE(bench.Apply(SceneChangeList{}));
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);
    CHECK(bench.scene.DirtyRows().Size() == 1 && bench.scene.DirtyRows()[0] == 0);
    CHECK(bench.gpu.UploadData()[render::GpuSceneWorldOffsetFloat4].y == 2500.0f);
    // 배율 0은 늘 끈다(0은 끄기 거리가 없다는 뜻이라 작은 양수다).
    bench.scene.SetViewDistanceScale(0.0);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.scene.WorldOffsetDisableDistanceSquared(0) > 0.0);
    CHECK(bench.scene.WorldOffsetDisableDistanceSquared(0) < 1.0);
}

// SP-RN2b(Docs/Design/Renderer 49.5절): 편집 선택·하위 선택 인스턴스 플래그가 항목 플래그 비트
// 2·3(정수값 float — 선택 깊이 pass가 선택 코드를 만든다)과 묶음 번호 비트 16–20으로 올라가고,
// 플래그 갱신이 그 행을 다시 올린다.
TEST(GpuScene_EditorSelectionFlagBits) {
    Bench bench;
    RenderInstanceAdd adds[] = {{Instance(0), InstanceAt(Mat4d::Identity())}};
    adds[0].desc.flags |= render::RenderInstanceEditorSelected;
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);
    CHECK(bench.gpu.UploadData()[render::GpuSceneCurrentPositionFloat4].w ==
          static_cast<float>(render::GpuSceneInstanceFlagEditorSelected));

    const render::RenderInstanceFlagsUpdate subdued[] = {
        {Instance(0), adds[0].desc.flags | render::RenderInstanceEditorSubdued |
                          (27u << render::RenderInstanceEditorOutlineShift)}};
    SceneChangeList changes;
    changes.flagUpdates = subdued;
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);
    CHECK(bench.gpu.UploadData()[render::GpuSceneCurrentPositionFloat4].w ==
          static_cast<float>(render::GpuSceneInstanceFlagEditorSelected |
                             render::GpuSceneInstanceFlagEditorSubdued |
                             (27u << render::GpuSceneInstanceEditorOutlineShift)));

    const render::RenderInstanceFlagsUpdate cleared[] = {
        {Instance(0), render::RenderInstanceVisible}};
    changes.flagUpdates = cleared;
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);
    CHECK(bench.gpu.UploadData()[render::GpuSceneCurrentPositionFloat4].w == 0.0f);
}

// RS7e4(30.6.10절): 볼륨 라이트맵 행으로 셰이더와 같은 식을 쓰면 원점에서 먼 볼륨에서도 색인 칸과
// 벽돌 안 위치가 CPU 배치와 맞는다.
TEST(GpuScene_VolumeLightmapRow) {
    render::VolumeLightmapLayout layout;
    layout.brickSize = 4;
    layout.bricks = IntVec3(32, 16, 3);
    const IntVec3 cellCounts(8, 20, 5);
    const Box<double> bounds{Vec3d(12345678.25, -300.5, 1000.0),
                             Vec3d(12345678.25 + 800.0, -300.5 + 1000.0, 1000.0 + 1000.0)};
    const render::VolumeLightmapGrid grid{bounds, cellCounts};
    layout.indirectionCells = grid.CellCount();
    shader::ShaderFloat4 row[render::GpuSceneInstanceFloat4Count];
    for (shader::ShaderFloat4& value : row) {
        value = {-1.0f, -1.0f, -1.0f, -1.0f};
    }

    render::PackGpuSceneVolumeLightmapRow(grid, layout, row);
    const shader::ShaderFloat4 high = row[render::GpuSceneVolumeLightmapOriginHighFloat4];
    const shader::ShaderFloat4 low = row[render::GpuSceneVolumeLightmapOriginLowFloat4];
    CHECK(high.w == static_cast<float>(render::GpuSceneInstanceFlagFree));
    CHECK(static_cast<double>(high.x) + static_cast<double>(low.x) == bounds.min.x);
    CHECK(static_cast<double>(high.y) + static_cast<double>(low.y) == bounds.min.y);
    CHECK(static_cast<double>(high.z) + static_cast<double>(low.z) == bounds.min.z);
    CHECK(low.w == 4.0f);
    const shader::ShaderFloat4 cells = row[render::GpuSceneVolumeLightmapCellsFloat4];
    CHECK(cells.x == 0.01f && cells.y == 0.02f && cells.z == 0.005f);
    CHECK(cells.w == static_cast<float>(layout.IndirectionFirstZ()));
    const shader::ShaderFloat4 dimensions = row[render::GpuSceneVolumeLightmapIndirectionFloat4];
    CHECK(dimensions.x == 8.0f && dimensions.y == 20.0f && dimensions.z == 5.0f);
    CHECK(dimensions.w == 15.0f);
    const IntVec3 stack = layout.StackSize();
    const shader::ShaderFloat4 texel = row[render::GpuSceneVolumeLightmapTexelFloat4];
    CHECK(texel.x == 1.0f / 160.0f && texel.y == 1.0f / 80.0f);
    CHECK(texel.z == 1.0f / static_cast<float>(stack.z) && texel.w == 1.0f / 15.0f);
    const shader::ShaderFloat4 size = row[render::GpuSceneVolumeLightmapStackFloat4];
    CHECK(size.x == 160.0f && size.y == 80.0f);
    // 나머지는 앞 프레임 값이 남지 않게 지운다.
    for (uint32 index = render::GpuSceneVolumeLightmapStackFloat4 + 1;
         index < render::GpuSceneInstanceFloat4Count; ++index) {
        CHECK(row[index].x == 0.0f && row[index].w == 0.0f);
    }
}

} // namespace gpu_scene_tests_file
