// velocity 인코딩 값이다(Docs/Design/Renderer 22.9절 RA8·개정 29). HLSL(VelocityEncoding.rsh)과 C++
// 렌더러(velocity 타깃 clear)가 같은 값을 쓴다. 장면 velocity는 RGBA16Float(OpenGL은 RG16Float)이고
// z는 깊이 비, w는 화소 표시다(54.1절 5).
#pragma once

// MeshDraw.drawFlags bit(C++ MeshDrawFlagPixelAnimation): 이 velocity 그리기의 머티리얼이 화면에서 움직이는
// 무늬를 가진다(UE HasPixelAnimation).
#define MESH_DRAW_FLAG_PIXEL_ANIMATION 128
// MeshDraw.drawFlags bit(C++ MeshDrawFlagVelocityFromDepth): 이 반투명 velocity 그리기는 깊이만 쓰고 velocity에
// 쓰지 않음 표지를 쓴다(Docs/Design/Renderer 54.6절).
#define MESH_DRAW_FLAG_VELOCITY_FROM_DEPTH 256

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
// 깊이 비(이전 device Z ÷ 현재 device Z − 1)의 한계다(half 최댓값보다 작다).
ROCKS_VELOCITY_CONSTANT VelocityMaxDepthRatio = 60000.0f;
// 깊이 비의 분모 하한이다(reversed-Z 무한 far에서 0으로 나누지 않는다).
ROCKS_VELOCITY_CONSTANT VelocityMinDeviceZ = 1.0e-30f;
// 화소 표시(w)의 bit 0 값이다: 화소 애니메이션이 있는 머티리얼이거나 temporal 반응성이 0보다 크다. 읽는 쪽은
// w가 이 값 이상인지 본다.
ROCKS_VELOCITY_CONSTANT VelocityPixelAnimation = 1.0f;
// bit 1 값이다(bit 0과 함께만 쓴다): temporal 반응성이 0.5보다 크다. 가시화만 읽는다(54.6절).
ROCKS_VELOCITY_CONSTANT VelocityStrongResponsiveness = 2.0f;

#undef ROCKS_VELOCITY_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
