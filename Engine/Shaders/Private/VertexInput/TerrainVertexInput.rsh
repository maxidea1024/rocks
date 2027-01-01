// 지형 정점 입력 타입 Terrain의 소스다(Docs/Design/Renderer 45.2.4·45.2.8절 TNR1b2 — UE LandscapeVertexFactory).
// 정적 메시 소스(StaticMeshVertexInput.rsh)와 같은 계약 함수를 준다. 정점 입력 축 셰이더는 이 파일을 직접
// include하지 않고 /Engine/Generated/VertexInput.rsh를 include한다.
//
// pass가 include 전에 정의한다:
//   VERTEX_INPUT_POSITION_ONLY  1이면 위치만 읽는다(위치 전용 depth·그림자·Wireframe).
//   VERTEX_INPUT_MATERIAL_PASS  1이면 머티리얼 문맥 채우기와 정점 → 픽셀 출력을 더한다(MaterialCommon.rsh·
//                               MaterialPassSupply.rsh 뒤에 include).
//
// UV 채널(UE GetMaterialVertexParameters — :537–606): 0 layer xy, 1 (layer x, 높이) XZ, 2 (layer y, 높이) YZ,
// 3 weightmap, 4 0(lightmap — 지형 lightmap은 Ignis 몫), 5 heightmap, 6·7 0. 픽셀 단계의 0–2는 머티리얼
// CustomizedUv 결과, 3·5는 weightmap·heightmap 값이다(UE GetMaterialPixelParameters — :468–531).
// 첫 include(VERTEX_INPUT_DECLARE_SUPPLY)는 공급 기능만 정한다 — 이 정점 입력은 더하는 기능이 없다(53.13절 4.2).
#if !defined(VERTEX_INPUT_DECLARE_SUPPLY)
#pragma once

#if !defined(VERTEX_INPUT_POSITION_ONLY) || !defined(VERTEX_INPUT_MATERIAL_PASS)
#error "VERTEX_INPUT_POSITION_ONLY and VERTEX_INPUT_MATERIAL_PASS must be defined before the vertex input"
#endif

#if VERTEX_INPUT_POSITION_ONLY && VERTEX_INPUT_MATERIAL_PASS
#error "a material pass cannot use the position-only vertex input"
#endif

// 지형 정점 입력 표지다(pass가 형식 예산 때문에 지형만 가를 때 읽는다 — ForwardOpaquePass.rsf).
#define VERTEX_INPUT_TERRAIN 1

#include "/Engine/Private/VertexInput/TerrainVertexFetch.rsh"
#include "/Engine/Private/Common/ViewModeIds.rsh"

#if VERTEX_INPUT_MATERIAL_PASS

// 픽셀로 넘기는 CustomizedUv 수(UE는 0–2만 — :733–744)와 사용자 보간 상한(정적 메시와 같은 출력 칸)이다.
#if MATERIAL_NUM_CUSTOMIZED_UVS > 3
#define TERRAIN_CUSTOMIZED_UVS 3
#else
#define TERRAIN_CUSTOMIZED_UVS MATERIAL_NUM_CUSTOMIZED_UVS
#endif
#define TERRAIN_MAX_INTERPOLANT_VECTORS 6

#if MATERIAL_NUM_INTERPOLANT_VECTORS > TERRAIN_MAX_INTERPOLANT_VECTORS
#error "the material uses more vertex interpolators than the Terrain vertex input can pass (see Renderer 45.2.8)"
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > TERRAIN_MAX_INTERPOLANT_VECTORS - VERTEX_INPUT_TRANSLUCENCY_SLOTS
#error "PerVertex translucency lighting needs the top vertex interpolator slots (see Renderer 52.12 TLV6b)"
#endif

// UV 채널 번호다.
static const uint TerrainLayerTexCoord = 0u;
static const uint TerrainLayerXzTexCoord = 1u;
static const uint TerrainLayerYzTexCoord = 2u;
static const uint TerrainWeightmapTexCoord = 3u;
static const uint TerrainHeightmapTexCoord = 5u;

// tangentToWorld0.w(pass 전용 값)의 기본값이다(정적 메시와 같다 — 반투명·물 pass가 덮어쓴다).
static const float VertexInputPassScalarDefault = 1.0;

// 단계 사이 struct다(SV_Position 맨 앞, TEXCOORDn 오름차순 — 셰이더 시스템 7.2절 7항). pass가 읽는 이름
// (translatedWorldPosition·tangentToWorld0.w·instanceIndex)은 정적 메시와 같다. 정점 색은 흰색 고정이고
// 픽셀 tangent 기저는 heightmap에서 다시 만들어 보내지 않는다(UE VertexColor = 1, :392–403·:512–515).
// UV 0·1·2(TEXCOORD6·7)는 머티리얼 CustomizedUv 수가 있을 때만, weightmap·heightmap UV(TEXCOORD8)는
// 늘 있다(픽셀 기저가 heightmap UV를 읽는다 — masked depth·그림자 PS도 법선을 계산한다).
struct VertexInputVaryings {
    precise float4 position : SV_Position;
    float3 translatedWorldPosition : TEXCOORD0;
    // pass 전용 값(w — 반투명·물 pass의 정점 구름 그림자)이다. xyz는 정점 T′(쓰지 않는 자리 — 정적
    // 메시와 같은 이름을 지킨다)다.
    float4 tangentToWorld0 : TEXCOORD1;
    nointerpolation uint instanceIndex : TEXCOORD4;
#if MATERIAL_USES_WPO
    float3 translatedWorldPositionNoOffsets : TEXCOORD5;
#endif
#if TERRAIN_CUSTOMIZED_UVS > 0
    // UV 0·1(UE LayerTexCoord·TransformedTexCoords.xy)이다.
    float4 texCoords0 : TEXCOORD6;
#endif
#if TERRAIN_CUSTOMIZED_UVS > 2
    // UV 2(UE TransformedTexCoords.zw)이다.
    float2 texCoords1 : TEXCOORD7;
#endif
    // weightmap·heightmap UV다(UE WeightHeightMapTexCoord).
    float4 weightHeightTexCoords : TEXCOORD8;
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    float4 interpolant0 : TEXCOORD10;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    float4 interpolant1 : TEXCOORD11;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    float4 interpolant2 : TEXCOORD12;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    float4 interpolant3 : TEXCOORD13;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    float4 interpolant4 : TEXCOORD14;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    float4 interpolant5 : TEXCOORD15;
#endif
#if VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 2
    // 정점 반투명 조명 볼륨 벡터다(Renderer 52.12절 TLV6b1 — 볼륨 조명 투명 pass의 PerVertex 방식만, UE
    // AmbientLightingVector·DirectionalLightingVector). TEXCOORD 번호는 16 미만이라(셰이더 시스템 7.2절 7항) 사용자
    // 보간의 맨 위 자리(VERTEX_INPUT_TRANSLUCENCY_SLOTS개)를 쓴다 — 머티리얼 보간이 그 자리까지 쓰면 컴파일 오류(UE에
    // 없는 한도, 52.12절 TLV6b 차이)다.
    float3 translucencyVolumeAmbient : TEXCOORD14;
    float3 translucencyVolumeDirectional : TEXCOORD15;
#elif VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 1
    float3 translucencyVolumeAmbient : TEXCOORD15;
#elif VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 3
    // 정점 forward 확산 직접광(흰 확산 — Renderer 52.12절 TLV6b2, UE VertexDiffuseLighting)이다.
    float3 translucencyVertexDiffuse : TEXCOORD15;
#endif
};

// 정점 단계 중간값이다.
struct VertexInputIntermediates {
    uint instanceIndex;
    GpuSceneInstance instance;
    TerrainVertex vertex;
    TerrainTexCoords texCoords;
    // 카메라 상대 위치(WPO 전)·이전 프레임 위치다.
    float3 translatedWorldPosition;
    float3 previousTranslatedWorldPosition;
    // world tangent 기저 행 [T, B, N]이다.
    float3x3 tangentToWorld;
};

VertexInputIntermediates VertexInputGetIntermediates(VertexInputAttributes input, uint instanceId) {
    const TerrainRecord record = LoadTerrainRecord();
    VertexInputIntermediates intermediates;
    intermediates.instanceIndex = GetVertexInputInstanceIndex(instanceId);
    intermediates.instance = LoadGpuSceneInstance(intermediates.instanceIndex);
    intermediates.vertex = ComputeTerrainVertex(input, record);
    intermediates.texCoords = ComputeTerrainTexCoords(intermediates.vertex, record);
    intermediates.translatedWorldPosition =
        GpuSceneTranslatedWorldPosition(intermediates.instance, intermediates.vertex.localPosition);
    intermediates.previousTranslatedWorldPosition =
        GpuScenePreviousTranslatedWorldPosition(intermediates.instance, intermediates.vertex.localPosition);
    intermediates.tangentToWorld = TerrainTangentToWorld(intermediates.vertex.normal, intermediates.instance);
    return intermediates;
}

// 정점 world 법선이다(UE VertexParameters.TangentToWorld[2] — 정점 조명, Renderer 52.12절 TLV6b2).
float3 VertexInputGetWorldNormal(VertexInputIntermediates intermediates) {
    return normalize(intermediates.tangentToWorld[2]);
}

// 정점 문맥 구조체를 채우고 공급 상태(인스턴스·정점 UV)를 둔다(21.6.1절).
MaterialVertexInputs VertexInputGetMaterialVertexInputs(VertexInputAttributes input,
                                                        VertexInputIntermediates intermediates) {
    MaterialPassInstance = intermediates.instance;
    const TerrainTexCoords coords = intermediates.texCoords;
    const float height = intermediates.vertex.lodPosition.z;
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassTexCoords[channel] = float2(0.0, 0.0);
    }

    MaterialPassTexCoords[TerrainLayerTexCoord] = coords.layer;
    MaterialPassTexCoords[TerrainLayerXzTexCoord] = float2(coords.layer.x, height);
    MaterialPassTexCoords[TerrainLayerYzTexCoord] = float2(coords.layer.y, height);
    MaterialPassTexCoords[TerrainWeightmapTexCoord] = coords.weightmap;
    MaterialPassTexCoords[TerrainHeightmapTexCoord] = coords.heightmap;

    const GpuSceneInstance instance = intermediates.instance;
    const float3 local = intermediates.vertex.localPosition;
    const float3 relative = GpuSceneRelativePosition(instance.localToRelative0, instance.localToRelative1,
                                                     instance.localToRelative2, local);
    const float3 previousRelative =
        GpuSceneRelativePosition(instance.previousLocalToRelative0, instance.previousLocalToRelative1,
                                 instance.previousLocalToRelative2, local);
    const float3 previousActor = GpuScenePreviousActorRelative(instance);

    MaterialVertexInputs inputs = (MaterialVertexInputs)0;
    MATERIAL_PASS_FILL_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PREVIOUS_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PRIMITIVE_FIELDS(inputs);
    inputs.previousActorPosition = MaterialPassDoubleFromParts(instance.previousPositionHigh, previousActor);
    inputs.previousActorTranslatedPosition =
        (instance.previousPositionHigh - prevCameraPositionHigh) + (previousActor - prevCameraPositionLow);
    inputs.vertexColor = float4(1.0, 1.0, 1.0, 1.0);
    inputs.vertexNormal = intermediates.tangentToWorld[2];
    inputs.vertexTangent = intermediates.tangentToWorld[0];
    inputs.tangentToWorld = intermediates.tangentToWorld;
    inputs.translatedWorldPosition = intermediates.translatedWorldPosition;
    inputs.previousTranslatedWorldPosition = intermediates.previousTranslatedWorldPosition;
    inputs.worldPosition = MaterialPassDoubleFromParts(instance.positionHigh, relative);
    inputs.previousWorldPosition = MaterialPassDoubleFromParts(instance.previousPositionHigh, previousRelative);
    inputs.worldPositionNoShaderOffsets = inputs.worldPosition;
    inputs.localPosition = local;
    inputs.previousLocalPosition = local;
    inputs.primitivePosition = local;
    inputs.previousPrimitivePosition = local;
    inputs.screenPosition = GpuSceneClipPosition(intermediates.translatedWorldPosition);
    return inputs;
}

// 정점 → 픽셀 출력이다. translatedWorldPosition은 WPO를 더한 최종 위치다. UV 0–2는 머티리얼 CustomizedUv
// 결과(머티리얼이 고치지 않으면 정점 값 — UE VertexFactoryGetInterpolantsVSToPS :714–773)다.
VertexInputVaryings VertexInputGetVaryings(VertexInputAttributes input, VertexInputIntermediates intermediates,
                                           MaterialVertexResult result, float3 translatedWorldPosition,
                                           float4 clipPosition) {
    VertexInputVaryings varyings = (VertexInputVaryings)0;
    varyings.position = clipPosition;
    varyings.translatedWorldPosition = translatedWorldPosition;
    varyings.tangentToWorld0 = float4(intermediates.tangentToWorld[0], VertexInputPassScalarDefault);
    varyings.instanceIndex = intermediates.instanceIndex;
#if MATERIAL_USES_WPO
    varyings.translatedWorldPositionNoOffsets = intermediates.translatedWorldPosition;
#endif
#if TERRAIN_CUSTOMIZED_UVS > 1
    varyings.texCoords0 = float4(result.customizedUvs[0], result.customizedUvs[1]);
#elif TERRAIN_CUSTOMIZED_UVS > 0
    varyings.texCoords0 = float4(result.customizedUvs[0], 0.0, 0.0);
#endif
#if TERRAIN_CUSTOMIZED_UVS > 2
    varyings.texCoords1 = result.customizedUvs[2];
#endif
    varyings.weightHeightTexCoords =
        float4(intermediates.texCoords.weightmap, intermediates.texCoords.heightmap);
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

#if VERTEX_INPUT_INTERPOLATES
// 정점 셋의 값을 무게(합 1)로 보간한다. position은 호출자가 채운다.
VertexInputVaryings VertexInputInterpolate(VertexInputVaryings vertices[3], float3 weights) {
    VertexInputVaryings varyings = vertices[0];
#define TERRAIN_INTERPOLATE(member)                                                                                    \
    varyings.member =                                                                                                  \
        vertices[0].member * weights.x + vertices[1].member * weights.y + vertices[2].member * weights.z
    TERRAIN_INTERPOLATE(translatedWorldPosition);
    TERRAIN_INTERPOLATE(tangentToWorld0);
#if MATERIAL_USES_WPO
    TERRAIN_INTERPOLATE(translatedWorldPositionNoOffsets);
#endif
#if TERRAIN_CUSTOMIZED_UVS > 0
    TERRAIN_INTERPOLATE(texCoords0);
#endif
#if TERRAIN_CUSTOMIZED_UVS > 2
    TERRAIN_INTERPOLATE(texCoords1);
#endif
    TERRAIN_INTERPOLATE(weightHeightTexCoords);
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    TERRAIN_INTERPOLATE(interpolant0);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    TERRAIN_INTERPOLATE(interpolant1);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    TERRAIN_INTERPOLATE(interpolant2);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    TERRAIN_INTERPOLATE(interpolant3);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    TERRAIN_INTERPOLATE(interpolant4);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    TERRAIN_INTERPOLATE(interpolant5);
#endif
#undef TERRAIN_INTERPOLATE
    return varyings;
}
#endif

// 그리는 물체의 GPU Scene 행이다(pass가 varyings.instanceIndex 대신 부른다).
uint VertexInputGetInstanceIndex(VertexInputVaryings varyings) {
    return varyings.instanceIndex;
}

// 래스터할 위치와 정점 조명을 구할 위치다(sprite 정점 입력만 다르다 — 53.13절).
float3 VertexInputGetRasterPosition(VertexInputIntermediates intermediates, float3 translatedWorldPosition) {
    return translatedWorldPosition;
}

float3 VertexInputGetVertexLightingPosition(VertexInputVaryings varyings) {
    return varyings.translatedWorldPosition;
}

#if VERTEX_INPUT_INTERPOLATES
// 법선을 읽는 heightmap UV의 기울기(xy = 가로 이웃, zw = 세로 이웃)다. CS에는 화면 미분이 없으므로 이웃 자리를 아는
// 셰이더가 머티리얼 입력을 만들기 전에 채운다. 채우지 않으면 가장 자세한 mip이다.
static float4 TerrainNormalGradient = float4(0.0, 0.0, 0.0, 0.0);
#endif

// 픽셀 문맥 구조체를 채우고 공급 상태(인스턴스·UV)를 둔다(21.6.1절). 픽셀 tangent 기저는 heightmap을
// bilinear로 다시 읽어 만들고 정점 법선·tangent 값도 그 기저다(UE VertexFactoryGetPerPixelTangentBasis —
// :392–403, VertexNormal = TangentToWorld[2]). 양면 부호·UnMirrored는 1이다(UE :515–524).
MaterialInputs VertexInputGetMaterialInputs(VertexInputVaryings varyings, bool isFrontFace) {
    MaterialPassInstance = LoadGpuSceneInstance(VertexInputGetInstanceIndex(varyings));
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassTexCoords[channel] = float2(0.0, 0.0);
    }

#if TERRAIN_CUSTOMIZED_UVS > 0
    MaterialPassTexCoords[TerrainLayerTexCoord] = varyings.texCoords0.xy;
#endif
#if TERRAIN_CUSTOMIZED_UVS > 1
    MaterialPassTexCoords[TerrainLayerXzTexCoord] = varyings.texCoords0.zw;
#endif
#if TERRAIN_CUSTOMIZED_UVS > 2
    MaterialPassTexCoords[TerrainLayerYzTexCoord] = varyings.texCoords1;
#endif
    MaterialPassTexCoords[TerrainWeightmapTexCoord] = varyings.weightHeightTexCoords.xy;
    MaterialPassTexCoords[TerrainHeightmapTexCoord] = varyings.weightHeightTexCoords.zw;

    const float3 translated = varyings.translatedWorldPosition;
#if MATERIAL_USES_WPO
    const float3 translatedNoOffsets = varyings.translatedWorldPositionNoOffsets;
#else
    const float3 translatedNoOffsets = translated;
#endif
#if VERTEX_INPUT_INTERPOLATES
    const float4 sampled = TerrainHeightmap.SampleGrad(TerrainHeightmapSampler, varyings.weightHeightTexCoords.zw,
                                                       TerrainNormalGradient.xy, TerrainNormalGradient.zw);
#else
    const float4 sampled =
        TerrainHeightmap.Sample(TerrainHeightmapSampler, varyings.weightHeightTexCoords.zw);
#endif
    const float3x3 tangentToWorld = TerrainTangentToWorld(TerrainDecodeNormal(sampled.zw), MaterialPassInstance);

    MaterialInputs inputs = (MaterialInputs)0;
    MATERIAL_PASS_FILL_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PRIMITIVE_FIELDS(inputs);
    inputs.svPosition = varyings.position;
    inputs.screenPosition = GpuSceneClipPosition(translated);
    // 표면에서 카메라로 향하는 방향이다(UE MaterialTemplate.ush:4702 — 직교면 −viewForward).
    inputs.cameraVector = MaterialPassIsOrthographicView() ? -MaterialPassViewForward() : normalize(-translated);
    inputs.twoSidedSign = 1.0;
    inputs.vertexColor = float4(1.0, 1.0, 1.0, 1.0);
    inputs.vertexNormal = tangentToWorld[2];
    inputs.vertexTangent = tangentToWorld[0];
    inputs.tangentToWorld = tangentToWorld;
    inputs.unMirrored = 1.0;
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

// 픽셀 노멀에 비친 시선이다(정적 메시와 같다).
float3 VertexInputReflectionVector(MaterialInputs inputs) {
    return -inputs.cameraVector + inputs.pixelNormal * dot(inputs.pixelNormal, inputs.cameraVector) * 2.0;
}

// 픽셀 노멀과 반사 벡터를 채운다(정적 메시와 같다 — 21.9절 호출 계약, 42.5b절 보기 모드).
void VertexInputFinishMaterialInputs(inout MaterialInputs inputs) {
    inputs.pixelNormal = EvaluateMaterialNormal(inputs);
    if (viewMode == ViewModeLightingOnly || viewMode == ViewModeReflections) {
        inputs.pixelNormal = normalize(inputs.tangentToWorld[2]) * inputs.twoSidedSign;
    }

    inputs.reflectionVector = VertexInputReflectionVector(inputs);
}

#endif
#endif
