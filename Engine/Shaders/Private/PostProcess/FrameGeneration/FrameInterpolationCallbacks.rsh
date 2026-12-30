// 프레임 생성 보간의 Rocks 콜백이다(Docs/Design/Renderer 57.5절 FG2). FidelityFX SDK v1.1.4
// ffx_frameinterpolation_callbacks_hlsl.h(MIT, Copyright (C) 2024 Advanced Micro Devices, Inc. — 고지는
// Engine/Source/ThirdParty/FidelityFXFrameGeneration)를 바탕으로 다시 썼다: 함수 이름·의미는 같고, 자원과
// 상수는 Rocks 파라미터 구조체(RendererShaders/FrameInterpolationShaderParameters.h)의 생성 선언을 읽는다.
//
// 진입점 .rsf가 먼저 자기 pass의 생성 헤더를 include하고 아래 표지 가운데 쓰는 것을 정의한 뒤 이 파일을
// include한다. 표지가 있는 함수만 정의된다. 한 pass만 쓰는 함수는 그 .rsf에 있다.
// - INTERPOLATION_LOAD_COLORS: 앞·이번 장면 층.
// - INTERPOLATION_LOAD_DILATED_DEPTH·LOAD_DILATED_MOTION: 넓힌 깊이와 motion.
// - INTERPOLATION_LOAD_LENS: 렌즈 왜곡의 이동.
// - INTERPOLATION_LOAD_MOTION_FIELD: 게임 움직임 field.
// - INTERPOLATION_LOAD_FLOW_FIELD: optical flow field.
// - INTERPOLATION_LOAD_PYRAMID: 만든 pyramid(움직임이나 채움 색).
// - INTERPOLATION_BUILD_PYRAMID: pyramid 만들기(SPD가 부르는 함수).
//
// FFX1과 다른 점은 57.5절 개정 823에 있다. 텍스처 밖을 읽으면 0을 직접 돌려준다(D3D12의 규칙).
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

// 깊이는 역 깊이이고 motion은 렌더 크기다. motion에는 jitter가 없다(FsrPrepareMotion.rsf).
#define FFX_FRAMEINTERPOLATION_OPTION_INVERTED_DEPTH 1
#define FFX_FRAMEINTERPOLATION_OPTION_LOW_RES_MOTION_VECTORS 1
#define FFX_FRAMEINTERPOLATION_OPTION_JITTERED_MOTION_VECTORS 0

// 공용 헤더가 자원이 있을 때만 정의하는 함수를 고르는 표지다(값은 쓰지 않는다).
#define FFX_FRAMEINTERPOLATION_BIND_CB_FRAMEINTERPOLATION 0
#if defined(INTERPOLATION_LOAD_MOTION_FIELD)
#define FFX_FRAMEINTERPOLATION_BIND_SRV_GAME_MOTION_VECTOR_FIELD_X 0
#define FFX_FRAMEINTERPOLATION_BIND_SRV_GAME_MOTION_VECTOR_FIELD_Y 0
#endif
#if defined(INTERPOLATION_LOAD_FLOW_FIELD)
#define FFX_FRAMEINTERPOLATION_BIND_SRV_OPTICAL_FLOW_MOTION_VECTOR_FIELD_X 0
#define FFX_FRAMEINTERPOLATION_BIND_SRV_OPTICAL_FLOW_MOTION_VECTOR_FIELD_Y 0
#endif
#if defined(INTERPOLATION_LOAD_PYRAMID)
#define FFX_FRAMEINTERPOLATION_BIND_SRV_INPAINTING_PYRAMID 0
#endif

#include "/ThirdParty/FidelityFXFrameGeneration/ffx_core.h"
#include "/Engine/Private/PostProcess/FrameGeneration/FrameGenerationColor.rsh"

// 세는 값의 번호다(FFX1). SPD의 원자 카운터는 두 번에 나눈 pyramid가 쓰지 않는다.
#define COUNTER_SPD 0
#define COUNTER_FRAME_INDEX_SINCE_LAST_RESET 1

FfxInt32x2 RenderSize() {
    return FrameInterpolation.sizes.xy;
}

// 렌더 크기의 텍스처는 이번 렌더 크기로 만든다.
FfxInt32x2 GetMaxRenderSize() {
    return FrameInterpolation.sizes.xy;
}

FfxInt32x2 DisplaySize() {
    return FrameInterpolation.sizes.zw;
}

FfxInt32x2 InterpolationRectBase() {
    return FrameInterpolation.sceneRect.xy;
}

FfxInt32x2 InterpolationRectSize() {
    return FrameInterpolation.sceneRect.zw;
}

FfxUInt32 BackBufferTransferFunction() {
    return FrameInterpolation.options.x;
}

FfxFloat32x4 DeviceToViewSpaceTransformFactors() {
    return FrameInterpolation.deviceToViewDepth;
}

FfxFloat32 TanHalfFoV() {
    return FrameInterpolation.lens.x;
}

FfxFloat32 MinLuminance() {
    return FrameInterpolation.lens.y;
}

FfxFloat32 MaxLuminance() {
    return FrameInterpolation.lens.z;
}

// 창 크기 ÷ 블록 크기의 버림이다. FFX1은 나눗셈을 float로 해 한 칸 모자랄 수 있다.
FfxInt32x2 GetOpticalFlowSize2() {
    return DisplaySize() / 8;
}

// 다시 시작한 프레임에는 보간 pass가 없고, motion에는 jitter가 없다.
FfxBoolean Reset() {
    return false;
}

FfxFloat32x2 Jitter() {
    return float2(0.0, 0.0);
}

// position이 [0, size) 안인가다.
bool IsInsideSize(int2 position, int2 size) {
    return all(position >= 0) && all(position < size);
}

#if defined(INTERPOLATION_LOAD_COLORS)
float3 EncodeSceneColor(float4 color) {
    return EncodeFrameGenerationColor(color.rgb, BackBufferTransferFunction());
}

float3 EncodeSceneLumaColor(float4 color) {
    return EncodeFrameGenerationLumaColor(color.rgb, BackBufferTransferFunction(), MinLuminance());
}

FfxFloat32x3 LoadPreviousBackbuffer(FfxInt32x2 position) {
    return EncodeSceneColor(interpolationPreviousColor.Load(int3(position, 0)));
}

FfxFloat32x3 LoadCurrentBackbuffer(FfxInt32x2 position) {
    return EncodeSceneColor(interpolationCurrentColor.Load(int3(position, 0)));
}

// 아래 둘은 움직임 field가 휘도를 구할 때만 부른다. 선형 색을 섞은 뒤 부호화한다. FFX1은 부호화한 색을 섞는다. 이 값은 두 그림이 비슷한 정도(5 bit)에만 쓰인다.
FfxFloat32x3 SamplePreviousBackbuffer(FfxFloat32x2 uv) {
    return EncodeSceneLumaColor(interpolationPreviousColor.SampleLevel(interpolationPreviousColorSampler, uv, 0));
}

FfxFloat32x3 SampleCurrentBackbuffer(FfxFloat32x2 uv) {
    return EncodeSceneLumaColor(interpolationCurrentColor.SampleLevel(interpolationCurrentColorSampler, uv, 0));
}
#endif

#if defined(INTERPOLATION_LOAD_DILATED_DEPTH)
FfxFloat32 LoadDilatedDepth(FfxInt32x2 position) {
    return IsInsideSize(position, RenderSize()) ? interpolationDilatedDepth.Load(int3(position, 0)) : 0.0;
}
#endif

#if defined(INTERPOLATION_LOAD_DILATED_MOTION)
FfxFloat32x2 LoadDilatedMotionVector(FfxInt32x2 position) {
    return IsInsideSize(position, RenderSize()) ? interpolationDilatedMotion.Load(int3(position, 0)).xy
                                                : float2(0.0, 0.0);
}
#endif

#if defined(INTERPOLATION_LOAD_LENS)
// 휜 화면의 UV에서 곧은 화면의 UV로 가는 이동이다(왜곡 LUT의 zw — LensDistortionCommon.rsh LensUndistortUv).
FfxFloat32x2 SampleDistortionField(FfxFloat32x2 uv) {
    return FrameInterpolation.options.y != 0u
               ? interpolationLensLut.SampleLevel(interpolationLensLutSampler, uv, 0).zw
               : float2(0.0, 0.0);
}
#endif

#if defined(INTERPOLATION_LOAD_MOTION_FIELD)
FfxUInt32x2 LoadGameFieldMv(FfxInt32x2 position) {
    if (!IsInsideSize(position, RenderSize())) {
        return uint2(0u, 0u);
    }

    return uint2(interpolationMotionFieldX.Load(int3(position, 0)), interpolationMotionFieldY.Load(int3(position, 0)));
}
#endif

#if defined(INTERPOLATION_LOAD_FLOW_FIELD)
// 이 field의 움직임은 창의 UV인데, 이것을 읽는 ffx_frameinterpolation.h는 장면 사각형의 UV인 게임 움직임과
// 똑같이 (장면 사각형 ÷ 창)을 곱한다. 그만큼 먼저 나눈다(57.5절 개정 823의 9). 위 16 bit는 우선순위다.
FfxUInt32x2 LoadOpticalFlowFieldMv(FfxInt32x2 position) {
    const uint2 packed = uint2(interpolationFlowFieldX.Load(int3(position, 0)),
                               interpolationFlowFieldY.Load(int3(position, 0)));
    if (all(InterpolationRectSize() == DisplaySize())) {
        return packed;
    }

    const float2 motion = f16tof32(packed) * float2(DisplaySize()) / float2(InterpolationRectSize());
    return (packed & 0xffff0000u) | f32tof16(motion);
}
#endif

#if defined(INTERPOLATION_LOAD_PYRAMID)
// 만들지 않은 단계는 ffx_frameinterpolation_*.h가 크기 0으로 보아 읽지 않는다.
FfxFloat32x4 LoadInpaintingPyramid(FfxInt32 mipLevel, FfxUInt32x2 position) {
    return interpolationPyramid.Load(int3(position, mipLevel));
}
#endif

#if defined(INTERPOLATION_BUILD_PYRAMID)
// 이번 dispatch가 만드는 단계 수(1–6)와 묶음 수다.
FfxUInt32 NumMips() {
    return FfxUInt32(FrameInterpolation.source.z);
}

FfxUInt32 NumWorkGroups() {
    return FfxUInt32(FrameInterpolation.source.w);
}

FfxUInt32x2 WorkGroupOffset() {
    return uint2(0u, 0u);
}

// 둘째 dispatch인가다. 그때 원본은 첫 dispatch가 쓴 마지막 단계다(Rocks.patch).
FfxBoolean PyramidSourceIsLevel() {
    return FrameInterpolation.options.z != 0u;
}

FfxFloat32x4 LoadPyramidSourceLevel(FfxInt32x2 position) {
    uint width = 0u;
    uint height = 0u;
    interpolationPyramidSource.GetDimensions(width, height);
    return IsInsideSize(position, int2(width, height)) ? interpolationPyramidSource.Load(int3(position, 0))
                                                       : float4(0.0, 0.0, 0.0, 0.0);
}

void StoreInpaintingPyramid(FfxInt32x2 position, FfxFloat32x4 value, FfxUInt32 index) {
    if (index == 0u) {
        interpolationPyramidLevel0Target[position] = value;
    } else if (index == 1u) {
        interpolationPyramidLevel1Target[position] = value;
    } else if (index == 2u) {
        interpolationPyramidLevel2Target[position] = value;
    } else if (index == 3u) {
        interpolationPyramidLevel3Target[position] = value;
    } else if (index == 4u) {
        interpolationPyramidLevel4Target[position] = value;
    } else if (index == 5u) {
        interpolationPyramidLevel5Target[position] = value;
    }
}

// 아래 셋은 SPD가 일곱째 단계부터 부른다. 한 dispatch는 여섯 단계까지만 만들므로 돌지 않는다.
FfxFloat32x4 RWLoadInpaintingPyramid(FfxInt32x2 position, FfxUInt32 index) {
    return float4(0.0, 0.0, 0.0, 0.0);
}

void StoreCounter(FfxInt32 index, FfxUInt32 value) {
}

void AtomicIncreaseCounter(FfxInt32 index, out FfxUInt32 previous) {
    previous = 0u;
}
#endif

#include "/ThirdParty/FidelityFXFrameGeneration/frameinterpolation/ffx_frameinterpolation_common.h"
