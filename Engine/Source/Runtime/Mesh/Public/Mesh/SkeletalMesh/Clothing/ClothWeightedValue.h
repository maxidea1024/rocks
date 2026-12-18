#pragma once

#include <Meta/Annotations.h>

// weight map으로 섞는 천 설정 값이다(Docs/Design/ClothSimulation 2.4절, UE
// FChaosClothWeightedValue).
namespace rocks {

// map 값이 0이면 low, 1이면 high, 그 사이는 선형이다. 해당 대상의 map이 없으면 low다.
//
// 사용 예:
//   config.edgeStiffnessWeighted = ClothWeightedValue{0.5f, 1.0f};
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothWeightedValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Weighted Value", DisplayName = "Low Weight") float low = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Weighted Value", DisplayName = "High Weight")
    float high = 1.0f;
};

} // namespace rocks
