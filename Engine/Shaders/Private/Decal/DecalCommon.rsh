// deferred decal PS 공통 본체다(Docs/Design/Renderer 30.5절 개정 136 — UE DeferredDecal.usf
// FPixelShaderInOut_MainPS·DecalCommon.ush DecalCommonOutput). stage 원문(.rsf)이 RENDER_PATH_DEFERRED·
// RENDER_PATH_FORWARD_PLUS·DECAL_RENDERSTAGE를 정의한 뒤 include한다.
//
// 대상 모드·MRT 쓰기는 UE가 C++(DRC FinalizeBlendDesc·GetRenderTargetMode·GetRenderTargetWriteMask)로
// 컴파일 정의를 넣지만 Rocks 셰이더 타입에는 머티리얼별 정의 hook이 없으므로 생성 원문 표지
// (MATERIAL_DECAL_WRITE_*·MATERIAL_BLEND_*)와 경로로 같은 규칙을 여기서 푼다. C++ 참조
// Renderer/DecalRendering.h와 같아야 한다(시험이 셰이더 타입 거르기와 대조한다).
//
// 픽셀: 장면 깊이로 SvPosition을 decal local로 되돌리고 box 밖은 버린다. 머티리얼 문맥은 decal을
// 프리미티브로(30.5절 decal 공급), TexCoord는 모두 decal UV, tangent 기저는 단위다. 출력은 UE
// DecalCommonOutput과 같다.
#pragma once

#if !defined(RENDER_PATH_DEFERRED) || !defined(RENDER_PATH_FORWARD_PLUS) || !defined(DECAL_RENDERSTAGE)
#error "RENDER_PATH_DEFERRED, RENDER_PATH_FORWARD_PLUS and DECAL_RENDERSTAGE must be defined by the decal pass"
#endif

#define MATERIAL_SUPPLY_VIEW 1
#define MATERIAL_SUPPLY_VERTEX 1
#define MATERIAL_SUPPLY_PRIMITIVE 1
#define MATERIAL_SUPPLY_DECAL 1
#define MATERIAL_SUPPLY_SCENE 1
#define MATERIAL_PASS_DECAL 1

#include "/Engine/Shared/DecalDefinitions.h"
#include "/Engine/Private/Material/MaterialContext.rsh"
#include "/Engine/Generated/RendererShaders/DecalConstants.rsh"

// decal 법선 변환이다(UE MaterialTemplate.ush:4225–4237 — 비균일 scale을 역으로 곱하고 decal 행렬로).
// tangent 공간 노멀 (x, y, z)는 decal 좌표 (−z, y, x)다.
float3 DecalTransformTangentNormalToWorld(float3 tangentNormal) {
    const float4 scaled = float4(-tangentNormal.z * decalInvScale.x, tangentNormal.y * decalInvScale.y,
                                 tangentNormal.x * decalInvScale.z, 0.0);
    return normalize(mul(scaled, decalToRelative).xyz);
}

#include "/Engine/Private/BasePass/MaterialPassSupply.rsh"
#include "/Engine/Private/Common/DeviceDepth.rsh"
#include "/Engine/Private/Decal/DecalSceneDepth.rsh"
// 장면 텍스처 공급이다(53.7절 — SceneDepth·CustomDepth·CustomStencil·WorldNormal).
#include "/Engine/Private/BasePass/MaterialPassSceneSupply.rsh"

// decal 노드 공급이다(UE MaterialTemplate.ush:1340–1415·1482–1497).
static float2 DecalPassUv;
static float4 DecalPassSvPosition;

// 깊이 버퍼에서 다시 구한 decal UV다(UE ComputeDecalUVFromSvPosition).
float2 DecalUvFromSvPosition(float4 position) {
    const float deviceZ = sceneDepth.Load(int3(int2(position.xy), 0));
    const float4 decal = mul(float4(position.xy, deviceZ, 1.0), svPositionToDecal);
    const float3 decalVector = decal.xyz / decal.w * 0.5 + 0.5;
    return decalVector.zy;
}

// 두 이웃 차이 중 짧은 쪽이다(UE ComputeDecalDDX·DDY — 가장자리 2×2 mip 결함을 피한다).
float2 DecalUvDerivative(float4 axis) {
    const float2 before = DecalPassUv - DecalUvFromSvPosition(DecalPassSvPosition - axis);
    const float2 after = DecalUvFromSvPosition(DecalPassSvPosition + axis) - DecalPassUv;
    return dot(before, before) < dot(after, after) ? before : after;
}

float DecalMipmapLevel(float2 textureSize) {
    const float2 dx = DecalUvDerivative(float4(1.0, 0.0, 0.0, 0.0)) * textureSize;
    const float2 dy = DecalUvDerivative(float4(0.0, 1.0, 0.0, 0.0)) * textureSize;
    return 0.5 * log2(max(dot(dx, dx), dot(dy, dy)));
}

#define MaterialPassDecalColor(c) decalColor
#define MaterialPassDecalLifetimeOpacity(c) decalParams.y
#define MaterialPassDecalMipmapLevel(c, a0) DecalMipmapLevel(a0)
#define MaterialPassDecalDerivativeX(c) DecalUvDerivative(float4(1.0, 0.0, 0.0, 0.0))
#define MaterialPassDecalDerivativeY(c) DecalUvDerivative(float4(0.0, 1.0, 0.0, 0.0))

#include "/Engine/Private/Material/MaterialCommon.rsh"
#include "/Engine/Private/Deferred/GBufferEncoding.rsh"

// ---- 블렌드 desc(UE FinalizeBlendDesc — DRC:31–101, Renderer/DecalRendering.h ComputeDecalBlendDesc) ----

// AlphaComposite는 그대로, Modulate는 GBuffer 경로(Deferred)만, 나머지는 Translucent 계열이다.
#define DECAL_BLEND_ALPHA_COMPOSITE MATERIAL_BLEND_ALPHA_COMPOSITE
#define DECAL_BLEND_MODULATE (MATERIAL_BLEND_MODULATE && RENDER_PATH_DEFERRED)
#define DECAL_WRITE_BASE_COLOR MATERIAL_DECAL_WRITE_BASE_COLOR
#define DECAL_WRITE_NORMAL (MATERIAL_DECAL_WRITE_NORMAL && !DECAL_BLEND_ALPHA_COMPOSITE)
#define DECAL_WRITE_ROUGHNESS MATERIAL_DECAL_WRITE_ROUGHNESS
#define DECAL_WRITE_EMISSIVE MATERIAL_DECAL_WRITE_EMISSIVE
#define DECAL_WRITE_AMBIENT_OCCLUSION MATERIAL_DECAL_WRITE_AMBIENT_OCCLUSION

// ---- 대상 모드·MRT 쓰기(UE GetRenderTargetMode·Count·WriteMask — DRC:263–348) ----

#if DECAL_RENDERSTAGE == DECAL_RENDERSTAGE_BEFOREBASEPASS
#define DECAL_RENDERTARGETMODE DECAL_RENDERTARGETMODE_DBUFFER
#define DECAL_RENDERTARGET_COUNT 3
#define DECAL_OUT_MRT0 DECAL_WRITE_BASE_COLOR
#define DECAL_OUT_MRT1 DECAL_WRITE_NORMAL
#define DECAL_OUT_MRT2 DECAL_WRITE_ROUGHNESS
#define DECAL_OUT_MRT3 0
#elif DECAL_RENDERSTAGE == DECAL_RENDERSTAGE_BEFORELIGHTING && DECAL_WRITE_NORMAL
#define DECAL_RENDERTARGETMODE DECAL_RENDERTARGETMODE_GBUFFER
#define DECAL_RENDERTARGET_COUNT 4
#define DECAL_OUT_MRT0 DECAL_WRITE_EMISSIVE
#define DECAL_OUT_MRT1 DECAL_WRITE_NORMAL
#define DECAL_OUT_MRT2 DECAL_WRITE_ROUGHNESS
#define DECAL_OUT_MRT3 DECAL_WRITE_BASE_COLOR
#elif DECAL_RENDERSTAGE == DECAL_RENDERSTAGE_BEFORELIGHTING
#define DECAL_RENDERTARGETMODE DECAL_RENDERTARGETMODE_GBUFFER_NONORMAL
#define DECAL_RENDERTARGET_COUNT 3
#define DECAL_OUT_MRT0 DECAL_WRITE_EMISSIVE
#define DECAL_OUT_MRT1 DECAL_WRITE_ROUGHNESS
#define DECAL_OUT_MRT2 DECAL_WRITE_BASE_COLOR
#define DECAL_OUT_MRT3 0
#elif DECAL_RENDERSTAGE == DECAL_RENDERSTAGE_EMISSIVE
#define DECAL_RENDERTARGETMODE DECAL_RENDERTARGETMODE_SCENECOLOR
#define DECAL_RENDERTARGET_COUNT 1
#define DECAL_OUT_MRT0 DECAL_WRITE_EMISSIVE
#define DECAL_OUT_MRT1 0
#define DECAL_OUT_MRT2 0
#define DECAL_OUT_MRT3 0
#elif DECAL_RENDERSTAGE == DECAL_RENDERSTAGE_AO
#define DECAL_RENDERTARGETMODE DECAL_RENDERTARGETMODE_AO
#define DECAL_RENDERTARGET_COUNT 1
#define DECAL_OUT_MRT0 DECAL_WRITE_AMBIENT_OCCLUSION
#define DECAL_OUT_MRT1 0
#define DECAL_OUT_MRT2 0
#define DECAL_OUT_MRT3 0
#else
#error "Unsupported DECAL_RENDERSTAGE"
#endif

struct DecalPixelOutput {
    float4 mrt0 : SV_Target0;
#if DECAL_RENDERTARGET_COUNT > 1
    float4 mrt1 : SV_Target1;
#endif
#if DECAL_RENDERTARGET_COUNT > 2
    float4 mrt2 : SV_Target2;
#endif
#if DECAL_RENDERTARGET_COUNT > 3
    float4 mrt3 : SV_Target3;
#endif
};

// device Z → view 깊이다(UE ConvertFromDeviceZ — View.invDeviceZToWorldZTransform).
float DecalViewDepth(float deviceZ) {
    return ConvertFromDeviceZ(deviceZ);
}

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

DecalPixelOutput DecalPixelMain(float4 svPosition) {
    // 그 픽셀의 장면 깊이로 래스터된 것처럼 한다(UE LookupDeviceZ).
    svPosition.z = sceneDepth.Load(int3(int2(svPosition.xy), 0));
    svPosition.w = DecalViewDepth(svPosition.z);
    const float4 decalHomogeneous = mul(float4(svPosition.xyz, 1.0), svPositionToDecal);
    const float3 local = decalHomogeneous.xyz / decalHomogeneous.w;
    // box 밖은 버린다.
    clip(local + 1.0);
    clip(1.0 - local);

    const float3 translated = DecalTranslatedWorldAt(svPosition.xy, svPosition.z);
    // 투영 방향에 수직인 두 축이 UV, 투영 방향 거리가 z다(DD:150–157).
    const float3 swizzle = (local * 0.5 + 0.5).zyx;
    DecalPassUv = swizzle.xy;
    DecalPassSvPosition = svPosition;

    MaterialPassInstance = DecalPassInstance();
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassTexCoords[channel] = swizzle.xy;
    }

    MaterialInputs inputs = (MaterialInputs)0;
    MATERIAL_PASS_FILL_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PRIMITIVE_FIELDS(inputs);
    inputs.svPosition = svPosition;
    inputs.screenPosition = mul(float4(translated, 1.0), translatedWorldToClip);
    // UE DD는 직교 view에서도 카메라 원점 쪽 방향이다(DeferredDecal.usf:150).
    inputs.cameraVector = normalize(-translated);
    inputs.lightVector = swizzle;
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
    inputs.pixelNormal = EvaluateMaterialNormal(inputs);
    inputs.reflectionVector =
        -inputs.cameraVector + inputs.pixelNormal * dot(inputs.pixelNormal, inputs.cameraVector) * 2.0;

    const SurfaceAttributes surface = EvaluateMaterialSurface(inputs);
    const float fading = saturate(4.0 - 4.0 * abs(swizzle.z * 2.0 - 1.0)) * decalParams.x;
    const float opacity = saturate(EvaluateMaterialOpacity(inputs)) * fading;

    // UE DecalCommonOutput(DC:89–168).
#if DECAL_RENDERSTAGE == DECAL_RENDERSTAGE_AO
    float3 color = lerp(float3(1.0, 1.0, 1.0), surface.ambientOcclusion.xxx, opacity);
#else
    float3 color = surface.emissive;
#endif
#if DECAL_RENDERTARGETMODE == DECAL_RENDERTARGETMODE_SCENECOLOR ||                                      \
    DECAL_RENDERTARGETMODE == DECAL_RENDERTARGETMODE_GBUFFER ||                                         \
    DECAL_RENDERTARGETMODE == DECAL_RENDERTARGETMODE_GBUFFER_NONORMAL
    color *= preExposure;
#endif

    DecalPixelOutput output = (DecalPixelOutput)0;
    output.mrt0 = float4(color, opacity);
#if DECAL_RENDERTARGETMODE == DECAL_RENDERTARGETMODE_DBUFFER
    // UE EncodeDBufferData(DBS:400–414): B는 128/255가 0이다.
    output.mrt0 = float4(surface.baseColor, opacity);
    output.mrt1 = float4(inputs.pixelNormal * 0.5 + 128.0 / 255.0, opacity);
    output.mrt2 = float4(surface.metallic, surface.specular, surface.roughness, opacity);
#elif DECAL_RENDERTARGETMODE == DECAL_RENDERTARGETMODE_GBUFFER ||                                       \
    DECAL_RENDERTARGETMODE == DECAL_RENDERTARGETMODE_GBUFFER_NONORMAL
    GBufferData data;
    data.staticLightingMarks = 0u;
    data.normal = inputs.pixelNormal;
    data.baseColor = surface.baseColor;
    data.metallic = surface.metallic;
    data.specular = surface.specular;
    data.roughness = surface.roughness;
    data.ambientOcclusion = surface.ambientOcclusion;
    data.indirectIrradiance = 0.0;
    // UE는 decal을 늘 DefaultLit으로 쓴다(B.a는 블렌드가 RGB만 써서 남는다).
    data.shadingModel = ShadingModelDefaultLit;
    data.perObjectData = 1.0;
    // C는 rgb만 쓰므로 알파의 규칙은 상관없다.
    const GBufferTargets targets = EncodeGBuffer(data, PlainGBufferOcclusion());
#if DECAL_RENDERTARGETMODE == DECAL_RENDERTARGETMODE_GBUFFER
    output.mrt1 = float4(targets.a.rgb, opacity);
    output.mrt2 = float4(targets.b.rgb, opacity);
    output.mrt3 = float4(targets.c.rgb, opacity);
#if DECAL_BLEND_MODULATE
    output.mrt3.rgb *= opacity;
#endif
#else
    output.mrt1 = float4(targets.b.rgb, opacity);
    output.mrt2 = float4(targets.c.rgb, opacity);
#if DECAL_BLEND_MODULATE
    output.mrt2.rgb *= opacity;
#endif
#endif
#endif

    // 쓰지 않는 대상은 0이다(블렌드 상태가 쓰기를 막지만 셰이더 비용도 뺀다 — UE와 같다).
#if !DECAL_OUT_MRT0
    output.mrt0 = float4(0.0, 0.0, 0.0, 0.0);
#endif
#if DECAL_RENDERTARGET_COUNT > 1 && !DECAL_OUT_MRT1
    output.mrt1 = float4(0.0, 0.0, 0.0, 0.0);
#endif
#if DECAL_RENDERTARGET_COUNT > 2 && !DECAL_OUT_MRT2
    output.mrt2 = float4(0.0, 0.0, 0.0, 0.0);
#endif
#if DECAL_RENDERTARGET_COUNT > 3 && !DECAL_OUT_MRT3
    output.mrt3 = float4(0.0, 0.0, 0.0, 0.0);
#endif
    return output;
}
