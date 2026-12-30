#pragma once

#include <RendererShaders/OpticalFlowShaderParameters.h>
#include <RendererShaders/OpticalFlowShaderParameters.shaderparams.h>
#include <RendererShaders/OpticalFlowShaderTypes.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 프레임 생성 optical flow의 엔진 CS 타입 desc다(Docs/Design/Renderer 57.5절 FG1b).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다.
namespace rocks::render::optical_flow {

// GLES는 R8Uint·RG16Sint storage image가 없고, D3D11은 표시 queue를 나눌 수 없어 프레임 생성을 받지
// 않는다(57.3절 D12).
inline bool ShouldCompile(shader::VertexInputTypeId, uint32,
                          const shader::ShaderFormatFacts& format) noexcept {
    return format.backend == shader::ShaderBackend::D3D12 ||
           format.backend == shader::ShaderBackend::Vulkan;
}

template <class Parameters>
inline constexpr shader::ShaderParameterLayout Layouts[] = {
    shader::ShaderParameterLayoutOf<OpticalFlowConstants>(),
    shader::ShaderParameterLayoutOf<Parameters>()};

template <class Parameters>
constexpr shader::ShaderTypeDesc MakeCompute(shader::ShaderTypeName name,
                                             StringView source) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.shouldCompile = &ShouldCompile;
    desc.parameterLayouts = Layouts<Parameters>;
    return desc;
}

inline constexpr shader::ShaderTypeDesc PrepareLumaComputeDesc =
    MakeCompute<OpticalFlowPrepareLumaParameters>(
        OpticalFlowPrepareLumaComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/OpticalFlowPrepareLuma.rsf");
inline constexpr shader::ShaderTypeDesc LumaPyramidComputeDesc =
    MakeCompute<OpticalFlowLumaPyramidParameters>(
        OpticalFlowLumaPyramidComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/OpticalFlowLumaPyramid.rsf");
inline constexpr shader::ShaderTypeDesc SceneHistogramComputeDesc =
    MakeCompute<OpticalFlowSceneHistogramParameters>(
        OpticalFlowSceneHistogramComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/OpticalFlowSceneHistogram.rsf");
inline constexpr shader::ShaderTypeDesc SceneChangeComputeDesc =
    MakeCompute<OpticalFlowSceneChangeParameters>(
        OpticalFlowSceneChangeComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/OpticalFlowSceneChange.rsf");
inline constexpr shader::ShaderTypeDesc SearchComputeDesc =
    MakeCompute<OpticalFlowSearchParameters>(
        OpticalFlowSearchComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/OpticalFlowSearch.rsf");
inline constexpr shader::ShaderTypeDesc FilterComputeDesc =
    MakeCompute<OpticalFlowFilterParameters>(
        OpticalFlowFilterComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/OpticalFlowFilter.rsf");
inline constexpr shader::ShaderTypeDesc UpscaleComputeDesc =
    MakeCompute<OpticalFlowUpscaleParameters>(
        OpticalFlowUpscaleComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/OpticalFlowUpscale.rsf");

} // namespace rocks::render::optical_flow
