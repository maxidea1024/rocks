// GPU Scene 인스턴스 항목 배치다(Docs/Design/Renderer 21.7절, EngineShaders 04.06 A06).
// HLSL(GpuSceneRead.rsh)과 C++ 업로드(Renderer GpuScene — RS0a2)가 같은 번호를 쓴다. 배치를
// 바꾸면 21.7절 표·셰이더·업로드를 함께 바꾼다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_GPU_SCENE_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_GPU_SCENE_CONSTANT inline constexpr rocks::uint32
#endif

// 인스턴스 하나의 float4 수다.
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFloat4Count = 12;
// float4 번호: 현재 위치 상위·표시 비트, 현재 행렬 열 셋, 이전 위치 상위·local 구 반지름, 이전 행렬
// 열 셋, local bounds 중심·random, local bounds 반 크기·딸린 자료(양수면 인스턴스 묶음 번호 + 1,
// 음수면 −(스플라인 메시 값의 첫 원소 + 1), 없으면 0 — GpuSceneRowLink.rsh), actor 상대 위치·편집
// Wireframe 색, WPO 한도.
ROCKS_GPU_SCENE_CONSTANT GpuSceneCurrentPositionFloat4 = 0;
ROCKS_GPU_SCENE_CONSTANT GpuSceneCurrentMatrixFloat4 = 1;
ROCKS_GPU_SCENE_CONSTANT GpuScenePreviousPositionFloat4 = 4;
ROCKS_GPU_SCENE_CONSTANT GpuScenePreviousMatrixFloat4 = 5;
ROCKS_GPU_SCENE_CONSTANT GpuSceneBoundsCenterFloat4 = 8;
ROCKS_GPU_SCENE_CONSTANT GpuSceneBoundsExtentFloat4 = 9;
ROCKS_GPU_SCENE_CONSTANT GpuSceneActorFloat4 = 10;
// WPO 한도(Renderer 53.5절 FU5)다: x = 최대 변위(cm, 0이면 제한 없음), y = 끄기 거리의 제곱(cm²,
// 0이면 없음). 채우지 않은 행(지형)은 0이라 늘 평가하고 자르지 않는다. z = Polyte로 그릴 수 있으면
// Polyte 메시 행 + 1, 아니면 0이다. w = Polyte 머티리얼 표의 시작이다(Docs/Design/Polyte 4.1절).
// 둘 다 정수값 float다.
ROCKS_GPU_SCENE_CONSTANT GpuSceneWorldOffsetFloat4 = 11;
// 표시 비트(정수값 float로 담는다 — 21.7절): 비트 0 = local → world 행렬식이 음수.
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagNegativeDeterminant = 1;
// 비트 1 = 해제된 행(항목이 비었다 — Renderer 22.7절, UE도 해제 행을 무효 값으로 지운다).
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagFree = 2;
// 비트 2·3 = 편집 선택·하위 선택(RenderInstanceEditorSelected·Subdued — Renderer 49.5절 SP-RN2b).
// 선택 깊이 pass가 선택 코드를 만든다.
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagEditorSelected = 4;
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagEditorSubdued = 8;
// 비트 4 = WPO를 평가하지 않는다(RenderInstanceDesc::evaluateWorldPositionOffset 거짓).
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagWorldOffsetOff = 16;
// 비트 5 = Masked 머티리얼 때문에 render.polyte.allow_masked가 켜져야 Polyte로 그린다.
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagPolyteMasked = 32;
// 비트 16–20 = 선택 외곽선 묶음 번호(RenderInstanceEditorOutlineMask — Renderer 45.2.13절)다.
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceEditorOutlineShift = 16;
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceEditorOutlineMask = 31;
// actor float4 w = 편집 Wireframe 색(sRGB 8bit — Renderer 42.5c절 RN6c) r + g·256 + b·65536을
// 정수값 float로 담는다(2^24 미만이라 정확하다).
ROCKS_GPU_SCENE_CONSTANT GpuSceneWireframeGreenScale = 256;
ROCKS_GPU_SCENE_CONSTANT GpuSceneWireframeBlueScale = 65536;

ROCKS_SHADER_STATIC_ASSERT(GpuSceneWorldOffsetFloat4 + 1 == GpuSceneInstanceFloat4Count,
                           "the GPU Scene instance layout must end with the world offset float4");

#undef ROCKS_GPU_SCENE_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
