#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 프레임 생성 optical flow pass의 상수와 자원이다(Docs/Design/Renderer 57.5절 FG1b). 셰이더 원문은
// /Engine/Private/PostProcess/FrameGeneration/이고, FidelityFX v1.1.4 논리 헤더가 부르는
// 콜백(OpticalFlowCallbacks.rsh)이 아래 이름을 읽는다. 읽는 자원은 opticalFlow<이름>, 쓰는 자원은
// 그 뒤에 Target을 붙인다.
//
// 사용 예(host가 pass마다 채운다):
//   auto* parameters = graph.AllocateParameters<render::OpticalFlowFilterParameters>();
//   parameters->opticalFlowUnfiltered.texture = searched;
//   parameters->opticalFlowTarget.view = filteredWrite;
namespace rocks::render {

// 모든 pass의 상수다(48 byte — 셰이더는 OpticalFlow.<멤버>, FFX1 cbOF와 cbOF_SPD).
ROCKS_SHADER_PARAMETERS(Name = "OpticalFlow", RootConstants)
struct alignas(16) OpticalFlowConstants {
    // (창 폭, 창 높이, pyramid 단계 번호, 단계 수)다.
    shader::ShaderInt4 size;
    // (이력을 비운 뒤의 프레임 번호, 전달 함수, SPD 묶음 수, 0)이다.
    shader::ShaderUint4 frame;
    // (최소 휘도, 최대 휘도, 0, 0)이다. scRGB 전달 함수만 쓴다.
    shader::ShaderFloat4 luminance;
};

// luma 준비 자원이다. 색은 선형 sRGB 원색(1.0 = paper white)이다.
ROCKS_SHADER_PARAMETERS(Name = "OpticalFlowPrepareLumaResources")
struct alignas(16) OpticalFlowPrepareLumaParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> opticalFlowColor;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR8ui>>
        opticalFlowLumaTarget;
};

// luma pyramid 자원이다(0단을 읽고 1–6단에 쓴다).
ROCKS_SHADER_PARAMETERS(Name = "OpticalFlowLumaPyramidResources")
struct alignas(16) OpticalFlowLumaPyramidParameters {
    GraphTextureSrvParameter<shader::ShaderTexture2D<uint32>> opticalFlowLuma;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR8ui>>
        opticalFlowLumaMip1Target;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR8ui>>
        opticalFlowLumaMip2Target;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR8ui>>
        opticalFlowLumaMip3Target;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR8ui>>
        opticalFlowLumaMip4Target;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR8ui>>
        opticalFlowLumaMip5Target;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR8ui>>
        opticalFlowLumaMip6Target;
};

// 히스토그램 셈 자원이다(0단 luma, 칸마다 원자 더하기 — 앞에서 0으로 지운다).
ROCKS_SHADER_PARAMETERS(Name = "OpticalFlowSceneHistogramResources")
struct alignas(16) OpticalFlowSceneHistogramParameters {
    GraphTextureSrvParameter<shader::ShaderTexture2D<uint32>> opticalFlowLuma;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        opticalFlowHistogramTarget;
};

// 장면 바뀜 판정 자원이다. 앞 프레임의 거른 히스토그램을 읽고 다음 프레임이 읽을 것에 쓴다(두 벌 —
// 57.5절 개정 822). 합과 결과는 마지막 묶음이 다른 묶음의 값을 읽으므로 globallycoherent다.
ROCKS_SHADER_PARAMETERS(Name = "OpticalFlowSceneChangeResources")
struct alignas(16) OpticalFlowSceneChangeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> opticalFlowHistogram;
    GraphTextureParameter<shader::ShaderTexture2D<float>> opticalFlowPreviousHistogram;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        opticalFlowNextHistogramTarget;
    GraphTextureUavParameter<
        shader::ShaderGloballyCoherentRWTexture2D<uint32, shader::ShaderImageR32ui>>
        opticalFlowDivergenceTarget;
    GraphTextureUavParameter<
        shader::ShaderGloballyCoherentRWTexture2D<uint32, shader::ShaderImageR32ui>>
        opticalFlowSceneChangeTarget;
};

// 검색 자원이다: 이번·앞 luma의 이 단계, 윗 단계에서 늘린 예측, 장면 바뀜을 읽고 움직임(이번 → 앞,
// 이 단계의 픽셀)을 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "OpticalFlowSearchResources")
struct alignas(16) OpticalFlowSearchParameters {
    GraphTextureSrvParameter<shader::ShaderTexture2D<uint32>> opticalFlowLuma;
    GraphTextureSrvParameter<shader::ShaderTexture2D<uint32>> opticalFlowPreviousLuma;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderInt2>> opticalFlowPrediction;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> opticalFlowSceneChange;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderInt2, shader::ShaderImageRg16i>>
        opticalFlowTarget;
};

// 거르기 자원이다.
ROCKS_SHADER_PARAMETERS(Name = "OpticalFlowFilterResources")
struct alignas(16) OpticalFlowFilterParameters {
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderInt2>> opticalFlowUnfiltered;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderInt2, shader::ShaderImageRg16i>>
        opticalFlowTarget;
};

// 늘리기 자원이다: 거른 움직임에서 다음(더 고운) 단계의 예측을 쓴다. luma는 이 단계다.
ROCKS_SHADER_PARAMETERS(Name = "OpticalFlowUpscaleResources")
struct alignas(16) OpticalFlowUpscaleParameters {
    GraphTextureSrvParameter<shader::ShaderTexture2D<uint32>> opticalFlowLuma;
    GraphTextureSrvParameter<shader::ShaderTexture2D<uint32>> opticalFlowPreviousLuma;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderInt2>> opticalFlowFiltered;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> opticalFlowSceneChange;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderInt2, shader::ShaderImageRg16i>>
        opticalFlowNextLevelTarget;
};

} // namespace rocks::render
