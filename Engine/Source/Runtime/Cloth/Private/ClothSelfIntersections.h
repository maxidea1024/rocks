#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// 천 LOD 하나의 엉킴 풀기다(Docs/Design/ClothSimulation 12.5절 — UE FPBDTriangleMeshCollisions의
// 교차·GIA·윤곽 최소화와 FPBDTriangleMeshIntersections). collision spring init이 해시를 만든 뒤
// 가장자리–면 교차를 찾고 윤곽을 만들어 채운다(색은 spring 제약 찾기가 쓴다). init 적용이 윤곽
// 최소화 목록으로 p를 한 번 민다. 교차 수 버퍼는 용량 capacity(처음 3 × 가장자리)이고 넘으면
// substep이 늘린다(CXD29). 나머지 버퍼는 AddCloth가 다 잡는다.
namespace rocks {

struct ClothSelfIntersections {
    explicit ClothSelfIntersections(Allocator& allocator) noexcept
        : edges(allocator), edgeFaces(allocator), faceEdges(allocator),
          pointTriangleStarts(allocator), pointTriangles(allocator), vertexContours(allocator),
          vertexColors(allocator), triangleContours(allocator), triangleColors(allocator),
          hitEdges(allocator), hitFaces(allocator), hitCoordinates(allocator),
          hitNormals(allocator), hitConsumed(allocator), edgeHitStarts(allocator), pairs(allocator),
          sections(allocator), pairHits(allocator), pairHitFlips(allocator),
          buildSections{Array<int32>(allocator), Array<int32>(allocator)}, bundle(allocator),
          regions(allocator), queues{Array<uint32>(allocator), Array<uint32>(allocator)},
          triangleSlots(allocator), uniqueTriangles(allocator), uniqueCounts(allocator),
          simplified(allocator), simplifiedOrder(allocator), thinTriangles(allocator),
          seedTriangles(allocator), contourVertices(allocator), contourGradients(allocator) {
    }

    // useSelfCollisions ∧ useSelfIntersections ∧ 동적 삼각형 있음이다(AddCloth 때 정한다).
    bool enabled = false;
    // 위상(12.5.3절 — 동적 부분 메시): 가장자리마다 꼭짓점 둘(solver 입자 번호, 작은 쪽 먼저)과
    // 면 둘(동적 삼각형 번호, 없으면 −1), 동적 삼각형마다 지역 가장자리 셋의 가장자리 번호다.
    Array<uint32> edges;
    Array<int32> edgeFaces;
    Array<uint32> faceEdges;
    // LOD 정점 v를 쓰는 동적 삼각형(오름차순)은
    // pointTriangles[pointTriangleStarts[v], pointTriangleStarts[v + 1])다.
    Array<uint32> pointTriangleStarts;
    Array<uint32> pointTriangles;
    // GIA 색(12.5.6절 — UE FGIAColor의 윤곽 번호 bit·색 bit)이다. 정점 색은 LOD 정점마다, 삼각형
    // 색은 동적 삼각형마다다. substep마다 0으로 시작한다.
    Array<uint32> vertexContours;
    Array<uint32> vertexColors;
    Array<uint32> triangleContours;
    Array<uint32> triangleColors;
    // 이번 substep 교차(12.5.4절 — 앞 hitCount개, 가장자리 번호 차례)다: 가장자리, 면, (s, u, v),
    // 면 법선, 윤곽 만들기가 쓴 표지다. 가장자리 e의 교차는 [edgeHitStarts[e],
    // edgeHitStarts[e + 1])다.
    Array<uint32> hitEdges;
    Array<uint32> hitFaces;
    Array<Vec3> hitCoordinates;
    Array<Vec3> hitNormals;
    Array<uint8> hitConsumed;
    Array<uint32> edgeHitStarts;
    uint32 hitCount = 0;
    // 교차 수 버퍼의 용량 C다(hitEdges·hitFaces·hitCoordinates·hitNormals·hitConsumed·pairs·
    // pairHits·pairHitFlips·contourVertices·contourGradients는 C, sections는 3C, buildSections·
    // bundle은 C + 2에 맞춘다).
    usize capacity = 0;
    // 윤곽 쌍(12.5.5절 — 앞 pairCount개)이다. 쌍마다 int32 열 개다: 닫힘 상태, 고리 꼭짓점 수,
    // 경계 가장자리 수(색 윤곽 0·1), 구간 시작·수(색 윤곽 0), 구간 시작·수(색 윤곽 1), 쓴 교차
    // 시작·수.
    Array<int32> pairs;
    uint32 pairCount = 0;
    // 구간이다(구간마다 int32 넷 — 삼각형, 고리 꼭짓점 지역 번호, 가로지른 지역 가장자리 둘).
    // 쌍의 색 윤곽 구간은 붙어 있다. sectionCount는 쓴 구간 수다.
    Array<int32> sections;
    uint32 sectionCount = 0;
    // 쌍이 쓴 교차(교차 번호)와 기울기 뒤집음 표지다(쌍마다 붙어 있다).
    Array<uint32> pairHits;
    Array<uint8> pairHitFlips;
    uint32 pairHitCount = 0;
    // 쌍 하나를 만드는 동안의 색 윤곽 둘 구간이다(구간마다 int32 넷).
    Array<int32> buildSections[2];
    // 채우기 묶음(구간 번호 — UE ContourSegments 넣은 차례)이다.
    Array<uint32> bundle;
    // 채우기 버퍼(12.5.6절): 영역 표·queue 둘(LOD 정점), 삼각형 칸 표(동적 삼각형 — −1이면
    // 없음)·첫 등장 삼각형·세기(삼각형마다 가로지름 셋·고리 셋)·줄인 구간(int32 넷 — 얇은 삼각형은
    // 삼각형 −1)·줄인 구간 차례·얇은 삼각형·씨앗 후보(동적 삼각형)다.
    Array<uint8> regions;
    Array<uint32> queues[2];
    Array<int32> triangleSlots;
    Array<uint32> uniqueTriangles;
    Array<int32> uniqueCounts;
    Array<int32> simplified;
    Array<uint32> simplifiedOrder;
    Array<uint32> thinTriangles;
    Array<uint32> seedTriangles;
    // 윤곽 최소화 목록(12.5.7절 — 앞 contourCount개)이다: 항목마다 가장자리 꼭짓점 둘·면 꼭짓점
    // 셋(solver 입자 번호)과 전역 기울기다.
    Array<uint32> contourVertices;
    Array<Vec3> contourGradients;
    uint32 contourCount = 0;
};

} // namespace rocks
