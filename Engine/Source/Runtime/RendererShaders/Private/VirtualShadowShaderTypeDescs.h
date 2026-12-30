#pragma once

#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

#include "PolyteShaderTypeDescs.h"

// 가상 그림자 엔진 셰이더 타입 desc다(Docs/Design/VirtualShadows). RendererShaderTypes.cpp만
// include해 타입 목록에 넣는다.
namespace rocks::render::virtual_shadow {

inline constexpr shader::ShaderParameterLayout PageLayouts[] = {
    shader::ShaderParameterLayoutOf<VirtualShadowPageParameters>(),
    shader::ShaderParameterLayoutOf<VirtualShadowPageConstants>()};
inline constexpr shader::ShaderParameterLayout RequestLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VirtualShadowRequestParameters>()};

// 풀에 원자 연산으로 깊이를 쓰는 셰이더와 함께 있어야 뜻이 있다. 그래서 Polyte와 픽셀 storage가
// 있는 형식만이다(결정 VSD5).
inline bool ShouldCompile(shader::VertexInputTypeId, uint32,
                          const shader::ShaderFormatFacts& format) noexcept {
    return polyte::FormatHasPolyte(format) &&
           (format.features & shader::ShaderFeaturePixelStorage) != 0;
}

constexpr shader::ShaderTypeDesc
MakePageType(const shader::ShaderTypeName& type, const char* path,
             Span<const shader::ShaderParameterLayout> layouts = PageLayouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        type, path, type.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    desc.shouldCompile = &ShouldCompile;
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    return desc;
}

inline constexpr shader::ShaderTypeDesc MarkPagesDesc = MakePageType(
    VirtualShadowMarkPagesComputeType, "/Engine/Private/VirtualShadow/VirtualShadowMarkPages.rsf");
inline constexpr shader::ShaderTypeDesc UpdatePagesDesc =
    MakePageType(VirtualShadowUpdatePagesComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowUpdatePages.rsf");
inline constexpr shader::ShaderTypeDesc SortPagesDesc = MakePageType(
    VirtualShadowSortPagesComputeType, "/Engine/Private/VirtualShadow/VirtualShadowSortPages.rsf");
inline constexpr shader::ShaderTypeDesc CountRequestsDesc =
    MakePageType(VirtualShadowCountRequestsComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowCountRequests.rsf");
inline constexpr shader::ShaderTypeDesc AllocatePagesDesc =
    MakePageType(VirtualShadowAllocatePagesComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowAllocatePages.rsf");
inline constexpr shader::ShaderTypeDesc LinkPagesDesc = MakePageType(
    VirtualShadowLinkPagesComputeType, "/Engine/Private/VirtualShadow/VirtualShadowLinkPages.rsf");
inline constexpr shader::ShaderTypeDesc PreparePagesDesc =
    MakePageType(VirtualShadowPreparePagesComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowPreparePages.rsf");
inline constexpr shader::ShaderTypeDesc InitPagesDesc = MakePageType(
    VirtualShadowInitPagesComputeType, "/Engine/Private/VirtualShadow/VirtualShadowInitPages.rsf");
inline constexpr shader::ShaderTypeDesc StatsDesc = MakePageType(
    VirtualShadowStatsComputeType, "/Engine/Private/VirtualShadow/VirtualShadowStats.rsf");
inline constexpr shader::ShaderTypeDesc RequestDesc =
    MakePageType(VirtualShadowRequestComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowRequest.rsf", RequestLayouts);

} // namespace rocks::render::virtual_shadow
