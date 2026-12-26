#pragma once

#include <Base/Types.h>

// UE Niagara CPU simplex noise(NiagaraSimplexNoise.cpp)를 연산 차례 그대로 옮긴 함수다
// (Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.2절, PUD280). UE CPU VM 결과와
// 비트로 같아야 하므로 식을 묶거나 바꾸지 않는다(빌드는 FMA 축약을 끈다 — -ffp-contract=off).
namespace rocks::detail {

// 점·offset·curl 값의 성분 수(xyz)와 Jacobian 행의 칸 수(d/dx, d/dy, d/dz, 값)다.
inline constexpr usize PlumeSimplexAxes = 3;
inline constexpr usize PlumeSimplexJacobianColumns = 4;

// seed에서 noise 장 offset(xyz)을 만든다(UE SimplexNoiseOffsetFromSeed).
void PlumeSimplexNoiseOffset(uint32 seed, float (&offset)[PlumeSimplexAxes]) noexcept;

// v(xyz)에서 simplex noise 세 장의 Jacobian을 만든다(UE JacobianSimplex_ALU). 행 i는 장 i의
// (d/dx, d/dy, d/dz, 값)이다. 범위 밖(int32를 넘는 격자)·NaN 입력도 정의된 값이다(9.12.2절).
void PlumeJacobianSimplex(
    const float (&v)[PlumeSimplexAxes],
    float (&jacobian)[PlumeSimplexAxes][PlumeSimplexJacobianColumns]) noexcept;

// v(xyz)의 curl noise 표본이다(UE SampleNoiseField — J[1][2] − J[2][1], J[2][0] − J[0][2],
// J[0][1] − J[1][0]). v는 이미 offset을 더한 점이다.
void PlumeCurlNoise(const float (&v)[PlumeSimplexAxes], float (&value)[PlumeSimplexAxes]) noexcept;

} // namespace rocks::detail
