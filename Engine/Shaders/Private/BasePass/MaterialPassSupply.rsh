// 머티리얼 pass의 문맥 공급 함수다(Docs/Design/Renderer 21.6·21.6.1절). 공급 기능 VIEW·VERTEX·
// PRIMITIVE의 함수형 문맥 값(MaterialPass<이름>·MaterialPassPrevious<이름>) 103개를 정의한다(VIEW 37,
// VERTEX 4, PRIMITIVE 62 — 생성 표 MaterialContext.rsh). 값별 식과 UE 근거는 21.6.1절 표다.
//
// 생성 머티리얼 원문(/Engine/Generated/Material.rsh — MaterialCommon.rsh 끝)이 이 매크로를 부르므로 그
// 앞에 선언돼야 하고, 문맥 구조체 타입이 필요하므로 MaterialContext.rsh 뒤에 와야 한다. 그래서 pass는
// 다음 순서로 include한다:
//   #define MATERIAL_SUPPLY_VIEW 1      (VERTEX·PRIMITIVE도)
//   #define RENDER_PATH_DEFERRED 0      (RENDER_PATH_FORWARD_PLUS도 — pass 경로, 14.3절)
//   #include "/Engine/Private/Material/MaterialContext.rsh"
//   #include "/Engine/Private/BasePass/MaterialPassSupply.rsh"
//   #include "/Engine/Private/Material/MaterialCommon.rsh"
//
// PRIMITIVE 값과 TexCoord는 pass가 Evaluate* 전에 채우는 정적 상태(MaterialPassInstance·
// MaterialPassTexCoords)를 읽는다(문맥 구조체는 생성 표가 정해 인스턴스 칸이 없다). 정점 단계는 정점
// UV(21.5절 clamp), 픽셀 단계는 CustomizedUv 보간 값을 넣는다.
//
// 항목 하나가 primitive 하나면 Instance·Local·Primitive 값이 같다. 인스턴스 묶음(55.4절)은 다르다: Object·Local·
// Primitive 값은 묶음 전체의 것이고 Instance 값은 항목의 것이다. 정점 입력이 MATERIAL_SUPPLY_INSTANCE_GROUP을 1로
// 정의해야 묶음 값을 읽는다.
#pragma once

#include "/Engine/Private/BasePass/MaterialPassView.rsh"
#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Math/ExtendedPrecision.rsh"
#include "/Engine/Private/Math/MatrixMath.rsh"
#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#include "/Engine/Shared/ViewFlagDefinitions.h"

#if !defined(RENDER_PATH_DEFERRED) || !defined(RENDER_PATH_FORWARD_PLUS)
#error "RENDER_PATH_DEFERRED and RENDER_PATH_FORWARD_PLUS must be defined by the material pass"
#endif

#ifndef MATERIAL_SUPPLY_PARTICLE_MESH
#define MATERIAL_SUPPLY_PARTICLE_MESH 0
#endif

#ifndef MATERIAL_SUPPLY_INSTANCE_GROUP
#define MATERIAL_SUPPLY_INSTANCE_GROUP 0
#endif

#if MATERIAL_SUPPLY_INSTANCE_GROUP
#include "/Engine/Private/Scene/InstanceGroupRead.rsh"
#endif

// MaterialPassInstance가 GPU Scene의 진짜 행인가다. 행을 지어내는 pass(decal, 후처리, 라이트 함수 등)는 0으로 정의한다.
// 그러면 custom primitive data가 0이고 그 버퍼를 묶지 않는다. 자기 상수에 값을 가진 pass는
// MATERIAL_PASS_CUSTOM_PRIMITIVE_DATA_ELEMENT(element)도 정의한다(element는 0–8, float4 하나 — Renderer 58.5절).
#ifndef MATERIAL_SUPPLY_OBJECT_ROW
#define MATERIAL_SUPPLY_OBJECT_ROW 1
#endif

#if MATERIAL_SUPPLY_OBJECT_ROW
#include "/Engine/Private/Scene/CustomPrimitiveDataRead.rsh"
#endif

#ifndef MATERIAL_SUPPLY_RUNTIME_VIRTUAL_TEXTURE
#define MATERIAL_SUPPLY_RUNTIME_VIRTUAL_TEXTURE 0
#endif

#if MATERIAL_SUPPLY_RUNTIME_VIRTUAL_TEXTURE
#include "/Engine/Private/VirtualTexture/RuntimeVirtualTextureSupply.rsh"
#else
#define MATERIAL_PASS_FILL_RUNTIME_VIRTUAL_TEXTURE_FIELDS(inputs)
#endif

// 현재 그리는 항목과 단계별 UV다(pass가 Evaluate* 전에 채운다).
static GpuSceneInstance MaterialPassInstance;
// 물체(primitive) 전체다: 물체 bounds·방향·actor 위치가 이 값이다. 인스턴스 묶음만 항목과 다르다.
#if MATERIAL_SUPPLY_INSTANCE_GROUP
static GpuSceneInstance MaterialPassObject;
// 항목의 GPU Scene 행이다(custom data 위치).
static uint MaterialPassInstanceRow;

// MaterialPassInstance를 채운 뒤에 부른다.
void MaterialPassSetInstanceGroup(uint row) {
    MaterialPassInstanceRow = row;
    MaterialPassObject = InstanceGroupObject(MaterialPassInstance);
}
#else
#define MaterialPassObject MaterialPassInstance
#endif
// Instance 공간(인스턴스, mesh 입자는 입자)과 Local → World 변환이 쓰는 공간이다. World → Local은 단계와 상관없이
// 물체(MaterialPassObject)를 쓴다. Local → World는 픽셀 단계가 물체, 정점 단계가 인스턴스나 입자다. 두 방향이 서로
// 역이 아닌 것은 UE의 규칙이다(MaterialTemplate.ush:1616–1770, HLSLMaterialTranslator.cpp:11225 — 바꾸면 있는
// 머티리얼이 달라진다). 정점 입력이 단계마다 MaterialPassLocalToWorldSpace를 채운다.
#if MATERIAL_SUPPLY_INSTANCE_GROUP
static GpuSceneInstance MaterialPassLocalToWorldSpace;
#define MaterialPassInstanceSpace MaterialPassInstance
#elif MATERIAL_SUPPLY_PARTICLE_MESH
static GpuSceneInstance MaterialPassLocalToWorldSpace;
static GpuSceneInstance MaterialPassInstanceSpace;
#else
#define MaterialPassLocalToWorldSpace MaterialPassInstance
#define MaterialPassInstanceSpace MaterialPassInstance
#endif
static float2 MaterialPassTexCoords[MATERIAL_MAX_TEXCOORDS];
#if MATERIAL_SUPPLY_LIGHTMAP
#if MATERIAL_ANALYTIC_DERIVATIVES
// 이 픽셀, 오른쪽, 아래의 라이트맵 atlas UV다(Renderer 30.8.2절). MeshPassPolyteStagePixel이 채운다.
static float2 MaterialPassCornerLightmapUvs[3];
#else
// 이 화소의 라이트맵 atlas UV다(Renderer 30.7.8절). MeshPassMaterialPixelInputs가 채운다.
static float2 MaterialPassLightmapUv;
#endif
#endif
#if MATERIAL_ANALYTIC_DERIVATIVES || MATERIAL_DISPLACEMENT_DERIVATIVES
// 이 픽셀, 오른쪽, 아래의 UV다(MaterialSystem 7.9절). MaterialInputs::derivativeCorner로 고른다.
static float2 MaterialPassCornerTexCoords[MATERIAL_MAX_TEXCOORDS * 3];
#endif

// ---- 공통 보조 ----

// double-float(high, low) → 머티리얼 Double(tile + offset)이다(21.6.1절 — 이 변환 하나만 쓴다).
MaterialDouble3 MaterialPassDoubleFromParts(float3 high, float3 low) {
    const float3 tile = round(high * MaterialDoubleTileSizeRcp);
    return MakeMaterialDouble3(tile, (high - tile * MaterialDoubleTileSize) + low);
}

// 머티리얼 Double world 위치 − 인스턴스 위치 상위(상대 world)다.
float3 MaterialPassRelativeFromDouble(MaterialDouble3 world, float3 positionHigh) {
    return (world.tile * MaterialDoubleTileSize - positionHigh) + world.offset;
}

// 아핀 4×4(행 벡터, 이동은 4행)를 3×3과 이동으로 만든다.
float4x4 MaterialPassAffine(float3x3 localToWorld3x3, float3 translation) {
    return float4x4(float4(localToWorld3x3[0], 0.0), float4(localToWorld3x3[1], 0.0), float4(localToWorld3x3[2], 0.0),
                    float4(translation, 1.0));
}

// ---- VIEW ----

// PreViewTranslation = −카메라 위치(UE GetPreViewTranslation).
#define MaterialPassPreViewTranslation(c) MaterialPassDoubleFromParts(-cameraPositionHigh, -cameraPositionLow)
#define MaterialPassPreviousPreViewTranslation(c)                                                            \
    MaterialPassDoubleFromParts(-prevCameraPositionHigh, -prevCameraPositionLow)

// view·카메라 공간 변환(UE TransformBase — View는 overridden view, Camera는 카메라 view).
#define MaterialPassTransformTranslatedWorldPositionToView(c, a0)                                            \
    TransformPosition((a0), MaterialPassTranslatedWorldToView)
#define MaterialPassPreviousTransformTranslatedWorldPositionToView(c, a0)                                    \
    TransformPosition((a0), prevTranslatedWorldToView)
#define MaterialPassTransformTranslatedWorldVectorToView(c, a0)                                              \
    TransformDirection((a0), MaterialPassTranslatedWorldToView)
#define MaterialPassPreviousTransformTranslatedWorldVectorToView(c, a0)                                      \
    TransformDirection((a0), prevTranslatedWorldToView)
#define MaterialPassTransformTranslatedWorldPositionToCamera(c, a0)                                          \
    TransformPosition((a0), translatedWorldToCameraView)
#define MaterialPassPreviousTransformTranslatedWorldPositionToCamera(c, a0)                                  \
    TransformPosition((a0), prevTranslatedWorldToCameraView)
#define MaterialPassTransformTranslatedWorldVectorToCamera(c, a0)                                            \
    TransformDirection((a0), translatedWorldToCameraView)
#define MaterialPassPreviousTransformTranslatedWorldVectorToCamera(c, a0)                                    \
    TransformDirection((a0), prevTranslatedWorldToCameraView)
#define MaterialPassTransformViewPositionToTranslatedWorld(c, a0)                                            \
    TransformPosition((a0), MaterialPassViewToTranslatedWorld)
#define MaterialPassPreviousTransformViewPositionToTranslatedWorld(c, a0)                                    \
    TransformPosition((a0), prevViewToTranslatedWorld)
#define MaterialPassTransformViewVectorToTranslatedWorld(c, a0)                                              \
    TransformDirection((a0), MaterialPassViewToTranslatedWorld)
#define MaterialPassPreviousTransformViewVectorToTranslatedWorld(c, a0)                                      \
    TransformDirection((a0), prevViewToTranslatedWorld)
#define MaterialPassTransformCameraPositionToTranslatedWorld(c, a0)                                          \
    TransformPosition((a0), cameraViewToTranslatedWorld)
#define MaterialPassPreviousTransformCameraPositionToTranslatedWorld(c, a0)                                  \
    TransformPosition((a0), prevCameraViewToTranslatedWorld)
#define MaterialPassTransformCameraVectorToTranslatedWorld(c, a0)                                            \
    TransformDirection((a0), cameraViewToTranslatedWorld)
#define MaterialPassPreviousTransformCameraVectorToTranslatedWorld(c, a0)                                    \
    TransformDirection((a0), prevCameraViewToTranslatedWorld)

// UE GetPeriodicWorldOrigin: frac(PreViewTranslation / s) × s를 확장 정밀도로(DFTwoProduct·DFFracDemote).
float3 MaterialPassPeriodicWorldOriginOf(float3 scale) {
    const float3 inverseScale = rcp(scale);
    const float3 high = -cameraPositionHigh;
    float3 product;
    float3 error;
    TwoProduct(high.x, inverseScale.x, product.x, error.x);
    TwoProduct(high.y, inverseScale.y, product.y, error.y);
    TwoProduct(high.z, inverseScale.z, product.z, error.z);
    const float3 low = error + (-cameraPositionLow) * inverseScale;
    return frac(frac(product) + frac(low)) * scale;
}

// UE GetPeriodicWorldOrigin_Pow2(DFFmodByPow2Demote — 2의 거듭제곱 나눗셈은 정확하다).
float3 MaterialPassPeriodicWorldOriginPow2Of(float3 scale) {
    return frac(frac(-cameraPositionHigh / scale) + frac(-cameraPositionLow / scale)) * scale;
}

#define MaterialPassPeriodicWorldOrigin(c, a0) MaterialPassPeriodicWorldOriginOf((a0))
#define MaterialPassPeriodicWorldOriginPow2(c, a0) MaterialPassPeriodicWorldOriginPow2Of((a0))

// 직교 투영 여부(UE IsOrthoProjection — viewToClip._44 ≥ 1)다.
bool MaterialPassIsOrthographicView() {
    return viewToClip._44 >= 1.0;
}

#define MaterialPassIsOrthographic(c) (MaterialPassIsOrthographicView() ? 1.0 : 0.0)

// view 공간 깊이(cm)다. 원근의 clip w·직교의 device z 역변환과 같은 값이다(UE GetScreenPositionDepth).
#define MaterialPassPixelDepth(c) TransformPosition((c).translatedWorldPosition, MaterialPassTranslatedWorldToView).z

// 정점: clip 위치에서(UE BufferUVToViewportUV(ScreenAlignedPosition)), 픽셀: SV_Position에서(UE
// SvPositionToViewportUV·GetPixelPosition).
float2 MaterialPassViewportUvOf(MaterialVertexInputs c) {
    const float2 ndc = c.screenPosition.xy / c.screenPosition.w;
    return float2(ndc.x * 0.5 + 0.5, ndc.y * -0.5 + 0.5);
}

float2 MaterialPassViewportUvOf(MaterialInputs c) {
    return (c.svPosition.xy - MaterialPassViewRectMin) * MaterialPassInvRenderSize;
}

float2 MaterialPassPixelPositionOf(MaterialVertexInputs c) {
    return MaterialPassViewportUvOf(c) * MaterialPassRenderSize;
}

float2 MaterialPassPixelPositionOf(MaterialInputs c) {
    return c.svPosition.xy - MaterialPassViewRectMin;
}

#define MaterialPassViewportUv(c) MaterialPassViewportUvOf((c))
#define MaterialPassPixelPosition(c) MaterialPassPixelPositionOf((c))

// 파란 잡음 시스템 텍스처가 생기기 전에는 UE 기본값 0이다(21.6.1절).
#define MaterialPassScalarBlueNoise(c) (0.0)

// 초점에서 벗어난 정도와 흐림 반경이다(Renderer 51.5.9절 PP2d — UE MaterialExpressionDepthOfFieldFunction,
// DepthOfFieldCommon.ush·CircleDOFCommon.ush). mode 0 = 앞·뒤, 1 = 앞만, 2 = 뒤만(0–1), 3 = 단순 원형 렌즈의
// CoC 반경(전체 해상도 픽셀, 앞은 음수)이다. 렌즈 값은 View 상수의 빈 칸에 있다(ViewConstants 주석).
float MaterialPassDepthOfFieldFunctionOf(float depth, uint mode) {
    const float focus = depthOfFieldFocalDistance;
    const bool nearer = depth < focus;
    // 초점 뒤 초점 구간은 선명하다.
    const float distanceToFocus = nearer ? focus - depth : max(depth - focus - asfloat(depthOfFieldFocalRegionBits), 0.0);
    const float transition = nearer ? asfloat(depthOfFieldNearTransitionBits) : indirectLightingColorScale.w;
    const float unfocused = saturate(distanceToFocus / transition);
    const bool selected = mode == 0u || (mode == 1u && nearer) || (mode == 2u && !nearer);
    const float circle = (depth - focus) / depth * precomputedIndirectLightingColorScale.w;
    const float blur = (1.0 - exp2(-depth * precomputedIndirectSpecularColorScale.w)) * lightGridZParams.w;
    // 식이 half 해상도 반경이라 2를 곱한다.
    const float radius = max(abs(circle), blur) * (circle < 0.0 ? -2.0 : 2.0);
    return mode == 3u ? radius : (selected ? unfocused : 0.0);
}

#define MaterialPassDepthOfFieldFunction(c, a0, a1) MaterialPassDepthOfFieldFunctionOf((a0), (a1))

// 머티리얼 noise LUT 시스템 텍스처다(21.13절 — UE View.PerlinNoiseGradientTexture·PerlinNoise3DTexture와
// 그 짝 샘플러, 내용은 RenderBase 11.5절). 2D는 point·wrap, 3D는 bilinear·wrap 샘플러다. 메시 pass
// 파라미터(GpuSceneRead.rsh가 include하는 MeshPassParameters.rsh)의 systemTextures 멤버다.
#define MaterialPassPerlinNoiseGradientTexture systemTextures_perlinNoiseGradient
#define MaterialPassPerlinNoiseGradientTextureSampler systemTextures_perlinNoiseGradientSampler
#define MaterialPassPerlinNoise3DTexture systemTextures_perlinNoise3D
#define MaterialPassPerlinNoise3DTextureSampler systemTextures_perlinNoise3DSampler

// pass 정체다. 반사 capture는 View 상수의 capture 표지(반사·sky light capture face view — Renderer
// 53.2절 RS-T28)이고, 그림자는 그림자 깊이 셰이더 타입이 include 앞에서 정의한다(UE SHADOW_DEPTH_SHADER).
// 볼륨 안개 voxel화 pass(53.13d절)인가다. 입자 정점 입력이 읽는다.
#if !defined(MATERIAL_PASS_FOG_VOXELIZE)
#define MATERIAL_PASS_FOG_VOXELIZE 0
#endif
// isFrontFace가 물체 공간의 앞뒤인가다. 광선 추적의 히트가 그렇다(RayMaterialCommon.rsh).
#if !defined(MATERIAL_PASS_OBJECT_FACING)
#define MATERIAL_PASS_OBJECT_FACING 0
#endif
#if !defined(MATERIAL_PASS_SHADOW_DEPTH)
#define MATERIAL_PASS_SHADOW_DEPTH 0
#endif
#define MaterialPassLightBakePass(c) (false)
#if defined(MESH_PASS_POLYTE) || defined(MESH_PASS_POLYTE_RASTER)
#define MaterialPassVirtualizedGeometryPass(c) (true)
#else
#define MaterialPassVirtualizedGeometryPass(c) (false)
#endif
#define MaterialPassReflectionCapturePass(c) (reflectionCaptureParameters.x != 0u)
#define MaterialPassShadowPass(c) (MATERIAL_PASS_SHADOW_DEPTH != 0)
#define MaterialPassGlobalIlluminationPass(c) (false)
#define MaterialPassRayTracingPass(c) (false)

// 렌더 경로(pass 정의 — MaterialSystem 6.9절 3항)와 능력 등급(21.4절 — 셰이더 시스템 SC10 정의)이다.
#define MaterialPassRenderPathDeferred(c) (RENDER_PATH_DEFERRED != 0)
#define MaterialPassRenderPathForwardPlus(c) (RENDER_PATH_FORWARD_PLUS != 0)
#define MaterialPassCapabilityTierSm6(c) (ROCKS_CAPABILITY_TIER_SM6 != 0)
#define MaterialPassCapabilityTierSm5(c) (ROCKS_CAPABILITY_TIER_SM5 != 0)

// 후처리 볼륨 사용자 플래그 비트 시험(HT:11934–11944).
#define MaterialPassPostProcessVolumeFlagTest(c, a0)                                                         \
    (((postVolumeUserFlags >> (uint)(a0)) & 1u) != 0u ? 1.0 : 0.0)

// ---- VERTEX ----

#if MATERIAL_ANALYTIC_DERIVATIVES || MATERIAL_DISPLACEMENT_DERIVATIVES
// 픽셀 문맥의 UV를 채운 뒤 그 자리의 것으로 옮겨 둔다.
void MaterialPassStoreTexCoords(uint corner) {
    [unroll]
    for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassCornerTexCoords[corner * MATERIAL_MAX_TEXCOORDS + channel] = MaterialPassTexCoords[channel];
    }
}

float2 MaterialPassTexCoordOf(MaterialVertexInputs c, uint channel) {
    return MaterialPassTexCoords[channel];
}

float2 MaterialPassTexCoordOf(MaterialInputs c, uint channel) {
    const float2 stored = MaterialPassCornerTexCoords[c.derivativeCorner * MATERIAL_MAX_TEXCOORDS + channel];
#if MATERIAL_ANALYTIC_DERIVATIVES
    return stored;
#else
    // 변위만 이웃 자리를 채운다. 그 밖의 함수는 하드웨어 미분을 쓰므로 가운데는 옮겨 둔 값이 없다.
    return c.derivativeCorner == 0u ? MaterialPassTexCoords[channel] : stored;
#endif
}

#define MaterialPassTexCoord(c, a0) MaterialPassTexCoordOf((c), (uint)(a0))
#else
#define MaterialPassTexCoord(c, a0) MaterialPassTexCoords[(uint)(a0)]
#endif
#define MaterialPassTransformTangentVectorToWorld(c, a0) mul((a0), (c).tangentToWorld)
// 표면 노멀·tangent 입력이다(UE TransformTangentNormalToWorld — 정규화, decal pass는 decal 법선 변환).
#if MATERIAL_PASS_DECAL
#define MaterialPassTransformTangentNormalToWorld(c, a0) DecalTransformTangentNormalToWorld(a0)
#else
#define MaterialPassTransformTangentNormalToWorld(c, a0) normalize(mul((a0), (c).tangentToWorld))
#endif
#define MaterialPassTransformWorldVectorToTangent(c, a0) mul((c).tangentToWorld, (a0))

// ---- LIGHTMAP ----

#if MATERIAL_SUPPLY_LIGHTMAP
#if MATERIAL_ANALYTIC_DERIVATIVES
#define MaterialPassLightmapUvs(c) MaterialPassCornerLightmapUvs[(c).derivativeCorner]
#else
#define MaterialPassLightmapUvs(c) MaterialPassLightmapUv
#endif
#endif

// ---- PRIMITIVE ----

// 현재 인스턴스의 world 원점(상위 + 상대 이동 — float로 줄인 값)이다.
float3 MaterialPassWorldOrigin(GpuSceneInstance instance) {
    return instance.positionHigh + GpuSceneRelativeOrigin(instance);
}

float3 MaterialPassPreviousWorldOrigin(GpuSceneInstance instance) {
    return instance.previousPositionHigh + GpuScenePreviousRelativeOrigin(instance);
}

// local → world 4×4(이동 = world 원점을 float로 줄인 값 — UE DFDemote)다.
float4x4 MaterialPassLocalToWorldMatrix(GpuSceneInstance instance) {
    return MaterialPassAffine(GpuSceneLocalToWorldLinear(instance), MaterialPassWorldOrigin(instance));
}

float4x4 MaterialPassPreviousLocalToWorldMatrix(GpuSceneInstance instance) {
    return MaterialPassAffine(GpuScenePreviousLocalToWorldLinear(instance), MaterialPassPreviousWorldOrigin(instance));
}

// world → local 4×4(3×3 역과 −원점·역)다.
float4x4 MaterialPassWorldToLocalMatrix(GpuSceneInstance instance) {
    const float3x3 inverse = InverseMatrix3x3(GpuSceneLocalToWorldLinear(instance));
    return MaterialPassAffine(inverse, -mul(MaterialPassWorldOrigin(instance), inverse));
}

float4x4 MaterialPassPreviousWorldToLocalMatrix(GpuSceneInstance instance) {
    const float3x3 inverse = InverseMatrix3x3(GpuScenePreviousLocalToWorldLinear(instance));
    return MaterialPassAffine(inverse, -mul(MaterialPassPreviousWorldOrigin(instance), inverse));
}

// 행렬 값이다. *Double 판도 같은 float4x4다(MaterialSchema가 LWC 행렬을 Float4x4 하나로 둔다 — MSR23).
#define MaterialPassInstanceToWorld(c) MaterialPassLocalToWorldMatrix(MaterialPassInstanceSpace)
#define MaterialPassPreviousInstanceToWorld(c) MaterialPassPreviousLocalToWorldMatrix(MaterialPassInstanceSpace)
#define MaterialPassInstanceToWorldDouble(c) MaterialPassInstanceToWorld(c)
#define MaterialPassPreviousInstanceToWorldDouble(c) MaterialPassPreviousInstanceToWorld(c)
#define MaterialPassLocalToWorldDouble(c) MaterialPassLocalToWorldMatrix(MaterialPassLocalToWorldSpace)
#define MaterialPassPreviousLocalToWorldDouble(c) MaterialPassPreviousLocalToWorldMatrix(MaterialPassLocalToWorldSpace)
#define MaterialPassWorldToInstance(c) MaterialPassWorldToLocalMatrix(MaterialPassInstanceSpace)
#define MaterialPassWorldToInstanceDouble(c) MaterialPassWorldToInstance(c)
#define MaterialPassWorldToLocal(c) MaterialPassWorldToLocalMatrix(MaterialPassObject)
#define MaterialPassPreviousWorldToLocal(c) MaterialPassPreviousWorldToLocalMatrix(MaterialPassObject)
#define MaterialPassWorldToLocalDouble(c) MaterialPassWorldToLocal(c)
#define MaterialPassPreviousWorldToLocalDouble(c) MaterialPassPreviousWorldToLocal(c)

// local 위치 → world(Double)·translated world, local 벡터 → world다(현재·이전).
MaterialDouble3 MaterialPassLocalPositionToWorld(GpuSceneInstance instance, float3 position) {
    const float3 relative = GpuSceneRelativePosition(instance.localToRelative0, instance.localToRelative1,
                                                     instance.localToRelative2, position);
    return MaterialPassDoubleFromParts(instance.positionHigh, relative);
}

MaterialDouble3 MaterialPassPreviousLocalPositionToWorld(GpuSceneInstance instance, float3 position) {
    const float3 relative =
        GpuSceneRelativePosition(instance.previousLocalToRelative0, instance.previousLocalToRelative1,
                                 instance.previousLocalToRelative2, position);
    return MaterialPassDoubleFromParts(instance.previousPositionHigh, relative);
}

float3 MaterialPassLocalVectorToWorld(GpuSceneInstance instance, float3 value) {
    return mul(value, GpuSceneLocalToWorldLinear(instance));
}

float3 MaterialPassPreviousLocalVectorToWorld(GpuSceneInstance instance, float3 value) {
    return mul(value, GpuScenePreviousLocalToWorldLinear(instance));
}

float3 MaterialPassWorldVectorToLocal(GpuSceneInstance instance, float3 value) {
    return mul(value, InverseMatrix3x3(GpuSceneLocalToWorldLinear(instance)));
}

float3 MaterialPassPreviousWorldVectorToLocal(GpuSceneInstance instance, float3 value) {
    return mul(value, InverseMatrix3x3(GpuScenePreviousLocalToWorldLinear(instance)));
}

// translated world 위치 → local이다(현재·이전 — 원점의 카메라 상대 위치를 빼고 3×3 역).
float3 MaterialPassTranslatedWorldPositionToLocal(GpuSceneInstance instance, float3 position) {
    const float3 origin =
        (instance.positionHigh - cameraPositionHigh) + (GpuSceneRelativeOrigin(instance) - cameraPositionLow);
    return MaterialPassWorldVectorToLocal(instance, position - origin);
}

float3 MaterialPassPreviousTranslatedWorldPositionToLocal(GpuSceneInstance instance, float3 position) {
    const float3 origin = (instance.previousPositionHigh - prevCameraPositionHigh) +
                          (GpuScenePreviousRelativeOrigin(instance) - prevCameraPositionLow);
    return MaterialPassPreviousWorldVectorToLocal(instance, position - origin);
}

// world 위치(Double) → local이다(현재·이전).
float3 MaterialPassWorldPositionToLocal(GpuSceneInstance instance, MaterialDouble3 position) {
    const float3 relative = MaterialPassRelativeFromDouble(position, instance.positionHigh);
    return MaterialPassWorldVectorToLocal(instance, relative - GpuSceneRelativeOrigin(instance));
}

float3 MaterialPassPreviousWorldPositionToLocal(GpuSceneInstance instance, MaterialDouble3 position) {
    const float3 relative = MaterialPassRelativeFromDouble(position, instance.previousPositionHigh);
    return MaterialPassPreviousWorldVectorToLocal(instance, relative - GpuScenePreviousRelativeOrigin(instance));
}

#define MaterialPassTransformLocalPositionToWorld(c, a0) MaterialPassLocalPositionToWorld(MaterialPassLocalToWorldSpace, (a0))
#define MaterialPassPreviousTransformLocalPositionToWorld(c, a0)                                             \
    MaterialPassPreviousLocalPositionToWorld(MaterialPassLocalToWorldSpace, (a0))
#define MaterialPassTransformLocalVectorToWorld(c, a0) MaterialPassLocalVectorToWorld(MaterialPassLocalToWorldSpace, (a0))
#define MaterialPassPreviousTransformLocalVectorToWorld(c, a0)                                               \
    MaterialPassPreviousLocalVectorToWorld(MaterialPassLocalToWorldSpace, (a0))
#define MaterialPassTransformLocalPositionToTranslatedWorld(c, a0)                                           \
    GpuSceneTranslatedWorldPosition(MaterialPassLocalToWorldSpace, (a0))
#define MaterialPassPreviousTransformLocalPositionToTranslatedWorld(c, a0)                                   \
    GpuScenePreviousTranslatedWorldPosition(MaterialPassLocalToWorldSpace, (a0))
#define MaterialPassTransformTranslatedWorldPositionToLocal(c, a0)                                           \
    MaterialPassTranslatedWorldPositionToLocal(MaterialPassObject, (a0))
#define MaterialPassPreviousTransformTranslatedWorldPositionToLocal(c, a0)                                   \
    MaterialPassPreviousTranslatedWorldPositionToLocal(MaterialPassObject, (a0))
#define MaterialPassTransformTranslatedWorldVectorToLocal(c, a0)                                             \
    MaterialPassWorldVectorToLocal(MaterialPassObject, (a0))
#define MaterialPassPreviousTransformTranslatedWorldVectorToLocal(c, a0)                                     \
    MaterialPassPreviousWorldVectorToLocal(MaterialPassObject, (a0))
#define MaterialPassTransformWorldPositionToLocal(c, a0) MaterialPassWorldPositionToLocal(MaterialPassObject, (a0))
#define MaterialPassPreviousTransformWorldPositionToLocal(c, a0)                                             \
    MaterialPassPreviousWorldPositionToLocal(MaterialPassObject, (a0))
#define MaterialPassTransformWorldVectorToLocal(c, a0) MaterialPassWorldVectorToLocal(MaterialPassObject, (a0))
#define MaterialPassPreviousTransformWorldVectorToLocal(c, a0)                                               \
    MaterialPassPreviousWorldVectorToLocal(MaterialPassObject, (a0))

// 인스턴스 공간이다. mesh 입자와 인스턴스 묶음이 아니면 local 공간과 같다(21.6.1절).
#define MaterialPassTransformInstancePositionToWorld(c, a0)                                                  \
    MaterialPassLocalPositionToWorld(MaterialPassInstanceSpace, (a0))
#define MaterialPassPreviousTransformInstancePositionToWorld(c, a0)                                          \
    MaterialPassPreviousLocalPositionToWorld(MaterialPassInstanceSpace, (a0))
#define MaterialPassTransformInstanceVectorToWorld(c, a0)                                                    \
    MaterialPassLocalVectorToWorld(MaterialPassInstanceSpace, (a0))
#define MaterialPassPreviousTransformInstanceVectorToWorld(c, a0)                                            \
    MaterialPassPreviousLocalVectorToWorld(MaterialPassInstanceSpace, (a0))
#define MaterialPassTransformInstancePositionToTranslatedWorld(c, a0)                                        \
    GpuSceneTranslatedWorldPosition(MaterialPassInstanceSpace, (a0))
#define MaterialPassPreviousTransformInstancePositionToTranslatedWorld(c, a0)                                \
    GpuScenePreviousTranslatedWorldPosition(MaterialPassInstanceSpace, (a0))
#define MaterialPassTransformInstanceVectorToTranslatedWorld(c, a0)                                          \
    MaterialPassLocalVectorToWorld(MaterialPassInstanceSpace, (a0))
#define MaterialPassPreviousTransformInstanceVectorToTranslatedWorld(c, a0)                                  \
    MaterialPassPreviousLocalVectorToWorld(MaterialPassInstanceSpace, (a0))
#define MaterialPassTransformTranslatedWorldPositionToInstance(c, a0)                                        \
    MaterialPassTranslatedWorldPositionToLocal(MaterialPassInstanceSpace, (a0))
#define MaterialPassPreviousTransformTranslatedWorldPositionToInstance(c, a0)                                \
    MaterialPassPreviousTranslatedWorldPositionToLocal(MaterialPassInstanceSpace, (a0))
#define MaterialPassTransformTranslatedWorldVectorToInstance(c, a0)                                          \
    MaterialPassWorldVectorToLocal(MaterialPassInstanceSpace, (a0))
#define MaterialPassTransformWorldPositionToInstance(c, a0)                                                  \
    MaterialPassWorldPositionToLocal(MaterialPassInstanceSpace, (a0))
#define MaterialPassTransformWorldVectorToInstance(c, a0)                                                    \
    MaterialPassWorldVectorToLocal(MaterialPassInstanceSpace, (a0))

// 양면 머티리얼의 법선 부호다(UE MaterialTemplate.ush:4713–4728 — facing × view culling 부호 × 물체 행렬식 부호).
// 래스터는 화면에서 앞뒤를 정하므로 거울상의 부호를 곱한다. 광선의 앞뒤는 이미 물체 공간의 것이다(UE RAYHITGROUPSHADER).
float MaterialPassTwoSidedSign(bool isFrontFace) {
    const float facing = isFrontFace ? 1.0 : -1.0;
#if MATERIAL_PASS_OBJECT_FACING
    return facing;
#else
    return facing * ((viewFlags & VIEW_FLAG_MIRRORED) != 0u ? -1.0 : 1.0) *
           GpuSceneDeterminantSign(MaterialPassInstance);
#endif
}

// world 경계(UE FBoxSphereBounds::TransformBy — BoxSphereBounds.h:517–537)다.
float3 MaterialPassWorldBoundsExtent() {
    const float3x3 localToWorld3x3 = GpuSceneLocalToWorldLinear(MaterialPassObject);
    const float3 extent = MaterialPassObject.localBoundsExtent;
    return abs(extent.x * localToWorld3x3[0]) + abs(extent.y * localToWorld3x3[1]) + abs(extent.z * localToWorld3x3[2]);
}

float MaterialPassWorldSphereRadius() {
    const float3x3 localToWorld3x3 = GpuSceneLocalToWorldLinear(MaterialPassObject);
    const float3 squared = localToWorld3x3[0] * localToWorld3x3[0] + localToWorld3x3[1] * localToWorld3x3[1] + localToWorld3x3[2] * localToWorld3x3[2];
    const float maxScale = sqrt(max(max(squared.x, squared.y), squared.z));
    return min(MaterialPassObject.localSphereRadius * maxScale, length(MaterialPassWorldBoundsExtent()));
}

// world 경계 중심의 상대 world 위치(상위 기준)다.
float3 MaterialPassRelativeBoundsCenter() {
    return GpuSceneRelativePosition(MaterialPassObject.localToRelative0, MaterialPassObject.localToRelative1,
                                    MaterialPassObject.localToRelative2, MaterialPassObject.localBoundsCenter);
}

#define MaterialPassObjectBounds(c) MaterialPassWorldBoundsExtent()
#define MaterialPassObjectRadius(c) MaterialPassWorldSphereRadius()
// object 방향은 local Z축이고 decal은 decal X축이다(UE DecalOrientation — MT:1466–1476).
#if MATERIAL_PASS_DECAL
#define MaterialPassObjectOrientation(c) decalOrientation.xyz
#else
#define MaterialPassObjectOrientation(c) normalize(GpuSceneLocalToWorldLinear(MaterialPassObject)[2])
#endif

// local 경계다. Object는 물체 전체, Instance·PreSkinned는 메시 하나다. 인스턴스 묶음이 아닌 정적 메시는 셋이 같다.
#define MaterialPassObjectLocalBoundsHalf(c) MaterialPassObject.localBoundsExtent
#define MaterialPassObjectLocalBoundsFull(c) (MaterialPassObject.localBoundsExtent * 2.0)
#define MaterialPassObjectLocalBoundsMin(c) (MaterialPassObject.localBoundsCenter - MaterialPassObject.localBoundsExtent)
#define MaterialPassObjectLocalBoundsMax(c) (MaterialPassObject.localBoundsCenter + MaterialPassObject.localBoundsExtent)
#define MaterialPassInstanceLocalBoundsHalf(c) MaterialPassInstance.localBoundsExtent
#define MaterialPassInstanceLocalBoundsFull(c) (MaterialPassInstance.localBoundsExtent * 2.0)
#define MaterialPassInstanceLocalBoundsMin(c)                                                                \
    (MaterialPassInstance.localBoundsCenter - MaterialPassInstance.localBoundsExtent)
#define MaterialPassInstanceLocalBoundsMax(c)                                                                \
    (MaterialPassInstance.localBoundsCenter + MaterialPassInstance.localBoundsExtent)
#define MaterialPassPreSkinnedLocalBoundsHalf(c) MaterialPassInstanceLocalBoundsHalf(c)
#define MaterialPassPreSkinnedLocalBoundsFull(c) MaterialPassInstanceLocalBoundsFull(c)
#define MaterialPassPreSkinnedLocalBoundsMin(c) MaterialPassInstanceLocalBoundsMin(c)
#define MaterialPassPreSkinnedLocalBoundsMax(c) MaterialPassInstanceLocalBoundsMax(c)

// 인스턴스 값(21.6.1·55.4절)이다. 인스턴스 묶음이 아니면 fade는 1이고 custom data는 기본값 인자다.
#define MaterialPassPerInstanceRandom(c) MaterialPassInstance.perInstanceRandom
#if MATERIAL_SUPPLY_INSTANCE_GROUP
float MaterialPassInstanceCustomData(uint index, float defaultValue) {
    return InstanceGroupCustomData(MaterialPassInstance, MaterialPassInstanceRow, index, defaultValue);
}

// 성분마다 자기 번호를 본다(UE GetPerInstanceCustomData3Vector).
float3 MaterialPassInstanceCustomData3(uint index, float3 defaultValue) {
    return float3(MaterialPassInstanceCustomData(index, defaultValue.x),
                  MaterialPassInstanceCustomData(index + 1u, defaultValue.y),
                  MaterialPassInstanceCustomData(index + 2u, defaultValue.z));
}

#define MaterialPassPerInstanceFadeAmount(c) InstanceGroupFade(MaterialPassInstance)
#define MaterialPassPerInstanceCustomData(c, a0, a1) MaterialPassInstanceCustomData((a0), (a1))
#define MaterialPassPerInstanceCustomData3Vector(c, a0, a1) MaterialPassInstanceCustomData3((a0), (a1))
#else
#define MaterialPassPerInstanceFadeAmount(c) (1.0)
#define MaterialPassPerInstanceCustomData(c, a0, a1) (a1)
#define MaterialPassPerInstanceCustomData3Vector(c, a0, a1) (a1)
#endif

// custom primitive data다(58.5절). 물체 전체의 값이라 묶음의 모든 인스턴스가 같은 값을 읽는다.
#if MATERIAL_SUPPLY_OBJECT_ROW || defined(MATERIAL_PASS_CUSTOM_PRIMITIVE_DATA_ELEMENT)
static const uint MaterialPassCustomDataElements = 9u;

float4 MaterialPassCustomDataElement(uint element, bool previous) {
#if defined(MATERIAL_PASS_CUSTOM_PRIMITIVE_DATA_ELEMENT)
    float4 value = float4(0.0, 0.0, 0.0, 0.0);
    if (element < MaterialPassCustomDataElements) {
        value = MATERIAL_PASS_CUSTOM_PRIMITIVE_DATA_ELEMENT(element);
    }

    return value;
#else
    return CustomPrimitiveDataElement(MaterialPassObject, element, previous);
#endif
}

float MaterialPassCustomData1(uint index, bool previous) {
    return MaterialPassCustomDataElement(index / 4u, previous)[index % 4u];
}

// index부터 연속한 넷이다. 번호는 상수라 4의 배수면 원소 하나만 읽는다. 마지막 값을 넘는 성분은 0이다.
float4 MaterialPassCustomData4(uint index, bool previous) {
    const uint element = index / 4u;
    const uint shift = index % 4u;
    float4 value = MaterialPassCustomDataElement(element, previous);
    if (shift != 0u) {
        const float4 next = MaterialPassCustomDataElement(element + 1u, previous);
        if (shift == 1u) {
            value = float4(value.yzw, next.x);
        } else if (shift == 2u) {
            value = float4(value.zw, next.xy);
        } else {
            value = float4(value.w, next.xyz);
        }
    }

    return value;
}

#define MaterialPassCustomPrimitiveData1(c, a0) MaterialPassCustomData1((a0), false)
#define MaterialPassPreviousCustomPrimitiveData1(c, a0) MaterialPassCustomData1((a0), true)
#define MaterialPassCustomPrimitiveData4(c, a0) MaterialPassCustomData4((a0), false)
#define MaterialPassPreviousCustomPrimitiveData4(c, a0) MaterialPassCustomData4((a0), true)
#else
#define MaterialPassCustomPrimitiveData1(c, a0) (0.0)
#define MaterialPassPreviousCustomPrimitiveData1(c, a0) (0.0)
#define MaterialPassCustomPrimitiveData4(c, a0) float4(0.0, 0.0, 0.0, 0.0)
#define MaterialPassPreviousCustomPrimitiveData4(c, a0) float4(0.0, 0.0, 0.0, 0.0)
#endif

// ---- 문맥 구조체 칸 채우기(정점·픽셀 공통 view 칸 — 21.6.1절 표) ----

// view 칸을 채운다(MaterialVertexInputs·MaterialInputs 공통 칸). previous 칸은 정점 구조체만 있다.
#define MATERIAL_PASS_FILL_VIEW_FIELDS(inputs)                                                               \
    (inputs).deltaTime = deltaTime;                                                                          \
    (inputs).cameraViewToTranslatedWorld = cameraViewToTranslatedWorld;                                      \
    (inputs).translatedWorldToCameraView = translatedWorldToCameraView;                                      \
    (inputs).translatedWorldToView = MaterialPassTranslatedWorldToView;                                      \
    (inputs).viewToTranslatedWorld = MaterialPassViewToTranslatedWorld;                                      \
    (inputs).time = time;                                                                                    \
    (inputs).realTime = realTime;                                                                            \
    (inputs).cameraPosition = MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow);            \
    (inputs).viewSize = MaterialPassRenderSize;                                                              \
    (inputs).sceneTexelSize = invBufferSize;                                                                 \
    (inputs).stateFrameIndexMod8 = frameIndexMod8;                                                           \
    (inputs).viewFieldOfView = fieldOfView;                                                                  \
    (inputs).viewTanHalfFieldOfView = tanAndInvTanHalfFov.xy;                                                \
    (inputs).viewCotanHalfFieldOfView = tanAndInvTanHalfFov.zw;                                              \
    (inputs).worldViewOrigin =                                                                               \
        MaterialPassDoubleFromParts(cameraPositionHigh,                                                      \
                                    cameraPositionLow + MaterialPassViewToTranslatedWorld[3].xyz);           \
    (inputs).temporalSampleCount = temporalAaParams.y;                                                       \
    (inputs).temporalSampleIndex = temporalAaParams.x;                                                       \
    (inputs).temporalSampleOffset = temporalAaParams.zw;                                                     \
    (inputs).preExposure = preExposure;                                                                      \
    (inputs).oneOverPreExposure = oneOverPreExposure;                                                        \
    (inputs).resolutionFraction = resolutionFraction.x;                                                      \
    (inputs).resolutionFractionInverse = resolutionFraction.y;                                               \
    (inputs).postVolumeUserFlags = (float)postVolumeUserFlags;                                               \
    (inputs).firstPersonFieldOfView = firstPersonFieldOfView;                                                \
    (inputs).firstPersonTanHalfFieldOfView = firstPersonTanAndInvTanHalfFov.xy;                              \
    (inputs).firstPersonCotanHalfFieldOfView = firstPersonTanAndInvTanHalfFov.zw;                            \
    (inputs).firstPersonScale = firstPersonScale;                                                            \
    (inputs).nearPlane = nearPlane;                                                                          \
    (inputs).materialTextureMipBias = materialTextureMipBias;                                                \
    (inputs).materialTextureDerivativeMultiply = materialTextureDerivativeMultiply;                          \
    MATERIAL_PASS_FILL_RUNTIME_VIRTUAL_TEXTURE_FIELDS(inputs)

// 이전 프레임 view 칸(MaterialVertexInputs만)이다. 이전 world view 원점은 이전 카메라 위치다(UE
// SceneView.cpp:2787).
#define MATERIAL_PASS_FILL_PREVIOUS_VIEW_FIELDS(inputs)                                                      \
    (inputs).previousCameraViewToTranslatedWorld = prevCameraViewToTranslatedWorld;                          \
    (inputs).previousTranslatedWorldToCameraView = prevTranslatedWorldToCameraView;                          \
    (inputs).previousTranslatedWorldToView = prevTranslatedWorldToView;                                      \
    (inputs).previousViewToTranslatedWorld = prevViewToTranslatedWorld;                                      \
    (inputs).previousTime = prevTime;                                                                        \
    (inputs).previousRealTime = prevRealTime;                                                                \
    (inputs).previousCameraPosition = MaterialPassDoubleFromParts(prevCameraPositionHigh, prevCameraPositionLow); \
    (inputs).previousViewFieldOfView = prevFieldOfView;                                                      \
    (inputs).previousViewTanHalfFieldOfView = prevTanAndInvTanHalfFov.xy;                                    \
    (inputs).previousViewCotanHalfFieldOfView = prevTanAndInvTanHalfFov.zw;                                  \
    (inputs).previousWorldViewOrigin = MaterialPassDoubleFromParts(prevCameraPositionHigh, prevCameraPositionLow); \
    (inputs).previousFirstPersonFieldOfView = prevFirstPersonFieldOfView;                                    \
    (inputs).previousFirstPersonTanHalfFieldOfView = prevFirstPersonTanAndInvTanHalfFov.xy;                  \
    (inputs).previousFirstPersonCotanHalfFieldOfView = prevFirstPersonTanAndInvTanHalfFov.zw;                \
    (inputs).previousFirstPersonScale = prevFirstPersonScale

// primitive 칸을 채운다(공통 — 이전 actor 위치는 정점 구조체만). Object = world 경계 중심(UE
// ObjectWorldPosition = world bounds origin).
#define MATERIAL_PASS_FILL_PRIMITIVE_FIELDS(inputs)                                                          \
    (inputs).objectPosition =                                                                                \
        MaterialPassDoubleFromParts(MaterialPassObject.positionHigh, MaterialPassRelativeBoundsCenter());    \
    (inputs).objectTranslatedPosition = (MaterialPassObject.positionHigh - cameraPositionHigh) +             \
                                        (MaterialPassRelativeBoundsCenter() - cameraPositionLow);            \
    (inputs).actorPosition =                                                                                 \
        MaterialPassDoubleFromParts(MaterialPassInstance.positionHigh, MaterialPassInstance.actorOffset);    \
    (inputs).actorTranslatedPosition = (MaterialPassInstance.positionHigh - cameraPositionHigh) +            \
                                       (MaterialPassInstance.actorOffset - cameraPositionLow);               \
    (inputs).distanceCullFade = 1.0
