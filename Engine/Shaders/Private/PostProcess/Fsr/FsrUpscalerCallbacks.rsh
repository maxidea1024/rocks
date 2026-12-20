// FSR 3.1 업스케일러의 Rocks 콜백이다(Docs/Design/Renderer 50.6절 UP2b). FidelityFX SDK v2.4.0
// ffx_fsr3upscaler_callbacks_hlsl.h(MIT, Copyright (c) 2023–2025 Advanced Micro Devices, Inc. — 고지는
// Engine/Source/ThirdParty/FidelityFX)를 바탕으로 다시 썼다: 함수 이름·의미는 같고, 자원과 상수는 Rocks
// 파라미터 구조체(RendererShaders/FsrShaderParameters.h)의 생성 선언을 읽는다. register를 적지 않고,
// storage image 형식은 생성 선언의 ROCKS_IMAGE_FORMAT이며, 텍스처마다 자기 샘플러(<이름>Sampler — 모두
// bilinear clamp, FFX s_LinearClamp 자리)를 쓴다.
//
// 진입점 .rsf가 먼저 자기 pass의 생성 헤더를 include하고 FFX와 같은 표지(FSR3UPSCALER_BIND_SRV_*·UAV_*·
// CB_*)를 정의한 뒤 이 파일을 include한다. 표지가 있는 자원의 getter만 정의된다(FFX 논리 헤더는 getter만
// 부른다). 고정 옵션: HDR 입력·저해상도 motion·역 깊이·reprojection Lanczos LUT 켬, jitter 든 motion·
// FP16·wave 연산 끔. 입력(색·깊이·mask·반투명 앞 색)은 장면 텍스처 안 view min(fsrInputOffset)을 더해
// 읽는다(Rocks 확장 — 50.6절 UP2d, FFX는 (0, 0)부터 읽는다).
//
// 사용 예(.rsf):
//   #include "/Engine/Generated/RendererShaders/FsrUpscalerConstants.rsh"
//   #include "/Engine/Generated/RendererShaders/FsrShadingChangeParameters.rsh"
//   #define FSR3UPSCALER_BIND_SRV_SPD_MIPS
//   #define FSR3UPSCALER_BIND_UAV_SHADING_CHANGE
//   #define FSR3UPSCALER_BIND_CB_FSR3UPSCALER
//   #include "/Engine/Private/PostProcess/Fsr/FsrUpscalerCallbacks.rsh"
//   #include "/ThirdParty/FidelityFX/upscalers/fsr3/include/gpu/fsr3upscaler/ffx_fsr3upscaler_common.h"
#pragma once

#define FFX_GPU 1
#define FFX_HLSL 1
// SM 6.2 16 bit cast는 쓰지 않는다(FP16 끔 — ShaderSystem 7.2절 5항 half 금지).
#define FFX_HLSL_SM 60
#define FFX_HALF 0
// register는 Rocks가 정한다(FFX_DECLARE_* 빈 전개 — 이 파일은 쓰지 않는다).
#define FFX_IMPLICIT_SHADER_REGISTER_BINDING_HLSL 1
// SPD는 wave 연산 없이 groupshared로 줄인다(모든 형식에서 같은 결과).
#define FFX_SPD_NO_WAVE_OPERATIONS 1

#define FFX_FSR3UPSCALER_OPTION_HDR_COLOR_INPUT 1
#define FFX_FSR3UPSCALER_OPTION_LOW_RESOLUTION_MOTION_VECTORS 1
#define FFX_FSR3UPSCALER_OPTION_JITTERED_MOTION_VECTORS 0
#define FFX_FSR3UPSCALER_OPTION_INVERTED_DEPTH 1
#define FFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE 1
#if !defined(FFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING)
#define FFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING 0
#endif

#include "/ThirdParty/FidelityFX/upscalers/fsr3/include/gpu/fsr3upscaler/ffx_fsr3upscaler_resources.h"
#include "/ThirdParty/FidelityFX/api/internal/gpu/ffx_core.h"

#if defined(FSR3UPSCALER_BIND_CB_FSR3UPSCALER)
// 입력 자원 안 view min(픽셀)이다.
FfxUInt32x2 FsrInputOffset() {
    return FfxUInt32x2(fsrInputOffset.xy);
}

// 자원 UV(FFX ClampUv 결과)에 view min을 더한다. size는 그 자원의 크기다.
FfxFloat32x2 FsrInputUv(FfxFloat32x2 fUV, FfxUInt32 width, FfxUInt32 height) {
    return fUV + FfxFloat32x2(fsrInputOffset.xy) / FfxFloat32x2(width, height);
}

FfxInt32x2 RenderSize() {
    return fsrRenderSize;
}

FfxInt32x2 PreviousFrameRenderSize() {
    return fsrPreviousFrameRenderSize;
}

FfxInt32x2 MaxRenderSize() {
    return fsrMaxRenderSize;
}

FfxInt32x2 UpscaleSize() {
    return fsrUpscaleSize;
}

FfxInt32x2 PreviousFrameUpscaleSize() {
    return fsrPreviousFrameUpscaleSize;
}

FfxInt32x2 MaxUpscaleSize() {
    return fsrMaxUpscaleSize;
}

FfxFloat32x2 Jitter() {
    return fsrJitter;
}

FfxFloat32x2 PreviousFrameJitter() {
    return fsrPreviousFrameJitter;
}

FfxFloat32x4 DeviceToViewSpaceTransformFactors() {
    return fsrDeviceToViewDepth;
}

FfxFloat32x2 MotionVectorScale() {
    return fsrMotionVectorScale;
}

FfxFloat32x2 DownscaleFactor() {
    return fsrDownscaleFactor;
}

FfxFloat32x2 MotionVectorJitterCancellation() {
    return fsrMotionVectorJitterCancellation;
}

FfxFloat32 TanHalfFoV() {
    return fsrTanHalfFov;
}

FfxFloat32 JitterSequenceLength() {
    return fsrJitterSequenceLength;
}

FfxFloat32 DeltaTime() {
    return fsrDeltaTime;
}

FfxFloat32 DeltaPreExposure() {
    return fsrDeltaPreExposure;
}

FfxFloat32 ViewSpaceToMetersFactor() {
    return fsrViewSpaceToMetersFactor;
}

FfxFloat32 FrameIndex() {
    return fsrFrameIndex;
}

FfxFloat32 VelocityFactor() {
    return fsrVelocityFactor;
}

FfxFloat32 AccumulationAddedPerFrame() {
    return fsrAccumulationAddedPerFrame;
}

FfxFloat32 MinDisocclusionAccumulation() {
    return fsrMinDisocclusionAccumulation;
}
#endif

// 진입점이 root signature를 박지 않는다(Rocks가 binding을 정한다).
#define FFX_FSR3UPSCALER_EMBED_ROOTSIG_CONTENT
#define FFX_FSR3UPSCALER_EMBED_CB2_ROOTSIG_CONTENT

#if defined(FSR3UPSCALER_BIND_CB_RCAS)
FfxUInt32x4 RCASConfig() {
    return FsrRcas.config;
}
#endif

#if defined(FSR3UPSCALER_BIND_CB_REACTIVE)
FfxFloat32 GenReactiveScale() {
    return FsrGenerateReactive.factors.x;
}

FfxFloat32 GenReactiveThreshold() {
    return FsrGenerateReactive.factors.y;
}

FfxFloat32 GenReactiveBinaryValue() {
    return FsrGenerateReactive.factors.z;
}

FfxUInt32 GenReactiveFlags() {
    return FsrGenerateReactive.flags.x;
}
#endif

#if defined(FSR3UPSCALER_BIND_CB_SPD)
FfxUInt32 MipCount() {
    return FsrSpd.counts.x;
}

FfxUInt32 NumWorkGroups() {
    return FsrSpd.counts.y;
}

FfxUInt32x2 WorkGroupOffset() {
    return FsrSpd.counts.zw;
}

FfxUInt32x2 SPD_RenderSize() {
    return FsrSpd.size.xy;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_SPD_MIPS)
FfxInt32x2 GetSPDMipDimensions(FfxUInt32 uMipLevel) {
    FfxUInt32 uWidth;
    FfxUInt32 uHeight;
    FfxUInt32 uLevels;
    fsrSpdMips.GetDimensions(uMipLevel, uWidth, uHeight, uLevels);
    return FfxInt32x2(uWidth, uHeight);
}

FfxFloat32x2 SampleSPDMipLevel(FfxFloat32x2 fUV, FfxUInt32 mipLevel) {
    return fsrSpdMips.SampleLevel(fsrSpdMipsSampler, fUV, mipLevel);
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_INPUT_DEPTH)
FfxFloat32 LoadInputDepth(FfxUInt32x2 iPxPos) {
    return fsrInputDepth[iPxPos + FsrInputOffset()];
}

FfxFloat32 SampleInputDepth(FfxFloat32x2 fUV) {
    FfxUInt32 uWidth;
    FfxUInt32 uHeight;
    fsrInputDepth.GetDimensions(uWidth, uHeight);
    return fsrInputDepth.SampleLevel(fsrInputDepthSampler, FsrInputUv(fUV, uWidth, uHeight), 0).x;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_REACTIVE_MASK)
FfxFloat32 LoadReactiveMask(FfxUInt32x2 iPxPos) {
    return fsrReactiveMask[iPxPos + FsrInputOffset()] * fsrReactivenessScale;
}

FfxInt32x2 GetReactiveMaskResourceDimensions() {
    FfxUInt32 uWidth;
    FfxUInt32 uHeight;
    fsrReactiveMask.GetDimensions(uWidth, uHeight);
    return FfxInt32x2(uWidth, uHeight);
}

FfxFloat32 SampleReactiveMask(FfxFloat32x2 fUV) {
    const FfxInt32x2 size = GetReactiveMaskResourceDimensions();
    const FfxFloat32x2 uv = FsrInputUv(fUV, FfxUInt32(size.x), FfxUInt32(size.y));
    return fsrReactiveMask.SampleLevel(fsrReactiveMaskSampler, uv, 0).x * fsrReactivenessScale;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_TRANSPARENCY_AND_COMPOSITION_MASK)
FfxFloat32 LoadTransparencyAndCompositionMask(FfxUInt32x2 iPxPos) {
    return fsrTransparencyAndCompositionMask[iPxPos + FsrInputOffset()];
}

FfxInt32x2 GetTransparencyAndCompositionMaskResourceDimensions() {
    FfxUInt32 uWidth;
    FfxUInt32 uHeight;
    fsrTransparencyAndCompositionMask.GetDimensions(uWidth, uHeight);
    return FfxInt32x2(uWidth, uHeight);
}

FfxFloat32 SampleTransparencyAndCompositionMask(FfxFloat32x2 fUV) {
    const FfxInt32x2 size = GetTransparencyAndCompositionMaskResourceDimensions();
    const FfxFloat32x2 uv = FsrInputUv(fUV, FfxUInt32(size.x), FfxUInt32(size.y));
    return fsrTransparencyAndCompositionMask.SampleLevel(fsrTransparencyAndCompositionMaskSampler, uv, 0).x;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_INPUT_COLOR)
FfxFloat32x3 LoadInputColor(FfxUInt32x2 iPxPos) {
    return fsrInputColor[iPxPos + FsrInputOffset()].rgb;
}

FfxFloat32x3 SampleInputColor(FfxFloat32x2 fUV) {
    FfxUInt32 uWidth;
    FfxUInt32 uHeight;
    fsrInputColor.GetDimensions(uWidth, uHeight);
    return fsrInputColor.SampleLevel(fsrInputColorSampler, FsrInputUv(fUV, uWidth, uHeight), 0).rgb;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_INPUT_MOTION_VECTORS)
FfxFloat32x2 LoadInputMotionVector(FfxUInt32x2 iPxDilatedMotionVectorPos) {
    const FfxFloat32x2 fSrcMotionVector = fsrInputMotionVectors[iPxDilatedMotionVectorPos].xy;
    return fSrcMotionVector * MotionVectorScale();
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_INTERNAL_UPSCALED)
FfxFloat32x4 LoadHistory(FfxUInt32x2 iPxHistory) {
    return fsrInternalUpscaled[iPxHistory];
}

FfxFloat32x4 SampleHistory(FfxFloat32x2 fUV) {
    return fsrInternalUpscaled.SampleLevel(fsrInternalUpscaledSampler, fUV, 0);
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_LUMA_HISTORY)
void StoreLumaHistory(FfxUInt32x2 iPxPos, FfxFloat32x4 fLumaHistory) {
    fsrLumaHistoryTarget[iPxPos] = fLumaHistory;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_LUMA_HISTORY)
FfxFloat32x4 LoadLumaHistory(FfxInt32x2 iPxPos) {
    return fsrLumaHistory[iPxPos];
}

FfxFloat32x4 SampleLumaHistory(FfxFloat32x2 fUV) {
    return fsrLumaHistory.SampleLevel(fsrLumaHistorySampler, fUV, 0);
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_RCAS_INPUT)
FfxFloat32x4 LoadRCAS_Input(FfxInt32x2 iPxPos) {
    return fsrRcasInput[iPxPos];
}

FfxFloat32x3 SampleRCAS_Input(FfxFloat32x2 fUV) {
    return fsrRcasInput.SampleLevel(fsrRcasInputSampler, fUV, 0).rgb;
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_INTERNAL_UPSCALED)
void StoreReprojectedHistory(FfxUInt32x2 iPxHistory, FfxFloat32x4 fHistory) {
    fsrInternalUpscaledTarget[iPxHistory] = fHistory;
}

void StoreInternalColorAndWeight(FfxUInt32x2 iPxPos, FfxFloat32x4 fColorAndWeight) {
    fsrInternalUpscaledTarget[iPxPos] = fColorAndWeight;
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_UPSCALED_OUTPUT)
void StoreUpscaledOutput(FfxUInt32x2 iPxPos, FfxFloat32x3 fColor) {
    fsrUpscaledOutputTarget[iPxPos] = FfxFloat32x4(fColor, 1.0f);
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_ACCUMULATION)
FfxFloat32 SampleAccumulation(FfxFloat32x2 fUV) {
    return fsrAccumulation.SampleLevel(fsrAccumulationSampler, fUV, 0);
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_ACCUMULATION)
void StoreAccumulation(FfxUInt32x2 iPxPos, FfxFloat32 fAccumulation) {
    fsrAccumulationTarget[iPxPos] = fAccumulation;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_SHADING_CHANGE)
FfxFloat32 LoadShadingChange(FfxUInt32x2 iPxPos) {
    return fsrShadingChange[iPxPos] * fsrShadingChangeScale;
}

FfxFloat32 SampleShadingChange(FfxFloat32x2 fUV) {
    return fsrShadingChange.SampleLevel(fsrShadingChangeSampler, fUV, 0) * fsrShadingChangeScale;
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SHADING_CHANGE)
void StoreShadingChange(FfxUInt32x2 iPxPos, FfxFloat32 fShadingChange) {
    fsrShadingChangeTarget[iPxPos] = fShadingChange;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_FARTHEST_DEPTH)
FfxInt32x2 GetFarthestDepthResourceDimensions() {
    FfxUInt32 uWidth;
    FfxUInt32 uHeight;
    fsrFarthestDepth.GetDimensions(uWidth, uHeight);
    return FfxInt32x2(uWidth, uHeight);
}

FfxFloat32 LoadFarthestDepth(FfxUInt32x2 iPxPos) {
    return fsrFarthestDepth[iPxPos];
}

FfxFloat32 SampleFarthestDepth(FfxFloat32x2 fUV) {
    return fsrFarthestDepth.SampleLevel(fsrFarthestDepthSampler, fUV, 0);
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_FARTHEST_DEPTH)
void StoreFarthestDepth(FfxUInt32x2 iPxPos, FfxFloat32 fDepth) {
    fsrFarthestDepthTarget[iPxPos] = fDepth;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_FARTHEST_DEPTH_MIP1)
FfxInt32x2 GetFarthestDepthMip1ResourceDimensions() {
    FfxUInt32 uWidth;
    FfxUInt32 uHeight;
    fsrFarthestDepthMip1.GetDimensions(uWidth, uHeight);
    return FfxInt32x2(uWidth, uHeight);
}

FfxFloat32 LoadFarthestDepthMip1(FfxUInt32x2 iPxPos) {
    return fsrFarthestDepthMip1[iPxPos];
}

FfxFloat32 SampleFarthestDepthMip1(FfxFloat32x2 fUV) {
    return fsrFarthestDepthMip1.SampleLevel(fsrFarthestDepthMip1Sampler, fUV, 0);
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_FARTHEST_DEPTH_MIP1)
void StoreFarthestDepthMip1(FfxUInt32x2 iPxPos, FfxFloat32 fDepth) {
    fsrFarthestDepthMip1Target[iPxPos] = fDepth;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_CURRENT_LUMA)
FfxFloat32 LoadCurrentLuma(FfxUInt32x2 iPxPos) {
    return fsrCurrentLuma[iPxPos];
}

FfxFloat32 SampleCurrentLuma(FfxFloat32x2 uv) {
    return fsrCurrentLuma.SampleLevel(fsrCurrentLumaSampler, uv, 0);
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_CURRENT_LUMA)
void StoreCurrentLuma(FfxUInt32x2 iPxPos, FfxFloat32 fLuma) {
    fsrCurrentLumaTarget[iPxPos] = fLuma;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_LUMA_INSTABILITY)
FfxFloat32 SampleLumaInstability(FfxFloat32x2 uv) {
    return fsrLumaInstability.SampleLevel(fsrLumaInstabilitySampler, uv, 0);
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_LUMA_INSTABILITY)
void StoreLumaInstability(FfxUInt32x2 iPxPos, FfxFloat32 fLumaInstability) {
    fsrLumaInstabilityTarget[iPxPos] = fLumaInstability;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_PREVIOUS_LUMA)
FfxFloat32 LoadPreviousLuma(FfxUInt32x2 iPxPos) {
    return fsrPreviousLuma[iPxPos];
}

FfxFloat32 SamplePreviousLuma(FfxFloat32x2 uv) {
    return fsrPreviousLuma.SampleLevel(fsrPreviousLumaSampler, uv, 0);
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_NEW_LOCKS)
FfxFloat32 LoadRwNewLocks(FfxUInt32x2 iPxPos) {
    return fsrNewLocksTarget[iPxPos];
}

void StoreNewLocks(FfxUInt32x2 iPxPos, FfxFloat32 newLock) {
    fsrNewLocksTarget[iPxPos] = newLock;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_RECONSTRUCTED_PREV_NEAREST_DEPTH)
FfxFloat32 LoadReconstructedPrevDepth(FfxUInt32x2 iPxPos) {
    return asfloat(fsrReconstructedPreviousNearestDepth[iPxPos]);
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_RECONSTRUCTED_PREV_NEAREST_DEPTH)
// 역 깊이라 가장 가까운 깊이는 최댓값이다(FFX INVERTED_DEPTH 1 — float bit의 uint 순서가 양수 float 순서와
// 같다).
void StoreReconstructedDepth(FfxUInt32x2 iPxSample, FfxFloat32 fDepth) {
    InterlockedMax(fsrReconstructedPreviousNearestDepthTarget[iPxSample], asuint(fDepth));
}

void SetReconstructedDepth(FfxUInt32x2 iPxSample, const FfxUInt32 uValue) {
    fsrReconstructedPreviousNearestDepthTarget[iPxSample] = uValue;
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_DILATED_DEPTH)
void StoreDilatedDepth(FFX_PARAMETER_IN FfxUInt32x2 iPxPos, FFX_PARAMETER_IN FfxFloat32 fDepth) {
    fsrDilatedDepthTarget[iPxPos] = fDepth;
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_DILATED_MOTION_VECTORS)
void StoreDilatedMotionVector(FFX_PARAMETER_IN FfxUInt32x2 iPxPos, FFX_PARAMETER_IN FfxFloat32x2 fMotionVector) {
    fsrDilatedMotionVectorsTarget[iPxPos] = fMotionVector;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_DILATED_MOTION_VECTORS)
FfxFloat32x2 LoadDilatedMotionVector(FfxUInt32x2 iPxInput) {
    return fsrDilatedMotionVectors[iPxInput];
}

FfxFloat32x2 SampleDilatedMotionVector(FfxFloat32x2 fUV) {
    return fsrDilatedMotionVectors.SampleLevel(fsrDilatedMotionVectorsSampler, fUV, 0);
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_DILATED_DEPTH)
FfxFloat32 LoadDilatedDepth(FfxUInt32x2 iPxInput) {
    return fsrDilatedDepth[iPxInput];
}

FfxFloat32 SampleDilatedDepth(FfxFloat32x2 fUV) {
    return fsrDilatedDepth.SampleLevel(fsrDilatedDepthSampler, fUV, 0);
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_INPUT_EXPOSURE)
// 노출 배율(Rocks 노출 텍스처 .x — 장면 색에 곱한 값)이다. 0이면 1이다(FFX 기본 노출 텍스처와 같다).
FfxFloat32 Exposure() {
    FfxFloat32 exposure = fsrInputExposure[FfxUInt32x2(0, 0)].x;
    if (exposure == 0.0f) {
        exposure = 1.0f;
    }

    return exposure;
}
#endif

// reprojection Lanczos LUT(128×1 R16Snorm — host가 FFX lanczos2 식으로 만든다)다.
FfxFloat32 SampleLanczos2Weight(FfxFloat32 x) {
#if defined(FSR3UPSCALER_BIND_SRV_LANCZOS_LUT)
    return fsrLanczosLut.SampleLevel(fsrLanczosLutSampler, FfxFloat32x2(x / 2, 0.5f), 0);
#else
    return 0.0f;
#endif
}

#if defined(FSR3UPSCALER_BIND_SRV_DILATED_REACTIVE_MASKS)
FfxFloat32x4 SampleDilatedReactiveMasks(FfxFloat32x2 fUV) {
    return fsrDilatedReactiveMasks.SampleLevel(fsrDilatedReactiveMasksSampler, fUV, 0);
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_DILATED_REACTIVE_MASKS)
void StoreDilatedReactiveMasks(FFX_PARAMETER_IN FfxUInt32x2 iPxPos,
                               FFX_PARAMETER_IN FfxFloat32x4 fDilatedReactiveMasks) {
    fsrDilatedReactiveMasksTarget[iPxPos] = fDilatedReactiveMasks;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_INPUT_OPAQUE_ONLY)
FfxFloat32x3 LoadOpaqueOnly(FFX_PARAMETER_IN FFX_MIN16_I2 iPxPos) {
    return fsrOpaqueOnly[FfxInt32x2(iPxPos) + FfxInt32x2(FsrInputOffset())].xyz;
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_FRAME_INFO)
FfxFloat32x4 LoadFrameInfo() {
    return fsrFrameInfoTarget[FfxInt32x2(0, 0)];
}

void StoreFrameInfo(FfxFloat32x4 fInfo) {
    fsrFrameInfoTarget[FfxInt32x2(0, 0)] = fInfo;
}
#endif

#if defined(FSR3UPSCALER_BIND_SRV_FRAME_INFO)
FfxFloat32x4 FrameInfo() {
    return fsrFrameInfo[FfxInt32x2(0, 0)];
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_5)
// mip 0–5 UAV다(mip 5는 마지막 group이 다른 group의 값을 읽어 globallycoherent — 생성 선언). mip마다
// 묶는 조건이 따로다: luma pyramid는 mip 5만 읽고 쓰므로 mip 5만 묶는다(UAV 수 — 50.6절 UP2c).
FfxFloat32x2 RWLoadPyramid(FFX_PARAMETER_IN FfxInt32x2 iPxPos, FFX_PARAMETER_IN FfxUInt32 index) {
#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_0)
    if (index == 0) {
        return fsrSpdMip0Target[iPxPos];
    }
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_1)
    if (index == 1) {
        return fsrSpdMip1Target[iPxPos];
    }
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_2)
    if (index == 2) {
        return fsrSpdMip2Target[iPxPos];
    }
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_3)
    if (index == 3) {
        return fsrSpdMip3Target[iPxPos];
    }
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_4)
    if (index == 4) {
        return fsrSpdMip4Target[iPxPos];
    }
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_5)
    if (index == 5) {
        return fsrSpdMip5Target[iPxPos];
    }
#endif

    return 0;
}

void StorePyramid(FFX_PARAMETER_IN FfxInt32x2 iPxPos, FFX_PARAMETER_IN FfxFloat32x2 outValue,
                  FFX_PARAMETER_IN FfxUInt32 index) {
#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_0)
    if (index == 0) {
        fsrSpdMip0Target[iPxPos] = outValue;
    }
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_1)
    if (index == 1) {
        fsrSpdMip1Target[iPxPos] = outValue;
    }
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_2)
    if (index == 2) {
        fsrSpdMip2Target[iPxPos] = outValue;
    }
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_3)
    if (index == 3) {
        fsrSpdMip3Target[iPxPos] = outValue;
    }
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_4)
    if (index == 4) {
        fsrSpdMip4Target[iPxPos] = outValue;
    }
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_MIPS_LEVEL_5)
    if (index == 5) {
        fsrSpdMip5Target[iPxPos] = outValue;
    }
#endif
}
#endif

#if defined(FSR3UPSCALER_BIND_UAV_SPD_GLOBAL_ATOMIC)
void SPD_IncreaseAtomicCounter(inout FfxUInt32 spdCounter) {
    InterlockedAdd(fsrSpdGlobalAtomicTarget[FfxInt32x2(0, 0)], 1, spdCounter);
}

void SPD_ResetAtomicCounter() {
    fsrSpdGlobalAtomicTarget[FfxInt32x2(0, 0)] = 0;
}
#endif
