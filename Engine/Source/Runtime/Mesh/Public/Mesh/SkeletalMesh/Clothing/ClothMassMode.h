#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 천 입자 질량을 정하는 방식이다(Docs/Design/ClothSimulation 2.4절, UE EClothMassMode — 값 순서가
// 같다).
namespace rocks {

ROCKS_ENUM()
enum class ClothMassMode : uint8 {
    // 모든 입자가 uniformMass(kg)다.
    UniformMass,
    // 천 전체 질량 totalMass(kg)를 이웃 면적 비례로 나눈다.
    TotalMass,
    // 밀도 density(kg/m²) × 이웃 면적이다.
    Density
};

} // namespace rocks
