#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <RenderData/MaterialEnums.h>

// 머티리얼 하나의 렌더 상태다(Docs/Design/MaterialSystem 9.4절 MS4a — Renderer 17.1절 "MS4 최소").
// artifact traits의 고정 부분에서 렌더러가 pass 선택·래스터 상태에 쓰는 칸만 옮긴다
// (MakeMaterialRenderState). 마스크 기준값은 생성 원문 정의(MATERIAL_OPACITY_MASK_CLIP)라 없다.
namespace rocks::material {

struct MaterialRenderState {
    MaterialDomain domain = MaterialDomain::Surface;
    BlendMode blendMode = BlendMode::Opaque;
    bool twoSided = false;
    // MaterialShadingModel 비트 집합이다(traits shadingModels).
    uint32 shadingModels = 0;
    bool usesOpacityMask = false;
    bool usesWpo = false;
    bool usesPdo = false;
    bool castsShadow = true;
    bool engineDefaultMaterial = false;
    // 상수 블록 float4 수다(0이면 상수 블록이 없다).
    uint32 floatVectors = 0;
    // 텍스처 slot 수다(MaterialTexture<k>).
    uint32 textureSlots = 0;
};

} // namespace rocks::material
