#include "../../../../Shaders/Shared/EditorPickLayout.h"
#include "InstanceGroupBench.h"
#include "RendererTestMaterials.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/EditorPickPlan.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 편집 picking·선택 시험이다(Docs/Design/Renderer 49.4·49.5절 SP-RN2): 요청 자르기, 결과 높이·용량,
// 결과 blob 쓰기·풀기 왕복과 손상 거부, 선택 코드(UE stencil 식), ViewDesc 선택색 검사, 렌더러의
// 요청 판정(Ok·거부)과 편집 묶음(hit proxy 항목 머티리얼 규칙·반투명 허용·선택 깊이 묶음), 편집
// View 상수(jitter 없음·출력 크기·1표본).
using namespace rocks;

namespace editor_picking_tests_file {

using render::EditorPickKind;
using render::EditorPickPlan;
using render::EditorPickRegion;
using render::EditorPickRequest;
using render::EditorPickResult;
using render::EditorPickStatus;
using render::Renderer;
using render::RendererFramePacket;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderMeshAdd;
using render::RenderMeshId;
using render::RenderSceneId;
using render::ViewDesc;
using render::ViewId;

namespace {

constexpr RenderSceneId Scene{6, 1, 0};

ViewDesc EditorView(uint32 index = 0) noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{index, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(64, 48);
    desc.bufferSize = IntVec2(64, 48);
    desc.editorView = true;
    return desc;
}

// 위치 stream 하나·section 하나의 메시다(local bounds 중심 원점, 반 크기 50).
struct TestMesh {
    TestMesh() noexcept {
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        desc.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        desc.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        desc.sections = Span<const render::RenderMeshSection>(&section, 1);
        desc.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        desc.bounds.sphereRadius = 86.6;
    }

    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc desc;
};

// 카메라 앞(+X) 거리 x의 인스턴스다(section 머티리얼 material).
render::RenderInstanceDesc InstanceAt(double x, const render::RenderMaterialId* material,
                                      uint32 extraFlags = 0) noexcept {
    render::RenderInstanceDesc desc;
    desc.mesh = RenderMeshId{SlotHandle{0, 1}};
    desc.localToWorld = Mat4d::Translation(Vec3d(x, 0.0, 0.0));
    desc.actorWorldPosition = Vec3d(x, 0.0, 0.0);
    desc.sectionMaterials = Span<const render::RenderMaterialId>(material, 1);
    desc.flags |= extraFlags;
    return desc;
}

EditorPickRequest PointPick(uint64 request, ViewId view, IntVec2 point) noexcept {
    EditorPickRequest pick;
    pick.view = view;
    pick.request = request;
    pick.kind = EditorPickKind::Point;
    pick.point = point;
    return pick;
}

uint32 CountOf(const Array<render::InstanceBatch>& batches, render::MeshPass pass) noexcept {
    uint32 count = 0;
    for (const render::InstanceBatch& batch : batches) {
        count += batch.pass == pass ? batch.count : 0u;
    }

    return count;
}

bool SameBytes(const void* left, const void* right, usize bytes) noexcept {
    const uint8* a = static_cast<const uint8*>(left);
    const uint8* b = static_cast<const uint8*>(right);
    for (usize index = 0; index < bytes; ++index) {
        if (a[index] != b[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 49.4절: 점은 점 ± EditorPickRadius를 출력 사각형 안으로 자르고(가장자리는 잘린 크기), 출력
// 밖의 점은 거부다. 사각형은 뒤집힌 축을 바꾸고 끝 픽셀 포함으로 자르며, 완전히 밖이면 거부다.
// 출력 크기가 0이면 늘 거부다.
TEST(EditorPick_ClipPointAndRect) {
    EditorPickRegion region;
    EditorPickRequest point = PointPick(1, ViewId{SlotHandle{0, 1}}, IntVec2(10, 10));
    REQUIRE(render::ClipEditorPickRequest(point, IntVec2(100, 100), region));
    CHECK(region.origin == IntVec2(5, 5) && region.size == IntVec2(11, 11));
    point.point = IntVec2(0, 99);
    REQUIRE(render::ClipEditorPickRequest(point, IntVec2(100, 100), region));
    CHECK(region.origin == IntVec2(0, 94) && region.size == IntVec2(6, 6));
    point.point = IntVec2(100, 5);
    CHECK(!render::ClipEditorPickRequest(point, IntVec2(100, 100), region));
    point.point = IntVec2(5, -1);
    CHECK(!render::ClipEditorPickRequest(point, IntVec2(100, 100), region));

    EditorPickRequest rect;
    rect.kind = EditorPickKind::Rect;
    rect.rectMin = IntVec2(20, 30);
    rect.rectMax = IntVec2(10, 5);
    REQUIRE(render::ClipEditorPickRequest(rect, IntVec2(100, 100), region));
    CHECK(region.origin == IntVec2(10, 5) && region.size == IntVec2(11, 26));
    rect.rectMin = IntVec2(-50, -50);
    rect.rectMax = IntVec2(500, 3);
    REQUIRE(render::ClipEditorPickRequest(rect, IntVec2(100, 100), region));
    CHECK(region.origin == IntVec2(0, 0) && region.size == IntVec2(100, 4));
    rect.rectMin = IntVec2(-10, -10);
    rect.rectMax = IntVec2(-1, -1);
    CHECK(!render::ClipEditorPickRequest(rect, IntVec2(100, 100), region));
    rect.rectMin = IntVec2(0, 0);
    rect.rectMax = IntVec2(4, 4);
    CHECK(!render::ClipEditorPickRequest(rect, IntVec2(0, 100), region));
}

// 결과 높이는 헤더 16 + 항목 × 5 texel을 담는 행 수(최소 1)다. 용량은 점이면 영역 픽셀 수,
// 사각형이면 min(픽셀 수, GPU Scene 행 수), 거부면 0이다.
TEST(EditorPick_ResultHeightAndCapacity) {
    const uint32 perFirstRow = (render::EditorPickResultWidth - render::EditorPickHeaderTexels) /
                               render::EditorPickEntryTexels;
    CHECK(render::EditorPickResultHeight(0) == 1);
    CHECK(render::EditorPickResultHeight(perFirstRow) == 1);
    CHECK(render::EditorPickResultHeight(perFirstRow + 1) == 2);
    // 두 행에 들어가는 항목 수다. 항목 하나가 두 행에 걸칠 수 있어 texel 수로 센다.
    constexpr uint32 InTwoRows =
        (render::EditorPickResultWidth * 2 - render::EditorPickHeaderTexels) /
        render::EditorPickEntryTexels;
    CHECK(render::EditorPickResultHeight(InTwoRows) == 2);
    CHECK(render::EditorPickResultHeight(InTwoRows + 1) == 3);

    EditorPickPlan plan;
    plan.status = EditorPickStatus::Ok;
    plan.request.kind = EditorPickKind::Point;
    plan.region.size = IntVec2(11, 11);
    CHECK(render::EditorPickCapacity(plan, 3, 0) == 121);
    plan.request.kind = EditorPickKind::Rect;
    plan.region.size = IntVec2(100, 100);
    CHECK(render::EditorPickCapacity(plan, 50, 0) == 50);
    CHECK(render::EditorPickCapacity(plan, 20000, 0) == 10000);
    // 편집 요소 id(49.8절 SP-RN2c)는 가상 행으로 용량을 늘린다(픽셀 수 상한은 그대로).
    CHECK(render::EditorPickCapacity(plan, 50, 30) == 80);
    CHECK(render::EditorPickCapacity(plan, 9990, 30) == 10000);
    plan.status = EditorPickStatus::Rejected;
    CHECK(render::EditorPickCapacity(plan, 50, 0) == 0);
}

// 쓰기 → 풀기 왕복이 모든 헤더 값(64 bit 요청 번호, view, 종류·상태, 영역, 깊이)과 항목을 지킨다.
// 거부 결과는 헤더만이다. readback tag는 결과 magic과 같다.
TEST(EditorPick_EncodeDecodeRoundTrip) {
    SystemAllocator allocator;
    CHECK(render::EditorPickReadbackTag == render::EditorPickMagic);
    EditorPickResult rect(allocator);
    rect.request = 0x1'0000'0002ull;
    rect.view = ViewId{SlotHandle{3, 7}};
    rect.kind = EditorPickKind::Rect;
    rect.origin = IntVec2(4, 9);
    rect.size = IntVec2(30, 2);
    const uint32 count = 300;
    for (uint32 index = 0; index < count; ++index) {
        REQUIRE(rect.instances.TryPushBack(RenderInstanceId{SlotHandle{index * 3, index + 1}}));
    }

    Array<uint8> blob(allocator);
    REQUIRE(render::EncodeEditorPickResult(rect, blob));
    CHECK(blob.Size() == static_cast<usize>(render::EditorPickResultHeight(count)) *
                             render::EditorPickResultWidth * 4);
    EditorPickResult decoded(allocator);
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    CHECK(decoded.request == rect.request && decoded.view == rect.view);
    CHECK(decoded.kind == EditorPickKind::Rect && decoded.status == EditorPickStatus::Ok);
    CHECK(decoded.origin == rect.origin && decoded.size == rect.size);
    CHECK(!decoded.depthValid);
    REQUIRE(decoded.instances.Size() == count);
    bool same = true;
    for (uint32 index = 0; index < count; ++index) {
        same = same && decoded.instances[index] == rect.instances[index];
    }

    CHECK(same);

    EditorPickResult point(allocator);
    point.request = 9;
    point.kind = EditorPickKind::Point;
    point.size = IntVec2(2, 1);
    point.depthValid = true;
    point.sceneDepth = 1234.5f;
    REQUIRE(point.instances.TryPushBack(RenderInstanceId{}));
    REQUIRE(point.instances.TryPushBack(RenderInstanceId{SlotHandle{5, 2}}));
    REQUIRE(render::EncodeEditorPickResult(point, blob));
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    CHECK(decoded.kind == EditorPickKind::Point && decoded.depthValid);
    CHECK(decoded.sceneDepth == 1234.5f);
    REQUIRE(decoded.instances.Size() == 2);
    CHECK(decoded.instances[0].slot.IsNull());
    CHECK(decoded.instances[1] == (RenderInstanceId{SlotHandle{5, 2}}));

    EditorPickResult rejected(allocator);
    rejected.request = 11;
    rejected.status = EditorPickStatus::Rejected;
    REQUIRE(render::EncodeEditorPickResult(rejected, blob));
    CHECK(blob.Size() == static_cast<usize>(render::EditorPickResultWidth) * 4);
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    CHECK(decoded.request == 11 && decoded.status == EditorPickStatus::Rejected);
    CHECK(decoded.instances.IsEmpty() && decoded.elements.IsEmpty());
}

// 49.8절: 헤더에 판정 packet 프레임 번호(64 bit)가 있고, 요소 항목(generation
// EditorPickElementGeneration)은 elements로 간다. 점은 두 지도를 칸마다(요소 칸은 null 인스턴스,
// 인스턴스 칸은 요소 0), 사각형은 인스턴스 집합 뒤 요소 집합이다. 요소 id 0·상한 밖은 쓰기가
// InvalidArgument다.
TEST(EditorPick_CarriesFrameAndElements) {
    SystemAllocator allocator;
    CHECK(render::EditorPickFormatVersion == 6);
    CHECK(render::EditorPickElementGenerationValue == NumericLimits<uint32>::Max());
    CHECK(render::EditorPickMaxElementProxies == render::EditorPickMaxElementProxiesValue);
    EditorPickResult point(allocator);
    point.request = 3;
    point.frame = 0x2'0000'0005ull;
    point.kind = EditorPickKind::Point;
    point.size = IntVec2(3, 1);
    REQUIRE(point.instances.TryPushBack(RenderInstanceId{SlotHandle{4, 9}}));
    REQUIRE(point.instances.TryPushBack(RenderInstanceId{}));
    REQUIRE(point.instances.TryPushBack(RenderInstanceId{}));
    REQUIRE(point.elements.TryPushBack(0u));
    REQUIRE(point.elements.TryPushBack(render::EditorPickMaxElementProxies));
    REQUIRE(point.elements.TryPushBack(0u));
    Array<uint8> blob(allocator);
    REQUIRE(render::EncodeEditorPickResult(point, blob));
    EditorPickResult decoded(allocator);
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    CHECK(decoded.frame == point.frame && decoded.request == 3);
    REQUIRE(decoded.instances.Size() == 3 && decoded.elements.Size() == 3);
    CHECK(decoded.instances[0] == (RenderInstanceId{SlotHandle{4, 9}}) && decoded.elements[0] == 0);
    CHECK(decoded.instances[1].slot.IsNull() &&
          decoded.elements[1] == render::EditorPickMaxElementProxies);
    CHECK(decoded.instances[2].slot.IsNull() && decoded.elements[2] == 0);

    // 요소가 없는 점은 elements를 비워 써도 되고 풀면 칸마다 0이다.
    point.elements.Clear();
    REQUIRE(render::EncodeEditorPickResult(point, blob));
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    REQUIRE(decoded.elements.Size() == 3);
    CHECK(decoded.elements[0] == 0 && decoded.elements[1] == 0 && decoded.elements[2] == 0);

    EditorPickResult rect(allocator);
    rect.kind = EditorPickKind::Rect;
    rect.frame = 77;
    rect.size = IntVec2(10, 10);
    REQUIRE(rect.instances.TryPushBack(RenderInstanceId{SlotHandle{1, 1}}));
    REQUIRE(rect.instances.TryPushBack(RenderInstanceId{SlotHandle{2, 1}}));
    REQUIRE(rect.elements.TryPushBack(1u));
    REQUIRE(rect.elements.TryPushBack(7u));
    REQUIRE(render::EncodeEditorPickResult(rect, blob));
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    CHECK(decoded.frame == 77);
    REQUIRE(decoded.instances.Size() == 2 && decoded.elements.Size() == 2);
    CHECK(decoded.instances[1] == (RenderInstanceId{SlotHandle{2, 1}}));
    CHECK(decoded.elements[0] == 1 && decoded.elements[1] == 7);

    // 쓰기 거부: 사각형 요소 0·상한 밖, 점 지도 칸 수 불일치.
    rect.elements[0] = 0;
    auto zero = render::EncodeEditorPickResult(rect, blob);
    CHECK(!zero && zero.Error() == ErrorCode::InvalidArgument);
    rect.elements[0] = render::EditorPickMaxElementProxies + 1;
    auto beyond = render::EncodeEditorPickResult(rect, blob);
    CHECK(!beyond && beyond.Error() == ErrorCode::InvalidArgument);
    REQUIRE(point.elements.TryPushBack(1u));
    auto ragged = render::EncodeEditorPickResult(point, blob);
    CHECK(!ragged && ragged.Error() == ErrorCode::InvalidArgument);
}

// 49.10절: 점 결과의 인스턴스 칸에 섹션 번호가 있다(빈 칸·요소 칸은 EditorPickNoSection,
// 가장 큰 번호 65534). 섹션 자료 없이 써도 되고 풀면 칸마다 없음이다. 사각형 결과에는 섹션이 없다.
// 쓰기는 칸 수 불일치, 인스턴스가 아닌 칸의 섹션, 상한 밖 섹션, 사각형의 섹션을 거부한다.
TEST(EditorPick_CarriesSections) {
    SystemAllocator allocator;
    CHECK(render::EditorPickFormatVersion == 6);
    constexpr uint32 LastSection = render::EditorPickMaxSectionValue - 1;
    EditorPickResult point(allocator);
    point.kind = EditorPickKind::Point;
    point.size = IntVec2(4, 1);
    const uint32 sections[] = {0, LastSection, render::EditorPickNoSection,
                               render::EditorPickNoSection};
    for (uint32 cell = 0; cell < 4; ++cell) {
        REQUIRE(point.instances.TryPushBack(cell < 2 ? RenderInstanceId{SlotHandle{cell, 3}}
                                                     : RenderInstanceId{}));
        REQUIRE(point.elements.TryPushBack(cell == 3 ? 5u : 0u));
        REQUIRE(point.sections.TryPushBack(sections[cell]));
    }

    Array<uint8> blob(allocator);
    REQUIRE(render::EncodeEditorPickResult(point, blob));
    EditorPickResult decoded(allocator);
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    REQUIRE(decoded.sections.Size() == 4 && decoded.instances.Size() == 4);
    for (uint32 cell = 0; cell < 4; ++cell) {
        CHECK(decoded.sections[cell] == sections[cell]);
        CHECK(decoded.instances[cell] == point.instances[cell]);
    }

    CHECK(decoded.elements[3] == 5);

    const auto rejects = [&](const EditorPickResult& result) noexcept {
        Array<uint8> out(allocator);
        auto encoded = render::EncodeEditorPickResult(result, out);
        return !encoded && encoded.Error() == ErrorCode::InvalidArgument;
    };
    point.sections[2] = 1;
    CHECK(rejects(point));
    point.sections[2] = render::EditorPickNoSection;
    point.sections[3] = 1;
    CHECK(rejects(point));
    point.sections[3] = render::EditorPickNoSection;
    point.sections[0] = render::EditorPickMaxSectionValue;
    CHECK(rejects(point));
    point.sections[0] = 0;
    REQUIRE(point.sections.TryPushBack(0u));
    CHECK(rejects(point));
    point.sections.Clear();
    REQUIRE(render::EncodeEditorPickResult(point, blob));
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    REQUIRE(decoded.sections.Size() == 4);
    CHECK(decoded.sections[0] == render::EditorPickNoSection);

    EditorPickResult rect(allocator);
    rect.kind = EditorPickKind::Rect;
    rect.size = IntVec2(10, 10);
    REQUIRE(rect.instances.TryPushBack(RenderInstanceId{SlotHandle{1, 1}}));
    REQUIRE(render::EncodeEditorPickResult(rect, blob));
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    CHECK(decoded.sections.IsEmpty() && decoded.instances.Size() == 1);
    REQUIRE(rect.sections.TryPushBack(0u));
    CHECK(rejects(rect));
}

// 49.10절: 카메라가 LOD를 고른 묶음의 칸에는 LOD 번호가 있다. 섹션과 같은 texel이지만 서로를
// 바꾸지 않는다. 쓰기는 칸 수 불일치, 인스턴스가 아닌 칸의 LOD, 상한 밖 LOD, 사각형의 LOD를
// 거부한다.
TEST(EditorPick_CarriesLods) {
    SystemAllocator allocator;
    constexpr uint8 LastLod = static_cast<uint8>(render::EditorPickMaxLodValue - 1);
    constexpr uint32 LastSection = render::EditorPickMaxSectionValue - 1;
    EditorPickResult point(allocator);
    point.kind = EditorPickKind::Point;
    point.size = IntVec2(4, 1);
    const uint8 lods[] = {0, LastLod, render::EditorPickNoLod, render::EditorPickNoLod};
    const uint32 sections[] = {LastSection, 0, 3, render::EditorPickNoSection};
    for (uint32 cell = 0; cell < 4; ++cell) {
        REQUIRE(point.instances.TryPushBack(cell < 3 ? RenderInstanceId{SlotHandle{cell, 3}}
                                                     : RenderInstanceId{}));
        REQUIRE(point.sections.TryPushBack(sections[cell]));
        REQUIRE(point.lods.TryPushBack(lods[cell]));
    }

    Array<uint8> blob(allocator);
    EditorPickResult decoded(allocator);
    REQUIRE(render::EncodeEditorPickResult(point, blob));
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    REQUIRE(decoded.lods.Size() == 4 && decoded.sections.Size() == 4);
    for (uint32 cell = 0; cell < 4; ++cell) {
        CHECK(decoded.lods[cell] == lods[cell] && decoded.sections[cell] == sections[cell]);
    }

    const auto rejects = [&](const EditorPickResult& result) noexcept {
        Array<uint8> out(allocator);
        auto encoded = render::EncodeEditorPickResult(result, out);
        return !encoded && encoded.Error() == ErrorCode::InvalidArgument;
    };
    point.lods[3] = 0;
    CHECK(rejects(point));
    point.lods[3] = render::EditorPickNoLod;
    point.lods[0] = LastLod + 1;
    CHECK(rejects(point));
    point.lods[0] = 0;
    REQUIRE(point.lods.TryPushBack(render::EditorPickNoLod));
    CHECK(rejects(point));
    // LOD 자료 없이 써도 된다. 풀면 칸마다 없음이다.
    point.lods.Clear();
    REQUIRE(render::EncodeEditorPickResult(point, blob));
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    REQUIRE(decoded.lods.Size() == 4);
    CHECK(decoded.lods[0] == render::EditorPickNoLod && decoded.sections[0] == LastSection);

    EditorPickResult rect(allocator);
    rect.kind = EditorPickKind::Rect;
    rect.size = IntVec2(10, 10);
    REQUIRE(rect.instances.TryPushBack(RenderInstanceId{SlotHandle{1, 1}}));
    REQUIRE(render::EncodeEditorPickResult(rect, blob));
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    CHECK(decoded.lods.IsEmpty());
    REQUIRE(rect.lods.TryPushBack(0));
    CHECK(rejects(rect));
}

// 45.2.13절: 지형 항목(index bit 31)은 terrains로 간다. 점은 세 지도를 칸마다, 사각형은
// 인스턴스·요소·지형 집합을 차례로 싣는다. 한 칸에 둘, null·마커 비트와 겹치는 지형 id, 칸 수가
// 다른 지도는 쓰기가 거부하고, generation 0인 지형 항목은 읽기가 거부한다.
TEST(EditorPick_CarriesTerrains) {
    SystemAllocator allocator;
    const auto terrainId = [](uint32 index, uint32 generation) noexcept {
        return render::RenderTerrainId{SlotHandle{index, generation}};
    };
    const RenderInstanceId instance{SlotHandle{4, 9}};
    EditorPickResult point(allocator);
    point.request = 5;
    point.kind = EditorPickKind::Point;
    point.size = IntVec2(4, 1);
    for (uint32 cell = 0; cell < 4; ++cell) {
        REQUIRE(point.instances.TryPushBack(cell == 0 ? instance : RenderInstanceId{}));
        REQUIRE(point.elements.TryPushBack(cell == 1 ? 7u : 0u));
        REQUIRE(
            point.terrains.TryPushBack(cell == 2 ? terrainId(0, 3) : render::RenderTerrainId{}));
    }

    Array<uint8> blob(allocator);
    REQUIRE(render::EncodeEditorPickResult(point, blob));
    EditorPickResult decoded(allocator);
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    REQUIRE((decoded.instances.Size() == 4 && decoded.elements.Size() == 4 &&
             decoded.terrains.Size() == 4));
    for (uint32 cell = 0; cell < 4; ++cell) {
        CHECK(decoded.instances[cell] == point.instances[cell]);
        CHECK(decoded.elements[cell] == point.elements[cell]);
        CHECK(decoded.terrains[cell] == point.terrains[cell]);
    }

    // 섹션은 인스턴스 칸에만 실린다.
    for (uint32 cell = 0; cell < 4; ++cell) {
        REQUIRE(point.sections.TryPushBack(cell == 0 ? 6u : render::EditorPickNoSection));
    }

    REQUIRE(render::EncodeEditorPickResult(point, blob));
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    REQUIRE(decoded.sections.Size() == 4);
    CHECK(decoded.sections[0] == 6 && decoded.sections[2] == render::EditorPickNoSection);
    CHECK(decoded.terrains[2] == point.terrains[2]);
    point.sections[2] = 0;
    CHECK(render::EncodeEditorPickResult(point, blob).Error() == ErrorCode::InvalidArgument);
    point.sections.Clear();

    EditorPickResult rect(allocator);
    rect.kind = EditorPickKind::Rect;
    rect.size = IntVec2(10, 10);
    REQUIRE(rect.instances.TryPushBack(instance));
    REQUIRE(rect.elements.TryPushBack(2u));
    REQUIRE(rect.elements.TryPushBack(3u));
    REQUIRE(rect.terrains.TryPushBack(terrainId(1, 1)));
    REQUIRE(rect.terrains.TryPushBack(terrainId(render::EditorPickTerrainMarker - 1, 2)));
    REQUIRE(render::EncodeEditorPickResult(rect, blob));
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    REQUIRE((decoded.instances.Size() == 1 && decoded.elements.Size() == 2 &&
             decoded.terrains.Size() == 2));
    CHECK(decoded.instances[0] == instance && decoded.elements[1] == 3);
    CHECK(decoded.terrains[0] == rect.terrains[0] && decoded.terrains[1] == rect.terrains[1]);

    // 지형만 있는 사각형이다(앞 종류가 없다).
    rect.instances.Clear();
    rect.elements.Clear();
    REQUIRE(render::EncodeEditorPickResult(rect, blob));
    // generation 0인 지형 항목은 손상이다.
    Array<uint8> broken(allocator);
    REQUIRE(broken.TryAppend(blob.View()));
    for (usize byte = 0; byte < 4; ++byte) {
        broken[(render::EditorPickHeaderTexels + 1) * 4 + byte] = 0;
    }

    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    CHECK(decoded.instances.IsEmpty() && decoded.elements.IsEmpty() &&
          decoded.terrains.Size() == 2);
    CHECK(render::DecodeEditorPickResult(broken.View(), decoded).Error() == ErrorCode::CorruptData);

    const auto rejects = [&](const EditorPickResult& result) noexcept {
        auto encoded = render::EncodeEditorPickResult(result, blob);
        return !encoded && encoded.Error() == ErrorCode::InvalidArgument;
    };
    rect.terrains[0] = render::RenderTerrainId{};
    CHECK(rejects(rect));
    rect.terrains[0] = terrainId(render::EditorPickTerrainMarker, 1);
    CHECK(rejects(rect));
    point.terrains[0] = terrainId(1, 1);
    CHECK(rejects(point));
    point.terrains[0] = render::RenderTerrainId{};
    point.terrains[1] = terrainId(1, 1);
    CHECK(rejects(point));
    point.terrains[1] = render::RenderTerrainId{};
    point.instances[1] = instance;
    CHECK(rejects(point));
    point.instances[1] = RenderInstanceId{};
    CHECK(!rejects(point));
    REQUIRE(point.terrains.TryPushBack(render::RenderTerrainId{}));
    CHECK(rejects(point));
}

// 55.5절: 인스턴스 항목은 묶음의 자리와 세대를 함께 싣는다. 사각형은 같은 인스턴스가
// 자리마다 온다. 비워 쓴 자리는 풀면 칸마다 null이다. 칸 수가 다르거나, null 인스턴스에 자리가
// 있거나, 세대 0인 자리에 번호가 있으면 쓰기가 거부한다. 요소와 지형 항목에 자리가 있으면 읽기가
// 거부한다.
TEST(EditorPick_CarriesInstanceSlots) {
    SystemAllocator allocator;
    using render::EditorPickInstanceSlot;
    const RenderInstanceId group{SlotHandle{4, 9}};
    const RenderInstanceId single{SlotHandle{5, 1}};
    EditorPickResult rect(allocator);
    rect.kind = EditorPickKind::Rect;
    rect.size = IntVec2(10, 10);
    const EditorPickInstanceSlot slots[] = {{0, 1}, {700, 3}, {}};
    for (const EditorPickInstanceSlot& slot : slots) {
        REQUIRE((rect.instances.TryPushBack(slot.IsNull() ? single : group) &&
                 rect.instanceSlots.TryPushBack(slot)));
    }

    REQUIRE(rect.elements.TryPushBack(2u));
    REQUIRE(rect.terrains.TryPushBack(render::RenderTerrainId{SlotHandle{1, 1}}));
    Array<uint8> blob(allocator);
    REQUIRE(render::EncodeEditorPickResult(rect, blob));
    EditorPickResult decoded(allocator);
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    REQUIRE((decoded.instances.Size() == 3 && decoded.instanceSlots.Size() == 3 &&
             decoded.elements.Size() == 1 && decoded.terrains.Size() == 1));
    for (usize index = 0; index < 3; ++index) {
        CHECK(decoded.instances[index] == rect.instances[index] &&
              decoded.instanceSlots[index] == slots[index]);
    }

    // 요소(넷째)와 지형(다섯째) 항목의 자리 세대를 1로 바꾼다.
    for (usize entry = 3; entry < 5; ++entry) {
        Array<uint8> broken(allocator);
        REQUIRE(broken.TryAppend(blob.View()));
        broken[(render::EditorPickHeaderTexels + entry * render::EditorPickEntryTexels + 3) * 4] =
            1;
        CHECK(render::DecodeEditorPickResult(broken.View(), decoded).Error() ==
              ErrorCode::CorruptData);
    }

    EditorPickResult point(allocator);
    point.size = IntVec2(2, 1);
    REQUIRE(
        (point.instances.TryPushBack(group) && point.instances.TryPushBack(RenderInstanceId{})));
    REQUIRE(render::EncodeEditorPickResult(point, blob));
    REQUIRE(render::DecodeEditorPickResult(blob.View(), decoded));
    REQUIRE(decoded.instanceSlots.Size() == 2);
    CHECK(decoded.instanceSlots[0].IsNull() && decoded.instanceSlots[1].IsNull());

    const auto rejects = [&]() noexcept {
        auto encoded = render::EncodeEditorPickResult(point, blob);
        return !encoded && encoded.Error() == ErrorCode::InvalidArgument;
    };
    REQUIRE(point.instanceSlots.TryPushBack(EditorPickInstanceSlot{3, 1}));
    CHECK(rejects());
    REQUIRE(point.instanceSlots.TryPushBack(EditorPickInstanceSlot{}));
    CHECK(!rejects());
    point.instanceSlots[1] = EditorPickInstanceSlot{0, 1};
    CHECK(rejects());
    point.instanceSlots[1] = EditorPickInstanceSlot{};
    point.instanceSlots[0] = EditorPickInstanceSlot{3, 0};
    CHECK(rejects());
}

// 렌더러는 묶음의 행마다 자리와 세대를 올린다(55.5절 RSI3a). 빈 자리와 묶음이 아닌 행은 자리가
// 없다.
TEST(Renderer_EditorPickInstanceSlots) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    const render::RenderMaterialId noMaterial{};
    TestMesh mesh;
    const RenderMeshAdd meshAdd{RenderMeshId{SlotHandle{0, 1}}, mesh.desc};
    RenderInstanceAdd adds[] = {
        {RenderInstanceId{SlotHandle{0, 1}}, InstanceAt(500.0, &noMaterial)},
        {RenderInstanceId{SlotHandle{1, 1}}, InstanceAt(600.0, &noMaterial)}};
    adds[1].desc.kind = render::RenderInstanceKind::InstancedStaticMesh;
    // 자리 70개 가운데 셋을 쓴다. 69는 둘째 chunk다.
    render::RenderInstanceGroupValues values;
    values.slotCount = 70;
    renderer_test::GroupUpdate update(allocator, adds[1].id, values);
    update.Spawn(0, renderer_test::GroupLocalAt(0.0, 0.0, 0.0), 0.0f, 4);
    update.Spawn(3, renderer_test::GroupLocalAt(0.0, 200.0, 0.0), 0.0f, 5);
    update.Spawn(69, renderer_test::GroupLocalAt(0.0, 400.0, 0.0), 0.0f, 6);
    const ViewDesc view = EditorView();
    const EditorPickRequest pick = PointPick(1, view.id, IntVec2(16, 12));
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const ViewDesc>(&view, 1);
    packet.editorPicks = Span<const EditorPickRequest>(&pick, 1);
    packet.changes.meshAdds = Span<const RenderMeshAdd>(&meshAdd, 1);
    packet.changes.adds = adds;
    packet.changes.instanceGroupUpdates =
        Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
    REQUIRE(renderer.ApplyFrame(packet, 1));

    const Span<const uint32> ids = renderer.EditorPickInstanceIds();
    REQUIRE((!ids.IsEmpty() && ids.Size() % render::EditorPickInstanceIdWords == 0));
    uint32 singles = 0;
    uint32 generations = 0;
    const render::GpuScene* const gpuScene = renderer.FindGpuScene(Scene);
    REQUIRE(gpuScene != nullptr);
    const uint32 first = gpuScene->GroupRowsOf(1).first;
    for (usize at = 0; at < ids.Size(); at += render::EditorPickInstanceIdWords) {
        if (ids[at + 1] == 0) {
            CHECK(ids[at] == 0 && ids[at + 2] == 0 && ids[at + 3] == 0);
            continue;
        }

        if (ids[at] == 0) {
            ++singles;
            CHECK(ids[at + 2] == 0 && ids[at + 3] == 0);
            continue;
        }

        CHECK(ids[at] == 1 && at / render::EditorPickInstanceIdWords == first + ids[at + 2]);
        CHECK(ids[at + 3] == (ids[at + 2] == 0 ? 4u : ids[at + 2] == 3 ? 5u : 6u));
        generations += ids[at + 3];
    }

    CHECK(singles == 1 && generations == 4 + 5 + 6);
}

// 손상 blob은 CorruptData다: 빈 blob, 행 크기의 배수가 아닌 길이, magic·형식 번호 불일치, 범위 밖
// 종류·상태, 길이를 넘는 항목 수, 점 지도 칸 수 불일치, 옛 형식 1–4 blob(호환 없음), 요소 id 0·상한
// 밖, 상한 밖 섹션 값과 인스턴스가 아닌 칸(빈 칸·요소·지형)의 섹션.
TEST(EditorPick_DecodeRejectsCorruptBlobs) {
    SystemAllocator allocator;
    EditorPickResult point(allocator);
    point.kind = EditorPickKind::Point;
    point.size = IntVec2(1, 1);
    REQUIRE(point.instances.TryPushBack(RenderInstanceId{SlotHandle{1, 1}}));
    Array<uint8> good(allocator);
    REQUIRE(render::EncodeEditorPickResult(point, good));
    EditorPickResult decoded(allocator);
    REQUIRE(render::DecodeEditorPickResult(good.View(), decoded));

    const auto corruptAt = [&](usize texel, uint32 value) noexcept -> bool {
        Array<uint8> copy(allocator);
        if (!copy.TryResize(good.Size())) {
            return false;
        }

        for (usize index = 0; index < good.Size(); ++index) {
            copy[index] = good[index];
        }

        copy[texel * 4] = static_cast<uint8>(value & 0xFFu);
        copy[texel * 4 + 1] = static_cast<uint8>((value >> 8) & 0xFFu);
        copy[texel * 4 + 2] = static_cast<uint8>((value >> 16) & 0xFFu);
        copy[texel * 4 + 3] = static_cast<uint8>(value >> 24);
        auto result = render::DecodeEditorPickResult(copy.View(), decoded);
        return !result && result.Error() == ErrorCode::CorruptData;
    };

    auto empty = render::DecodeEditorPickResult(Span<const uint8>(), decoded);
    CHECK(!empty && empty.Error() == ErrorCode::CorruptData);
    auto ragged =
        render::DecodeEditorPickResult(Span<const uint8>(good.Data(), good.Size() - 4), decoded);
    CHECK(!ragged && ragged.Error() == ErrorCode::CorruptData);
    CHECK(corruptAt(render::EditorPickHeaderMagic, 0x12345678u));
    CHECK(corruptAt(render::EditorPickHeaderVersion, render::EditorPickFormatVersion + 1));
    CHECK(corruptAt(render::EditorPickHeaderKindStatus, 2u));
    CHECK(corruptAt(render::EditorPickHeaderKindStatus, 2u << 8));
    CHECK(corruptAt(render::EditorPickHeaderCount, render::EditorPickResultWidth));
    CHECK(corruptAt(render::EditorPickHeaderSizeX, 2u));
    CHECK(corruptAt(render::EditorPickHeaderVersion, 1u));
    CHECK(corruptAt(render::EditorPickHeaderVersion, 2u));
    CHECK(corruptAt(render::EditorPickHeaderVersion, 3u));
    CHECK(corruptAt(render::EditorPickHeaderVersion, 4u));
    CHECK(corruptAt(render::EditorPickHeaderVersion, 5u));
    // 세대가 0인데 자리가 있는 항목이다.
    CHECK(corruptAt(render::EditorPickHeaderTexels + 2, 5u));
    const usize entry = render::EditorPickHeaderTexels;
    // 섹션 위는 LOD + 1이다. 가장 큰 LOD를 넘거나 그 위의 bit가 있으면 손상이다.
    CHECK(corruptAt(entry + 4, (render::EditorPickMaxLodValue + 1) << 16));
    CHECK(corruptAt(entry + 4, 1u << 20) && corruptAt(entry + 4, 1u << 31));
    CHECK(!corruptAt(entry + 4,
                     render::EditorPickMaxSectionValue | (render::EditorPickMaxLodValue << 16)));
    // 항목을 (index, generation, section 값)으로 바꾼 blob을 거부하는가다.
    const auto corruptEntry = [&](uint32 index, uint32 section = 0,
                                  uint32 generation =
                                      render::EditorPickElementGenerationValue) noexcept -> bool {
        Array<uint8> copy(allocator);
        if (!copy.TryResize(good.Size())) {
            return false;
        }

        for (usize at = 0; at < good.Size(); ++at) {
            copy[at] = good[at];
        }

        const uint32 values[render::EditorPickEntryTexels] = {index, generation, 0u, 0u, section};
        for (usize texel = 0; texel < render::EditorPickEntryTexels; ++texel) {
            for (usize byte = 0; byte < 4; ++byte) {
                copy[(entry + texel) * 4 + byte] =
                    static_cast<uint8>((values[texel] >> (byte * 8)) & 0xFFu);
            }
        }

        auto result = render::DecodeEditorPickResult(copy.View(), decoded);
        return !result && result.Error() == ErrorCode::CorruptData;
    };
    CHECK(corruptEntry(0u));
    CHECK(corruptEntry(render::EditorPickMaxElementProxies + 1));
    CHECK(!corruptEntry(1u));
    CHECK(corruptEntry(1u, 1u) && corruptEntry(1u, 1u << 16));
    CHECK(corruptEntry(0u, 1u, 0u));
    CHECK(!corruptEntry(0u, 0u, 0u));
    CHECK(!corruptEntry(render::EditorPickTerrainMarker | 1u, 0u, 1u));
    CHECK(corruptEntry(render::EditorPickTerrainMarker | 1u, 1u, 1u));
}

// 49.5절: 선택 코드는 UE EditorSelection stencil 식이다 — 선택은 색 0·id 번호 mod 28 + 4(예약 0–3
// 위), 하위 선택은 색 1·id 번호 mod 32, 둘 다면 하위 선택, 아니면 0이다.
TEST(EditorSelection_CodeMatchesUeStencilRule) {
    CHECK(render::EditorSelectionCode(0, true, false) == 4);
    CHECK(render::EditorSelectionCode(27, true, false) == 31);
    CHECK(render::EditorSelectionCode(28, true, false) == 4);
    CHECK(render::EditorSelectionCode(33, false, true) == ((1u << 5) | 1u));
    CHECK(render::EditorSelectionCode(33, true, true) == ((1u << 5) | 1u));
    CHECK(render::EditorSelectionCode(7, false, false) == 0);
    for (uint32 outline = 0; outline < 200; ++outline) {
        const uint32 code = render::EditorSelectionCode(outline, true, false);
        CHECK(code >= render::EditorSelectionReservedIds);
        CHECK(code < render::EditorSelectionUniqueIds);
    }
}

// ViewDesc 선택색 검사: 음수·비유한 색과 비유한 강조 세기는 거부이고, 강조 세기는 [0, 1]로 잘린다.
// 기본 하위 선택색은 UE GetSubduedSelectionColor 값이다. 직교 view는 반투명 picking을 늘 켠다.
TEST(EditorSelection_ViewDescValidation) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    ViewDesc view = EditorView();
    CHECK(view.editorSubduedSelectionColor.r == 0.6624f &&
          view.editorSubduedSelectionColor.g == 0.4582f &&
          view.editorSubduedSelectionColor.b == 0.2994f);
    CHECK(render::ValidateViewDesc(view) == nullptr);
    ViewDesc negative = view;
    negative.editorSelectionColor.g = -0.1f;
    CHECK(render::ValidateViewDesc(negative) != nullptr);
    ViewDesc infinite = view;
    infinite.editorSubduedSelectionColor.b = platform::BitCast<float>(0x7f800000u);
    CHECK(render::ValidateViewDesc(infinite) != nullptr);
    ViewDesc notFinite = view;
    notFinite.editorSelectionHighlightIntensity = platform::BitCast<float>(0x7fc00000u);
    CHECK(render::ValidateViewDesc(notFinite) != nullptr);

    view.editorSelectionHighlightIntensity = 3.0f;
    view.editorAllowSelectTranslucent = false;
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const ViewDesc>(&view, 1);
    REQUIRE(renderer.ApplyFrame(packet, 1));
    REQUIRE(renderer.Views().Size() == 1);
    CHECK(renderer.Views()[0].view.editorSelectionHighlightIntensity == 1.0f);
    CHECK(!renderer.Views()[0].view.editorAllowSelectTranslucent);
    view.projection = render::ViewProjection::Orthographic;
    view.orthoWidth = 1000.0;
    view.orthoNearPlane = 0.0;
    view.orthoFarPlane = 5000.0;
    REQUIRE(renderer.ApplyFrame(packet, 2));
    CHECK(renderer.Views()[0].view.editorAllowSelectTranslucent);
}

// 49.4절 판정: 에디터 view 안의 점은 Ok(그 view 결과 번호·자른 영역, view가 hit proxy를 그린다),
// 출력 밖 점·에디터가 아닌 view·packet에 없는 view는 거부다(요청마다 Warning·거부 수). 요청이 없는
// 에디터 view는 hit proxy를 그리지 않는다. hit proxy view만 편집 요소 정점(hitProxy 0·범위 밖
// 제외)과 그 최대 id를 만든다(49.8절 SP-RN2c).
TEST(Renderer_EditorPickPlansResolveAndReject) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    ViewDesc views[3] = {EditorView(0), EditorView(1), EditorView(2)};
    views[1].editorView = false;
    const EditorPickRequest picks[] = {PointPick(1, views[0].id, IntVec2(3, 4)),
                                       PointPick(2, views[0].id, IntVec2(64, 4)),
                                       PointPick(3, views[1].id, IntVec2(3, 4)),
                                       PointPick(4, ViewId{SlotHandle{9, 1}}, IntVec2(3, 4))};
    render::RenderSimpleLine lines[3] = {{Vec3d(100.0, 0.0, 0.0), Vec3d(100.0, 10.0, 0.0),
                                          render::RenderSimpleColor(255, 0, 0), 0.0f},
                                         {Vec3d(100.0, 0.0, 0.0), Vec3d(100.0, 10.0, 0.0),
                                          render::RenderSimpleColor(255, 0, 0), 0.0f},
                                         {Vec3d(100.0, 0.0, 0.0), Vec3d(100.0, 10.0, 0.0),
                                          render::RenderSimpleColor(255, 0, 0), 0.0f}};
    lines[1].hitProxy = 4;
    lines[2].hitProxy = render::EditorPickMaxElementProxies + 1;
    render::RenderSimpleElementSet elements;
    elements.collection = render::RenderSimpleElementCollection::Editor;
    elements.lines = lines;
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const ViewDesc>(views, 3);
    packet.editorPicks = picks;
    packet.simpleElements = Span<const render::RenderSimpleElementSet>(&elements, 1);
    REQUIRE(renderer.ApplyFrame(packet, 1));
    REQUIRE(renderer.Views().Size() == 3);
    CHECK(renderer.Views()[0].hitProxyElementMax == 4);
    CHECK(renderer.Views()[0].hitProxyElements.VertexCount() == 2);
    CHECK(renderer.Views()[1].hitProxyElements.IsEmpty() &&
          renderer.Views()[1].hitProxyElementMax == 0);
    const Span<const EditorPickPlan> plans = renderer.EditorPicks();
    REQUIRE(plans.Size() == 4);
    CHECK(plans[0].status == EditorPickStatus::Ok && plans[0].viewResult == 0);
    CHECK(plans[0].region.origin == IntVec2(0, 0) && plans[0].region.size == IntVec2(9, 10));
    CHECK(plans[1].status == EditorPickStatus::Rejected);
    CHECK(plans[2].status == EditorPickStatus::Rejected);
    CHECK(plans[3].status == EditorPickStatus::Rejected);
    CHECK(renderer.EditorPickRejections() == 3);
    CHECK(renderer.Views()[0].editorHitProxy);
    CHECK(!renderer.Views()[1].editorHitProxy && !renderer.Views()[2].editorHitProxy);
    CHECK(!renderer.Views()[0].simpleElements.IsEmpty());

    // 색 보정 가시화(51.8.7절 PP5b)는 편집 요소를 그리지 않는다.
    views[0].visualizeColorGrading = true;
    packet.editorPicks = Span<const EditorPickRequest>();
    REQUIRE(renderer.ApplyFrame(packet, 2));
    CHECK(renderer.Views()[0].simpleElements.IsEmpty());
    CHECK(!renderer.Views()[2].simpleElements.IsEmpty());

    // 다음 프레임은 요청이 없다(판정은 프레임마다 다시 한다).
    packet.editorPicks = Span<const EditorPickRequest>();
    REQUIRE(renderer.ApplyFrame(packet, 3));
    CHECK(renderer.EditorPicks().IsEmpty());
    CHECK(!renderer.Views()[0].editorHitProxy);
    CHECK(renderer.Views()[0].hitProxyElements.IsEmpty() &&
          renderer.Views()[0].hitProxyElementMax == 0);
    CHECK(renderer.EditorPickRejections() == 3);
}

// 고를 수 없는 인스턴스는 picking에만 나오지 않는다. 선택 표시가 있으면 외곽선은 그린다(49.4절).
TEST(Renderer_EditorPickSkipsUnselectableInstances) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    renderer_test::TestMaterial opaque(allocator, {});
    REQUIRE(opaque.ready);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    const render::RenderMaterialId material = renderer_test::DrawMaterialId;
    const render::RenderMaterialAdd materialAdd{material, opaque.Desc()};
    TestMesh mesh;
    const RenderMeshAdd meshAdd{RenderMeshId{SlotHandle{0, 1}}, mesh.desc};
    const RenderInstanceAdd adds[] = {
        {RenderInstanceId{SlotHandle{0, 1}},
         InstanceAt(500.0, &material,
                    render::RenderInstanceEditorUnpickable | render::RenderInstanceEditorSelected)},
        {RenderInstanceId{SlotHandle{1, 1}}, InstanceAt(600.0, &material)}};
    ViewDesc view = EditorView(0);
    view.outputSize = IntVec2(32, 24);
    const EditorPickRequest pick = PointPick(1, view.id, IntVec2(16, 12));
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const ViewDesc>(&view, 1);
    packet.changes.materialAdds = Span<const render::RenderMaterialAdd>(&materialAdd, 1);
    packet.changes.meshAdds = Span<const RenderMeshAdd>(&meshAdd, 1);
    packet.changes.adds = adds;
    packet.editorPicks = Span<const EditorPickRequest>(&pick, 1);
    REQUIRE(renderer.ApplyFrame(packet, 1));
    REQUIRE(renderer.Views().Size() == 1 && renderer.Views()[0].editorHitProxy);
    CHECK(CountOf(renderer.Views()[0].hitProxyBatches, render::MeshPass::HitProxy) == 1);
    CHECK(CountOf(renderer.Views()[0].selectionBatches, render::MeshPass::EditorSelection) == 1);
}

// 49.4·49.5절 편집 묶음: hit proxy는 보이는 인스턴스 전부(마스크 머티리얼은 그 머티리얼, 불투명은
// 엔진 셰이더 — UE TryAddMeshBatch), 반투명은 허용할 때만이다. 선택 깊이 묶음은 선택·하위 선택
// 인스턴스만(반투명 포함), pass EditorSelection·컬 없음이다. 편집 View 상수는 jitter 없는 투영·출력
// 크기·1표본이다.
TEST(Renderer_EditorBatchesFollowSelectionAndMaterialRules) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial opaque(allocator, {});
    renderer_test::TestMaterialOptions maskedOptions;
    maskedOptions.blendMode = BlendMode::Masked;
    maskedOptions.usesOpacityMask = true;
    renderer_test::TestMaterial masked(allocator, maskedOptions);
    renderer_test::TestMaterialOptions translucentOptions;
    translucentOptions.blendMode = BlendMode::Translucent;
    renderer_test::TestMaterial translucent(allocator, translucentOptions);
    REQUIRE(opaque.ready && masked.ready && translucent.ready);
    const render::RenderMaterialId opaqueId = renderer_test::DrawMaterialId;
    const render::RenderMaterialId maskedId{SlotHandle{1, 1}};
    const render::RenderMaterialId translucentId{SlotHandle{2, 1}};
    const render::RenderMaterialAdd materialAdds[] = {
        {opaqueId, opaque.Desc()}, {maskedId, masked.Desc()}, {translucentId, translucent.Desc()}};
    TestMesh mesh;
    const RenderMeshAdd meshAdd{RenderMeshId{SlotHandle{0, 1}}, mesh.desc};
    const RenderInstanceAdd adds[] = {
        {RenderInstanceId{SlotHandle{0, 1}},
         InstanceAt(500.0, &opaqueId, render::RenderInstanceEditorSelected)},
        {RenderInstanceId{SlotHandle{1, 1}}, InstanceAt(600.0, &maskedId)},
        {RenderInstanceId{SlotHandle{2, 1}},
         InstanceAt(700.0, &translucentId,
                    render::RenderInstanceEditorSelected | render::RenderInstanceEditorSubdued)}};
    ViewDesc views[2] = {EditorView(0), EditorView(1)};
    views[0].outputSize = IntVec2(32, 24);
    views[1].editorView = false;
    const EditorPickRequest pick = PointPick(1, views[0].id, IntVec2(16, 12));
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const ViewDesc>(views, 2);
    packet.changes.materialAdds = materialAdds;
    packet.changes.meshAdds = Span<const RenderMeshAdd>(&meshAdd, 1);
    packet.changes.adds = adds;
    packet.editorPicks = Span<const EditorPickRequest>(&pick, 1);
    REQUIRE(renderer.ApplyFrame(packet, 1));
    REQUIRE(renderer.Views().Size() == 2);
    const render::RenderViewResult& editor = renderer.Views()[0];
    REQUIRE(editor.editorHitProxy);
    CHECK(CountOf(editor.hitProxyBatches, render::MeshPass::HitProxy) == 2);
    CHECK(CountOf(editor.hitProxyBatches, render::MeshPass::HitProxyTranslucent) == 1);
    bool maskedUsesMaterial = false;
    bool opaqueUsesEngine = false;
    for (const render::InstanceBatch& batch : editor.hitProxyBatches) {
        maskedUsesMaterial = maskedUsesMaterial || batch.material == maskedId;
        opaqueUsesEngine = opaqueUsesEngine ||
                           (batch.pass == render::MeshPass::HitProxy && batch.material.IsNull());
        CHECK(batch.material != opaqueId);
    }

    CHECK(maskedUsesMaterial && opaqueUsesEngine);
    REQUIRE(editor.editorSelection);
    uint32 selected = 0;
    for (const render::InstanceBatch& batch : editor.selectionBatches) {
        CHECK(batch.pass == render::MeshPass::EditorSelection);
        CHECK(batch.cull == graphics::CullMode::None);
        selected += batch.count;
    }

    CHECK(selected == 2);
    // 편집 View 상수: jitter 없는 투영, 출력 크기 대상(원점 0), 1표본이다.
    const render::ViewConstants& constants = editor.editorConstants;
    const shader::ShaderFloat4x4 noJitter =
        render::ToShaderMatrix(editor.view.translatedWorldToClipNoJitter);
    CHECK(SameBytes(&constants.translatedWorldToClip, &noJitter, sizeof(noJitter)));
    CHECK(constants.renderSize.x == 32.0f && constants.renderSize.y == 24.0f);
    CHECK(constants.viewRectMin.x == 0.0f && constants.viewRectMin.y == 0.0f);
    CHECK(constants.msaaSampleCount == 1);
    // 에디터가 아닌 view는 편집 묶음이 없다.
    const render::RenderViewResult& game = renderer.Views()[1];
    CHECK(!game.editorHitProxy && !game.editorSelection);
    CHECK(game.hitProxyBatches.IsEmpty() && game.selectionBatches.IsEmpty());

    // 반투명 picking을 끄면 hit proxy에서 빠지지만 선택 깊이에는 남는다(UE bUseSelectionOutline).
    views[0].editorAllowSelectTranslucent = false;
    packet.changes = render::SceneChangeList{};
    REQUIRE(renderer.ApplyFrame(packet, 2));
    const render::RenderViewResult& opaqueOnly = renderer.Views()[0];
    CHECK(CountOf(opaqueOnly.hitProxyBatches, render::MeshPass::HitProxyTranslucent) == 0);
    CHECK(CountOf(opaqueOnly.hitProxyBatches, render::MeshPass::HitProxy) == 2);
    CHECK(CountOf(opaqueOnly.selectionBatches, render::MeshPass::EditorSelection) == 2);

    // 색 보정 가시화는 외곽선만 그리지 않는다(51.8.7절 PP5b). 메시 picking은 그대로다.
    views[0].visualizeColorGrading = true;
    REQUIRE(renderer.ApplyFrame(packet, 3));
    CHECK(!renderer.Views()[0].editorSelection && renderer.Views()[0].editorHitProxy);
    CHECK(renderer.Views()[0].selectionBatches.IsEmpty());
    views[0].visualizeColorGrading = false;

    // 고를 수 없는 인스턴스는 hit proxy에서만 빠진다. 선택 깊이와 base pass에는 남는다.
    const auto drawn = [&renderer]() noexcept {
        uint32 count = 0;
        for (const render::InstanceBatch& batch : renderer.Views()[0].baseBatches) {
            count += batch.count;
        }

        return count;
    };
    const uint32 baseCount = drawn();
    const render::RenderInstanceFlagsUpdate unpickable[] = {
        {adds[0].id, render::RenderInstanceVisible | render::RenderInstanceEditorSelected |
                         render::RenderInstanceEditorUnpickable}};
    packet.changes.flagUpdates = unpickable;
    REQUIRE(renderer.ApplyFrame(packet, 4));
    CHECK(CountOf(renderer.Views()[0].hitProxyBatches, render::MeshPass::HitProxy) == 1);
    CHECK(CountOf(renderer.Views()[0].selectionBatches, render::MeshPass::EditorSelection) == 2);
    CHECK(baseCount != 0 && drawn() == baseCount);

    // 선택을 풀면(플래그 갱신) 선택 깊이 묶음이 없다. 요청이 없으면 hit proxy도 없다.
    const render::RenderInstanceFlagsUpdate cleared[] = {
        {adds[0].id, render::RenderInstanceVisible}, {adds[2].id, render::RenderInstanceVisible}};
    packet.changes.flagUpdates = cleared;
    packet.editorPicks = Span<const EditorPickRequest>();
    REQUIRE(renderer.ApplyFrame(packet, 5));
    CHECK(!renderer.Views()[0].editorSelection && !renderer.Views()[0].editorHitProxy);
    CHECK(renderer.Views()[0].selectionBatches.IsEmpty());
}

} // namespace editor_picking_tests_file
