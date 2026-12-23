#pragma once

#include <MaterialSchema/MaterialDoubleParts.h>

namespace rocks::material {

// double 값을 Double 값(LWC) tile + offset 쌍으로 나눈다(Docs/Design/MaterialSystem 6.9절, Ignis
// 14.9.2절 "형"). tile = floor(v / MaterialDoubleTileSize + 0.5)(double로 계산 — floor는
// DeterministicMath라 기계와 무관하다), offset = float(v − tile × MaterialDoubleTileSize)다(크기가
// 2의 거듭제곱이라 뺄셈은 double에서 정확하고 float 변환 한 번만 반올림한다).
//
// 같은 값을 내야 하는 세 곳이 이 함수 하나를 부른다: 런타임 상수 프로그램의 DoubleTile·
// DoubleOffset 칸(MaterialRuntime), 생성 원문의 Double 상수(MaterialSourceWriter), Ignis 머티리얼
// 해석기의 Double 입력·상수. tile 경계는 ±MaterialDoubleTileSize / 2(±1,048,576 cm)다.
//
// 사용 예:
//   const MaterialDoubleParts parts = SplitMaterialDouble(1048576.0); // {1, -1048576}
//
// 스레드: 순수 함수라 어느 스레드에서나 부를 수 있다. NaN·Inf 입력은 IEEE 결과를 그대로 낸다(tile
// NaN·±Inf).
ROCKS_MATERIALSCHEMA_API MaterialDoubleParts SplitMaterialDouble(double value) noexcept;

} // namespace rocks::material
