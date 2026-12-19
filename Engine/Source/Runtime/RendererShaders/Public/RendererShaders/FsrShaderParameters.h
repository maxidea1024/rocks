#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// FSR 3.1 업스케일러 pass의 상수와 자원이다(Docs/Design/Renderer 50.6절 UP2b). 셰이더 원문은
// /Engine/Private/PostProcess/Fsr/이고, FidelityFX 논리 헤더(/ThirdParty/FidelityFX)가 부르는 콜백
// (FsrUpscalerCallbacks.rsh)이 아래 이름을 읽는다. 빌드가 FsrShaderParameters.shaderparams.h(생성
// 표)와 /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다.
//
// 이름 규칙: 읽는 자원은 fsr<FFX 자원 이름>, 쓰는 자원(UAV)은 그 뒤에 Target을 붙인다(한 pass가 짝
// 자원의 이전 판을 읽고 다음 판에 쓴다 — 예: accumulation). 형식은 FFX 내부 자원
// 표(ffx_fsr3upscaler.cpp getInternalResourceDescriptions)와 같다.
//
// 사용 예(host가 pass마다 채운다 — UP2c):
//   auto* parameters = graph.AllocateParameters<render::FsrShadingChangeParameters>();
//   parameters->fsrSpdMips = graph.CreateSrv(spdMips);
//   parameters->fsrShadingChangeTarget = graph.CreateUav(shadingChange);
namespace rocks::render {

// FSR 공통 상수다(160 byte, FFX cbFSR3Upscaler와 같은 멤버·순서 — 생성 cbuffer는 멤버를 전역
// 이름으로 펼친다). 크기는 픽셀, jitter는 render 픽셀 단위, motion은 UV 차이(이전 − 현재)다.
// host(UP2c)가 FFX fsr3upscalerDispatch 식으로 dispatch마다 채운다.
ROCKS_SHADER_PARAMETERS(Name = "FsrUpscaler")
struct alignas(16) FsrUpscalerConstants {
    // render 크기와 직전 프레임 render 크기다.
    shader::ShaderInt2 fsrRenderSize;
    shader::ShaderInt2 fsrPreviousFrameRenderSize;
    // 출력 크기와 직전 프레임 출력 크기다.
    shader::ShaderInt2 fsrUpscaleSize;
    shader::ShaderInt2 fsrPreviousFrameUpscaleSize;
    // context 자원의 최대 render·출력 크기다.
    shader::ShaderInt2 fsrMaxRenderSize;
    shader::ShaderInt2 fsrMaxUpscaleSize;
    // device 깊이 → view 깊이 변환 계수다(FFX SetupDeviceDepthToViewSpaceDepthParams — 역·무한
    // 깊이).
    shader::ShaderFloat4 fsrDeviceToViewDepth;
    // 이번·직전 프레임 jitter(render 픽셀)다.
    shader::ShaderFloat2 fsrJitter;
    shader::ShaderFloat2 fsrPreviousFrameJitter;
    // motion 배율(입력이 UV라 (1, 1))과 render ÷ 출력 크기다.
    shader::ShaderFloat2 fsrMotionVectorScale;
    shader::ShaderFloat2 fsrDownscaleFactor;
    // jitter 든 motion의 jitter 상쇄량(JITTERED_MV 0이라 쓰지 않는다 — FFX와 같은 칸), 수평 시야각
    // 절반의 tan, jitter 주기 길이다.
    shader::ShaderFloat2 fsrMotionVectorJitterCancellation;
    float fsrTanHalfFov;
    float fsrJitterSequenceLength;
    // 프레임 간격(초, [0, 1]), 직전 ÷ 이번 pre-exposure, view 단위 → m(cm이라 0.01), 프레임
    // 번호(reset이면 0)다.
    float fsrDeltaTime;
    float fsrDeltaPreExposure;
    float fsrViewSpaceToMetersFactor;
    float fsrFrameIndex;
    // FFX 기본 계수(velocity·반응성·shading change·프레임당 누적·disocclusion 최소 누적)다.
    float fsrVelocityFactor;
    float fsrReactivenessScale;
    float fsrShadingChangeScale;
    float fsrAccumulationAddedPerFrame;
    float fsrMinDisocclusionAccumulation;
};

// 단일 pass 하향 사슬(SPD) 상수다(32 byte — 셰이더는 FsrSpd.<멤버>, FFX cbSPD). counts = (mip 수,
// 그룹 수, 그룹 offset x·y), size = (render 크기 x·y, 0, 0)이다. host는 FFX ffxSpdSetup 식을 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "FsrSpd", RootConstants)
struct alignas(16) FsrSpdConstants {
    shader::ShaderUint4 counts;
    shader::ShaderUint4 size;
};

// RCAS 상수다(16 byte — 셰이더는 FsrRcas.<멤버>, FFX cbRCAS). config = FFX FsrRcasCon
// 결과(sharpness를 stop으로 — x는 float bit)다.
ROCKS_SHADER_PARAMETERS(Name = "FsrRcas", RootConstants)
struct alignas(16) FsrRcasConstants {
    shader::ShaderUint4 config;
};

// reactive 생성 상수다(32 byte — 셰이더는 FsrGenerateReactive.<멤버>, FFX cbGenerateReactive를 기본
// 타입마다 slot 하나로 나눈다). factors = (scale, threshold, binary 값, 0), flags = (FFX
// FFX_FSR3UPSCALER_AUTOREACTIVEFLAGS_* 비트, 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "FsrGenerateReactive", RootConstants)
struct alignas(16) FsrGenerateReactiveConstants {
    shader::ShaderFloat4 factors;
    shader::ShaderUint4 flags;
};

// motion 준비 상수다(96 byte — 셰이더는 FsrPrepareMotion.<멤버>). rect = (장면 텍스처 안 view min
// x·y, render 크기 x·y), flags = (velocity 있음 0/1, 0, 0, 0), clipToPrevClip = 현재 jitter 없는
// clip → 이전 clip(행 벡터 p·M — 내장 TAA와 같은 값)이다.
ROCKS_SHADER_PARAMETERS(Name = "FsrPrepareMotion", RootConstants)
struct alignas(16) FsrPrepareMotionConstants {
    shader::ShaderInt4 rect;
    shader::ShaderUint4 flags;
    shader::ShaderFloat4x4 clipToPrevClip;
};

// motion 준비 CS 자원이다: 장면 깊이(reversed-Z)·velocity(Rocks (이전 − 현재) viewport UV, 쓰지
// 않은 표본은 x = VelocityNotWrittenMarker)를 Load로 읽고 render 크기 RG16Float(원점)에 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "FsrPrepareMotionResources")
struct alignas(16) FsrPrepareMotionParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneVelocity;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrMotionTarget;
};

// prepare inputs pass 자원이다(FFX ffx_fsr3upscaler_prepare_inputs_pass.hlsl).
ROCKS_SHADER_PARAMETERS(Name = "FsrPrepareInputsResources")
struct alignas(16) FsrPrepareInputsParameters {
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> fsrInputMotionVectors;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrInputDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrInputColor;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrDilatedMotionVectorsTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        fsrDilatedDepthTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        fsrReconstructedPreviousNearestDepthTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR16f>>
        fsrFarthestDepthTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR16f>>
        fsrCurrentLumaTarget;
};

// luma pyramid pass 자원이다(FFX ffx_fsr3upscaler_luma_pyramid_pass.hlsl — SPD). spd mip은 mip마다
// UAV 하나이고, 마지막 group이 읽는 mip 5와 원자 계수는 globallycoherent다.
ROCKS_SHADER_PARAMETERS(Name = "FsrLumaPyramidResources")
struct alignas(16) FsrLumaPyramidParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrCurrentLuma;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrFarthestDepth;
    GraphTextureUavParameter<
        shader::ShaderGloballyCoherentRWTexture2D<uint32, shader::ShaderImageR32ui>>
        fsrSpdGlobalAtomicTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        fsrFrameInfoTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip0Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip1Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip2Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip3Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip4Target;
    GraphTextureUavParameter<
        shader::ShaderGloballyCoherentRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip5Target;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR16f>>
        fsrFarthestDepthMip1Target;
};

// shading change pyramid pass 자원이다(FFX ffx_fsr3upscaler_shading_change_pyramid_pass.hlsl —
// SPD).
ROCKS_SHADER_PARAMETERS(Name = "FsrShadingChangePyramidResources")
struct alignas(16) FsrShadingChangePyramidParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrCurrentLuma;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrPreviousLuma;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> fsrDilatedMotionVectors;
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrInputExposure;
    GraphTextureUavParameter<
        shader::ShaderGloballyCoherentRWTexture2D<uint32, shader::ShaderImageR32ui>>
        fsrSpdGlobalAtomicTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip0Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip1Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip2Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip3Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip4Target;
    GraphTextureUavParameter<
        shader::ShaderGloballyCoherentRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        fsrSpdMip5Target;
};

// shading change pass 자원이다(FFX ffx_fsr3upscaler_shading_change_pass.hlsl). spd mip은 mip 사슬
// 전체를 읽는 view다.
ROCKS_SHADER_PARAMETERS(Name = "FsrShadingChangeResources")
struct alignas(16) FsrShadingChangeParameters {
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> fsrSpdMips;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        fsrShadingChangeTarget;
};

// prepare reactivity pass 자원이다(FFX ffx_fsr3upscaler_prepare_reactivity_pass.hlsl).
// accumulation은 짝 자원의 이전 판을 읽고 다음 판에 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "FsrPrepareReactivityResources")
struct alignas(16) FsrPrepareReactivityParameters {
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> fsrReconstructedPreviousNearestDepth;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> fsrDilatedMotionVectors;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrDilatedDepth;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrReactiveMask;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrTransparencyAndCompositionMask;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrAccumulation;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrShadingChange;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrCurrentLuma;
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrInputExposure;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        fsrDilatedReactiveMasksTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        fsrNewLocksTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        fsrAccumulationTarget;
};

// luma instability pass 자원이다(FFX ffx_fsr3upscaler_luma_instability_pass.hlsl). luma history는
// 짝 자원의 이전 판을 읽고 다음 판에 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "FsrLumaInstabilityResources")
struct alignas(16) FsrLumaInstabilityParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrInputExposure;
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrDilatedReactiveMasks;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> fsrDilatedMotionVectors;
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrFrameInfo;
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrLumaHistory;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrFarthestDepthMip1;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrCurrentLuma;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        fsrLumaHistoryTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR16f>>
        fsrLumaInstabilityTarget;
};

// accumulate pass 자원이다(FFX ffx_fsr3upscaler_accumulate_pass.hlsl — 퍼뮤테이션
// FSR_APPLY_SHARPENING 0이면 출력에 쓰고, 1이면 internal upscaled만 쓰고 RCAS가 출력에 쓴다).
// internal upscaled는 짝 자원의 이전 판을 읽고 다음 판에 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "FsrAccumulateResources")
struct alignas(16) FsrAccumulateParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrInputExposure;
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrDilatedReactiveMasks;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> fsrDilatedMotionVectors;
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrInternalUpscaled;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrLanczosLut;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrFarthestDepthMip1;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrCurrentLuma;
    GraphTextureParameter<shader::ShaderTexture2D<float>> fsrLumaInstability;
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrInputColor;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        fsrInternalUpscaledTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        fsrUpscaledOutputTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        fsrNewLocksTarget;
};

// RCAS pass 자원이다(FFX ffx_fsr3upscaler_rcas_pass.hlsl — 입력은 accumulate가 쓴 internal
// upscaled).
ROCKS_SHADER_PARAMETERS(Name = "FsrRcasResources")
struct alignas(16) FsrRcasParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrInputExposure;
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrRcasInput;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        fsrUpscaledOutputTarget;
};

// reactive 생성 pass 자원이다(FFX ffx_fsr3upscaler_autogen_reactive_pass.hlsl — 반투명 전 장면 색과
// 이번 장면 색의 차이로 R8 reactive mask를 쓴다).
ROCKS_SHADER_PARAMETERS(Name = "FsrGenerateReactiveResources")
struct alignas(16) FsrGenerateReactiveParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrOpaqueOnly;
    GraphTextureParameter<shader::ShaderTexture2D<>> fsrInputColor;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        fsrAutoReactiveTarget;
};

} // namespace rocks::render
