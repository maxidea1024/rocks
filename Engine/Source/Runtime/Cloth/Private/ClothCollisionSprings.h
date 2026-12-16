#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// 천 LOD 하나의 collision spring(입자–삼각형 자기 충돌)이다(Docs/Design/ClothSimulation 12.4절 —
// UE FPBDTriangleMeshCollisions·FPBDCollisionSpringConstraints, 엉킴 풀기 없이). substep init이
// 동적 삼각형 계층 공간 해시를 x로 만들고 동적 정점마다 가까운 삼각형(최대 셋)으로 제약을 찾는다.
// 반복마다 충돌 규칙 뒤에 입자를 삼각형 면에서 두께만큼 밀어낸다. 모든 버퍼는 AddCloth가 잡는다.
namespace rocks {

struct ClothCollisionSprings {
    explicit ClothCollisionSprings(Allocator& allocator) noexcept
        : triangles(allocator), vertices(allocator), neighborStarts(allocator),
          neighbors(allocator), elementKeys(allocator), elementTriangles(allocator),
          elementNext(allocator), heads(allocator), boundsMin(allocator), boundsMax(allocator),
          usedLods(allocator), usedLodSizes(allocator), candidates(allocator),
          resultTriangles(allocator), resultBarys(allocator), resultPoints(allocator),
          resultPhis(allocator), resultOrder(allocator), constraints(allocator), barys(allocator),
          flips(allocator) {
    }

    // useSelfCollisions다(AddCloth 때 정한다).
    bool enabled = false;
    // t = Max(selfCollisionThickness, 0), μ = Clamp(selfCollisionFriction, 0, 1)다(AddCloth 때 한
    // 번 — NonAnimatable).
    float thickness = 0.0f;
    float friction = 0.0f;
    // 동적 삼각형이다(삼각형마다 solver 입자 번호 셋 — 차례가 동적 삼각형 번호).
    Array<uint32> triangles;
    // 동적 정점이다(solver 입자 번호 — 첫 등장 차례, invM > 0).
    Array<uint32> vertices;
    // 이웃 끔 목록이다. LOD 정점 v의 이웃(거리 1…5, LOD 정점 번호 오름차순)은
    // neighbors[neighborStarts[v], neighborStarts[v + 1])다.
    Array<uint32> neighborStarts;
    Array<uint32> neighbors;
    // 해시 원소(용량 8 × 동적 삼각형)마다 열쇠 x·y·z·LOD, 삼각형, 같은 버킷의 다음 원소(−1이면
    // 끝)다. 이번 substep에 넣은 수가 elementCount다.
    Array<int32> elementKeys;
    Array<uint32> elementTriangles;
    Array<int32> elementNext;
    uint32 elementCount = 0;
    // 버킷마다 첫 원소다(크기는 RoundUpToPowerOfTwo(2 × 동적 삼각형), −1이면 비었다).
    Array<int32> heads;
    // 동적 삼각형마다 x 상자다.
    Array<Vec3> boundsMin;
    Array<Vec3> boundsMax;
    // 쓴 LOD와 칸 크기다(UE UsedLods 차례 — 앞 usedLodCount개).
    Array<int32> usedLods;
    Array<float> usedLodSizes;
    uint32 usedLodCount = 0;
    // 정점 하나의 질의 버퍼다(크기 = 동적 삼각형 수): 넓은 시험 후보, 좁은 시험 결과(삼각형·무게·
    // 최근접 점·φ), 정렬 차례.
    Array<uint32> candidates;
    Array<uint32> resultTriangles;
    Array<Vec3> resultBarys;
    Array<Vec3> resultPoints;
    Array<float> resultPhis;
    Array<uint32> resultOrder;
    // 이번 substep 제약이다(용량 3 × 동적 정점 — 앞 constraintCount개). 제약마다 입자·삼각형
    // 꼭짓점 셋(solver 입자 번호), 무게, 표지(bit 0 면 방향 뒤집음, bit 1 GIA 뒤집음 — 마찰 0,
    // 12.5.8절)다.
    Array<uint32> constraints;
    Array<Vec3> barys;
    Array<uint8> flips;
    uint32 constraintCount = 0;
};

} // namespace rocks
