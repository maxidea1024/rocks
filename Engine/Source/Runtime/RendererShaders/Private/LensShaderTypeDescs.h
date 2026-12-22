#pragma once

#include <RendererShaders/LensShaderParameters.h>
#include <RendererShaders/LensShaderParameters.shaderparams.h>
#include <RendererShaders/LensShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 렌즈·필름 엔진 셰이더 타입 desc다(Docs/Design/Renderer 51.7절 PP4). RendererShaderTypes.cpp만
// include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더 시스템 SSD2).
namespace rocks::render::lens {

inline constexpr char FilmGrainReduceSource[] =
    "/Engine/Private/PostProcess/Lens/FilmGrainReduce.rsf";

inline constexpr shader::ShaderParameterLayout FilmGrainReduceLayouts[] = {
    shader::ShaderParameterLayoutOf<FilmGrainReduceParameters>(),
    shader::ShaderParameterLayoutOf<FilmGrainReduceConstants>()};

constexpr shader::ShaderTypeDesc
MakeType(shader::ShaderTypeName name, StringView source, uint32 stage,
         Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, source, name.name, stage, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = layouts;
    return desc;
}

inline constexpr shader::ShaderTypeDesc FilmGrainReduceComputeDesc =
    MakeType(FilmGrainReduceComputeType, FilmGrainReduceSource, shader::ShaderStageCompute,
             FilmGrainReduceLayouts);

} // namespace rocks::render::lens
