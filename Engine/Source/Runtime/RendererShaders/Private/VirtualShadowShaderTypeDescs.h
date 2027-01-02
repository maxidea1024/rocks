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
    shader::ShaderParameterLayoutOf<VirtualShadowRequestParameters>(),
    shader::ShaderParameterLayoutOf<VirtualShadowRequestConstants>()};

inline constexpr shader::ShaderParameterLayout DirectionalMaskLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VirtualShadowDirectionalMaskParameters>(),
    shader::ShaderParameterLayoutOf<VirtualShadowMaskConstants>()};

inline constexpr shader::ShaderParameterLayout LocalMaskLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VirtualShadowLocalMaskParameters>(),
    shader::ShaderParameterLayoutOf<VirtualShadowMaskConstants>()};

inline constexpr shader::ShaderParameterLayout VisualizeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VirtualShadowVisualizeParameters>(),
    shader::ShaderParameterLayoutOf<VirtualShadowVisualizeConstants>()};

inline constexpr shader::ShaderParameterLayout RedrawLayouts[] = {
    shader::ShaderParameterLayoutOf<VirtualShadowRedrawParameters>(),
    shader::ShaderParameterLayoutOf<VirtualShadowRedrawConstants>()};

inline constexpr shader::ShaderParameterLayout HzbLayouts[] = {
    shader::ShaderParameterLayoutOf<VirtualShadowHzbParameters>(),
    shader::ShaderParameterLayoutOf<VirtualShadowHzbConstants>()};

inline constexpr shader::ShaderParameterLayout MeshLayouts[] = {
    shader::ShaderParameterLayoutOf<VirtualShadowMeshParameters>(),
    shader::ShaderParameterLayoutOf<VirtualShadowMeshConstants>()};

constexpr shader::ShaderTypeDesc
MakePageType(const shader::ShaderTypeName& type, const char* path,
             Span<const shader::ShaderParameterLayout> layouts = PageLayouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        type, path, type.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    // 풀에 깊이를 쓰는 셰이더와 함께 있어야 뜻이 있다.
    desc.shouldCompile = &polyte::ShouldCompileVirtualShadow;
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    return desc;
}

inline constexpr shader::ShaderTypeDesc MarkPagesDesc = MakePageType(
    VirtualShadowMarkPagesComputeType, "/Engine/Private/VirtualShadow/VirtualShadowMarkPages.rsf");
inline constexpr shader::ShaderTypeDesc InvalidateDesc =
    MakePageType(VirtualShadowInvalidateComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowInvalidate.rsf");
inline constexpr shader::ShaderTypeDesc NoteOverflowDesc =
    MakePageType(VirtualShadowNoteOverflowComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowRedraw.rsf", RedrawLayouts);
inline constexpr shader::ShaderTypeDesc PlanRedrawDesc =
    MakePageType(VirtualShadowPlanRedrawComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowRedraw.rsf", RedrawLayouts);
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
inline constexpr shader::ShaderTypeDesc MergePagesDesc =
    MakePageType(VirtualShadowMergePagesComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowMergePages.rsf");
inline constexpr shader::ShaderTypeDesc StatsDesc = MakePageType(
    VirtualShadowStatsComputeType, "/Engine/Private/VirtualShadow/VirtualShadowStats.rsf");
inline constexpr shader::ShaderTypeDesc SelectHzbDesc =
    MakePageType(VirtualShadowSelectHzbComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowSelectHzb.rsf", HzbLayouts);
inline constexpr shader::ShaderTypeDesc BuildHzbDesc =
    MakePageType(VirtualShadowBuildHzbComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowBuildHzb.rsf", HzbLayouts);
inline constexpr shader::ShaderTypeDesc RequestDesc =
    MakePageType(VirtualShadowRequestComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowRequest.rsf", RequestLayouts);
inline constexpr shader::ShaderTypeDesc DirectionalMaskDesc = MakePageType(
    VirtualShadowDirectionalMaskComputeType,
    "/Engine/Private/VirtualShadow/VirtualShadowDirectionalMask.rsf", DirectionalMaskLayouts);
inline constexpr shader::ShaderTypeDesc LocalMaskDesc =
    MakePageType(VirtualShadowLocalMaskComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowLocalMask.rsf", LocalMaskLayouts);
inline constexpr shader::ShaderTypeDesc VisualizeDesc = shader::CreatedOnUse(
    MakePageType(VirtualShadowVisualizeComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowVisualize.rsf", VisualizeLayouts));
inline constexpr shader::ShaderTypeDesc MeshCullDesc =
    MakePageType(VirtualShadowMeshCullComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowMeshCull.rsf", MeshLayouts);
inline constexpr shader::ShaderTypeDesc MeshArgsDesc =
    MakePageType(VirtualShadowMeshArgsComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowMeshArgs.rsf", MeshLayouts);
inline constexpr shader::ShaderTypeDesc MeshSortDesc =
    MakePageType(VirtualShadowMeshSortComputeType,
                 "/Engine/Private/VirtualShadow/VirtualShadowMeshSort.rsf", MeshLayouts);

} // namespace rocks::render::virtual_shadow
