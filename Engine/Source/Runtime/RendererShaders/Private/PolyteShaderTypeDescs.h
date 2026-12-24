#pragma once

#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// Polyte 엔진 셰이더 타입 desc다(Docs/Design/Polyte 5장). RendererShaderTypes.cpp만 include해 타입
// 목록에 넣는다.
namespace rocks::render::polyte {

inline constexpr shader::ShaderParameterLayout CullLayouts[] = {
    shader::ShaderParameterLayoutOf<PolyteCullParameters>(),
    shader::ShaderParameterLayoutOf<PolyteCullConstants>()};

// 64 bit 이미지 원자 연산이 있는 backend만이다(PolyteCapsOf).
inline bool ShouldCompile(shader::VertexInputTypeId, uint32,
                          const shader::ShaderFormatFacts& format) noexcept {
    return format.backend == shader::ShaderBackend::D3D12 ||
           format.backend == shader::ShaderBackend::Vulkan;
}

constexpr shader::ShaderTypeDesc MakeCullType(const shader::ShaderTypeName& type,
                                              const char* path) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        type, path, type.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = CullLayouts;
    desc.shouldCompile = &ShouldCompile;
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    return desc;
}

inline constexpr shader::ShaderTypeDesc InstanceCullComputeDesc =
    MakeCullType(PolyteInstanceCullComputeType, "/Engine/Private/Polyte/PolyteInstanceCull.rsf");
inline constexpr shader::ShaderTypeDesc NodeCullComputeDesc =
    MakeCullType(PolyteNodeCullComputeType, "/Engine/Private/Polyte/PolyteNodeCull.rsf");
inline constexpr shader::ShaderTypeDesc ClusterCullComputeDesc =
    MakeCullType(PolyteClusterCullComputeType, "/Engine/Private/Polyte/PolyteClusterCull.rsf");
inline constexpr shader::ShaderTypeDesc CullArgsComputeDesc =
    MakeCullType(PolyteCullArgsComputeType, "/Engine/Private/Polyte/PolyteCullArgs.rsf");
inline constexpr shader::ShaderTypeDesc CullCountersComputeDesc =
    MakeCullType(PolyteCullCountersComputeType, "/Engine/Private/Polyte/PolyteCullCounters.rsf");

} // namespace rocks::render::polyte
