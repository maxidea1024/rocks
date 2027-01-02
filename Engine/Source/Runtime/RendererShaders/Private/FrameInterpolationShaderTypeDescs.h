#pragma once

#include <RendererShaders/FrameInterpolationShaderParameters.h>
#include <RendererShaders/FrameInterpolationShaderParameters.shaderparams.h>
#include <RendererShaders/FrameInterpolationShaderTypes.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 프레임 생성 보간의 엔진 CS 타입 desc다(Docs/Design/Renderer 57.5절 FG2).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다.
namespace rocks::render::frame_interpolation {

// GLES는 optical flow(R8Uint·RG16Sint storage image)를 돌리지 못하고, D3D11은 표시 queue를 나눌 수
// 없어 프레임 생성을 받지 않는다(57.3절 D12).
inline bool ShouldCompile(shader::VertexInputTypeId, uint32,
                          const shader::ShaderFormatFacts& format) noexcept {
    return format.backend == shader::ShaderBackend::D3D12 ||
           format.backend == shader::ShaderBackend::Vulkan;
}

template <class Parameters>
inline constexpr shader::ShaderParameterLayout Layouts[] = {
    shader::ShaderParameterLayoutOf<FrameInterpolationConstants>(),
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

inline constexpr shader::ShaderTypeDesc PrepareComputeDesc =
    MakeCompute<FrameInterpolationPrepareParameters>(
        FrameInterpolationPrepareComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/FrameInterpolationPrepare.rsf");
inline constexpr shader::ShaderTypeDesc SetupComputeDesc =
    MakeCompute<FrameInterpolationSetupParameters>(
        FrameInterpolationSetupComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/FrameInterpolationSetup.rsf");
inline constexpr shader::ShaderTypeDesc MiddleDepthComputeDesc =
    MakeCompute<FrameInterpolationMiddleDepthParameters>(
        FrameInterpolationMiddleDepthComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/FrameInterpolationMiddleDepth.rsf");
inline constexpr shader::ShaderTypeDesc MotionFieldComputeDesc =
    MakeCompute<FrameInterpolationMotionFieldParameters>(
        FrameInterpolationMotionFieldComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/FrameInterpolationMotionField.rsf");
inline constexpr shader::ShaderTypeDesc MotionPyramidComputeDesc =
    MakeCompute<FrameInterpolationMotionPyramidParameters>(
        FrameInterpolationMotionPyramidComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/FrameInterpolationMotionPyramid.rsf");
inline constexpr shader::ShaderTypeDesc FlowFieldComputeDesc =
    MakeCompute<FrameInterpolationFlowFieldParameters>(
        FrameInterpolationFlowFieldComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/FrameInterpolationFlowField.rsf");
inline constexpr shader::ShaderTypeDesc DisocclusionComputeDesc =
    MakeCompute<FrameInterpolationDisocclusionParameters>(
        FrameInterpolationDisocclusionComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/FrameInterpolationDisocclusion.rsf");
inline constexpr shader::ShaderTypeDesc BlendComputeDesc =
    MakeCompute<FrameInterpolationBlendParameters>(
        FrameInterpolationBlendComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/FrameInterpolationBlend.rsf");
inline constexpr shader::ShaderTypeDesc FillPyramidComputeDesc =
    MakeCompute<FrameInterpolationFillPyramidParameters>(
        FrameInterpolationFillPyramidComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/FrameInterpolationFillPyramid.rsf");
inline constexpr shader::ShaderTypeDesc FillComputeDesc =
    MakeCompute<FrameInterpolationFillParameters>(
        FrameInterpolationFillComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/FrameInterpolationFill.rsf");
inline constexpr shader::ShaderTypeDesc VisualizeComputeDesc =
    shader::CreatedOnUse(MakeCompute<FrameInterpolationVisualizeParameters>(
        FrameInterpolationVisualizeComputeType,
        "/Engine/Private/PostProcess/FrameGeneration/FrameInterpolationVisualize.rsf"));

} // namespace rocks::render::frame_interpolation
