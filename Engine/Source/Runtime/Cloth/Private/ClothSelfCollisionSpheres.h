#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

// 천 LOD 하나의 자기 충돌 구 구속이다(Docs/Design/ClothSimulation 12.3절 — UE
// FPBDSelfCollisionSphereConstraints). 쿠킹한 정점 부분 집합의 입자끼리 반경 radius 구 둘이 겹치면
// 밀어낸다. substep init이 점 공간 해시로 쌍을 찾고, 반복마다 충돌 규칙 뒤에 적용한다.
namespace rocks {

struct ClothSelfCollisionSpheres {
    explicit ClothSelfCollisionSpheres(Allocator& allocator) noexcept
        : particles(allocator), cells(allocator), next(allocator), heads(allocator),
          pairs(allocator) {
    }

    // useSelfCollisionSpheres ∧ ¬useSelfCollisions ∧ 집합이 비지 않음이다(AddCloth 때 정한다).
    bool enabled = false;
    // UE Max(selfCollisionSphereRadius, 0)다(AddCloth 때 한 번 — NonAnimatable).
    float radius = 0.0f;
    // 항목마다 solver 입자 번호다(selfCollisionVertices + LOD offset, 오름차순).
    Array<uint32> particles;
    // 해시 원소(항목과 같은 번호)마다 칸 x·y·z와 같은 버킷의 다음 원소(−1이면 끝)다.
    Array<int32> cells;
    Array<int32> next;
    // 버킷마다 첫 원소다(크기는 항목 수를 올린 2의 거듭제곱, −1이면 비었다).
    Array<int32> heads;
    // 이번 substep에 찾은 쌍이다(쌍마다 solver 입자 번호 둘 — 적용 차례).
    Array<uint32> pairs;
};

} // namespace rocks
