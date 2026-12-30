// base pass가 DBuffer decal을 표면에 적용하는 함수다(Docs/Design/Renderer 30.5절 RS7d3, UE
// BasePassPixelShader.usf:1109–1135). Forward+ base pass(ForwardOpaquePass.rsf)와 다층 표면 base pass
// (LayeredGBufferPass.rsf)가 조명·저장 전에 부른다.
//
// 부르는 pass는 MATERIAL_SUPPLY_SCENE과 MATERIAL_SUPPLY_DBUFFER를 1로 두고 MeshPassCommon.rsh 뒤에 include한다.
#pragma once

#include "/Engine/Private/Decal/DBufferDecodeShared.rsh"
#include "/Engine/Shared/DecalDefinitions.h"

#if MATERIAL_DECAL_RESPONSE_COLOR || MATERIAL_DECAL_RESPONSE_NORMAL || MATERIAL_DECAL_RESPONSE_ROUGHNESS
#define BASE_PASS_READS_DBUFFER 1
#else
#define BASE_PASS_READS_DBUFFER 0
#endif

#if BASE_PASS_READS_DBUFFER
// 이 그리기가 decal을 받는가다. SingleLayerWater는 받지 않는다.
bool BasePassReceivesDecals() {
    const bool singleLayerWater = (MATERIAL_SHADING_MODELS & (1u << ShadingModelSingleLayerWater)) != 0u;
    return !singleLayerWater && (MeshDraw.drawFlags & MESH_DRAW_FLAG_RECEIVES_DECALS) != 0u;
}

// 화소의 DBuffer다. 화면 AO처럼 텍스처 크기 배율로 Load한다(decal이 없는 view는 clear 값 1×1).
DBufferData LoadBasePassDBuffer(float2 svPosition) {
    uint width = 0u;
    uint height = 0u;
    dbufferA.GetDimensions(width, height);
    const int3 texel = MaterialPassScenePointTexel(svPosition * invBufferSize, width, height);
    return DecodeDBufferData(dbufferA.Load(texel), dbufferB.Load(texel), dbufferC.Load(texel));
}
#endif

// 표면 하나에 적용한다. 법선은 조명이 읽는 pixelNormal(UE MaterialParameters.WorldNormal)에 적용하고 반사
// 벡터를 다시 계산한다.
void BasePassApplyDecals(inout MaterialInputs inputs, inout SurfaceAttributes surface) {
#if BASE_PASS_READS_DBUFFER
    if (BasePassReceivesDecals()) {
        const DBufferData data = LoadBasePassDBuffer(inputs.svPosition.xy);
        ApplyDBufferData(data, inputs.pixelNormal, surface.subsurfaceColor, surface.roughness, surface.baseColor,
                         surface.metallic, surface.specular);
#if MATERIAL_DECAL_RESPONSE_NORMAL
        inputs.reflectionVector =
            -inputs.cameraVector + inputs.pixelNormal * dot(inputs.pixelNormal, inputs.cameraVector) * 2.0;
#endif
    }
#endif
}
