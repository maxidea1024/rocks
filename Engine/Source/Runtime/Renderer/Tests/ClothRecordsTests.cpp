#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/ClothRecords.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/SkinRecords.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// RS12e1 시험이다(Docs/Design/Renderer 38.5e절 — 천 CX8b1): 메시 표 천 섹션 검사, 장면 천 갱신
// 적용·거부·끔·이전 값·움직임, 천 섹션 레코드 묶음·변형 작업·넘침.
using namespace rocks;

namespace cloth_records_tests_file {

using render::BuildClothRecords;
using render::BuildSkinRecords;
using render::ClothFrameData;
using render::ClothNoData;
using render::RenderBufferRef;
using render::RenderClothData;
using render::RenderClothSlot;
using render::RenderClothUpdate;
using render::Renderer;
using render::RendererFramePacket;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderInstanceKind;
using render::RenderMaterialId;
using render::RenderMeshAdd;
using render::RenderMeshClothSection;
using render::RenderMeshDesc;
using render::RenderMeshId;
using render::RenderMeshSection;
using render::RenderScene;
using render::RenderSceneId;
using render::RenderSkinBone;
using render::RenderVertexStreamDesc;
using render::SkinRecordElementFloats;

constexpr RenderSceneId ClothScene{9, 1, 0};
constexpr uint32 ClothDataIndex = 3;
constexpr uint32 ClothSimVertices = 3;
constexpr uint32 FloatNanBits = 0x7FC0'0000u;

RenderInstanceId ClothInstance(uint32 index) noexcept {
    return RenderInstanceId{SlotHandle{index, 1}};
}

RenderMeshId ClothMeshId(uint32 index) noexcept {
    return RenderMeshId{SlotHandle{index, 1}};
}

// skin 메시(본 둘·영향 넷, 정점 8, section 둘)와 section 1(정점 4–7)의 천 섹션이다.
struct ClothTestMesh {
    ClothTestMesh() noexcept {
        streams[0].buffer = RenderBufferRef{SlotHandle{0, 1}};
        streams[0].stride = 12;
        streams[1].buffer = RenderBufferRef{SlotHandle{2, 1}};
        streams[1].stride = 4;
        streams[1].format = graphics::VertexFormat::UByte4;
        streams[1].location = render::RenderMeshBoneIndicesLocation;
        streams[2].buffer = RenderBufferRef{SlotHandle{3, 1}};
        streams[2].stride = 4;
        streams[2].format = graphics::VertexFormat::UByte4Unorm;
        streams[2].location = render::RenderMeshBoneWeightsLocation;
        sections[0] = RenderMeshSection{0, 36};
        sections[1] = RenderMeshSection{36, 36};
        cloth[0].section = 1;
        cloth[0].dataIndex = ClothDataIndex;
        cloth[0].firstVertex = 4;
        cloth[0].vertexCount = 4;
        cloth[0].requiredSimVertices = ClothSimVertices;
        cloth[0].mappingsBuffer = RenderBufferRef{SlotHandle{7, 1}};
        cloth[0].mappingsOffset = render::RenderClothMappingBytes;
        desc.streams = Span<const RenderVertexStreamDesc>(streams, 3);
        desc.indices.buffer = RenderBufferRef{SlotHandle{1, 1}};
        desc.sections = Span<const RenderMeshSection>(sections, 2);
        desc.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        desc.bounds.sphereRadius = 86.6;
        desc.vertexCount = 8;
        desc.boneCount = 2;
        desc.influencesPerVertex = render::RenderMeshInfluencesLow;
        desc.clothSections = Span<const RenderMeshClothSection>(cloth, 1);
    }

    RenderVertexStreamDesc streams[3];
    RenderMeshSection sections[2];
    RenderMeshClothSection cloth[2];
    RenderMeshDesc desc;
};

const RenderMaterialId TwoNullMaterials[2] = {RenderMaterialId{}, RenderMaterialId{}};

render::RenderInstanceDesc ClothInstanceDesc(RenderMeshId mesh) noexcept {
    render::RenderInstanceDesc desc;
    desc.mesh = mesh;
    desc.kind = RenderInstanceKind::SkinnedMesh;
    desc.sectionMaterials = TwoNullMaterials;
    return desc;
}

RendererFramePacket ClothPacket() noexcept {
    RendererFramePacket packet;
    packet.scene = ClothScene;
    return packet;
}

// x만큼 옮기는 clothToLocal이다.
RenderSkinBone ClothTranslation(float x) noexcept {
    RenderSkinBone bone;
    bone.columns[0][0] = 1.0f;
    bone.columns[1][1] = 1.0f;
    bone.columns[2][2] = 1.0f;
    bone.columns[0][3] = x;
    return bone;
}

// 시뮬레이션 정점 셋(위치 x = base + 번호, 법선 +Z)이다.
struct ClothValues {
    explicit ClothValues(float base, usize vertices = ClothSimVertices) noexcept : count(vertices) {
        for (usize index = 0; index < vertices; ++index) {
            positions[index] = Vec3(base + static_cast<float>(index), 0.0f, 0.0f);
            normals[index] = Vec3(0.0f, 0.0f, 1.0f);
        }
    }

    RenderClothData Data(uint32 dataIndex = ClothDataIndex) const noexcept {
        RenderClothData data;
        data.dataIndex = dataIndex;
        data.positions = Span<const Vec3>(positions, count);
        data.normals = Span<const Vec3>(normals, count);
        data.clothToLocal = ClothTranslation(0.0f);
        return data;
    }

    Vec3 positions[4];
    Vec3 normals[4];
    usize count;
};

// 메시 표: 천 섹션 계약의 거부 조건마다 InvalidArgument이고, 추가는 천 섹션을 복사한다.
TEST(RenderMeshTable_ClothSectionsAreValidated) {
    ClothTestMesh valid;
    REQUIRE(render::ValidateRenderMeshDesc(valid.desc));

    const auto rejects = [](void (*mutate)(ClothTestMesh&)) noexcept {
        ClothTestMesh mesh;
        mutate(mesh);
        return !render::ValidateRenderMeshDesc(mesh.desc);
    };
    // 정적 메시(본·영향 stream 없음)의 천 섹션.
    CHECK(rejects([](ClothTestMesh& mesh) noexcept {
        mesh.desc.boneCount = 0;
        mesh.desc.influencesPerVertex = 0;
        mesh.desc.streams = Span<const RenderVertexStreamDesc>(mesh.streams, 1);
    }));
    CHECK(rejects([](ClothTestMesh& mesh) noexcept { mesh.desc.vertexCount = 0; }));
    CHECK(rejects([](ClothTestMesh& mesh) noexcept { mesh.cloth[0].section = 2; }));
    // section 순서(같은 번호 둘)와 dataIndex 중복.
    CHECK(rejects([](ClothTestMesh& mesh) noexcept {
        mesh.cloth[1] = mesh.cloth[0];
        mesh.cloth[1].dataIndex = ClothDataIndex + 1;
        mesh.desc.clothSections = Span<const RenderMeshClothSection>(mesh.cloth, 2);
    }));
    CHECK(rejects([](ClothTestMesh& mesh) noexcept {
        mesh.cloth[1] = mesh.cloth[0];
        mesh.cloth[0].section = 0;
        mesh.desc.clothSections = Span<const RenderMeshClothSection>(mesh.cloth, 2);
    }));
    CHECK(rejects([](ClothTestMesh& mesh) noexcept { mesh.cloth[0].influenceCount = 2; }));
    CHECK(rejects([](ClothTestMesh& mesh) noexcept { mesh.cloth[0].vertexCount = 0; }));
    CHECK(rejects([](ClothTestMesh& mesh) noexcept { mesh.cloth[0].firstVertex = 5; }));
    CHECK(rejects([](ClothTestMesh& mesh) noexcept { mesh.cloth[0].requiredSimVertices = 0; }));
    CHECK(rejects([](ClothTestMesh& mesh) noexcept { mesh.cloth[0].mappingsBuffer = {}; }));
    CHECK(rejects([](ClothTestMesh& mesh) noexcept { mesh.cloth[0].mappingsOffset = 2; }));
    // 영향 다섯·두 섹션(section 엄격 증가, dataIndex 다름)은 받는다.
    ClothTestMesh two;
    two.cloth[0].influenceCount = render::RenderClothInfluencesMultiple;
    two.cloth[1] = two.cloth[0];
    two.cloth[0].section = 0;
    two.cloth[0].firstVertex = 0;
    two.cloth[1].dataIndex = ClothDataIndex + 1;
    two.desc.clothSections = Span<const RenderMeshClothSection>(two.cloth, 2);
    CHECK(render::ValidateRenderMeshDesc(two.desc));

    SystemAllocator allocator;
    render::RenderMeshTable table(allocator);
    REQUIRE(table.Add(ClothMeshId(0), two.desc));
    const render::RenderMesh* mesh = table.Find(ClothMeshId(0));
    REQUIRE(mesh != nullptr && mesh->clothSections.Size() == 2);
    CHECK(mesh->clothSections[1].dataIndex == ClothDataIndex + 1 &&
          mesh->clothSections[1].mappingsOffset == render::RenderClothMappingBytes);
}

// 천도 정점의 움직임이다. 캐시 방식이 Rigid면 가상 그림자가 보는 번호는 오르지 않는다. 메시가
// 바뀌면 오른다(Docs/Design/VirtualShadows 13.3절).
TEST(RenderScene_ClothMotionAndShadowCacheBehavior) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    ClothTestMesh clothMesh;
    const RenderMeshAdd meshAdds[] = {{ClothMeshId(0), clothMesh.desc}};
    RenderInstanceAdd adds[] = {{ClothInstance(0), ClothInstanceDesc(ClothMeshId(0))},
                                {ClothInstance(1), ClothInstanceDesc(ClothMeshId(0))}};
    adds[1].desc.shadowCacheBehavior = render::RenderShadowCacheBehavior::Rigid;
    RendererFramePacket added = ClothPacket();
    added.changes.meshAdds = meshAdds;
    added.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(added, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(ClothScene);
    REQUIRE(scene != nullptr && scene->ShadowShapeFrame(1) == scene->LastFrame());

    const ClothValues values(10.0f);
    const RenderClothData data[] = {values.Data()};
    const RenderClothUpdate updates[] = {{ClothInstance(0), data}, {ClothInstance(1), data}};
    RendererFramePacket moved = ClothPacket();
    moved.changes.clothUpdates = updates;
    REQUIRE(renderer.ApplyFrame(moved, renderer.FrameNumber() + 1));
    CHECK(scene->ShapeFrame(0) == scene->LastFrame() && scene->ShapeFrame(1) == scene->LastFrame());
    CHECK(scene->ShadowShapeFrame(0) == scene->LastFrame());
    CHECK(scene->ShadowShapeFrame(1) == scene->LastFrame() - 1);

    render::RenderInstanceMeshUpdate swap;
    swap.id = ClothInstance(1);
    swap.mesh = ClothMeshId(0);
    swap.sectionMaterials = TwoNullMaterials;
    RendererFramePacket swapped = ClothPacket();
    swapped.changes.meshUpdates = Span<const render::RenderInstanceMeshUpdate>(&swap, 1);
    REQUIRE(renderer.ApplyFrame(swapped, renderer.FrameNumber() + 1));
    CHECK(scene->ShadowShapeFrame(1) == scene->LastFrame());
}

// 장면: 천 갱신은 skinned·천 섹션 메시에만, 자료마다 메시 천 섹션 dataIndex·중복 없음·같은 길이·
// requiredSimVertices 이상·유한한 값이어야 한다(위반이면 갱신 전체 무시). 첫 자료·teleport·정점 수
// 변경은 이전 = 현재, 이번 프레임 갱신이면 이전 = 직전 현재, 갱신 없는 프레임은 이전 = 현재,
// 빈 갱신은 끈다. 천만 바뀌어도 skin 움직임이고 ShapeFrame이 오른다.
TEST(RenderScene_ClothUpdates) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    ClothTestMesh clothMesh;
    ClothTestMesh plainMesh;
    plainMesh.desc.clothSections = {};
    const RenderMeshAdd meshAdds[] = {{ClothMeshId(0), clothMesh.desc},
                                      {ClothMeshId(1), plainMesh.desc}};
    const RenderInstanceAdd adds[] = {{ClothInstance(0), ClothInstanceDesc(ClothMeshId(0))},
                                      {ClothInstance(1), ClothInstanceDesc(ClothMeshId(1))}};
    RendererFramePacket added = ClothPacket();
    added.changes.meshAdds = meshAdds;
    added.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(added, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(ClothScene);
    REQUIRE(scene != nullptr && scene->IsRowAlive(0) && scene->IsRowAlive(1));
    CHECK(scene->ClothSlotCount(0) == 0 && !scene->IsSkinMoving(0));

    const auto apply = [&](Span<const RenderClothUpdate> updates) noexcept {
        RendererFramePacket packet = ClothPacket();
        packet.changes.clothUpdates = updates;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    };
    const auto applyOne = [&](RenderInstanceId id, Span<const RenderClothData> data,
                              bool teleport = false, float blend = 1.0f) noexcept {
        const RenderClothUpdate updates[] = {{id, data, blend, Vec3(1.0f, 1.0f, 1.0f), teleport}};
        return apply(updates);
    };

    // 거부: 천 섹션 없는 메시, 없는 dataIndex, 중복, 길이 다름, 정점 부족, 유한하지 않은 값.
    const ClothValues a(10.0f);
    const RenderClothData good[] = {a.Data()};
    REQUIRE(applyOne(ClothInstance(1), good));
    const RenderClothData unknown[] = {a.Data(ClothDataIndex + 1)};
    REQUIRE(applyOne(ClothInstance(0), unknown));
    const RenderClothData twice[] = {a.Data(), a.Data()};
    REQUIRE(applyOne(ClothInstance(0), twice));
    RenderClothData uneven = a.Data();
    uneven.normals = Span<const Vec3>(a.normals, ClothSimVertices - 1);
    const RenderClothData unevenData[] = {uneven};
    REQUIRE(applyOne(ClothInstance(0), unevenData));
    const ClothValues few(10.0f, ClothSimVertices - 1);
    const RenderClothData fewData[] = {few.Data()};
    REQUIRE(applyOne(ClothInstance(0), fewData));
    ClothValues nan(10.0f);
    nan.positions[1].y = platform::BitCast<float>(FloatNanBits);
    const RenderClothData nanData[] = {nan.Data()};
    REQUIRE(applyOne(ClothInstance(0), nanData));
    REQUIRE(applyOne(ClothInstance(0), good, false, platform::BitCast<float>(FloatNanBits)));
    CHECK(scene->ContractViolations() == 7);
    CHECK(scene->ClothSlotCount(0) == 0);

    // 첫 자료: 이전 = 현재, 움직이지 않음, ShapeFrame이 오름.
    REQUIRE(applyOne(ClothInstance(0), good, false, 0.75f));
    REQUIRE(scene->ClothSlotCount(0) == 1);
    CHECK(scene->FindClothSlot(0, ClothDataIndex) == 0);
    CHECK(scene->FindClothSlot(0, ClothDataIndex + 1) == render::RenderNoClothSlot);
    CHECK(scene->ClothBlendWeight(0) == 0.75f);
    CHECK(scene->ShapeFrame(0) == scene->LastFrame());
    RenderClothSlot current = scene->ClothSlot(0, 0);
    RenderClothSlot previous = scene->PreviousClothSlot(0, 0, scene->LastFrame());
    REQUIRE(current.positions.Size() == ClothSimVertices &&
            previous.positions.Size() == ClothSimVertices);
    CHECK(current.positions[2].x == 12.0f && previous.positions[2].x == 12.0f);
    CHECK(current.normals[2].z == 1.0f);
    CHECK(!scene->IsClothSlotMoving(0, 0, scene->LastFrame()) && !scene->IsSkinMoving(0));

    // 둘째 자료: 이전 = 직전 현재, 천만 바뀌어도 skin 움직임.
    const ClothValues b(20.0f);
    const RenderClothData second[] = {b.Data()};
    REQUIRE(applyOne(ClothInstance(0), second));
    current = scene->ClothSlot(0, 0);
    previous = scene->PreviousClothSlot(0, 0, scene->LastFrame());
    CHECK(current.positions[0].x == 20.0f && previous.positions[0].x == 10.0f);
    CHECK(scene->IsClothSlotMoving(0, 0, scene->LastFrame()) && scene->IsSkinMoving(0));
    CHECK(render::IsInstanceMoving(*scene, 0));

    // 갱신 없는 프레임: 이전 = 현재.
    REQUIRE(renderer.ApplyFrame(ClothPacket(), renderer.FrameNumber() + 1));
    previous = scene->PreviousClothSlot(0, 0, scene->LastFrame());
    CHECK(previous.positions[0].x == 20.0f && !scene->IsSkinMoving(0));

    // 같은 값은 움직이지 않고 ShapeFrame도 올리지 않는다(천 14.3절 — 매 packet 보냄). 행렬만
    // 바뀌면 움직이고 올린다. 섞기 무게만 바뀌면 움직이지 않지만 올린다.
    // PathTracing 누적 무효화도 값이 바뀐 갱신 때만 오른다(38.5e절 RS12e — ClothChangeFrame).
    const uint64 invalidation = renderer.PathTracingInvalidation();
    REQUIRE(applyOne(ClothInstance(0), second));
    CHECK(!scene->IsSkinMoving(0));
    CHECK(scene->ShapeFrame(0) != scene->LastFrame());
    CHECK(scene->ClothChangeFrame() != scene->LastFrame());
    CHECK(renderer.PathTracingInvalidation() == invalidation);
    RenderClothData moved = b.Data();
    moved.clothToLocal = ClothTranslation(5.0f);
    const RenderClothData movedData[] = {moved};
    REQUIRE(applyOne(ClothInstance(0), movedData));
    CHECK(scene->IsSkinMoving(0));
    CHECK(scene->ShapeFrame(0) == scene->LastFrame());
    CHECK(scene->ClothChangeFrame() == scene->LastFrame());
    CHECK(renderer.PathTracingInvalidation() == invalidation + 1);
    CHECK(scene->PreviousClothSlot(0, 0, scene->LastFrame()).clothToLocal.columns[0][3] == 0.0f);
    CHECK(scene->ClothSlot(0, 0).clothToLocal.columns[0][3] == 5.0f);
    REQUIRE(applyOne(ClothInstance(0), movedData));
    CHECK(scene->ShapeFrame(0) != scene->LastFrame());
    REQUIRE(applyOne(ClothInstance(0), movedData, false, 0.5f));
    CHECK(!scene->IsSkinMoving(0) && scene->ShapeFrame(0) == scene->LastFrame());

    // teleport: 이전 = 새 값(움직이지 않지만 값이 바뀌었으니 ShapeFrame은 오른다).
    const ClothValues c(30.0f);
    const RenderClothData third[] = {c.Data()};
    REQUIRE(applyOne(ClothInstance(0), third, true));
    CHECK(scene->PreviousClothSlot(0, 0, scene->LastFrame()).positions[0].x == 30.0f);
    CHECK(!scene->IsSkinMoving(0));
    CHECK(scene->ShapeFrame(0) == scene->LastFrame());

    // 메시를 바꾸면 천 결과를 비운다. 같은 packet의 천 갱신은 새 메시의 것이고 이전 =
    // 현재다(53.14절).
    render::RenderInstanceMeshUpdate swap;
    swap.id = ClothInstance(0);
    swap.mesh = ClothMeshId(1);
    swap.sectionMaterials = TwoNullMaterials;
    RendererFramePacket toPlain = ClothPacket();
    toPlain.changes.meshUpdates = Span<const render::RenderInstanceMeshUpdate>(&swap, 1);
    REQUIRE(renderer.ApplyFrame(toPlain, renderer.FrameNumber() + 1));
    CHECK(scene->ClothSlotCount(0) == 0 && scene->ClothBlendWeight(0) == 1.0f);
    swap.mesh = ClothMeshId(0);
    const RenderClothUpdate swapped[] = {{ClothInstance(0), second}};
    RendererFramePacket toCloth = ClothPacket();
    toCloth.changes.meshUpdates = Span<const render::RenderInstanceMeshUpdate>(&swap, 1);
    toCloth.changes.clothUpdates = swapped;
    REQUIRE(renderer.ApplyFrame(toCloth, renderer.FrameNumber() + 1));
    REQUIRE(scene->ClothSlotCount(0) == 1);
    CHECK(scene->PreviousClothSlot(0, 0, scene->LastFrame()).positions[0].x == 20.0f);
    CHECK(!scene->IsSkinMoving(0));

    // 정점 수가 바뀐 자료는 처음 받은 자료처럼 이전 = 현재다.
    const ClothValues longer(40.0f, ClothSimVertices + 1);
    const RenderClothData longerData[] = {longer.Data()};
    REQUIRE(applyOne(ClothInstance(0), longerData));
    CHECK(scene->ClothSlot(0, 0).positions.Size() == ClothSimVertices + 1);
    CHECK(scene->PreviousClothSlot(0, 0, scene->LastFrame()).positions[0].x == 40.0f);
    CHECK(!scene->IsSkinMoving(0));

    // 한 프레임에 갱신 둘: 뒤가 이기고 이전은 프레임 시작 값이다.
    const RenderClothUpdate pair[] = {
        {ClothInstance(0), third, 1.0f, Vec3(1.0f, 1.0f, 1.0f), false},
        {ClothInstance(0), second, 0.5f, Vec3(2.0f, 1.0f, 1.0f), false}};
    REQUIRE(applyOne(ClothInstance(0), third));
    REQUIRE(apply(pair));
    CHECK(scene->ClothSlot(0, 0).positions[0].x == 20.0f);
    CHECK(scene->PreviousClothSlot(0, 0, scene->LastFrame()).positions[0].x == 30.0f);
    CHECK(scene->ClothBlendWeight(0) == 0.5f && scene->ClothWorldScale(0).x == 2.0f);

    // teleport는 그 프레임 동안 유지한다: 뒤 일반 갱신도 이전 = 새 값(움직임 없음).
    const RenderClothUpdate teleportPair[] = {
        {ClothInstance(0), third, 1.0f, Vec3(1.0f, 1.0f, 1.0f), true},
        {ClothInstance(0), second, 1.0f, Vec3(1.0f, 1.0f, 1.0f), false}};
    REQUIRE(apply(teleportPair));
    CHECK(scene->ClothSlot(0, 0).positions[0].x == 20.0f);
    CHECK(scene->PreviousClothSlot(0, 0, scene->LastFrame()).positions[0].x == 20.0f);
    CHECK(!scene->IsSkinMoving(0));

    // 빈 갱신은 끈다.
    REQUIRE(applyOne(ClothInstance(0), {}));
    CHECK(scene->ClothSlotCount(0) == 0 && !scene->IsSkinMoving(0));
    CHECK(scene->ContractViolations() == 7);
}

// 레코드: 천 섹션마다 묶음 둘(머리 복사본·천 머리)을 skin 레코드 뒤에 붙인다. 자료가 없으면 w =
// ClothNoData, 있으면 현재 작업 하나(움직였으면 이전 작업 하나 더 — 이전 stride 1)다. 원소가
// 상한을 넘으면 Unsupported다(자료는 부르기 전 그대로).
TEST(ClothRecords_SectionBlocksAndJobs) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    ClothTestMesh clothMesh;
    const RenderMeshAdd meshAdds[] = {{ClothMeshId(0), clothMesh.desc}};
    const RenderInstanceAdd adds[] = {{ClothInstance(0), ClothInstanceDesc(ClothMeshId(0))}};
    RendererFramePacket added = ClothPacket();
    added.changes.meshAdds = meshAdds;
    added.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(added, renderer.FrameNumber() + 1));
    const RenderScene* scene = renderer.FindScene(ClothScene);
    REQUIRE(scene != nullptr);

    Array<float> data(allocator);
    Array<uint32> records(allocator);
    render::MorphFrameData morph(allocator);
    ClothFrameData cloth(allocator);
    // skin 레코드: 머리 1 + 본 2 × 3 × 2 = 13원소.
    constexpr uint32 SkinElements = 13;
    const auto build = [&](uint64 maxElements) noexcept {
        if (!BuildSkinRecords(*scene, renderer.Meshes(), scene->LastFrame(), 1u << 16, 1u << 16,
                              data, records, morph) ||
            data.Size() != SkinElements * SkinRecordElementFloats) {
            return false;
        }

        return BuildClothRecords(*scene, renderer.Meshes(), scene->LastFrame(), maxElements,
                                 records.View(), data, cloth)
            .IsOk();
    };
    const auto element = [&](uint32 index, uint32 component) noexcept {
        return data[index * SkinRecordElementFloats + component];
    };

    // 자료 없음: 묶음 머리 13, w = ClothNoData, 작업 없음.
    REQUIRE(build(1u << 16));
    REQUIRE(cloth.records.Size() == 1);
    CHECK(cloth.records[0].row == 0 && cloth.records[0].section == 1 &&
          cloth.records[0].record == SkinElements);
    REQUIRE(data.Size() == (SkinElements + render::ClothRecordElements) * SkinRecordElementFloats);
    CHECK(element(SkinElements, 0) == element(0, 0) && element(SkinElements, 2) == 2.0f);
    CHECK(element(SkinElements, 3) == ClothNoData);
    CHECK(cloth.jobs.IsEmpty() && cloth.simData.IsEmpty() && cloth.vertexElements == 0);
    CHECK(render::ClothSectionSkinRecord(cloth, records.View(), 0, 1) == SkinElements);
    CHECK(render::ClothSectionSkinRecord(cloth, records.View(), 0, 0) == records[0]);
    CHECK(render::ClothSectionSkinRecord(cloth, records.View(), 5, 1) == render::NoSkinRecord);

    const auto applyOne = [&](const ClothValues& values, Vec3 scale) noexcept {
        const RenderClothData clothData[] = {values.Data()};
        const RenderClothUpdate updates[] = {{ClothInstance(0), clothData, 0.75f, scale, false}};
        RendererFramePacket packet = ClothPacket();
        packet.changes.clothUpdates = updates;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    };

    // 첫 자료(움직이지 않음): 천 머리(현재 quad 0, 이전 quad 0, 첫 정점 4, stride 3), 작업 하나.
    const ClothValues a(10.0f);
    REQUIRE(applyOne(a, Vec3(-2.0f, 1.0f, 1.0f)));
    REQUIRE(build(1u << 16));
    CHECK(element(SkinElements, 3) == static_cast<float>(SkinElements + 1));
    CHECK(element(SkinElements + 1, 0) == 0.0f && element(SkinElements + 1, 1) == 0.0f &&
          element(SkinElements + 1, 2) == 4.0f && element(SkinElements + 1, 3) == 3.0f);
    REQUIRE(cloth.jobs.Size() == 1);
    const render::ClothDeformJob& job = cloth.jobs[0];
    CHECK(job.row == 0 && job.mesh == ClothMeshId(0) && job.clothSection == 0 &&
          job.vertexCount == 4 && job.influenceCount == 1 && job.simFirst == 0 &&
          job.simVertexCount == ClothSimVertices && job.outputFirst == 0 &&
          job.outputQuads == render::ClothVertexCurrentQuads);
    // 시뮬레이션 자료: 머리 4(clothToLocal 열 셋, (|scale|, blend)) + 정점 3 × 2.
    REQUIRE(cloth.simData.Size() == (4u + 2u * ClothSimVertices) * SkinRecordElementFloats);
    CHECK(cloth.simData[0] == 1.0f && cloth.simData[3] == 0.0f);
    CHECK(cloth.simData[12] == 2.0f && cloth.simData[13] == 1.0f && cloth.simData[15] == 0.75f);
    // 정점 1: 위치 (11, 0, 0, 0) 원소 6, 법선 (0, 0, 1, 0) 원소 7.
    CHECK(cloth.simData[6 * 4] == 11.0f && cloth.simData[7 * 4 + 2] == 1.0f);
    CHECK(cloth.vertexElements == 4u * 3u * 4u);

    // 움직임: 이전 구간 따로(이전 quad 12, stride 1), 이전 작업이 직전 값을 쓴다.
    const ClothValues b(20.0f);
    REQUIRE(applyOne(b, Vec3(1.0f, 1.0f, 1.0f)));
    REQUIRE(build(1u << 16));
    CHECK(element(SkinElements + 1, 0) == 0.0f && element(SkinElements + 1, 1) == 12.0f &&
          element(SkinElements + 1, 3) == 1.0f);
    REQUIRE(cloth.jobs.Size() == 2);
    CHECK(cloth.jobs[1].simFirst == 10 && cloth.jobs[1].outputFirst == 48 &&
          cloth.jobs[1].outputQuads == render::ClothVertexPreviousQuads);
    CHECK(cloth.simData[(10 + 4) * 4] == 10.0f);
    CHECK(cloth.simData[(10 + 3) * 4 + 3] == 0.75f);
    CHECK(cloth.vertexElements == 48u + 16u);

    // 천 결과 uint 합(64)이 상한을 넘으면 Unsupported — skin 자료는 그대로, 천 자료는 비움.
    CHECK(!build(63));
    CHECK(data.Size() == SkinElements * SkinRecordElementFloats);
    CHECK(cloth.jobs.IsEmpty() && cloth.records.IsEmpty() && cloth.vertexElements == 0);
}

} // namespace cloth_records_tests_file
