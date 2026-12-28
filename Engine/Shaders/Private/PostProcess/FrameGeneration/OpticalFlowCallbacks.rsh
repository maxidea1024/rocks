// 프레임 생성 optical flow의 Rocks 콜백이다(Docs/Design/Renderer 55.5절 FG1b). FidelityFX SDK v1.1.4
// ffx_opticalflow_callbacks_hlsl.h(MIT, Copyright (C) 2024 Advanced Micro Devices, Inc. — 고지는
// Engine/Source/ThirdParty/FidelityFXFrameGeneration)를 바탕으로 다시 썼다: 함수 이름·의미는 같고, 자원과
// 상수는 Rocks 파라미터 구조체(RendererShaders/OpticalFlowShaderParameters.h)의 생성 선언을 읽는다.
//
// 진입점 .rsf가 먼저 자기 pass의 생성 헤더를 include하고 아래 표지 가운데 쓰는 것을 정의한 뒤 이 파일을
// include한다. 표지가 있는 함수만 정의된다.
// - OPTICAL_FLOW_LOAD_COLOR·STORE_LUMA: luma 준비.
// - OPTICAL_FLOW_LUMA_PYRAMID: pyramid(SPD가 부르는 함수).
// - OPTICAL_FLOW_LOAD_LUMA·LOAD_PREVIOUS_LUMA: 이 단계의 이번·앞 luma.
// - OPTICAL_FLOW_LOAD_SCENE_CHANGE: 장면 바뀜 읽기(IsSceneChanged).
//
// FFX1과 다른 점(55.5절 개정 810): 음수 색은 0으로, luma는 255로 자른다. 텍스처 밖을 읽으면 0을 직접
// 돌려준다. SDR 색은 여기서 sRGB로 부호화한다(55.3절 D6).
//
// 한 .rsf는 FidelityFX 가상 루트 둘(/ThirdParty/FidelityFX, 이 파일의 v1.1.4) 가운데 하나만
// include한다(FFX_CORE_H guard가 같다).
#pragma once

#define FFX_GPU 1
#define FFX_HLSL 1
#define FFX_HLSL_SM 60
#define FFX_HALF 0
#define FFX_IMPLICIT_SHADER_REGISTER_BINDING_HLSL 1
// SPD는 wave 연산 없이 groupshared로 줄인다(모든 형식에서 같은 결과).
#define FFX_SPD_NO_WAVE_OPERATIONS 1

#define FFX_OPTICALFLOW_USE_MSAD4_INSTRUCTION 0
#define FFX_OPTICALFLOW_FIX_TOP_LEFT_BIAS 1
#define FFX_OPTICALFLOW_USE_HEURISTICS 1
#define FFX_OPTICALFLOW_BLOCK_SIZE 8
#define FFX_LOCAL_SEARCH_FALLBACK 1

#include "/ThirdParty/FidelityFXFrameGeneration/ffx_core.h"
#include "/ThirdParty/FidelityFXFrameGeneration/opticalflow/ffx_opticalflow_common.h"

// 이력을 비운 뒤 장면 바뀜으로 다루는 마지막 프레임 번호다(FFX1 — 최근 네 프레임의 판정이 채워지는 동안).
static const FfxUInt32 OpticalFlowLastWarmupFrame = 5u;
// 장면이 바뀌었다고 보는 히스토그램 차이다(FFX1).
static const FfxFloat32 OpticalFlowSceneChangeThreshold = 0.45;
// 흐름을 0으로 두는 최근 판정 bit다(네 프레임).
static const FfxUInt32 OpticalFlowSceneChangeHistoryMask = 0xfu;
static const FfxUInt32 OpticalFlowMaxLuma = 255u;

FfxInt32x2 DisplaySize() {
    return OpticalFlow.size.xy;
}

FfxUInt32 OpticalFlowPyramidLevel() {
    return FfxUInt32(OpticalFlow.size.z);
}

FfxUInt32 OpticalFlowPyramidLevelCount() {
    return FfxUInt32(OpticalFlow.size.w);
}

FfxUInt32 FrameIndex() {
    return OpticalFlow.frame.x;
}

FfxUInt32 BackbufferTransferFunction() {
    return OpticalFlow.frame.y;
}

FfxUInt32 NumWorkGroups() {
    return OpticalFlow.frame.z;
}

FfxFloat32x2 MinMaxLuminance() {
    return OpticalFlow.luminance.xy;
}

FfxBoolean CrossedSceneChangeThreshold(FfxFloat32 sceneChangeValue) {
    return sceneChangeValue > OpticalFlowSceneChangeThreshold;
}

// 움직임 텍스처를 읽는다. 밖이면 0이다.
FfxInt32x2 LoadOpticalFlowVector(Texture2D<int2> source, FfxInt32x2 position) {
    uint width = 0u;
    uint height = 0u;
    source.GetDimensions(width, height);
    const bool inside = all(position >= 0) && position.x < int(width) && position.y < int(height);
    return inside ? source.Load(int3(position, 0)) : int2(0, 0);
}

#if defined(OPTICAL_FLOW_LOAD_COLOR)
#include "/Engine/Private/Color/TransferFunctions.rsh"

// 입력 색을 자르는 위쪽 끝이다(half의 최댓값). 무한대가 luma 변환에 들어가지 않는다.
static const float OpticalFlowMaxColor = 65504.0;

FfxFloat32x4 LoadInputColor(FfxUInt32x2 position) {
    // 원본은 scRGB에서 최소 휘도를 뺀다. 그보다 어두운 색이 음수가 되지 않게 여기서 자른다.
    const float darkest = BackbufferTransferFunction() == 2u ? max(MinMaxLuminance().x, 0.0) / 80.0 : 0.0;
    const float3 color = clamp(opticalFlowColor.Load(int3(position, 0)).rgb, darkest, OpticalFlowMaxColor);
    return float4(BackbufferTransferFunction() == 0u ? LinearToSrgb(color) : color, 1.0);
}
#endif

#if defined(OPTICAL_FLOW_STORE_LUMA)
void StoreOpticalFlowInput(FfxInt32x2 position, FfxUInt32 luma) {
    opticalFlowLumaTarget[position] = min(luma, OpticalFlowMaxLuma);
}
#endif

#if defined(OPTICAL_FLOW_LUMA_PYRAMID) || defined(OPTICAL_FLOW_LOAD_LUMA)
// luma를 읽는다. 오른쪽이나 아래로 벗어나면 0이다.
FfxUInt32 LoadLumaOrZero(FfxInt32x2 position) {
    uint width = 0u;
    uint height = 0u;
    opticalFlowLuma.GetDimensions(width, height);
    const bool inside = position.x < int(width) && position.y < int(height);
    return inside ? opticalFlowLuma.Load(int3(position, 0)) : 0u;
}
#endif

#if defined(OPTICAL_FLOW_LUMA_PYRAMID)
FfxUInt32 LoadRwOpticalFlowInput(FfxInt32x2 position) {
    return LoadLumaOrZero(position);
}

// SPD가 만든 단계 index(0이 pyramid 1단)를 쓴다.
void SPD_SetMipmap(int2 position, int index, float value) {
    const uint luma = uint(value);
    if (index == 0) {
        opticalFlowLumaMip1Target[position] = luma;
    } else if (index == 1) {
        opticalFlowLumaMip2Target[position] = luma;
    } else if (index == 2) {
        opticalFlowLumaMip3Target[position] = luma;
    } else if (index == 3) {
        opticalFlowLumaMip4Target[position] = luma;
    } else if (index == 4) {
        opticalFlowLumaMip5Target[position] = luma;
    } else if (index == 5) {
        opticalFlowLumaMip6Target[position] = luma;
    }
}
#endif

#if defined(OPTICAL_FLOW_LOAD_LUMA) || defined(OPTICAL_FLOW_LOAD_PREVIOUS_LUMA)
// 이 단계 luma의 가로 네 픽셀을 uint 하나로 묶는다. 화면 밖은 가장자리 값이다(GetPackedLuma).
FfxUInt32 LoadPackedLuma(Texture2D<uint> source, FfxInt32x2 position) {
    const int2 size = DisplaySize() >> int(OpticalFlowPyramidLevel());
    const int2 first = int2(ffxClamp(position.x, 0, size.x - 4), ffxClamp(position.y, 0, size.y - 1));
    uint luma[4];
    for (int offset = 0; offset < 4; ++offset) {
        luma[offset] = first.x + offset < size.x ? source.Load(int3(first.x + offset, first.y, 0)) : 0u;
    }

    return GetPackedLuma(size.x, position.x, luma[0], luma[1], luma[2], luma[3]);
}
#endif

#if defined(OPTICAL_FLOW_LOAD_LUMA)
FfxUInt32 LoadOpticalFlowInput(FfxInt32x2 position) {
    return LoadLumaOrZero(position);
}

FfxUInt32 LoadFirstImagePackedLuma(FfxInt32x2 position) {
    return LoadPackedLuma(opticalFlowLuma, position);
}
#endif

#if defined(OPTICAL_FLOW_LOAD_PREVIOUS_LUMA)
FfxUInt32 LoadSecondImagePackedLuma(FfxInt32x2 position) {
    return LoadPackedLuma(opticalFlowPreviousLuma, position);
}
#endif

#if defined(OPTICAL_FLOW_LOAD_SCENE_CHANGE)
FfxBoolean IsSceneChanged() {
    const uint history = opticalFlowSceneChange.Load(int3(SCD_OUTPUT_HISTORY_BITS_SLOT, 0, 0));
    return FrameIndex() <= OpticalFlowLastWarmupFrame || (history & OpticalFlowSceneChangeHistoryMask) != 0u;
}
#endif
