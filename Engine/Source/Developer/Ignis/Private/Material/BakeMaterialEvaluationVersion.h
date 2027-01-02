#pragma once

#include <Base/Types.h>

namespace rocks::bake_material {

// 머티리얼 평가의 판이다(Docs/Design/Ignis 14.9.12절 "판"). 같은 입력에서 평가 결과가 달라지는
// 변경이면 올린다. 평가 결과를 간직하는 쪽(HLOD)이 자기 key에 넣는다.
//
// Ignis의 key는 이 값을 읽지 않는다(넣으면 모든 레벨이 낡은 것이 된다). 그래서 올릴 때는 Ignis의
// 판(BakeFingerprintVersion과 표면 키)도 함께 올린다.
inline constexpr uint32 BakeMaterialEvaluationVersion = 1;

} // namespace rocks::bake_material
