#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// 천 LOD 하나의 속도장이다(Docs/Design/ClothSimulation 9.7절·12.2절, UE FVelocityAndPressureField —
// legacy 그룹 속도장). 압력과 공기역학(drag·lift)을 한 식으로 계산한다. 요소는 LOD 삼각형 전체이고,
// substep마다 적분 전에 요소 힘을 계산해 동적 입자 가속도에 더한다. 배열은 AddCloth 때 잡는다(값이
// Animatable이라 실행 중 켜질 수 있다).
namespace rocks {

// UE legacy 설정 변환의 공기 밀도(kg/m³ — ChaosClothingSimulationConfig.cpp:204)다.
inline constexpr float ClothDefaultFluidDensity = 1.225f;

struct ClothVelocityField {
    explicit ClothVelocityField(Allocator& allocator) noexcept
        : pressureWeights(allocator), dragWeights(allocator), outerDragWeights(allocator),
          liftWeights(allocator), outerLiftWeights(allocator), forces(allocator),
          accelerations(allocator) {
    }

    // 요소(삼각형 목록 순서)마다 대상 map 평균 w_t다(9.7.2절 식). map이 없으면(길이가 다르면) 비어
    // 있다. 대상은 차례로 Pressure·Drag·OuterDrag·Lift·OuterLift다.
    Array<float> pressureWeights;
    Array<float> dragWeights;
    Array<float> outerDragWeights;
    Array<float> liftWeights;
    Array<float> outerLiftWeights;
    // 요소마다 이번 substep 힘이다(켜진 substep에만 쓴다).
    Array<Vec3> forces;
    // LOD 입자마다 이번 substep 가속도(천 중력 + 외력 + 요소 힘 × 역질량)다. 동적 입자만 읽는다.
    Array<Vec3> accelerations;
};

} // namespace rocks
