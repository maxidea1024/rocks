#pragma once

#include <Base/Types.h>
#include <RenderData/RenderIds.h>

// skinned 렌더 메시의 천 섹션 하나다(Docs/Design/Renderer 38.5e절 RS12e, 천 시뮬레이션 5.2절 —
// UE FSkelMeshRenderSection::ClothingData·ClothMappingDataLODs[0]). 그 section의 정점은
// SkinnedMeshCloth 정점 입력으로 그리고, dataIndex번 천 결과(RenderClothData)에 얹는다.
//
// 매핑은 메시 버퍼 안 mappingsOffset부터 정점(firstVertex 기준) × influenceCount개, 64 byte씩이다
// (천 7.7.3절 배치 — 위치·법선·tangent Vec4 셋, sourceIndices uint16 넷, weight float, 채움 4
// byte). 렌더러는 R32Uint view로 읽으므로 시작 byte는 RenderClothMappingAlignment의 배수다.
//
// 사용 예(메시 렌더 캐시):
//   render::RenderMeshClothSection cloth;
//   cloth.section = 2;
//   cloth.mappingsBuffer = bulk;
//   cloth.mappingsOffset = lodMappingOffset;
//
// 스레드: 값 타입이다(동기화 없음).
namespace rocks::render {

// 렌더 정점 하나의 매핑 수다(하나 또는 다섯 — UE NUM_INFLUENCES_PER_VERTEX, 천 7.7절).
inline constexpr uint32 RenderClothInfluencesSingle = 1;
inline constexpr uint32 RenderClothInfluencesMultiple = 5;
// 매핑 하나의 byte 수와 매핑 구간 시작 byte의 배수다.
inline constexpr uint64 RenderClothMappingBytes = 64;
inline constexpr uint64 RenderClothMappingAlignment = 4;

struct RenderMeshClothSection {
    // 메시 section 번호다(RenderMeshDesc::sections 안).
    uint32 section = 0;
    // 천 데이터 번호다(쿠킹 SkinnedClothSection::dataIndex — RenderClothData::dataIndex와 맞춘다).
    uint32 dataIndex = 0;
    // 섹션 정점 구간이다(정점 번호 firstVertex … firstVertex + vertexCount − 1).
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
    // RenderClothInfluencesSingle 또는 RenderClothInfluencesMultiple이다.
    uint32 influenceCount = RenderClothInfluencesSingle;
    // 매핑이 쓰는 시뮬레이션 정점 번호의 최댓값 + 1이다(skin만 쓰는 영향의 번호는 세지 않는다).
    // 천 결과의 정점 수는 이 값 이상이어야 한다.
    uint32 requiredSimVertices = 0;
    // 매핑이 놓인 메시 버퍼와 그 안 시작 byte다.
    RenderBufferRef mappingsBuffer;
    uint64 mappingsOffset = 0;
};

} // namespace rocks::render
