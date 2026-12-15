#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothTether.h>
#include <Meta/Annotations.h>

// 천 tether 묶음 목록이다(Docs/Design/ClothSimulation 2.3절·7.2절, UE FClothTetherData —
// CRC/Public/ClothTetherData.h, 묶음의 배열을 평평하게 폈다).
namespace rocks {

// 묶음 b는 tethers[batchStarts[b] .. batchStarts[b + 1])이다(마지막 묶음은 끝까지). 한 묶음 안
// tether는 같은 동적 입자를 두 번 쓰지 않아 병렬로 풀 수 있다(UE 묶음 규칙 — 쿠킹 CX2 계약, 검증은
// 보지 않는다). 검증 규칙(ValidateClothingData): tether가 없으면 batchStarts도 비고, 있으면 0으로
// 시작해 엄격 증가하며 모두 < tether 수, tether마다 두 입자가 정점 안이고 서로 다르며 거리 ≥ 0이다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothTethers {
    ROCKS_GENERATED_BODY()

    explicit ClothTethers(Allocator& allocator) noexcept
        : tethers(allocator), batchStarts(allocator) {
    }

    ROCKS_PROPERTY() Array<ClothTether> tethers;
    ROCKS_PROPERTY() Array<uint32> batchStarts;
};

} // namespace rocks
