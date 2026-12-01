// velocity 인코딩 값이다(Docs/Design/Renderer 22.9절 RA8·개정 29). HLSL(VelocityEncoding.rsh)과 C++
// 렌더러(velocity 타깃 clear)가 같은 값을 쓴다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_VELOCITY_CONSTANT static const float
#else
namespace rocks::render {
#define ROCKS_VELOCITY_CONSTANT inline constexpr float
#endif

// 쓰지 않은 표본의 표지다(velocity x = half 최댓값 65504, y = 0 — velocity 타깃 clear 값). 소비자는
// x ≥ 이 값이면 깊이와 이전 view 행렬로 카메라 이동분만 구한다.
ROCKS_VELOCITY_CONSTANT VelocityNotWrittenMarker = 65504.0f;
// 쓴 표본의 (이전 − 현재) viewport UV를 성분마다 [−값, 값]으로 자른다(표지와 겹치지 않게).
ROCKS_VELOCITY_CONSTANT VelocityMaxMagnitude = 2.0f;
// clip w의 아래 한계다. 이전 위치가 카메라 뒤·근평면이면(w ≤ 0) 무한·NaN 대신 이 값으로 나눠 ±2로
// 잘린 결정적 값을 쓴다.
ROCKS_VELOCITY_CONSTANT VelocityMinClipW = 1.0e-6f;

#undef ROCKS_VELOCITY_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
