#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialContextFeature.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <MaterialSchema/MaterialSurfaceLayout.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <RenderData/MaterialEnums.h>

// 머티리얼 셰이더 특성의 고정 부분이다(Docs/Design/MaterialSystem 8.3절, 16절 MSR20 — custom 출력
// 이름을 뺀 칸과 그 수). pass 셰이더 타입의 거르기(materialShouldCompile)가 조합마다 할당 없이
// 읽는다(ReadMaterialShaderTraitsFixed). 칸의 뜻은 MaterialShaderTraits와 같다.
//
// 사용 예(RendererShaders 거르기):
//   MaterialShaderTraitsFixed traits;
//   usize consumed = 0;
//   if (!ReadMaterialShaderTraitsFixed(bytes, traits, consumed)) { return false; }
//   return traits.domain == MaterialDomain::Surface && traits.blendMode == BlendMode::Opaque;
namespace rocks::material {

struct MaterialShaderTraitsFixed {
    MaterialDomain domain = MaterialDomain::Surface;
    BlendMode blendMode = BlendMode::Opaque;
    bool twoSided = false;
    uint32 shadingModels = 0;
    TranslucencyPass translucencyPass = TranslucencyPass::AfterDepthOfField;
    bool writesVelocity = false;
    bool castsShadow = true;
    bool usesWpo = false;
    bool usesPreviousWpo = false;
    bool usesPdo = false;
    bool usesOpacityMask = false;
    bool usesDistortion = false;
    MaterialContextFeatureMask vertexFeatures = NoMaterialContextFeatures;
    MaterialContextFeatureMask pixelFeatures = NoMaterialContextFeatures;
    MaterialCapabilityTier minimumTier = MaterialCapabilityTier::Mobile;
    // custom 출력 이름 수다(이름 자체는 읽지 않는다 — 길이만 검사하고 건너뛴다).
    uint32 customOutputCount = 0;
    bool engineDefaultMaterial = false;
    MaterialQualityLevel quality = MaterialQualityLevel::None;
    MaterialSurfaceLayout surface{};
};

} // namespace rocks::material
