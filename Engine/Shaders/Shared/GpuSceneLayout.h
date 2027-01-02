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
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFloat4Count = 13;
// float4 번호: 현재 위치 상위·표시 비트, 현재 행렬 열 셋, 이전 위치 상위·local 구 반지름, 이전 행렬
// 열 셋, local bounds 중심·random, local bounds 반 크기·딸린 자료(양수면 인스턴스 묶음 번호 + 1,
// 음수면 −(스플라인 메시 값의 첫 원소 + 1), 없으면 0 — GpuSceneRowLink.rsh), actor 상대 위치·편집
// Wireframe 색, WPO 한도·Polyte, bounds 여유·skin 헤더.
ROCKS_GPU_SCENE_CONSTANT GpuSceneCurrentPositionFloat4 = 0;
ROCKS_GPU_SCENE_CONSTANT GpuSceneCurrentMatrixFloat4 = 1;
ROCKS_GPU_SCENE_CONSTANT GpuScenePreviousPositionFloat4 = 4;
ROCKS_GPU_SCENE_CONSTANT GpuScenePreviousMatrixFloat4 = 5;
ROCKS_GPU_SCENE_CONSTANT GpuSceneBoundsCenterFloat4 = 8;
ROCKS_GPU_SCENE_CONSTANT GpuSceneBoundsExtentFloat4 = 9;
ROCKS_GPU_SCENE_CONSTANT GpuSceneActorFloat4 = 10;
// WPO 한도(Renderer 53.5절 FU5)다: x = 최대 변위(cm, 0이면 제한 없음), y = 끄기 거리의 제곱(cm²,
// 0이면 없음). 지형의 행은 x만 채운다. z = Polyte로 그릴 수 있으면
// Polyte 메시 행 + 1, 아니면 0이다. w = Polyte 머티리얼 표의 시작이다(Docs/Design/Polyte 4.1절).
// 둘 다 정수값 float다.
ROCKS_GPU_SCENE_CONSTANT GpuSceneWorldOffsetFloat4 = 11;
// x = culling이 bounds를 축마다 늘리는 길이(cm)다. WPO의 최대 변위에 머티리얼 변위가 미는 길이를
// 더한 값이라(Docs/Design/Polyte 9.5절) WPO를 자르는 한도로 쓰면 안 된다. y = skinned 인스턴스의
// skin 헤더 번호 + 1이다(아니면 0 — Docs/Design/Polyte 8.5절, 정수값 float). z =
// 조립 메시의 붙임 표가 시작하는 원소 + 1이다(아니면 0 — 같은 문서 11.4.1절, 정수값 float).
// w = custom primitive data의 첫 원소 + 1이다(InstanceCustomData, 없으면 0 — Renderer 58.3절,
// 정수값 float).
ROCKS_GPU_SCENE_CONSTANT GpuSceneBoundsPadFloat4 = 12;
// 라이트맵 행의 배치다(30.6.3절 RS7e1). GpuSceneInstanceFlagLightmap이 있는 인스턴스 행의 바로 다음
// 행이고, float4 0의 w에 GpuSceneInstanceFlagFree를 두어 인스턴스가 아님을 알린다. 0 = x 그림자
// 채널 bit 0–3과 GpuSceneLightmapHighQualityBit(정수값 float), y·z atlas의 논리 texel 크기, 1 =
// atlas 좌표 배율·시작, 2·3 = 양자화 배율, 4·5 = 양자화 더하기, 6 = 채널마다 1 ÷ 반그림자 폭, 7 = x
// 메시 라이트맵 UV 채널, y atlas 번호(정수값 float — atlas 번호는 texel 상태 보기만 읽는다),
// 나머지는 0이다. 굽기 전 라이트맵 행(GpuSceneInstanceFlagUnbuiltLightmap)도 1의 x·y에 여백을 뺀
// 해상도, 7의 x에 UV 채널, 7의 y에 물체의 texel 상태(RenderLightmapTexelMark)를 두고 나머지는
// 0이다. 밀도 보기만 읽는다(Ignis 14.19.3·14.19.6절).
ROCKS_GPU_SCENE_CONSTANT GpuSceneLightmapHeaderFloat4 = 0;
ROCKS_GPU_SCENE_CONSTANT GpuSceneLightmapCoordinateFloat4 = 1;
ROCKS_GPU_SCENE_CONSTANT GpuSceneLightmapScaleFloat4 = 2;
ROCKS_GPU_SCENE_CONSTANT GpuSceneLightmapAddFloat4 = 4;
ROCKS_GPU_SCENE_CONSTANT GpuSceneLightmapPenumbraFloat4 = 6;
ROCKS_GPU_SCENE_CONSTANT GpuSceneLightmapMeshFloat4 = 7;
// 라이트맵 행 머리 x의 bit다: 아래 넷은 유효한 정적 그림자 채널, 이 bit는 atlas가 고품질(HQ)
// 인코딩인가다(없으면 LQ).
ROCKS_GPU_SCENE_CONSTANT GpuSceneLightmapShadowChannelMask = 15;
ROCKS_GPU_SCENE_CONSTANT GpuSceneLightmapHighQualityBit = 16;
// 이 bit는 atlas에 하늘 가림 텍스처가 있는가다(30.6.9절 RS7e2d).
ROCKS_GPU_SCENE_CONSTANT GpuSceneLightmapSkyOcclusionBit = 32;
// 볼륨 라이트맵 행의 배치다(30.6.10절 RS7e4). 버퍼의 마지막 행이고 float4 0의 w에
// GpuSceneInstanceFlagFree를 둔다. 0 = 볼륨 최소점 상위, 1 = 최소점 하위와 벽돌 크기(칸), 2 = 색인
// 칸 ÷ cm와 색인 구역의 첫 z, 3 = 색인 차원과 벽돌 층 하나의 깊이(texel), 4 = 1 ÷ 쌓은 텍스처
// 크기와 1 ÷ ambient 텍스처 깊이(가로·세로는 같다), 5 = 쌓은 텍스처의 가로·세로다. 수는 모두 정수값
// 이거나 float이고 나머지는 0이다.
ROCKS_GPU_SCENE_CONSTANT GpuSceneVolumeLightmapOriginHighFloat4 = 0;
ROCKS_GPU_SCENE_CONSTANT GpuSceneVolumeLightmapOriginLowFloat4 = 1;
ROCKS_GPU_SCENE_CONSTANT GpuSceneVolumeLightmapCellsFloat4 = 2;
ROCKS_GPU_SCENE_CONSTANT GpuSceneVolumeLightmapIndirectionFloat4 = 3;
ROCKS_GPU_SCENE_CONSTANT GpuSceneVolumeLightmapTexelFloat4 = 4;
ROCKS_GPU_SCENE_CONSTANT GpuSceneVolumeLightmapStackFloat4 = 5;
// 표시 비트(정수값 float로 담는다 — 21.7절): 비트 0 = local → world 행렬식이 음수.
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagNegativeDeterminant = 1;
// 비트 1 = 인스턴스가 아닌 행(해제된 행과 라이트맵 행 — 해제된 행은 항목이 비었다 —
// Renderer 22.7절, UE도 해제 행을 무효 값으로 지운다).
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagFree = 2;
// 비트 2·3 = 편집 선택·하위 선택(RenderInstanceEditorSelected·Subdued — Renderer 49.5절 SP-RN2b).
// 선택 깊이 pass가 선택 코드를 만든다.
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagEditorSelected = 4;
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagEditorSubdued = 8;
// 비트 4 = WPO를 평가하지 않는다(RenderInstanceDesc::evaluateWorldPositionOffset 거짓).
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagWorldOffsetOff = 16;
// 비트 5 = Masked 머티리얼 때문에 render.polyte.allow_masked가 켜져야 Polyte로 그린다.
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagPolyteMasked = 32;
// 비트 6 = 구운 라이트맵이 있다. 다음 행이 라이트맵 행이다.
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagLightmap = 64;
// 비트 7 = 채널 0인 Stationary directional의 정적 그림자를 볼륨 라이트맵에서 한 점씩 읽는다
// (RenderInstanceSingleSampleStationaryShadow — Renderer 30.6.10절 RS7e4).
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagSingleSampleShadow = 128;
// 비트 8 = 라이트맵을 받지만 쓰는 atlas가 없다. 다음 행이 굽기 전 라이트맵 행이다. 편집기가 물을
// 때만 있다(비트 6과 함께 서지 않는다).
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceFlagUnbuiltLightmap = 256;
// 비트 9–12 = custom primitive data의 지금 값이 차지한 원소(float4) 수다. 이전 프레임 값이 같은
// 수만큼 이어진다(Renderer 58.3절).
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceCustomDataShift = 9;
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceCustomDataMask = 15;
// 비트 16–20 = 선택 외곽선 묶음 번호(RenderInstanceEditorOutlineMask — Renderer 45.2.13절)다.
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceEditorOutlineShift = 16;
ROCKS_GPU_SCENE_CONSTANT GpuSceneInstanceEditorOutlineMask = 31;
// actor float4 w = 편집 Wireframe 색(sRGB 8bit — Renderer 42.5c절 RN6c) r + g·256 + b·65536을
// 정수값 float로 담는다(2^24 미만이라 정확하다).
ROCKS_GPU_SCENE_CONSTANT GpuSceneWireframeGreenScale = 256;
ROCKS_GPU_SCENE_CONSTANT GpuSceneWireframeBlueScale = 65536;

ROCKS_SHADER_STATIC_ASSERT(GpuSceneLightmapMeshFloat4 < GpuSceneInstanceFloat4Count,
                           "the lightmap row must fit in one GPU Scene row");
ROCKS_SHADER_STATIC_ASSERT(GpuSceneVolumeLightmapStackFloat4 < GpuSceneInstanceFloat4Count,
                           "the volume lightmap row must fit in one GPU Scene row");
ROCKS_SHADER_STATIC_ASSERT(GpuSceneBoundsPadFloat4 + 1 == GpuSceneInstanceFloat4Count,
                           "the GPU Scene instance layout must end with the bounds pad float4");

#undef ROCKS_GPU_SCENE_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
