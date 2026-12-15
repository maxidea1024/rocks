#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// 천 LOD 하나의 압력 속도장이다(Docs/Design/ClothSimulation 9.7절, UE FVelocityAndPressureField —
// legacy 그룹 속도장). 요소는 LOD 삼각형 전체이고, substep마다 적분 전에 요소 힘을 계산해 동적
// 입자 가속도에 더한다. 배열은 AddCloth 때 잡는다(값이 Animatable이라 실행 중 켜질 수 있다).
namespace rocks {

struct ClothPressureField {
    explicit ClothPressureField(Allocator& allocator) noexcept
        : weights(allocator), forces(allocator), accelerations(allocator) {
    }

    // 요소(삼각형 목록 순서)마다 Pressure map 평균 w_t다. map이 없으면(길이가 다르면) 비어 있다.
    Array<float> weights;
    // 요소마다 이번 substep 힘이다(켜진 substep에만 쓴다).
    Array<Vec3> forces;
    // LOD 입자마다 이번 substep 가속도(천 중력 + 요소 힘 × 역질량)다. 동적 입자만 읽는다.
    Array<Vec3> accelerations;
};

} // namespace rocks
