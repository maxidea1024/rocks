#pragma once

#include <Base/Types.h>

namespace rocks::math {

// 1D Perlin 잡음이다(UE FMath::PerlinNoise1D — UnrealMath.cpp). 주기 256, 정수 점에서 0, 결과는
// (−1, 1)이다. 순열 256·기울기 ±k/8·5차 fade로 UE와 같은 값을 낸다.
//
// 사용 예(카메라 흔들림 — offset을 시간 × 주파수만큼 나아가며 읽는다):
//   offset += deltaSeconds * frequency;
//   const float value = amplitude * math::PerlinNoise1D(offset);
//
// 비유한 입력의 결과는 정하지 않는다. 스레드: 상태가 없어 어느 스레드에서나 부를 수 있다.
ROCKS_CORE_API float PerlinNoise1D(float x) noexcept;

} // namespace rocks::math
