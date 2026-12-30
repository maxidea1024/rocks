#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 천 장거리 부착(tether) 하나다(Docs/Design/ClothSimulation 2.3절·7.2절, UE FClothTetherData 원소
// TTuple<int32, int32, float> — CRC/Private/ClothTetherData.cpp:307, 고정·동적·거리 순).
namespace rocks {

// 동적 입자가 고정 입자에서 referenceLength(cm) × tetherScale보다 멀어지지 않게 묶는다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothTether {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 kinematicIndex = 0;
    ROCKS_PROPERTY() int32 dynamicIndex = 0;
    ROCKS_PROPERTY() float referenceLength = 0.0f;
};

} // namespace rocks
