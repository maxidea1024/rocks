#include "RendererTestMaterials.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderIdAllocator.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/SkinRecords.h>
#include <Shared/GpuSceneLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>
#include <string.h>

// RS0a2a 시험이다(Docs/Design/Renderer 22.11절 (a)·이전 변환): id 할당기의 보류 해제, 적용
// 순서(메시 추가 → 제거 → 추가 → 변환 → 플래그 → 메시 제거), 계약 위반의 Log Error와 무시, 이전
// 변환(이동 다음 프레임 이전 = 현재와 변경 행), teleport, 그리기 항목 캐시, world bounds, 같은
// packet 열의 같은 결과.
using namespace rocks;

namespace render_scene_tests_file {

using render::BuildSkinRecords;
using render::RenderBufferRef;
using render::Renderer;
using render::RendererFramePacket;
using render::RenderIdAllocator;
using render::RenderInstanceAdd;
using render::RenderInstanceFlagsUpdate;
using render::RenderInstanceId;
using render::RenderInstanceKind;
using render::RenderInstanceTransform;
using render::RenderMeshAdd;
using render::RenderMeshBoneIndicesLocation;
using render::RenderMeshBoneWeightsLocation;
using render::RenderMeshDesc;
using render::RenderMeshId;
using render::RenderMeshInfluencesLow;
using render::RenderMeshSection;
using render::RenderScene;
using render::RenderSceneId;
using render::RenderSkinBone;
using render::RenderSkinPose;
using render::RenderVertexStreamDesc;
using render::SkinNoMorph;
using render::SkinRecordBoneElements;
using render::SkinRecordElementFloats;
using render::SkinRecordHeaderElements;

// 로그 템플릿을 남기는 sink다(Manual 모드에서 Pump로 받는다).
class TemplateCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 160;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다.
struct CapturedLogs {
    CapturedLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    TemplateCapture capture;
    LogSystem logs;
};

constexpr const char* SceneViolationTemplate =
    "Render scene {Command} ignored for instance {Index}:{Generation}: {Reason}";
constexpr const char* MeshRemoveViolationTemplate =
    "Render mesh remove ignored for mesh {Index}:{Generation}: {Error}";
constexpr const char* MeshAddViolationTemplate =
    "Render mesh add ignored for mesh {Index}:{Generation}: {Error}";

constexpr RenderSceneId SceneA{7, 1, 0};
constexpr RenderSceneId SceneB{7, 2, 0};

RenderInstanceId Instance(uint32 index, uint32 generation = 1) noexcept {
    return RenderInstanceId{SlotHandle{index, generation}};
}

RenderMeshId MeshId(uint32 index, uint32 generation = 1) noexcept {
    return RenderMeshId{SlotHandle{index, generation}};
}

// 위치 stream 하나·section 하나의 메시다(local bounds 중심 (0, 0, 50), 반 크기 50, 반지름 86.6).
struct TestMesh {
    TestMesh() noexcept {
        streams[0].buffer = RenderBufferRef{SlotHandle{0, 1}};
        streams[0].stride = 12;
        sections[0] = RenderMeshSection{0, 36};
        desc.streams = Span<const RenderVertexStreamDesc>(streams, 1);
        desc.indices.buffer = RenderBufferRef{SlotHandle{1, 1}};
        desc.sections = Span<const RenderMeshSection>(sections, 1);
        desc.bounds.center = Vec3d(0.0, 0.0, 50.0);
        desc.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        desc.bounds.sphereRadius = 86.6;
    }

    RenderVertexStreamDesc streams[1];
    RenderMeshSection sections[1];
    RenderMeshDesc desc;
};

// section 하나(머티리얼 없음 — 장면 표만 보는 시험, 23.4절 판정 Skip)인 인스턴스다.
render::RenderInstanceDesc InstanceDesc(RenderMeshId mesh, const Mat4d& localToWorld) noexcept {
    render::RenderInstanceDesc desc;
    desc.mesh = mesh;
    desc.localToWorld = localToWorld;
    desc.actorWorldPosition = localToWorld.GetTranslation();
    desc.sectionMaterials = renderer_test::NullSectionMaterials;
    return desc;
}

RendererFramePacket Packet(RenderSceneId scene) noexcept {
    RendererFramePacket packet;
    packet.scene = scene;
    return packet;
}

// 시험 1: 해제한 index는 CommitReleases 전에는 다시 주지 않고, 그 뒤에는 가장 작은 index부터
// generation을 올려 준다. 이중 해제·stale handle은 InvalidArgument다.
TEST(RenderIdAllocator_PendingReleaseAndSmallestFirst) {
    SystemAllocator allocator;
    RenderIdAllocator ids(allocator);
    const SlotHandle a = ids.Allocate().Value();
    const SlotHandle b = ids.Allocate().Value();
    const SlotHandle c = ids.Allocate().Value();
    CHECK(a == (SlotHandle{0, 1}) && b == (SlotHandle{1, 1}) && c == (SlotHandle{2, 1}));

    REQUIRE(ids.Release(b));
    CHECK(!ids.IsAlive(b));
    CHECK(ids.Release(b).Error() == ErrorCode::InvalidArgument);
    // 보류 중에는 새 index다.
    CHECK(ids.Allocate().Value() == (SlotHandle{3, 1}));
    REQUIRE(ids.CommitReleases());
    CHECK(ids.Allocate().Value() == (SlotHandle{1, 2}));

    REQUIRE(ids.Release(c));
    REQUIRE(ids.Release(a));
    REQUIRE(ids.CommitReleases());
    CHECK(ids.Allocate().Value() == (SlotHandle{0, 2}));
    CHECK(ids.Allocate().Value() == (SlotHandle{2, 2}));
    CHECK(ids.Release(a).Error() == ErrorCode::InvalidArgument);
    CHECK(ids.Release(SlotHandle{}).Error() == ErrorCode::InvalidArgument);
    CHECK(ids.IndexCount() == 4);
}

// 시험 1b: 여러 index를 한 번에 확정하면 할당 가능 목록과 merge돼 작은 index부터 나온다.
// maxGeneration에 닿은 index는 폐기한다.
TEST(RenderIdAllocator_MergeOrderAndRetirement) {
    SystemAllocator allocator;
    RenderIdAllocator ids(allocator, 2);
    SlotHandle handles[6];
    for (SlotHandle& handle : handles) {
        handle = ids.Allocate().Value();
    }

    REQUIRE(ids.Release(handles[4]));
    REQUIRE(ids.Release(handles[1]));
    REQUIRE(ids.Release(handles[5]));
    REQUIRE(ids.CommitReleases());
    REQUIRE(ids.Release(handles[0]));
    REQUIRE(ids.Release(handles[3]));
    REQUIRE(ids.CommitReleases());
    CHECK(ids.Allocate().Value() == (SlotHandle{0, 2}));
    CHECK(ids.Allocate().Value() == (SlotHandle{1, 2}));
    CHECK(ids.Allocate().Value() == (SlotHandle{3, 2}));
    CHECK(ids.Allocate().Value() == (SlotHandle{4, 2}));
    CHECK(ids.Allocate().Value() == (SlotHandle{5, 2}));

    // generation 2(최대)에서 해제한 index 0은 다시 주지 않는다.
    REQUIRE(ids.Release(SlotHandle{0, 2}));
    REQUIRE(ids.CommitReleases());
    CHECK(ids.Allocate().Value() == (SlotHandle{6, 1}));
}

// 시험 2: 같은 packet의 메시 추가 → 인스턴스 추가가 되고, 인스턴스 제거 → 메시 제거가 된다. 같은
// packet에서 제거한 index의 새 generation 추가도 된다(제거가 먼저).
TEST(RenderScene_ApplyOrderWithinPacket) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    TestMesh mesh;

    const RenderMeshAdd meshAdds[] = {{MeshId(0), mesh.desc}};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceDesc(MeshId(0), Mat4d::Identity())}};
    RendererFramePacket first = Packet(SceneA);
    first.changes.meshAdds = meshAdds;
    first.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(first, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(SceneA);
    REQUIRE(scene != nullptr);
    CHECK(scene->IsAlive(Instance(0)));
    CHECK(renderer.Meshes().UserCount(MeshId(0)) == 1);

    // 제거 → 새 generation 추가(같은 index) → 메시 제거 시도(아직 새 인스턴스가 쓴다 → 무시·Error).
    const RenderInstanceId removes[] = {Instance(0)};
    const RenderInstanceAdd readds[] = {
        {Instance(0, 2), InstanceDesc(MeshId(0), Mat4d::Identity())}};
    const RenderMeshId meshRemoves[] = {MeshId(0)};
    RendererFramePacket second = Packet(SceneA);
    second.changes.removes = removes;
    second.changes.adds = readds;
    second.changes.meshRemoves = meshRemoves;
    REQUIRE(renderer.ApplyFrame(second, renderer.FrameNumber() + 1));
    CHECK(!scene->IsAlive(Instance(0)));
    CHECK(scene->IsAlive(Instance(0, 2)));
    CHECK(renderer.Meshes().Contains(MeshId(0)));
    CHECK(renderer.MeshContractViolations() == 1);
    CHECK(logs.Count(LogLevel::Error, MeshRemoveViolationTemplate) == 1);
    CHECK(scene->RemovedRows().Size() == 1 && scene->RemovedRows()[0] == 0);
    CHECK(scene->DirtyRows().Size() == 1 && scene->DirtyRows()[0] == 0);

    // 인스턴스 제거와 메시 제거를 한 packet에 — 메시 제거가 마지막이라 된다.
    const RenderInstanceId lastRemoves[] = {Instance(0, 2)};
    RendererFramePacket third = Packet(SceneA);
    third.changes.removes = lastRemoves;
    third.changes.meshRemoves = meshRemoves;
    REQUIRE(renderer.ApplyFrame(third, renderer.FrameNumber() + 1));
    CHECK(!renderer.Meshes().Contains(MeshId(0)));
    CHECK(scene->LiveCount() == 0);
    CHECK(renderer.FrameNumber() == 3);
    CHECK(scene->ContractViolations() == 0);
}

// 시험 3: 계약 위반 명령은 그 명령만 무시하고 Log Error다 — stale generation 변환·플래그, 없는
// 메시의 추가, 살아 있는 index의 추가, 유한하지 않은 행렬, 잘못된 메시 desc, 없는 메시 제거.
TEST(RenderScene_ContractViolationsAreIgnoredWithError) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    TestMesh mesh;
    TestMesh noPosition;
    noPosition.streams[0].location = 1;

    const RenderMeshAdd meshAdds[] = {{MeshId(0), mesh.desc}, {MeshId(1), noPosition.desc}};
    const Mat4d moved = Mat4d::Translation(Vec3d(10.0, 0.0, 0.0));
    Mat4d notFinite = Mat4d::Identity();
    notFinite.m[12] = NumericLimits<double>::Max() * 2.0;
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceDesc(MeshId(0), Mat4d::Identity())},
                                      {Instance(0), InstanceDesc(MeshId(0), moved)},
                                      {Instance(1), InstanceDesc(MeshId(1), Mat4d::Identity())},
                                      {Instance(2), InstanceDesc(MeshId(0), notFinite)}};
    const RenderInstanceTransform transforms[] = {{Instance(0, 5), moved, Vec3d(), false}};
    const RenderInstanceFlagsUpdate flags[] = {{Instance(3), 0u}};
    const RenderMeshId meshRemoves[] = {MeshId(4)};
    RendererFramePacket packet = Packet(SceneA);
    packet.changes.meshAdds = meshAdds;
    packet.changes.adds = adds;
    packet.changes.transforms = transforms;
    packet.changes.flagUpdates = flags;
    packet.changes.meshRemoves = meshRemoves;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));

    const RenderScene* scene = renderer.FindScene(SceneA);
    REQUIRE(scene != nullptr);
    CHECK(scene->LiveCount() == 1);
    CHECK(scene->LocalToWorld(0) == Mat4d::Identity());
    CHECK(scene->ContractViolations() == 5);
    CHECK(logs.Count(LogLevel::Error, SceneViolationTemplate) == 5);
    CHECK(renderer.MeshContractViolations() == 2);
    CHECK(logs.Count(LogLevel::Error, MeshAddViolationTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, MeshRemoveViolationTemplate) == 1);
    CHECK(!renderer.Meshes().Contains(MeshId(1)));
    CHECK(renderer.Meshes().UserCount(MeshId(0)) == 1);
}

// 시험 4: 이동 프레임은 이전 = 프레임 시작의 현재, 다음 프레임(갱신 없음)은 이전 = 현재로 바꾸고
// 변경 행이다. 그다음 프레임은 변경 행이 아니다. 같은 프레임 두 갱신은 뒤가 이기고 이전은 프레임
// 시작 값, teleport는 그 프레임 동안 이전 = 현재다.
TEST(RenderScene_PreviousTransformFollowsMovedList) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    TestMesh mesh;
    const Mat4d start = Mat4d::Translation(Vec3d(0.0, 0.0, 0.0));
    const Mat4d step1 = Mat4d::Translation(Vec3d(10.0, 0.0, 0.0));
    const Mat4d step2 = Mat4d::Translation(Vec3d(20.0, 0.0, 0.0));
    const Mat4d step3 = Mat4d::Translation(Vec3d(30.0, 0.0, 0.0));

    const RenderMeshAdd meshAdds[] = {{MeshId(0), mesh.desc}};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceDesc(MeshId(0), start)},
                                      {Instance(1), InstanceDesc(MeshId(0), start)}};
    RendererFramePacket added = Packet(SceneA);
    added.changes.meshAdds = meshAdds;
    added.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(added, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(SceneA);
    REQUIRE(scene != nullptr);
    CHECK(scene->PreviousLocalToWorld(0) == start);

    // 프레임 2: 행 0은 두 번 갱신(뒤가 이김, 이전 = 시작), 행 1은 teleport.
    const RenderInstanceTransform moves[] = {{Instance(0), step1, Vec3d(), false},
                                             {Instance(0), step2, Vec3d(), false},
                                             {Instance(1), step3, Vec3d(), true}};
    RendererFramePacket moving = Packet(SceneA);
    moving.changes.transforms = moves;
    REQUIRE(renderer.ApplyFrame(moving, renderer.FrameNumber() + 1));
    CHECK(scene->LocalToWorld(0) == step2);
    CHECK(scene->PreviousLocalToWorld(0) == start);
    CHECK(scene->PreviousLocalToWorld(1) == step3);
    CHECK(scene->DirtyRows().Size() == 2);

    // 프레임 3: 갱신 없음 → 행 0만 이전 = 현재로 바뀌고 변경 행이다(행 1은 이미 같다).
    REQUIRE(renderer.ApplyFrame(Packet(SceneA), renderer.FrameNumber() + 1));
    CHECK(scene->PreviousLocalToWorld(0) == step2);
    CHECK(scene->DirtyRows().Size() == 1 && scene->DirtyRows()[0] == 0);
    CHECK(scene->DirtyFrame(0) == 3);

    // 프레임 4: 변경 없음.
    REQUIRE(renderer.ApplyFrame(Packet(SceneA), renderer.FrameNumber() + 1));
    CHECK(scene->DirtyRows().IsEmpty());

    // 프레임 5–6: teleport 뒤 같은 프레임의 보통 갱신도 이전 = 현재다.
    const RenderInstanceTransform teleportThenMove[] = {{Instance(0), step1, Vec3d(), true},
                                                        {Instance(0), step3, Vec3d(), false}};
    RendererFramePacket teleported = Packet(SceneA);
    teleported.changes.transforms = teleportThenMove;
    REQUIRE(renderer.ApplyFrame(teleported, renderer.FrameNumber() + 1));
    CHECK(scene->LocalToWorld(0) == step3);
    CHECK(scene->PreviousLocalToWorld(0) == step3);
    REQUIRE(renderer.ApplyFrame(Packet(SceneA), renderer.FrameNumber() + 1));
    CHECK(scene->DirtyRows().IsEmpty());
}

// skin 메시(38.5a절 RS12a): 정적 TestMesh에 영향 번호·가중치(location 8·9, 영향 4개)와 본 둘을
// 더한다.
struct SkinnedTestMesh {
    SkinnedTestMesh() noexcept {
        streams[0] = base.streams[0];
        streams[1].buffer = RenderBufferRef{SlotHandle{2, 1}};
        streams[1].stride = 4;
        streams[1].format = graphics::VertexFormat::UByte4;
        streams[1].location = RenderMeshBoneIndicesLocation;
        streams[2].buffer = RenderBufferRef{SlotHandle{3, 1}};
        streams[2].stride = 4;
        streams[2].format = graphics::VertexFormat::UByte4Unorm;
        streams[2].location = RenderMeshBoneWeightsLocation;
        desc = base.desc;
        desc.streams = Span<const RenderVertexStreamDesc>(streams, 3);
        desc.boneCount = 2;
        desc.influencesPerVertex = RenderMeshInfluencesLow;
    }

    TestMesh base;
    RenderVertexStreamDesc streams[3];
    RenderMeshDesc desc;
};

// float 양의 무한대 비트다.
constexpr uint32 FloatInfinityBits = 0x7F80'0000u;

RenderSkinBone SkinBoneWithTranslation(float x) noexcept {
    RenderSkinBone bone;
    bone.columns[0][0] = 1.0f;
    bone.columns[1][1] = 1.0f;
    bone.columns[2][2] = 1.0f;
    bone.columns[0][3] = x;
    return bone;
}

// 시험: skinned 인스턴스(38.5a절 RS12a)는 skin 메시에만 붙고 pose는 본 수가 같아야 한다. 이번
// 프레임 갱신이면 이전 = 직전 현재(처음은 새 값), 갱신이 없는 프레임은 이전 = 현재, teleport는
// 이전 = 새 값이다. skin 레코드는 머리(정수값 float — 현재·이전 첫 원소, 본 수, morph 없음)와 본
// 열 셋을 잇고, 원소가 상한을 넘으면 Unsupported다.
TEST(RenderScene_SkinnedPosesAndRecords) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    TestMesh staticMesh;
    SkinnedTestMesh skinnedMesh;
    const Mat4d place = Mat4d::Translation(Vec3d(0.0, 0.0, 0.0));
    const RenderMeshAdd meshAdds[] = {{MeshId(0), staticMesh.desc}, {MeshId(1), skinnedMesh.desc}};
    render::RenderInstanceDesc skinned = InstanceDesc(MeshId(1), place);
    skinned.kind = RenderInstanceKind::SkinnedMesh;
    render::RenderInstanceDesc wrongMesh = InstanceDesc(MeshId(0), place);
    wrongMesh.kind = RenderInstanceKind::SkinnedMesh;
    const render::RenderInstanceDesc wrongKind = InstanceDesc(MeshId(1), place);
    const RenderInstanceAdd adds[] = {
        {Instance(0), skinned}, {Instance(1), wrongMesh}, {Instance(2), wrongKind}};
    RendererFramePacket added = Packet(SceneA);
    added.changes.meshAdds = meshAdds;
    added.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(added, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(SceneA);
    REQUIRE(scene != nullptr);
    CHECK(scene->IsRowAlive(0) && !scene->IsRowAlive(1) && !scene->IsRowAlive(2));
    CHECK(scene->ContractViolations() == 2);
    CHECK(scene->Kind(0) == RenderInstanceKind::SkinnedMesh);
    CHECK(scene->SkinBones(0).IsEmpty());

    const RenderSkinBone poseA[] = {SkinBoneWithTranslation(1.0f), SkinBoneWithTranslation(2.0f)};
    const RenderSkinBone poseB[] = {SkinBoneWithTranslation(3.0f), SkinBoneWithTranslation(4.0f)};
    const RenderSkinBone poseC[] = {SkinBoneWithTranslation(5.0f), SkinBoneWithTranslation(6.0f)};
    const RenderSkinBone threeBones[] = {SkinBoneWithTranslation(7.0f),
                                         SkinBoneWithTranslation(8.0f),
                                         SkinBoneWithTranslation(9.0f)};
    const auto applyPose = [&](Span<const RenderSkinBone> bones, bool teleport) noexcept {
        const RenderSkinPose poses[] = {{Instance(0), bones, teleport, {}}};
        RendererFramePacket packet = Packet(SceneA);
        packet.changes.skinPoses = poses;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    };

    // pose가 없는 skinned 행은 움직이지 않는다(38.5b절 RS12b).
    CHECK(!scene->IsSkinMoving(0) && !render::IsInstanceMoving(*scene, 0));
    // 첫 pose: 이전 = 새 값(velocity 0 — 움직이지 않음).
    REQUIRE(applyPose(poseA, false));
    CHECK(scene->SkinBones(0)[1].columns[0][3] == 2.0f);
    CHECK(scene->PreviousSkinBones(0, scene->LastFrame())[1].columns[0][3] == 2.0f);
    CHECK(!scene->IsSkinMoving(0) && !render::IsInstanceMoving(*scene, 0));
    // 둘째 pose: 이전 = 직전 현재(움직임 — velocity pass가 그린다).
    REQUIRE(applyPose(poseB, false));
    CHECK(scene->SkinBones(0)[0].columns[0][3] == 3.0f);
    CHECK(scene->PreviousSkinBones(0, scene->LastFrame())[0].columns[0][3] == 1.0f);
    CHECK(scene->IsSkinMoving(0) && render::IsInstanceMoving(*scene, 0));
    // 같은 값을 다시 보내면 이전 = 현재라 움직이지 않는다.
    REQUIRE(applyPose(poseB, false));
    CHECK(!scene->IsSkinMoving(0) && !render::IsInstanceMoving(*scene, 0));
    // 갱신 없는 프레임: 이전 = 현재.
    REQUIRE(renderer.ApplyFrame(Packet(SceneA), renderer.FrameNumber() + 1));
    CHECK(scene->PreviousSkinBones(0, scene->LastFrame())[0].columns[0][3] == 3.0f);
    CHECK(!scene->IsSkinMoving(0) && !render::IsInstanceMoving(*scene, 0));
    // 본 수가 다른 pose는 거부한다(현재는 그대로).
    REQUIRE(applyPose(threeBones, false));
    CHECK(scene->ContractViolations() == 3);
    CHECK(scene->SkinBones(0)[0].columns[0][3] == 3.0f);
    // teleport: 이전 = 새 값(움직이지 않음).
    REQUIRE(applyPose(poseC, true));
    CHECK(scene->PreviousSkinBones(0, scene->LastFrame())[1].columns[0][3] == 6.0f);
    CHECK(!scene->IsSkinMoving(0) && !render::IsInstanceMoving(*scene, 0));

    // 레코드: 행 0 머리 원소 0, 현재 본 첫 원소 1, 이전 본 첫 원소 1 + 2 × 3 = 7, 본 2, morph 없음.
    Array<float> data(allocator);
    Array<uint32> records(allocator);
    render::MorphFrameData morph(allocator);
    REQUIRE(BuildSkinRecords(*scene, renderer.Meshes(), scene->LastFrame(), 1u << 16, 1u << 16,
                             data, records, morph));
    CHECK(morph.jobs.IsEmpty() && morph.weights.IsEmpty() && morph.deltaElements == 0);
    REQUIRE(records.Size() == scene->RowCount());
    CHECK(records[0] == 0);
    const uint32 elements = SkinRecordHeaderElements + 2 * 2 * SkinRecordBoneElements;
    REQUIRE(data.Size() == elements * SkinRecordElementFloats);
    CHECK(data[0] == 1.0f && data[1] == 7.0f && data[2] == 2.0f && data[3] == SkinNoMorph);
    // 현재 본 1의 첫 열 w(원소 1 + 3, 성분 3)와 이전 본 1(teleport — 같은 값)이다.
    CHECK(data[(1 + 3) * SkinRecordElementFloats + 3] == 6.0f);
    CHECK(data[(7 + 3) * SkinRecordElementFloats + 3] == 6.0f);
    // 상한을 넘으면 Unsupported(비운다).
    auto overflow = BuildSkinRecords(*scene, renderer.Meshes(), scene->LastFrame(), elements - 1,
                                     1u << 16, data, records, morph);
    CHECK(!overflow && overflow.Error() == ErrorCode::Unsupported && data.IsEmpty() &&
          records.IsEmpty());
}

// skin 머리의 자리는 행이 살아 있는 동안 바뀌지 않고 지운 자리는 다시 쓴다. 레코드는 머리가 모두
// 앞에 있고 빈 자리의 머리는 0이다. GPU Scene 항목이 자리 + 1을 담는다(Docs/Design/Polyte 8.5절).
TEST(RenderScene_SkinHeadersKeepTheirSlots) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    TestMesh staticMesh;
    SkinnedTestMesh skinnedMesh;
    const Mat4d place = Mat4d::Translation(Vec3d(0.0, 0.0, 0.0));
    const RenderMeshAdd meshAdds[] = {{MeshId(0), staticMesh.desc}, {MeshId(1), skinnedMesh.desc}};
    render::RenderInstanceDesc skinned = InstanceDesc(MeshId(1), place);
    skinned.kind = RenderInstanceKind::SkinnedMesh;
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceDesc(MeshId(0), place)},
                                      {Instance(1), skinned},
                                      {Instance(2), skinned},
                                      {Instance(3), skinned}};
    RendererFramePacket added = Packet(SceneA);
    added.changes.meshAdds = meshAdds;
    added.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(added, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(SceneA);
    REQUIRE(scene != nullptr);
    CHECK(scene->SkinSlot(0) == render::NoSkinSlot);
    CHECK(scene->SkinSlot(1) == 0 && scene->SkinSlot(2) == 1 && scene->SkinSlot(3) == 2);

    const render::RenderInstanceId removed[] = {Instance(2)};
    RendererFramePacket gone = Packet(SceneA);
    gone.changes.removes = removed;
    REQUIRE(renderer.ApplyFrame(gone, renderer.FrameNumber() + 1));
    CHECK(scene->SkinSlot(1) == 0 && scene->SkinSlot(2) == render::NoSkinSlot);
    CHECK(scene->SkinSlot(3) == 2 && scene->SkinSlotCount() == 3);
    Array<float> data(allocator);
    Array<uint32> records(allocator);
    render::MorphFrameData morph(allocator);
    const auto build = [&](uint64 maxElements) noexcept {
        return BuildSkinRecords(*scene, renderer.Meshes(), scene->LastFrame(), maxElements,
                                1u << 16, data, records, morph)
            .IsOk();
    };
    // 머리 셋과 두 행의 본 둘 × 현재·이전 × 열 셋이다.
    constexpr uint32 Elements = 3 + 2 * 2 * 2 * SkinRecordBoneElements;
    REQUIRE(build(Elements));
    REQUIRE(data.Size() == Elements * SkinRecordElementFloats && records.Size() == 4);
    CHECK(records[0] == render::NoSkinRecord && records[1] == 0);
    CHECK(records[2] == render::NoSkinRecord && records[3] == 2);
    CHECK(data[0] == 3.0f && data[1] == 9.0f && data[2] == 2.0f && data[3] == SkinNoMorph);
    CHECK(data[4] == 0.0f && data[5] == 0.0f && data[6] == 0.0f && data[7] == 0.0f);
    CHECK(data[8] == 15.0f && data[9] == 21.0f && data[10] == 2.0f);
    CHECK(!build(Elements - 1));

    REQUIRE(render::BuildEmptySkinRecords(scene->SkinSlotCount(), data));
    REQUIRE(data.Size() == 3 * SkinRecordElementFloats);
    for (const float value : data) {
        CHECK(value == 0.0f);
    }

    shader::ShaderFloat4 entry[render::GpuSceneInstanceFloat4Count];
    render::PackGpuSceneEntry(*scene, 3, renderer.Meshes(), entry);
    CHECK(entry[render::GpuSceneBoundsExtentFloat4].w == 3.0f);
    render::PackGpuSceneEntry(*scene, 0, renderer.Meshes(), entry);
    CHECK(entry[render::GpuSceneBoundsExtentFloat4].w == 0.0f);

    // 같은 번호의 새 인스턴스가 빈 자리를 받는다.
    const RenderInstanceAdd again[] = {{Instance(2, 2), skinned}};
    RendererFramePacket back = Packet(SceneA);
    back.changes.adds = again;
    REQUIRE(renderer.ApplyFrame(back, renderer.FrameNumber() + 1));
    CHECK(scene->SkinSlot(2) == 1 && scene->SkinSlotCount() == 3);
}

// 시험 4c(38.5c절 RS12c): morph 메시 검사, 가중치 적용·거부, 가중치만 바뀐 움직임, 레코드 morph
// 머리·gather 작업, 변화량 상한.
TEST(RenderScene_MorphWeightsAndRecords) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    SkinnedTestMesh morphMesh;
    morphMesh.desc.vertexCount = 4;
    morphMesh.desc.morphTargetCount = 2;
    morphMesh.desc.morphOffsets.buffer = RenderBufferRef{SlotHandle{5, 1}};
    morphMesh.desc.morphEntries.buffer = RenderBufferRef{SlotHandle{6, 1}};
    morphMesh.desc.morphEntries.offset = render::RenderMorphEntryBytes;
    // 정적 메시의 morph, 버퍼 없는 morph 수, 정렬 어긋난 entries 시작은 거부한다.
    TestMesh staticMorph;
    staticMorph.desc.vertexCount = 4;
    staticMorph.desc.morphTargetCount = 1;
    staticMorph.desc.morphOffsets = morphMesh.desc.morphOffsets;
    staticMorph.desc.morphEntries = morphMesh.desc.morphEntries;
    SkinnedTestMesh noBuffers;
    noBuffers.desc.vertexCount = 4;
    noBuffers.desc.morphTargetCount = 1;
    SkinnedTestMesh misaligned;
    misaligned.desc = morphMesh.desc;
    misaligned.desc.streams = Span<const RenderVertexStreamDesc>(misaligned.streams, 3);
    misaligned.desc.morphEntries.offset = 4;
    CHECK(!render::ValidateRenderMeshDesc(staticMorph.desc));
    CHECK(!render::ValidateRenderMeshDesc(noBuffers.desc));
    CHECK(!render::ValidateRenderMeshDesc(misaligned.desc));
    REQUIRE(render::ValidateRenderMeshDesc(morphMesh.desc));

    const Mat4d place = Mat4d::Translation(Vec3d(0.0, 0.0, 0.0));
    const RenderMeshAdd meshAdds[] = {{MeshId(0), morphMesh.desc}};
    render::RenderInstanceDesc skinned = InstanceDesc(MeshId(0), place);
    skinned.kind = RenderInstanceKind::SkinnedMesh;
    const RenderInstanceAdd adds[] = {{Instance(0), skinned}};
    RendererFramePacket added = Packet(SceneA);
    added.changes.meshAdds = meshAdds;
    added.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(added, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(SceneA);
    REQUIRE(scene != nullptr && scene->IsRowAlive(0));
    REQUIRE(renderer.Meshes().Find(MeshId(0))->morphTargetCount == 2);

    const RenderSkinBone pose[] = {SkinBoneWithTranslation(1.0f), SkinBoneWithTranslation(2.0f)};
    const auto applyPose = [&](Span<const float> weights, bool teleport) noexcept {
        const RenderSkinPose poses[] = {{Instance(0), pose, teleport, weights}};
        RendererFramePacket packet = Packet(SceneA);
        packet.changes.skinPoses = poses;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    };
    Array<float> data(allocator);
    Array<uint32> records(allocator);
    render::MorphFrameData morph(allocator);
    const auto build = [&](uint64 maxMorph) noexcept {
        return BuildSkinRecords(*scene, renderer.Meshes(), scene->LastFrame(), 1u << 16, maxMorph,
                                data, records, morph)
            .IsOk();
    };

    // pose가 없으면 가중치는 모두 0 — morph 머리가 없다.
    REQUIRE(build(1u << 16));
    CHECK(data[3] == SkinNoMorph && morph.jobs.IsEmpty());

    // 가중치 수가 다르거나 유한하지 않으면 거부한다.
    const float oneWeight[] = {0.5f};
    const float infinite[] = {0.5f, platform::BitCast<float>(FloatInfinityBits)};
    REQUIRE(applyPose(oneWeight, false));
    REQUIRE(applyPose(infinite, false));
    CHECK(scene->ContractViolations() == 2);
    CHECK(scene->SkinMorphWeights(0).IsEmpty());

    // 첫 pose(0.5, −0.25): 움직이지 않음, gather 작업 하나(현재 = 이전 구간).
    const float first[] = {0.5f, -0.25f};
    REQUIRE(applyPose(first, false));
    CHECK(!scene->IsSkinMoving(0));
    REQUIRE(build(1u << 16));
    // 머리: 현재 본 첫 원소 2(머리 + morph 머리 뒤), 이전 본 2 + 6, 본 2, morph 머리 원소 1.
    CHECK(data[0] == 2.0f && data[1] == 8.0f && data[2] == 2.0f && data[3] == 1.0f);
    // morph 머리: 현재·이전 변화량 첫 uint 0, 정점 수 4.
    CHECK(data[4] == 0.0f && data[5] == 0.0f && data[6] == 4.0f && data[7] == 0.0f);
    REQUIRE(morph.jobs.Size() == 1);
    CHECK(morph.jobs[0].row == 0 && morph.jobs[0].vertexCount == 4 &&
          morph.jobs[0].morphCount == 2 && morph.jobs[0].weightFirst == 0 &&
          morph.jobs[0].deltaFirst == 0);
    CHECK(morph.deltaElements == 4u * render::MorphDeltaUintsPerVertex);
    REQUIRE(morph.weights.Size() == 2);
    CHECK(morph.weights[0] == 0.5f && morph.weights[1] == -0.25f);

    // 가중치만 바꾸면 움직임이고 작업이 둘(이전 구간 따로)이다.
    const float second[] = {0.75f, -0.25f};
    REQUIRE(applyPose(second, false));
    CHECK(scene->IsSkinMoving(0) && render::IsInstanceMoving(*scene, 0));
    REQUIRE(build(1u << 16));
    const uint32 set = 4u * render::MorphDeltaUintsPerVertex;
    CHECK(data[4] == 0.0f && data[5] == static_cast<float>(set));
    REQUIRE(morph.jobs.Size() == 2 && morph.weights.Size() == 4);
    CHECK(morph.weights[0] == 0.75f && morph.weights[2] == 0.5f);
    CHECK(morph.jobs[1].weightFirst == 2 && morph.jobs[1].deltaFirst == set);
    CHECK(morph.deltaElements == 2u * set);
    // 변화량 상한을 넘으면 Unsupported(모두 비운다).
    CHECK(!build(2u * set - 1u) && data.IsEmpty() && records.IsEmpty() && morph.jobs.IsEmpty());

    // teleport면 움직이지 않는다. 0 가중치 둘이면(현재·이전 모두 0) morph 머리가 없다.
    const float zero[] = {0.0f, 0.0f};
    REQUIRE(applyPose(zero, true));
    CHECK(!scene->IsSkinMoving(0));
    REQUIRE(build(1u << 16));
    CHECK(data[3] == SkinNoMorph && morph.jobs.IsEmpty());
}

// 시험 5: 그리기 항목 키는 추가·행렬식 부호가 바뀔 때만 다시 만든다(음수면 Front 컬). world
// bounds는 Core TransformBoxSphereBounds 값이다. 플래그 갱신은 변경 행이다.
TEST(RenderScene_DrawItemCacheAndWorldBounds) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial material(allocator, {});
    REQUIRE(material.ready);
    const render::RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, material.Desc()}};
    TestMesh mesh;
    const Mat4d placed =
        Mat4d::Scale(Vec3d(2.0, 2.0, 2.0)) * Mat4d::Translation(Vec3d(100.0, 0.0, 0.0));

    const RenderMeshAdd meshAdds[] = {{MeshId(0), mesh.desc}};
    render::RenderInstanceDesc drawn = InstanceDesc(MeshId(0), placed);
    drawn.sectionMaterials = renderer_test::DrawSectionMaterials;
    const RenderInstanceAdd adds[] = {{Instance(0), drawn}};
    RendererFramePacket added = Packet(SceneA);
    added.changes.materialAdds = materialAdds;
    added.changes.meshAdds = meshAdds;
    added.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(added, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(SceneA);
    REQUIRE(scene != nullptr);
    // 추가 한 번 + 머티리얼 추가 뒤 다시 만들기 한 번(23.4절 — 바뀐 머티리얼을 쓰는 행).
    CHECK(scene->DrawItemRebuilds() == 2);
    // Draw section 하나: 위치 전용 depth·velocity·base pass·그림자 depth·Wireframe·HitProxy 순
    // (23.4절 개정 32, 26.5절, 42.5c절 RN6c — WPO가 아니라 머티리얼 없음·컬 없음, 49.4절 SP-RN2a).
    REQUIRE(scene->DrawItems(0).Size() == 6);
    CHECK(scene->DrawItems(0)[4] ==
          (render::DrawItemKey{
              render::MeshPass::Wireframe, MeshId(0), graphics::CullMode::None, {}, 0}));
    CHECK(scene->DrawItems(0)[3].pass == render::MeshPass::ShadowDepth);
    CHECK(scene->DrawItems(0)[0] ==
          (render::DrawItemKey{
              render::MeshPass::PositionDepth, MeshId(0), graphics::CullMode::Back, {}, 0}));
    CHECK(scene->DrawItems(0)[1].pass == render::MeshPass::Velocity);
    CHECK(scene->DrawItems(0)[2] ==
          (render::DrawItemKey{render::MeshPass::BasePass, MeshId(0), graphics::CullMode::Back,
                               renderer_test::DrawMaterialId, 0}));

    const BoxSphereBounds<double>& bounds = scene->WorldBounds(0);
    CHECK(bounds.origin == Vec3d(100.0, 0.0, 100.0));
    CHECK(bounds.boxExtent == Vec3d(100.0, 100.0, 100.0));
    CHECK(bounds.sphereRadius == 173.2);

    // 같은 부호 이동은 다시 만들지 않는다.
    const RenderInstanceTransform same[] = {
        {Instance(0), Mat4d::Translation(Vec3d(5.0, 0.0, 0.0)), Vec3d(), false}};
    RendererFramePacket moved = Packet(SceneA);
    moved.changes.transforms = same;
    REQUIRE(renderer.ApplyFrame(moved, renderer.FrameNumber() + 1));
    CHECK(scene->DrawItemRebuilds() == 2);

    // 음수 행렬식(x 반전)은 Front로 다시 만든다.
    const RenderInstanceTransform mirrored[] = {
        {Instance(0), Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)), Vec3d(), false}};
    RendererFramePacket flipped = Packet(SceneA);
    flipped.changes.transforms = mirrored;
    REQUIRE(renderer.ApplyFrame(flipped, renderer.FrameNumber() + 1));
    CHECK(scene->NegativeDeterminant(0));
    CHECK(scene->DrawItemRebuilds() == 3);
    CHECK(scene->DrawItems(0)[0].cull == graphics::CullMode::Front);

    const RenderInstanceFlagsUpdate flags[] = {{Instance(0), render::RenderInstanceCastShadow}};
    RendererFramePacket flagged = Packet(SceneA);
    flagged.changes.flagUpdates = flags;
    REQUIRE(renderer.ApplyFrame(flagged, renderer.FrameNumber() + 1));
    CHECK(scene->Flags(0) == render::RenderInstanceCastShadow);
    CHECK(scene->DirtyRows().Size() == 1);
}

// 시험 6: 장면 id마다 따로다. 장면을 버리면 메시 사용자 수가 내려가 메시를 지울 수 있다.
TEST(Renderer_ScenesAreSeparatedById) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    TestMesh mesh;
    const RenderMeshAdd meshAdds[] = {{MeshId(0), mesh.desc}};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceDesc(MeshId(0), Mat4d::Identity())}};
    RendererFramePacket a = Packet(SceneA);
    a.changes.meshAdds = meshAdds;
    a.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(a, renderer.FrameNumber() + 1));
    RendererFramePacket b = Packet(SceneB);
    b.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(b, renderer.FrameNumber() + 1));
    CHECK(renderer.FindScene(SceneA)->IsAlive(Instance(0)));
    CHECK(renderer.FindScene(SceneB)->IsAlive(Instance(0)));
    CHECK(renderer.Meshes().UserCount(MeshId(0)) == 2);

    REQUIRE(renderer.RemoveScene(SceneA));
    CHECK(renderer.FindScene(SceneA) == nullptr);
    CHECK(renderer.RemoveScene(SceneA).Error() == ErrorCode::NotFound);
    REQUIRE(renderer.RemoveScene(SceneB));
    const RenderMeshId meshRemoves[] = {MeshId(0)};
    RendererFramePacket removed = Packet(SceneA);
    removed.changes.meshRemoves = meshRemoves;
    REQUIRE(renderer.ApplyFrame(removed, renderer.FrameNumber() + 1));
    CHECK(renderer.Meshes().LiveCount() == 0);
}

// 시험 7: 같은 packet 열을 두 렌더러에 주면 프레임마다 같은 변경 행·제거 행·칸이다(완료 기준 (a)의
// 장면 부분 — 장치 호출 열은 RS0a2c·d).
TEST(Renderer_SamePacketsSameSceneState) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer first(allocator, {&scheduler, render::DefaultFrameSlots});
    Renderer second(allocator, {&scheduler, render::DefaultFrameSlots});
    TestMesh mesh;
    const RenderMeshAdd meshAdds[] = {{MeshId(0), mesh.desc}};

    // 결정적 의사 난수(LCG)로 추가·이동·제거를 섞는다.
    uint64 state = 12345;
    const auto next = [&state]() noexcept {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32>(state >> 33);
    };

    constexpr uint32 Slots = 32;
    uint32 generations[Slots] = {};
    bool live[Slots] = {};
    for (uint32 frame = 0; frame < 40; ++frame) {
        RenderInstanceAdd adds[Slots];
        RenderInstanceId removes[Slots];
        RenderInstanceTransform transforms[Slots];
        RenderInstanceFlagsUpdate flags[Slots];
        uint32 addCount = 0;
        uint32 removeCount = 0;
        uint32 transformCount = 0;
        uint32 flagCount = 0;
        for (uint32 slot = 0; slot < Slots; ++slot) {
            const uint32 roll = next() % 6;
            const Mat4d at =
                Mat4d::Translation(Vec3d(static_cast<double>(next() % 1000), 0.0, 0.0));
            if (!live[slot] && roll == 0) {
                ++generations[slot];
                adds[addCount++] = {Instance(slot, generations[slot]), InstanceDesc(MeshId(0), at)};
                live[slot] = true;
            } else if (live[slot] && roll == 1) {
                removes[removeCount++] = Instance(slot, generations[slot]);
                live[slot] = false;
            } else if (live[slot] && (roll == 2 || roll == 3)) {
                // 음수 scale(행렬식 부호)과 teleport를 섞는다.
                const Mat4d placed = roll == 3 ? Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) * at : at;
                transforms[transformCount++] = {Instance(slot, generations[slot]), placed, Vec3d(),
                                                (next() % 3) == 0};
            } else if (live[slot] && roll == 4) {
                flags[flagCount++] = {Instance(slot, generations[slot]), next() % 8};
            }
        }

        RendererFramePacket packet = Packet(SceneA);
        if (frame == 0) {
            packet.changes.meshAdds = meshAdds;
        }

        packet.changes.adds = Span<const RenderInstanceAdd>(adds, addCount);
        packet.changes.removes = Span<const RenderInstanceId>(removes, removeCount);
        packet.changes.transforms = Span<const RenderInstanceTransform>(transforms, transformCount);
        packet.changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(flags, flagCount);
        REQUIRE(first.ApplyFrame(packet, first.FrameNumber() + 1));
        REQUIRE(second.ApplyFrame(packet, second.FrameNumber() + 1));

        const RenderScene* a = first.FindScene(SceneA);
        const RenderScene* b = second.FindScene(SceneA);
        REQUIRE(a->DirtyRows().Size() == b->DirtyRows().Size());
        REQUIRE(a->RemovedRows().Size() == b->RemovedRows().Size());
        for (usize index = 0; index < a->RemovedRows().Size(); ++index) {
            CHECK(a->RemovedRows()[index] == b->RemovedRows()[index]);
        }

        for (usize index = 0; index < a->DirtyRows().Size(); ++index) {
            CHECK(a->DirtyRows()[index] == b->DirtyRows()[index]);
            if (index > 0) {
                CHECK(a->DirtyRows()[index - 1] < a->DirtyRows()[index]);
            }
        }

        for (uint32 row = 0; row < a->RowCount(); ++row) {
            CHECK(a->IsRowAlive(row) == b->IsRowAlive(row));
            CHECK(a->LocalToWorld(row) == b->LocalToWorld(row));
            CHECK(a->PreviousLocalToWorld(row) == b->PreviousLocalToWorld(row));
            CHECK(a->Flags(row) == b->Flags(row));
            CHECK(a->DirtyFrame(row) == b->DirtyFrame(row));
            CHECK(a->WorldBounds(row).origin == b->WorldBounds(row).origin);
            CHECK(a->WorldBounds(row).boxExtent == b->WorldBounds(row).boxExtent);
            CHECK(a->WorldBounds(row).sphereRadius == b->WorldBounds(row).sphereRadius);
            REQUIRE(a->DrawItems(row).Size() == b->DrawItems(row).Size());
            for (usize item = 0; item < a->DrawItems(row).Size(); ++item) {
                CHECK(a->DrawItems(row)[item] == b->DrawItems(row)[item]);
            }
        }

        CHECK(a->ContractViolations() == 0);
    }
}

// 시험 8: 같은 packet의 추가 -> 변환은 이전 = 추가 값(UE식), 제거 -> 변환·플래그는 위반, stale
// generation 플래그는 위반, RenderIdIndexLimit 이상 index 추가는 행을 늘리지 않고 위반이다. 메시는
// 같은 packet 중복 추가(AlreadyExists)·옛 generation 재추가(StaleHandle)·다른 장면이 쓰는 메시
// 제거(Busy)가 위반이다.
TEST(RenderScene_SamePacketCommandsAndLimits) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    TestMesh mesh;
    const Mat4d start = Mat4d::Translation(Vec3d(1.0, 0.0, 0.0));
    const Mat4d moved = Mat4d::Translation(Vec3d(2.0, 0.0, 0.0));

    const RenderMeshAdd meshAdds[] = {{MeshId(0), mesh.desc}, {MeshId(0), mesh.desc}};
    const RenderInstanceAdd adds[] = {
        {Instance(0), InstanceDesc(MeshId(0), start)},
        {Instance(1), InstanceDesc(MeshId(0), start)},
        {Instance(render::RenderIdIndexLimit), InstanceDesc(MeshId(0), start)}};
    const RenderInstanceTransform transforms[] = {{Instance(0), moved, Vec3d(), false}};
    RendererFramePacket first = Packet(SceneA);
    first.changes.meshAdds = meshAdds;
    first.changes.adds = adds;
    first.changes.transforms = transforms;
    REQUIRE(renderer.ApplyFrame(first, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(SceneA);
    REQUIRE(scene != nullptr);
    CHECK(scene->RowCount() == 2);
    CHECK(scene->LocalToWorld(0) == moved);
    CHECK(scene->PreviousLocalToWorld(0) == start);
    CHECK(scene->ContractViolations() == 1);
    CHECK(renderer.MeshContractViolations() == 1);

    // 제거 -> 같은 id 변환·플래그(위반 둘), stale generation 플래그(위반 하나).
    const RenderInstanceId removes[] = {Instance(1)};
    const RenderInstanceTransform removedMove[] = {{Instance(1), moved, Vec3d(), false}};
    const RenderInstanceFlagsUpdate flags[] = {{Instance(1), 0u}, {Instance(0, 7), 0u}};
    RendererFramePacket second = Packet(SceneA);
    second.changes.removes = removes;
    second.changes.transforms = removedMove;
    second.changes.flagUpdates = flags;
    REQUIRE(renderer.ApplyFrame(second, renderer.FrameNumber() + 1));
    CHECK(scene->ContractViolations() == 4);
    CHECK(logs.Count(LogLevel::Error, SceneViolationTemplate) == 4);

    // 다른 장면이 메시를 쓰면 지울 수 없고, 옛 generation 재추가는 StaleHandle이다.
    const RenderInstanceAdd otherAdds[] = {{Instance(0), InstanceDesc(MeshId(0), start)}};
    const RenderInstanceId sceneARemoves[] = {Instance(0)};
    const RenderMeshId meshRemoves[] = {MeshId(0)};
    RendererFramePacket other = Packet(SceneB);
    other.changes.adds = otherAdds;
    REQUIRE(renderer.ApplyFrame(other, renderer.FrameNumber() + 1));
    RendererFramePacket third = Packet(SceneA);
    third.changes.removes = sceneARemoves;
    third.changes.meshRemoves = meshRemoves;
    REQUIRE(renderer.ApplyFrame(third, renderer.FrameNumber() + 1));
    CHECK(renderer.Meshes().Contains(MeshId(0)));
    CHECK(renderer.MeshContractViolations() == 2);
    REQUIRE(renderer.RemoveScene(SceneB));
    RendererFramePacket fourth = Packet(SceneA);
    fourth.changes.meshRemoves = meshRemoves;
    REQUIRE(renderer.ApplyFrame(fourth, renderer.FrameNumber() + 1));
    CHECK(!renderer.Meshes().Contains(MeshId(0)));
    const RenderMeshAdd staleAdd[] = {{MeshId(0, 1), mesh.desc}};
    RendererFramePacket fifth = Packet(SceneA);
    fifth.changes.meshAdds = staleAdd;
    REQUIRE(renderer.ApplyFrame(fifth, renderer.FrameNumber() + 1));
    CHECK(!renderer.Meshes().Contains(MeshId(0, 1)));
    CHECK(renderer.MeshContractViolations() == 3);
    CHECK(logs.Count(LogLevel::Error, MeshAddViolationTemplate) == 2);
    CHECK(logs.Count(LogLevel::Error, MeshRemoveViolationTemplate) == 1);
}

// 시험 9: 이동한 다음 프레임에 지우고 다시 추가한 행은 직전 이동 목록에 남아도 오염되지 않는다(이전
// = 추가 값, 그다음 프레임 변경 행 아님).
TEST(RenderScene_MovedRowRemovedAndReaddedStaysClean) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    TestMesh mesh;
    const Mat4d start = Mat4d::Translation(Vec3d(1.0, 0.0, 0.0));
    const Mat4d moved = Mat4d::Translation(Vec3d(2.0, 0.0, 0.0));
    const Mat4d readded = Mat4d::Translation(Vec3d(3.0, 0.0, 0.0));
    const RenderMeshAdd meshAdds[] = {{MeshId(0), mesh.desc}};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceDesc(MeshId(0), start)}};
    RendererFramePacket first = Packet(SceneA);
    first.changes.meshAdds = meshAdds;
    first.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(first, renderer.FrameNumber() + 1));

    const RenderInstanceTransform transforms[] = {{Instance(0), moved, Vec3d(), false}};
    RendererFramePacket second = Packet(SceneA);
    second.changes.transforms = transforms;
    REQUIRE(renderer.ApplyFrame(second, renderer.FrameNumber() + 1));

    const RenderInstanceId removes[] = {Instance(0)};
    const RenderInstanceAdd readds[] = {{Instance(0, 2), InstanceDesc(MeshId(0), readded)}};
    RendererFramePacket third = Packet(SceneA);
    third.changes.removes = removes;
    third.changes.adds = readds;
    REQUIRE(renderer.ApplyFrame(third, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(SceneA);
    CHECK(scene->LocalToWorld(0) == readded);
    CHECK(scene->PreviousLocalToWorld(0) == readded);
    CHECK(scene->DirtyRows().Size() == 1);
    REQUIRE(renderer.ApplyFrame(Packet(SceneA), renderer.FrameNumber() + 1));
    CHECK(scene->DirtyRows().IsEmpty());
}

// 시험 10: 장면 적용 frame은 1부터 단조 증가해야 한다(0·같은 번호·작은 번호는 InvalidArgument이고
// 장면은 그대로다).
TEST(RenderScene_FrameNumberMustIncrease) {
    SystemAllocator allocator;
    render::RenderMeshTable meshes(allocator);
    renderer_test::ReadyMaterials materials(allocator);
    REQUIRE(materials.ready);
    RenderScene scene(allocator, SceneA);
    TestMesh mesh;
    REQUIRE(meshes.Add(MeshId(0), mesh.desc));
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceDesc(MeshId(0), Mat4d::Identity())}};
    render::SceneChangeList changes;
    changes.adds = adds;
    CHECK(scene.ApplyInstanceChanges(changes, meshes, materials, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.LiveCount() == 0);
    REQUIRE(scene.ApplyInstanceChanges(changes, meshes, materials, 2));
    CHECK(scene.ApplyInstanceChanges(render::SceneChangeList{}, meshes, materials, 2).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.ApplyInstanceChanges(render::SceneChangeList{}, meshes, materials, 1).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.DirtyRows().Size() == 1);
    REQUIRE(scene.ApplyInstanceChanges(render::SceneChangeList{}, meshes, materials, 3));
    scene.Clear(meshes, materials);
    CHECK(meshes.UserCount(MeshId(0)) == 0);
}

// 시험 11(22.9.2절): ApplyFrame의 프레임 번호는 lane 프레임 번호다. 같은 lane 프레임에 장면 여럿을
// 적용할 수 있고(장면마다 단조 증가), 그 장면의 직전 번호 이하는 InvalidArgument이며 메시 추가도
// 하지 않는다.
TEST(Renderer_FrameNumberIsLaneFrame) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    TestMesh mesh;
    // 0은 잘못된 번호다 — 장면을 만들지 않는다.
    CHECK(renderer.ApplyFrame(Packet(SceneA), 0).Error() == ErrorCode::InvalidArgument);
    CHECK(renderer.FindScene(SceneA) == nullptr);
    REQUIRE(renderer.ApplyFrame(Packet(SceneA), 5));
    REQUIRE(renderer.ApplyFrame(Packet(SceneB), 5));
    CHECK(renderer.LastScene() == SceneB);
    CHECK(renderer.FrameNumber() == 5);

    const RenderMeshAdd meshAdds[] = {{MeshId(0), mesh.desc}};
    RendererFramePacket stale = Packet(SceneA);
    stale.changes.meshAdds = meshAdds;
    CHECK(renderer.ApplyFrame(stale, 5).Error() == ErrorCode::InvalidArgument);
    CHECK(renderer.ApplyFrame(stale, 4).Error() == ErrorCode::InvalidArgument);
    CHECK(!renderer.Meshes().Contains(MeshId(0)));
    REQUIRE(renderer.ApplyFrame(stale, 7));
    CHECK(renderer.Meshes().Contains(MeshId(0)));
    CHECK(renderer.FindScene(SceneA)->LastFrame() == 7);
}

// 그림자 캐시의 정적·움직임 분류(43.5c절 BW3a — UE often moving)다: 플래그 없는 정적 메시만
// 정적이고, RenderInstanceMovable과 skinned 인스턴스는 자주 움직이는 물체다.
TEST(RenderScene_ShadowCasterOftenMoving) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    TestMesh staticMesh;
    SkinnedTestMesh skinnedMesh;
    const Mat4d place = Mat4d::Translation(Vec3d(0.0, 0.0, 0.0));
    const RenderMeshAdd meshAdds[] = {{MeshId(0), staticMesh.desc}, {MeshId(1), skinnedMesh.desc}};
    const render::RenderInstanceDesc fixed = InstanceDesc(MeshId(0), place);
    render::RenderInstanceDesc movable = InstanceDesc(MeshId(0), place);
    movable.flags |= render::RenderInstanceMovable;
    render::RenderInstanceDesc skinned = InstanceDesc(MeshId(1), place);
    skinned.kind = RenderInstanceKind::SkinnedMesh;
    const RenderInstanceAdd adds[] = {
        {Instance(0), fixed}, {Instance(1), movable}, {Instance(2), skinned}};
    RendererFramePacket added = Packet(SceneA);
    added.changes.meshAdds = meshAdds;
    added.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(added, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(SceneA);
    REQUIRE(scene != nullptr);
    REQUIRE(scene->IsRowAlive(0) && scene->IsRowAlive(1) && scene->IsRowAlive(2));
    CHECK(!render::ShadowCasterOftenMoving(*scene, 0));
    CHECK(render::ShadowCasterOftenMoving(*scene, 1));
    CHECK(render::ShadowCasterOftenMoving(*scene, 2));
}

// 모양 변경 프레임(43.5c절 BW3a — 그림자 캐시 정적 시전 서명)은 추가·변환·section 머티리얼
// 배정에서 오른다. 직전 이동 행의 이전 = 현재 맞춤은 변경 행이지만 velocity만 바뀌어 오르지 않는다.
// 머티리얼 배정은 GPU 항목이 그대로라(최대 WPO 변위가 같다) 변경 프레임을 바꾸지 않는다.
TEST(RenderScene_ShapeFrameSkipsPreviousTransformSync) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial material(allocator, {});
    REQUIRE(material.ready);
    const render::RenderMaterialId otherMaterial{SlotHandle{1, 1}};
    const render::RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, material.Desc()}, {otherMaterial, material.Desc()}};
    TestMesh mesh;
    const RenderMeshAdd meshAdds[] = {{MeshId(0), mesh.desc}};
    render::RenderInstanceDesc drawn =
        InstanceDesc(MeshId(0), Mat4d::Translation(Vec3d(0.0, 0.0, 0.0)));
    drawn.sectionMaterials = renderer_test::DrawSectionMaterials;
    const RenderInstanceAdd adds[] = {{Instance(0), drawn}};
    RendererFramePacket added = Packet(SceneA);
    added.changes.materialAdds = materialAdds;
    added.changes.meshAdds = meshAdds;
    added.changes.adds = adds;
    const uint64 addedFrame = renderer.FrameNumber() + 1;
    REQUIRE(renderer.ApplyFrame(added, addedFrame));
    const RenderScene* scene = renderer.FindScene(SceneA);
    REQUIRE(scene != nullptr);
    CHECK(scene->ShapeFrame(0) == addedFrame);
    CHECK(scene->DirtyFrame(0) == addedFrame);

    const RenderInstanceTransform moves[] = {
        {Instance(0), Mat4d::Translation(Vec3d(10.0, 0.0, 0.0)), Vec3d(), false}};
    RendererFramePacket moving = Packet(SceneA);
    moving.changes.transforms = moves;
    const uint64 movedFrame = addedFrame + 1;
    REQUIRE(renderer.ApplyFrame(moving, movedFrame));
    CHECK(scene->ShapeFrame(0) == movedFrame);

    // 갱신 없는 다음 프레임: 이전 = 현재 맞춤으로 변경 행이 되지만 모양은 그대로다.
    const uint64 syncFrame = movedFrame + 1;
    REQUIRE(renderer.ApplyFrame(Packet(SceneA), syncFrame));
    CHECK(scene->DirtyFrame(0) == syncFrame);
    CHECK(scene->ShapeFrame(0) == movedFrame);

    const render::RenderMaterialAssignment assignments[] = {{Instance(0), 0, otherMaterial}};
    RendererFramePacket assigned = Packet(SceneA);
    assigned.changes.materialAssignments = assignments;
    const uint64 assignedFrame = syncFrame + 1;
    REQUIRE(renderer.ApplyFrame(assigned, assignedFrame));
    CHECK(scene->ShapeFrame(0) == assignedFrame);
    CHECK(scene->DirtyFrame(0) == syncFrame);
}

} // namespace render_scene_tests_file
