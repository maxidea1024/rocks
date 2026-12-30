#pragma once

#include <Base/Types.h>

// 산맥 만들기의 잡음이다(Docs/Design/Terrain 14.7.5절 TN5g3). 같은 좌표와 seed면 늘 같은 값이다.
// 상태가 없어 어느 스레드에서나 부를 수 있다.
namespace sandbox::mountain {

// 격자 점 (x, y)의 난수 비트다. 이웃한 점과 이웃한 seed의 값이 서로 관계없다.
rocks::uint32 HashCell(rocks::int32 x, rocks::int32 y, rocks::uint32 seed) noexcept;

// 2D 기울기 잡음이다. 정수 점에서 0이고 대략 [−1, 1]이다.
float GradientNoise(float x, float y, rocks::uint32 seed) noexcept;

// 두 배씩 잔 잡음을 절반씩 더한 값이다(대략 [−1, 1]).
float FractalNoise(float x, float y, rocks::int32 octaves, rocks::uint32 seed) noexcept;

// 능선 모양의 잡음이다(대략 [0, 1], 능선이 1). 능선에서 먼 곳은 잔 잡음도 약하다.
float RidgeNoise(float x, float y, rocks::int32 octaves, rocks::uint32 seed) noexcept;

// value가 low 이하면 0, high 이상이면 1이고 사이는 기울기 0으로 시작하고 끝나는 곡선이다.
float SmoothStep(float low, float high, float value) noexcept;

} // namespace sandbox::mountain
