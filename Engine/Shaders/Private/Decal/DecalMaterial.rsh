// 데칼 상자 안의 한 자리에서 머티리얼을 평가하는 함수와, 머티리얼이 쓰는 대상의 정의다(Docs/Design/Renderer 30.5절).
// Decal/DecalSupply.rsh와 Material/MaterialCommon.rsh 뒤에 include한다.
//
// 사용 예:
//   const float3 place = (local * 0.5 + 0.5).zyx;   // xy는 UV, z는 투영 방향의 자리다
//   MaterialInputs inputs = DecalMaterialInputs(place, translated, svPosition);
//   FinishDecalMaterialInputs(inputs);
//   const float opacity = DecalMaterialOpacity(inputs, place);
#pragma once

#if !defined(RENDER_PATH_DEFERRED)
#error "RENDER_PATH_DEFERRED must be defined by the decal pass"
#endif

// ---- 블렌드 desc(UE FinalizeBlendDesc — DRC:31–101, Renderer/DecalRendering.h ComputeDecalBlendDesc) ----

// AlphaComposite는 그대로, Modulate는 GBuffer 경로(Deferred)만, 나머지는 Translucent 계열이다.
#define DECAL_BLEND_ALPHA_COMPOSITE MATERIAL_BLEND_ALPHA_COMPOSITE
#define DECAL_BLEND_MODULATE (MATERIAL_BLEND_MODULATE && RENDER_PATH_DEFERRED)
#define DECAL_WRITE_BASE_COLOR MATERIAL_DECAL_WRITE_BASE_COLOR
#define DECAL_WRITE_NORMAL (MATERIAL_DECAL_WRITE_NORMAL && !DECAL_BLEND_ALPHA_COMPOSITE)
#define DECAL_WRITE_ROUGHNESS MATERIAL_DECAL_WRITE_ROUGHNESS
#define DECAL_WRITE_EMISSIVE MATERIAL_DECAL_WRITE_EMISSIVE
#define DECAL_WRITE_AMBIENT_OCCLUSION MATERIAL_DECAL_WRITE_AMBIENT_OCCLUSION

// decal 상수로 인스턴스를 만든다(30.5절 — UE GIdentityPrimitiveUniformBuffer + DecalToWorld: 경계 0).
GpuSceneInstance DecalPassInstance() {
    GpuSceneInstance instance = (GpuSceneInstance)0;
    instance.positionHigh = decalPositionHigh.xyz;
    instance.localToRelative0 =
        float4(decalToRelative[0][0], decalToRelative[1][0], decalToRelative[2][0], decalToRelative[3][0]);
    instance.localToRelative1 =
        float4(decalToRelative[0][1], decalToRelative[1][1], decalToRelative[2][1], decalToRelative[3][1]);
    instance.localToRelative2 =
        float4(decalToRelative[0][2], decalToRelative[1][2], decalToRelative[2][2], decalToRelative[3][2]);
    instance.previousPositionHigh = instance.positionHigh;
    instance.previousLocalToRelative0 = instance.localToRelative0;
    instance.previousLocalToRelative1 = instance.localToRelative1;
    instance.previousLocalToRelative2 = instance.localToRelative2;
    // actor 위치 = object 위치 = decal 원점(UE ActorWorldPosition — MT:1866–1873, 상위 + 하위).
    instance.actorOffset = decalToRelative[3].xyz;
    return instance;
}

// place의 xy는 decal UV이고 z는 투영 방향의 자리다(0..1). translated는 카메라에 상대적인 world다.
MaterialInputs DecalMaterialInputs(float3 place, float3 translated, float4 svPosition) {
    MaterialPassInstance = DecalPassInstance();
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassTexCoords[channel] = place.xy;
    }

    MaterialInputs inputs = (MaterialInputs)0;
    MATERIAL_PASS_FILL_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PRIMITIVE_FIELDS(inputs);
    inputs.svPosition = svPosition;
    inputs.screenPosition = mul(float4(translated, 1.0), translatedWorldToClip);
    // UE DD는 직교 view에서도 카메라 원점 쪽 방향이다(DeferredDecal.usf:150).
    inputs.cameraVector = normalize(-translated);
    inputs.lightVector = place;
    inputs.twoSidedSign = 1.0;
    inputs.vertexColor = float4(1.0, 1.0, 1.0, 1.0);
    // tangent 기저는 단위다(UE MakeInitializedMaterialPixelParameters — DD는 바꾸지 않는다).
    inputs.vertexNormal = float3(0.0, 0.0, 1.0);
    inputs.vertexTangent = float3(1.0, 0.0, 0.0);
    inputs.tangentToWorld = float3x3(1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0);
    inputs.unMirrored = 1.0;
    inputs.translatedWorldPosition = translated;
    inputs.translatedWorldPositionNoShaderOffsets = translated;
    inputs.worldPosition = MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + translated);
    inputs.worldPositionNoShaderOffsets = inputs.worldPosition;
    inputs.localPosition = MaterialPassTranslatedWorldPositionToLocal(MaterialPassInstance, translated);
    inputs.localPositionNoShaderOffsets = inputs.localPosition;
    inputs.primitivePosition = inputs.localPosition;
    inputs.primitivePositionNoShaderOffsets = inputs.localPosition;
    return inputs;
}

float3 DecalReflectionVector(MaterialInputs inputs) {
    return -inputs.cameraVector + inputs.pixelNormal * dot(inputs.pixelNormal, inputs.cameraVector) * 2.0;
}

// 법선과 반사 벡터를 채운다.
void FinishDecalMaterialInputs(inout MaterialInputs inputs) {
    inputs.pixelNormal = EvaluateMaterialNormal(inputs);
    inputs.reflectionVector = DecalReflectionVector(inputs);
}

// 투영 방향의 두 끝에서 옅어지는 것까지 곱한 opacity다.
float DecalMaterialOpacity(MaterialInputs inputs, float3 place) {
    const float fading = saturate(4.0 - 4.0 * abs(place.z * 2.0 - 1.0)) * decalParams.x;
    return saturate(EvaluateMaterialOpacity(inputs)) * fading;
}
