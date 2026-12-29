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

#define MATERIAL_SUPPLY_SCENE 1
// 가상 텍스처의 피드백을 덧그리는 칸에 적는다(Docs/Design/VirtualTexture 7.8절). 깊이를 쓰지 않는 pass다.
#define MATERIAL_PASS_VIRTUAL_TEXTURE_FEEDBACK 2
#include "/Engine/Private/Decal/DecalSupply.rsh"
#include "/Engine/Private/Common/DeviceDepth.rsh"
#include "/Engine/Private/Decal/DecalSceneDepth.rsh"
// 장면 텍스처 공급이다(53.7절 — SceneDepth·CustomDepth·CustomStencil·WorldNormal).
#include "/Engine/Private/BasePass/MaterialPassSceneSupply.rsh"

// decal 노드 공급이다(UE MaterialTemplate.ush:1340–1415·1482–1497).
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
    return DecalMipLevelOf(DecalUvDerivative(float4(1.0, 0.0, 0.0, 0.0)),
                           DecalUvDerivative(float4(0.0, 1.0, 0.0, 0.0)), textureSize);
}

#define MaterialPassDecalMipmapLevel(c, a0) DecalMipmapLevel(a0)
#define MaterialPassDecalDerivativeX(c) DecalUvDerivative(float4(1.0, 0.0, 0.0, 0.0))
#define MaterialPassDecalDerivativeY(c) DecalUvDerivative(float4(0.0, 1.0, 0.0, 0.0))

#include "/Engine/Private/Material/MaterialCommon.rsh"
#include "/Engine/Private/VirtualTexture/VirtualTextureFeedbackPass.rsh"
#include "/Engine/Private/Deferred/GBufferEncoding.rsh"

#include "/Engine/Private/Decal/DecalMaterial.rsh"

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
    BeginMaterialVirtualTexture(svPosition.xy);
    MaterialInputs inputs = DecalMaterialInputs(swizzle, translated, svPosition);
    FinishDecalMaterialInputs(inputs);

    const SurfaceAttributes surface = EvaluateMaterialSurface(inputs);
    const float opacity = DecalMaterialOpacity(inputs, swizzle);
    WriteMaterialVirtualTextureFeedback(uint(decalParams.z));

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
#if DECAL_RENDERTARGETMODE == DECAL_RENDERTARGETMODE_SCENECOLOR ||                                      \
    DECAL_RENDERTARGETMODE == DECAL_RENDERTARGETMODE_GBUFFER ||                                         \
    DECAL_RENDERTARGETMODE == DECAL_RENDERTARGETMODE_GBUFFER_NONORMAL
    // 가상 텍스처 보기 모드(Docs/Design/VirtualTexture 9.1.5절)는 아래 면의 색을 그대로 둔다.
    if (IsVirtualTextureViewMode()) {
        output.mrt0 = float4(0.0, 0.0, 0.0, 0.0);
    }
#endif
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
