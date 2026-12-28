#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 프레임 생성 보간 pass의 상수와 자원이다(Docs/Design/Renderer 57.5절 FG2). 셰이더 원문은
// /Engine/Private/PostProcess/FrameGeneration/이고, FidelityFX v1.1.4 논리 헤더가 부르는
// 콜백(FrameInterpolationCallbacks.rsh)이 아래 이름을 읽는다. 읽는 자원은 interpolation<이름>, 쓰는
// 자원은 그 뒤에 Target을 붙인다.
//
// 사용 예(host가 pass마다 채운다):
//   auto* parameters = graph.AllocateParameters<render::FrameInterpolationSetupParameters>();
//   UpscalerRead(parameters->interpolationSceneChange, flow.sceneChange);
//   parameters->interpolationFrameCountTarget.view = frameCountWrite;
namespace rocks::render {

// 모든 pass의 상수다(96 byte — 셰이더는 FrameInterpolation.<멤버>, FFX1 cbFI와
// cbInpaintingPyramid).
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolation", RootConstants)
struct alignas(16) FrameInterpolationConstants {
    // (렌더 폭, 렌더 높이, 창 폭, 창 높이)다.
    shader::ShaderInt4 sizes;
    // 창 안의 장면 사각형 (x, y, 폭, 높이)다. 이 밖은 보간하지 않는다.
    shader::ShaderInt4 sceneRect;
    // (장면 텍스처 안 view의 x, y, 이번 pyramid dispatch의 단계 수, 묶음 수)다.
    shader::ShaderInt4 source;
    // (전달 함수, 렌즈 왜곡 여부, 둘째 pyramid dispatch 여부, 진단 그림)이다.
    shader::ShaderUint4 options;
    // 장치 깊이 → view 깊이(m)와 NDC → view 계수다(FFX1 fDeviceToViewDepth).
    shader::ShaderFloat4 deviceToViewDepth;
    // (가로 반화각의 tan, 최소 휘도, 최대 휘도, 0)이다. 휘도는 scRGB 전달 함수만 쓴다.
    shader::ShaderFloat4 lens;
};

// 보간 준비 자원이다. 앞 깊이는 InterlockedMax로 쓰므로 앞에서 0으로 지운다.
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolationPrepareResources")
struct alignas(16) FrameInterpolationPrepareParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> interpolationSceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> interpolationMotion;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        interpolationDilatedMotionTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        interpolationDilatedDepthTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        interpolationPreviousDepthTarget;
};

// 초기화 자원이다: 장면 바뀜을 읽고 이력을 비운 뒤의 프레임 수를 고친다.
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolationSetupResources")
struct alignas(16) FrameInterpolationSetupParameters {
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationSceneChange;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        interpolationFrameCountTarget;
};

// 가운데 시각의 깊이 자원이다(앞에서 0으로 지운다).
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolationMiddleDepthResources")
struct alignas(16) FrameInterpolationMiddleDepthParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> interpolationDilatedDepth;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> interpolationDilatedMotion;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationLensLut;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        interpolationMiddleDepthTarget;
};

// 게임 움직임 field 자원이다(앞에서 0으로 지운다). 두 축이 텍스처 하나씩이다.
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolationMotionFieldResources")
struct alignas(16) FrameInterpolationMotionFieldParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationPreviousColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationCurrentColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> interpolationDilatedDepth;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> interpolationDilatedMotion;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationLensLut;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        interpolationMotionFieldXTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        interpolationMotionFieldYTarget;
};

// 게임 움직임 field의 pyramid 자원이다. interpolationPyramidSource는 둘째 dispatch의 원본(첫째가 쓴
// 마지막 단계)이고, 첫째에서는 1×1 값 0이다.
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolationMotionPyramidResources")
struct alignas(16) FrameInterpolationMotionPyramidParameters {
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationMotionFieldX;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationMotionFieldY;
    GraphTextureSrvParameter<shader::ShaderTexture2D<>> interpolationPyramidSource;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel0Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel1Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel2Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel3Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel4Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel5Target;
};

// optical flow field 자원이다(앞에서 0으로 지운다).
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolationFlowFieldResources")
struct alignas(16) FrameInterpolationFlowFieldParameters {
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderInt2>> interpolationFlow;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationPreviousColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationCurrentColor;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        interpolationFlowFieldXTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        interpolationFlowFieldYTarget;
};

// 가림 마스크 자원이다.
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolationDisocclusionResources")
struct alignas(16) FrameInterpolationDisocclusionParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> interpolationDilatedDepth;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationPreviousDepth;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationMiddleDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationLensLut;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationMotionFieldX;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationMotionFieldY;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationPyramid;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        interpolationDisocclusionTarget;
};

// 보간 자원이다.
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolationBlendResources")
struct alignas(16) FrameInterpolationBlendParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationPreviousColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationCurrentColor;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationMotionFieldX;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationMotionFieldY;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationPyramid;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationFlowFieldX;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationFlowFieldY;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> interpolationDisocclusion;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationFrameCount;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationBlendedTarget;
};

// 채움 색의 pyramid 자원이다. 원본의 규칙은 움직임 pyramid와 같다.
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolationFillPyramidResources")
struct alignas(16) FrameInterpolationFillPyramidParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationBlended;
    GraphTextureSrvParameter<shader::ShaderTexture2D<>> interpolationPyramidSource;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel0Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel1Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel2Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel3Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel4Target;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationPyramidLevel5Target;
};

// 채움 자원이다. 출력은 생성 프레임의 장면 층이다.
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolationFillResources")
struct alignas(16) FrameInterpolationFillParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationBlended;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationCurrentColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationPreviousColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationPyramid;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationOutputTarget;
};

// 진단 그림 자원이다.
ROCKS_SHADER_PARAMETERS(Name = "FrameInterpolationVisualizeResources")
struct alignas(16) FrameInterpolationVisualizeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationCurrentColor;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationMotionFieldX;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> interpolationMotionFieldY;
    GraphTextureParameter<shader::ShaderTexture2D<>> interpolationPyramid;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> interpolationDisocclusion;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        interpolationOutputTarget;
};

} // namespace rocks::render
