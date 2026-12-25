#pragma once

#include "BasicShapeWriter.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks {

// 머티리얼을 보는 셰이더 볼이다(Docs/Design/MaterialEditor 12.5절 MED36): 둥근 가장자리의 받침,
// 가는 목, 홈을 두른 공. Z축을 도는 회전체이고 다른 기본 도형처럼 100 cm다.
inline constexpr uint32 ShaderBallSides = 64;
// 단순 충돌 볼록의 둘레 조각 수다.
inline constexpr uint32 ShaderBallHullSides = 16;

// 메시를 짓는다. u는 둘레, v는 위 극에서 아래 극까지 단면 길이다. 오류: 할당 실패.
Result<void> BuildShaderBallMesh(BasicShapeWriter& writer) noexcept;

// 셰이더 볼을 어림하는 볼록 단면의 (반지름, z)를 아래에서 위로 더한다. 공의 곡면은 꺾은선이라
// 메시가 1 cm쯤 나온다. 위 극 (0, 50)은 넣지 않는다. 오류: 할당 실패.
Result<void> AppendShaderBallHullOutline(Array<Vec2>& outline) noexcept;

} // namespace rocks
