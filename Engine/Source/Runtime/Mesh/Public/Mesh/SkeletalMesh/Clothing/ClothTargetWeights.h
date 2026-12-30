#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Meta/Annotations.h>

// 시뮬레이션 메시에 밀어 넣은 weight map 하나다(Docs/Design/ClothSimulation 2.3절, UE
// FClothPhysicalMeshData::WeightMaps의 한 항목 — 대상 → FPointWeightMap 값).
namespace rocks {

// 대상과 정점마다 값 하나다. 쿠킹이 켜진 칠한 map(ClothWeightMap)을 대상별로 옮긴다(UE
// PushWeightsToMesh). 검증 규칙(ValidateClothingData): 대상은 None이 아니고 메시 안 map끼리 엄격
// 증가, 값 수 = 정점 수.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothTargetWeights {
    ROCKS_GENERATED_BODY()

    explicit ClothTargetWeights(Allocator& allocator) noexcept : values(allocator) {
    }

    ROCKS_PROPERTY() ClothWeightTarget target = ClothWeightTarget::None;
    ROCKS_PROPERTY() Array<float> values;
};

} // namespace rocks
