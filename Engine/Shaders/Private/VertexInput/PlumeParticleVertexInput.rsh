// 입자 정점 입력의 공통 계약 함수다(Docs/Design/Renderer 53.13절 FU13a·53.13b절). 정점 입력 축 셰이더는 이 파일을 직접
// include하지 않는다. 모양 파일이 PlumeParticleVertex.rsh 뒤에 다음을 정의하고 include한다.
//
//   VertexInputAttributes, VertexInputGetIntermediates(input, instanceId)
//   PlumeParticleRasterPosition(position)            래스터할 카메라 상대 위치
//   PlumeParticleVertexLightingPosition(varyings)    정점 조명을 구할 위치
//   PlumeParticleLoadPixel(varyings)                 픽셀 단계의 공급 상태(MaterialPassInstance 뒤)
//   PlumeParticlePixelColor·PixelSubUvs(varyings)    픽셀 문맥의 입자 색과 SubUV 둘
//   PLUME_PARTICLE_SPHERICAL_BASIS                   구 법선 머티리얼 설정을 따르는가(0·1)
#pragma once

float3 VertexInputGetWorldNormal(VertexInputIntermediates intermediates) {
    return normalize(intermediates.tangentToWorld[2]);
}

// 정점 문맥 구조체를 채우고 공급 상태(정점 UV)를 둔다(21.6.1절).
MaterialVertexInputs VertexInputGetMaterialVertexInputs(VertexInputAttributes input,
                                                        VertexInputIntermediates intermediates) {
    const float4 texCoords[2] = {intermediates.texCoords01, intermediates.texCoords23};
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        const float4 pair = texCoords[min(channel / 2u, 1u)];
        const float2 value = (channel & 1u) != 0u ? pair.zw : pair.xy;
        MaterialPassTexCoords[channel] = channel < 4u ? value : float2(0.0, 0.0);
    }

    const GpuSceneInstance instance = intermediates.instance;
    const float3 translated = intermediates.translatedWorldPosition;
    const float3 previousTranslated = intermediates.previousTranslatedWorldPosition;
    const float3 previousActor = GpuScenePreviousActorRelative(instance);

    MaterialVertexInputs inputs = (MaterialVertexInputs)0;
    MATERIAL_PASS_FILL_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PREVIOUS_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PRIMITIVE_FIELDS(inputs);
    inputs.previousActorPosition = MaterialPassDoubleFromParts(instance.previousPositionHigh, previousActor);
    inputs.previousActorTranslatedPosition =
        (instance.previousPositionHigh - prevCameraPositionHigh) + (previousActor - prevCameraPositionLow);
    MATERIAL_PASS_FILL_PARTICLE_FIELDS(inputs, intermediates.color, intermediates.subUvs);
    inputs.previousParticlePositionTranslated = MaterialPassPreviousParticleCenter();
    inputs.vertexColor = intermediates.color;
    inputs.vertexNormal = intermediates.tangentToWorld[2];
    inputs.vertexTangent = intermediates.tangentToWorld[0];
    inputs.tangentToWorld = intermediates.tangentToWorld;
    inputs.translatedWorldPosition = translated;
    inputs.previousTranslatedWorldPosition = previousTranslated;
    inputs.worldPosition = MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + translated);
    inputs.previousWorldPosition =
        MaterialPassDoubleFromParts(prevCameraPositionHigh, prevCameraPositionLow + previousTranslated);
    inputs.worldPositionNoShaderOffsets = inputs.worldPosition;
    inputs.localPosition = MaterialPassTranslatedWorldPositionToLocal(MaterialPassInstance, translated);
    inputs.previousLocalPosition =
        MaterialPassPreviousTranslatedWorldPositionToLocal(MaterialPassInstance, previousTranslated);
    inputs.primitivePosition = inputs.localPosition;
    inputs.previousPrimitivePosition = inputs.previousLocalPosition;
    inputs.screenPosition = GpuSceneClipPosition(PlumeParticleRasterPosition(translated));
    return inputs;
}

// 정점 → 픽셀 출력이다. translatedWorldPosition은 WPO를 더한 최종 위치다.
VertexInputVaryings VertexInputGetVaryings(VertexInputAttributes input, VertexInputIntermediates intermediates,
                                           MaterialVertexResult result, float3 translatedWorldPosition,
                                           float4 clipPosition) {
    const float3x3 tangentToWorld = intermediates.tangentToWorld;
    const float basisSign =
        dot(cross(tangentToWorld[0], tangentToWorld[1]), tangentToWorld[2]) < 0.0 ? -1.0 : 1.0;
    VertexInputVaryings varyings = (VertexInputVaryings)0;
    varyings.position = clipPosition;
    varyings.translatedWorldPosition = translatedWorldPosition;
    varyings.tangentToWorld0 = float4(tangentToWorld[0], VertexInputPassScalarDefault);
    varyings.tangentToWorld2 = float4(tangentToWorld[2], basisSign);
    varyings.particleValues = intermediates.particleValues;
    varyings.particleIndex = intermediates.particleIndex;
#if MATERIAL_USES_WPO
    varyings.translatedWorldPositionNoOffsets = intermediates.translatedWorldPosition;
#endif
#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 0
    varyings.texCoords0 = float4(result.customizedUvs[0], result.customizedUvs[1]);
#endif
#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 1
    varyings.texCoords1 = float4(result.customizedUvs[2], result.customizedUvs[3]);
#endif
#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 2
    varyings.texCoords2 = float4(result.customizedUvs[4], result.customizedUvs[5]);
#endif
#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 3
    varyings.texCoords3 = float4(result.customizedUvs[6], result.customizedUvs[7]);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    varyings.interpolant0 = result.interpolants[0];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    varyings.interpolant1 = result.interpolants[1];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    varyings.interpolant2 = result.interpolants[2];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    varyings.interpolant3 = result.interpolants[3];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    varyings.interpolant4 = result.interpolants[4];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    varyings.interpolant5 = result.interpolants[5];
#endif
    return varyings;
}

#if PARTICLE_VERTEX_PREVIOUS_POSITION_SLOT
void VertexInputSetPreviousPosition(inout VertexInputVaryings varyings, float3 previousTranslatedWorldPosition) {
    varyings.previousTranslatedWorldPosition = previousTranslatedWorldPosition;
}

float3 VertexInputGetPreviousPosition(VertexInputVaryings varyings) {
    return varyings.previousTranslatedWorldPosition;
}
#endif

// 그리는 물체의 GPU Scene 행이다.
uint VertexInputGetInstanceIndex(VertexInputVaryings varyings) {
    return ParticleGpuSceneRow();
}

// 입자는 인스턴스마다의 거리 제한이 없다(정점 입력 계약 — StaticMeshVertexFetch.rsh).
float4 VertexInputDrawLimits(GpuSceneInstance instance) {
    return float4(0.0, 0.0, 0.0, 0.0);
}

// 래스터할 위치다(sprite의 구 불투명도 머티리얼은 카메라 쪽으로 당긴다).
float3 VertexInputGetRasterPosition(VertexInputIntermediates intermediates, float3 translatedWorldPosition) {
    return PlumeParticleRasterPosition(translatedWorldPosition);
}

// 정점 조명을 구할 위치다(UE VertexFactoryGetPositionForVertexLighting).
float3 VertexInputGetVertexLightingPosition(VertexInputVaryings varyings) {
    return PlumeParticleVertexLightingPosition(varyings);
}

// 픽셀 문맥 구조체를 채우고 공급 상태(인스턴스·입자·CustomizedUv)를 둔다(21.6.1절).
MaterialInputs VertexInputGetMaterialInputs(VertexInputVaryings varyings, bool isFrontFace) {
    MaterialPassInstance = LoadGpuSceneInstance(ParticleGpuSceneRow());
    PlumeParticleLoadPixel(varyings);
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassTexCoords[channel] = float2(0.0, 0.0);
    }

#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 0
    MaterialPassTexCoords[0] = varyings.texCoords0.xy;
    MaterialPassTexCoords[1] = varyings.texCoords0.zw;
#endif
#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 1
    MaterialPassTexCoords[2] = varyings.texCoords1.xy;
    MaterialPassTexCoords[3] = varyings.texCoords1.zw;
#endif
#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 2
    MaterialPassTexCoords[4] = varyings.texCoords2.xy;
    MaterialPassTexCoords[5] = varyings.texCoords2.zw;
#endif
#if PARTICLE_VERTEX_CUSTOMIZED_UV_PAIRS > 3
    MaterialPassTexCoords[6] = varyings.texCoords3.xy;
    MaterialPassTexCoords[7] = varyings.texCoords3.zw;
#endif

    const float3 translated = varyings.translatedWorldPosition;
#if MATERIAL_USES_WPO
    const float3 translatedNoOffsets = varyings.translatedWorldPositionNoOffsets;
#else
    const float3 translatedNoOffsets = translated;
#endif
    const float3 raster = PlumeParticleRasterPosition(translated);
    const float3 tangent = varyings.tangentToWorld0.xyz;
    const float3 normal = varyings.tangentToWorld2.xyz;

    MaterialInputs inputs = (MaterialInputs)0;
    MATERIAL_PASS_FILL_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PRIMITIVE_FIELDS(inputs);
    const float4 color = PlumeParticlePixelColor(varyings);
    const float4 subUvs = PlumeParticlePixelSubUvs(varyings);
    MATERIAL_PASS_FILL_PARTICLE_FIELDS(inputs, color, subUvs);
    inputs.svPosition = varyings.position;
    // UE는 래스터 위치에서 되구한 값을 쓴다(구 불투명도가 이 깊이를 읽는다).
    inputs.screenPosition = GpuSceneClipPosition(raster);
    const float3 viewForward =
        float3(translatedWorldToView[0].z, translatedWorldToView[1].z, translatedWorldToView[2].z);
    inputs.cameraVector = MaterialPassIsOrthographicView() ? -viewForward : normalize(-translated);
    // 양면 머티리얼이면 정적 메시와 같은 부호다(UE는 모든 정점 팩토리의 값을 덮어쓴다 — MaterialTemplate.ush:4713–4728).
#if MATERIAL_TWO_SIDED
    inputs.twoSidedSign = MaterialPassTwoSidedSign(isFrontFace);
#else
    inputs.twoSidedSign = 1.0;
#endif
    // UnMirrored는 1이고 정점 색은 흰색이다(UE sprite·ribbon의 색은 ParticleColor로만 읽는다).
    inputs.unMirrored = 1.0;
    inputs.vertexColor = float4(1.0, 1.0, 1.0, 1.0);
#if MATERIAL_SPHERICAL_PARTICLE_NORMALS && PLUME_PARTICLE_SPHERICAL_BASIS
    // 구 법선은 sprite만이다. 중심도 WPO만큼 옮긴다(UE DisplacedParticleCenterForNormal).
    inputs.tangentToWorld = MaterialPassSphericalParticleBasis(
        raster, MaterialPassParticleCenter() + (translated - translatedNoOffsets));
#else
    inputs.tangentToWorld = float3x3(tangent, cross(normal, tangent) * varyings.tangentToWorld2.w, normal);
#endif
    inputs.vertexNormal = inputs.tangentToWorld[2];
    inputs.vertexTangent = inputs.tangentToWorld[0];
    inputs.translatedWorldPosition = translated;
    inputs.worldPosition = MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + translated);
    inputs.translatedWorldPositionNoShaderOffsets = translatedNoOffsets;
    inputs.worldPositionNoShaderOffsets =
        MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + translatedNoOffsets);
    inputs.localPosition = MaterialPassTranslatedWorldPositionToLocal(MaterialPassInstance, translated);
    inputs.localPositionNoShaderOffsets =
        MaterialPassTranslatedWorldPositionToLocal(MaterialPassInstance, translatedNoOffsets);
    inputs.primitivePosition = inputs.localPosition;
    inputs.primitivePositionNoShaderOffsets = inputs.localPositionNoShaderOffsets;
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    inputs.interpolants[0] = varyings.interpolant0;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    inputs.interpolants[1] = varyings.interpolant1;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    inputs.interpolants[2] = varyings.interpolant2;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    inputs.interpolants[3] = varyings.interpolant3;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    inputs.interpolants[4] = varyings.interpolant4;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    inputs.interpolants[5] = varyings.interpolant5;
#endif
    return inputs;
}

// 픽셀 노멀과 반사 벡터를 채운다(정적 메시와 같다 — 21.9절 호출 계약, 42.5b절 보기 모드).
void VertexInputFinishMaterialInputs(inout MaterialInputs inputs) {
    inputs.pixelNormal = EvaluateMaterialNormal(inputs);
    if (viewMode == ViewModeLightingOnly || viewMode == ViewModeReflections) {
        inputs.pixelNormal = normalize(inputs.tangentToWorld[2]) * inputs.twoSidedSign;
    }

    inputs.reflectionVector =
        -inputs.cameraVector + inputs.pixelNormal * dot(inputs.pixelNormal, inputs.cameraVector) * 2.0;
}
