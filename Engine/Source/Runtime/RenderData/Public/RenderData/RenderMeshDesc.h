#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshClothSection.h>
#include <RenderData/RenderMeshCards.h>
#include <RenderData/RenderMeshDistanceField.h>
#include <RenderData/RenderMeshPolyte.h>
#include <RenderData/RenderMeshShapeKey.h>

// 렌더 메시 기술이다(Docs/Design/Renderer 22.5절). 게임 lane이 버퍼를 렌더 lane에 올린
// 뒤(PostResource) 메시 추가 명령으로 넘긴다. 정점 stream의 location은 21.5절 표다(0 위치 필수, 1
// tangent, 2 법선, 3–6 UV 쌍, 7 색).
//
// 사용 예:
//   const render::RenderVertexStreamDesc streams[] = {{buffer, 0, 12,
//   graphics::VertexFormat::Float3, 0}}; render::RenderMeshDesc mesh; mesh.streams = streams;
namespace rocks::render {

// 정점 stream location 표다(Renderer 21.5절 0–7, skin 메시 영향 8–11 — 38.5a절 RS12a). 렌더러와
// 메시 렌더 캐시(WorldIntegration)가 같이 쓴다(38.5d절 RS12d1).
inline constexpr uint32 RenderMeshMaxStreams = 12;
// 위치(필수, Float3)·tangent·법선·첫 UV 쌍(3–6)·색 location이다.
inline constexpr uint32 RenderMeshPositionLocation = 0;
inline constexpr uint32 RenderMeshTangentLocation = 1;
inline constexpr uint32 RenderMeshNormalLocation = 2;
inline constexpr uint32 RenderMeshFirstTexCoordLocation = 3;
inline constexpr uint32 RenderMeshColorLocation = 7;
// UV 쌍 수(location 3–6)와 UV 채널 상한(MeshDrawConstants.texCoordCount)이다.
inline constexpr uint32 RenderMeshTexCoordPairs = 4;
inline constexpr uint32 RenderMeshMaxTexCoords = 8;
// skin 메시 영향 번호·가중치 location과 둘째 벌(영향 8개)이다.
inline constexpr uint32 RenderMeshBoneIndicesLocation = 8;
inline constexpr uint32 RenderMeshBoneWeightsLocation = 9;
inline constexpr uint32 RenderMeshBoneIndicesExtraLocation = 10;
inline constexpr uint32 RenderMeshBoneWeightsExtraLocation = 11;
// skin 메시 정점당 영향 수(4·8)다.
inline constexpr uint32 RenderMeshInfluencesLow = 4;
inline constexpr uint32 RenderMeshInfluencesHigh = 8;
// morph 자료 원소 크기다(38.5c절 RS12c — offsets uint32, entries uint4). 버퍼 안 시작 byte는 그
// 배수다(typed view 원소 단위로 읽는다).
inline constexpr uint64 RenderMorphOffsetBytes = 4;
inline constexpr uint64 RenderMorphEntryBytes = 16;

// 정점 stream 하나다(버퍼 안 시작 byte·stride·형식·셰이더 location).
struct RenderVertexStreamDesc {
    RenderBufferRef buffer;
    uint64 offset = 0;
    uint32 stride = 0;
    graphics::VertexFormat format = graphics::VertexFormat::Float3;
    uint32 location = 0;
};

// index 버퍼다.
struct RenderIndexBufferDesc {
    RenderBufferRef buffer;
    uint64 offset = 0;
    graphics::IndexFormat format = graphics::IndexFormat::UInt16;
};

// section 하나다(같은 인스턴스 목록으로 그린다 — 22.7절). indexCount가 0일 수 있다(Polyte의 대체
// 메시는 줄이면서 삼각형이 없어진 section도 번호를 지킨다).
struct RenderMeshSection {
    uint32 firstIndex = 0;
    uint32 indexCount = 0;
    // 어떤 pass도 그리지 않는 섹션이다(쿠킹 MeshRenderSection::disabled — UE
    // FSkelMeshRenderSection::bDisabled). 섹션 번호와 머티리얼 자리는 그대로 있다.
    bool disabled = false;
    // 그림자를 드리운다(쿠킹 MeshRenderSection::castShadow — Renderer 26.5절). 끄면 화면에는 보이고
    // 그림자에서만 빠진다. 물체의 RenderInstanceCastShadow도 켜져 있어야 드리운다.
    bool castShadow = true;
    // 광선 추적 장면에 넣는다(쿠킹 MeshRenderSection::visibleInRayTracing — RayScene 4.11절).
    bool visibleInRayTracing = true;
};

// 삼각형 묶음 하나의 삼각형 수다(section의 마지막 묶음만 적을 수 있다 — Renderer 36.7.2절 VC8b).
inline constexpr uint32 RenderMeshClusterTriangles = 128;
// 렌더러가 상자 하나로 먼저 거르는 이어진 묶음의 수다.
inline constexpr uint32 RenderMeshClustersPerGroup = 32;

// 삼각형 묶음 하나의 local 상자다. section의 묶음 k는 index [firstIndex + k × 384, 다음 384개)다.
struct RenderMeshCluster {
    Vec3 min;
    Vec3 max;
};

// 삼각형 수로 section의 묶음 수를 구한다.
constexpr uint32 RenderMeshClusterCount(uint32 triangles) noexcept {
    return triangles / RenderMeshClusterTriangles +
           (triangles % RenderMeshClusterTriangles != 0 ? 1u : 0u);
}

// local bounds다(상자 중심·반 크기와 구 반지름 — 메시 에셋 bounds, cm).
struct RenderLocalBounds {
    Vec3d center;
    Vec3d extent;
    double sphereRadius = 0.0;
};

// morph 자료 버퍼 하나다(버퍼와 그 안 시작 byte — 38.5c절 RS12c).
struct RenderMorphBufferDesc {
    RenderBufferRef buffer;
    uint64 offset = 0;
};

struct RenderMeshDesc {
    Span<const RenderVertexStreamDesc> streams;
    RenderIndexBufferDesc indices;
    Span<const RenderMeshSection> sections;
    // section 순으로 이은 삼각형 묶음이다. 비우면 section 전체가 묶음 하나다(페이지·slice마다
    // 겹치는 묶음만 그리는 voxel화가 전체를 그린다). 있으면 수가 section 묶음 수의 합이다.
    Span<const RenderMeshCluster> clusters;
    RenderLocalBounds bounds;
    // UV 채널 수(0–8 — MeshDrawConstants.texCoordCount)다.
    uint32 texCoordCount = 0;
    // 정점 수다(Renderer 21.5절 공용 기본 stream의 크기 — 색·UV stream이 없는 메시를 머티리얼
    // pass로 그릴 때 쓴다). 0이면 그런 메시의 머티리얼 pass를 그리지 않는다(Warning 한 번).
    uint32 vertexCount = 0;
    // skin 메시면 LOD bone map 크기(본 수 — 1 이상)와 정점당 영향 수(4·8)다(Renderer 38.5a절 RS12a
    // — 영향 번호 location 8·가중치 9, 영향 8개면 + 10·11). 정적 메시는 둘 다 0이다.
    uint32 boneCount = 0;
    uint32 influencesPerVertex = 0;
    // morph target 자료다(Renderer 38.5c절 RS12c — morph가 있는 skinned 메시만, 아니면 0·비움).
    // morphOffsets는 정점마다 uint32 하나씩 정점 수 + 1개 prefix(정점 v의 항목은 [offsets[v],
    // offsets[v + 1]))이고, morphEntries는 항목마다 16 byte uint4(x morph 번호, y half2(위치 x·y),
    // z half2(위치 z·법선 x), w half2(법선 y·z) — 정점 순, 한 정점 안은 morph 번호 오름차순)다. 둘
    // 다 MeshBufferReadUsage 버퍼다.
    uint32 morphTargetCount = 0;
    RenderMorphBufferDesc morphOffsets;
    RenderMorphBufferDesc morphEntries;
    // 메시를 더한 뒤에도 정점 버퍼의 내용이 바뀐다(Docs/Design/DynamicMesh 4.4절). 이 메시의
    // 인스턴스는 RenderInstanceBoundsUpdate를 받는다. 정적 메시만 되고, 미리 구운
    // 모양(clusters, distanceField, cards, polyte)을 함께 가질 수 없다.
    bool hasDynamicVertices = false;
    // 천 섹션이다(Renderer 38.5e절 RS12e — skinned 메시만, section 번호 엄격 증가, dataIndex
    // 중복 없음). 그 section은 SkinnedMeshCloth 정점 입력으로 그린다(morph는 적용하지 않는다 — UE).
    Span<const RenderMeshClothSection> clothSections;
    // 거리장이다(Renderer 37.5b절 RD2a — 정적 메시만, 없으면 null). 가리키는 값은 추가를 적용할 때
    // 복사한다.
    const RenderMeshDistanceFieldDesc* distanceField = nullptr;
    // Radia 카드다(Renderer 37.5f절 RD3b — 거리장이 있는 메시만, 없으면 null). 가리키는 값은 추가를
    // 적용할 때 복사한다.
    const RenderMeshCardsDesc* cards = nullptr;
    // 거리장과 카드의 열쇠다. 같은 열쇠로 더한 메시들은 그 둘을 나눠 쓴다. 비우면 메시마다 따로다.
    RenderMeshShapeKey shapeKey;
    // Polyte다(Docs/Design/Polyte 4.1절, 없으면 null). 있으면 위의 stream과 section은 Polyte를 쓰지
    // 않는 경로가 그리는 대체 메시다. 스킨 메시는 morph와 천 섹션이 없을 때만 가진다(8.1절).
    // 가리키는 값은 추가를 적용할 때 복사한다.
    const RenderMeshPolyteDesc* polyte = nullptr;
};

} // namespace rocks::render
