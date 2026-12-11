// 반투명 pass scene 공급(MATERIAL_SUPPLY_SCENE)의 상수다(Docs/Design/Renderer 28.7절 RS5f — UE
// TranslucentLightingShaders.usf EncodeSceneColorForMaterialNode, MaterialTemplate.ush
// DecodeSceneColorAndAlpharForMaterialNode·SceneTextureLookup, Common.ush
// CalcScreenUVFromOffsetFraction). C++ CPU 기준(Renderer/SceneSupply.h)과 HLSL(장면 색 복사 PS·
// BasePass/MaterialPassSceneSupply.rsh)이 같은 값을 쓴다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_SCENE_SUPPLY_UINT static const uint
#define ROCKS_SCENE_SUPPLY_FLOAT static const float
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_SCENE_SUPPLY_UINT inline constexpr rocks::uint32
#define ROCKS_SCENE_SUPPLY_FLOAT inline constexpr float
#endif

// 장면 색 복사 부호화다: rgb = pow(rgb × 배율, 지수)([0, 10]을 [0, 1]로 — 어두운 쪽 정밀도), 해독은
// pow(enc, 해독 지수) × 해독 배율 × oneOverPreExposure다(UE .1f·.25f, 4·10).
ROCKS_SCENE_SUPPLY_FLOAT SceneColorCopyEncodeScale = 0.1f;
ROCKS_SCENE_SUPPLY_FLOAT SceneColorCopyEncodeExponent = 0.25f;
ROCKS_SCENE_SUPPLY_FLOAT SceneColorCopyDecodeScale = 10.0f;
ROCKS_SCENE_SUPPLY_FLOAT SceneColorCopyDecodeExponent = 4.0f;
// CalcScreenUVFromOffsetFraction의 NDC clamp 한계다(UE ±.999f — BufferBilinearUVMinMax가 아니다).
ROCKS_SCENE_SUPPLY_FLOAT SceneScreenUvOffsetNdcLimit = 0.999f;
// UE CalcScreenUVFromOffsetFraction의 offset → NDC 배율이다(x 2, y −2 — 화면 y가 아래로).
ROCKS_SCENE_SUPPLY_FLOAT SceneScreenUvOffsetNdcScaleX = 2.0f;
ROCKS_SCENE_SUPPLY_FLOAT SceneScreenUvOffsetNdcScaleY = -2.0f;
// SceneTextureLookup이 RS5f1에서 값을 내는 id다(MaterialSchema SceneTextureId = UE ESceneTextureId
// — Renderer SceneSupply.cpp가 static_assert로 묶는다). AmbientOcclusion은 화면 AO가 없는 값
// 1이다(UE 흰 AO 텍스처 — 실제 AO는 RS5f2). 다른 id는 0이다(GBuffer는 RS5f2).
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdSceneDepth = 1;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdSeparateTranslucency = 9;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdCustomDepth = 13;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdAmbientOcclusion = 24;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdCustomStencil = 25;
// custom depth가 없을 때의 device Z다(UE SystemTextures.DepthDummy = 0 — 먼 깊이).
ROCKS_SCENE_SUPPLY_FLOAT SceneCustomDepthDummyDeviceZ = 0.0f;

#undef ROCKS_SCENE_SUPPLY_UINT
#undef ROCKS_SCENE_SUPPLY_FLOAT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
