#pragma once

#include <RendererShaders/MotionBlurShaderParameters.h>
#include <RendererShaders/MotionBlurShaderParameters.shaderparams.h>
#include <RendererShaders/MotionBlurShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>

// motion blur 엔진 셰이더 타입 desc다(Docs/Design/Renderer 51.6.5절 PP3b).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더
// 시스템 SSD2).
namespace rocks::render::motion_blur {

inline constexpr char FlattenSource[] =
    "/Engine/Private/PostProcess/MotionBlur/MotionBlurFlatten.rsf";
inline constexpr char TileReduceSource[] =
    "/Engine/Private/PostProcess/MotionBlur/MotionBlurTileReduce.rsf";
inline constexpr char TileGatherSource[] =
    "/Engine/Private/PostProcess/MotionBlur/MotionBlurTileGather.rsf";
inline constexpr char TileScatterSource[] =
    "/Engine/Private/PostProcess/MotionBlur/MotionBlurTileScatter.rsf";
inline constexpr char FilterSource[] =
    "/Engine/Private/PostProcess/MotionBlur/MotionBlurFilter.rsf";

inline constexpr shader::ShaderParameterLayout FlattenLayouts[] = {
    shader::ShaderParameterLayoutOf<MotionBlurFlattenParameters>(),
    shader::ShaderParameterLayoutOf<MotionBlurFlattenConstants>()};
inline constexpr shader::ShaderParameterLayout TileReduceLayouts[] = {
    shader::ShaderParameterLayoutOf<MotionBlurTileReduceParameters>(),
    shader::ShaderParameterLayoutOf<MotionBlurTileReduceConstants>()};
inline constexpr shader::ShaderParameterLayout TileGatherLayouts[] = {
    shader::ShaderParameterLayoutOf<MotionBlurTileGatherParameters>(),
    shader::ShaderParameterLayoutOf<MotionBlurTileGatherConstants>()};
inline constexpr shader::ShaderParameterLayout TileScatterLayouts[] = {
    shader::ShaderParameterLayoutOf<MotionBlurTileScatterParameters>(),
    shader::ShaderParameterLayoutOf<MotionBlurTileScatterConstants>()};
inline constexpr shader::ShaderParameterLayout FilterLayouts[] = {
    shader::ShaderParameterLayoutOf<MotionBlurFilterParameters>(),
    shader::ShaderParameterLayoutOf<MotionBlurFilterConstants>()};

inline constexpr shader::ShaderPermutationDimension DirectionsDimensions[] = {
    shader::ShaderPermutationDimension::IntRange(MotionBlurDirectionsDimension, 1,
                                                 MotionBlurDirectionsCount)};

constexpr shader::ShaderTypeDesc
MakeType(shader::ShaderTypeName name, StringView source, uint32 stage,
         Span<const shader::ShaderParameterLayout> layouts,
         Span<const shader::ShaderPermutationDimension> dimensions) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, source, name.name, stage, shader::ShaderTypeOwner::Engine);
    // 앞뒤 pass가 CS이므로 CS가 없는 형식에는 타일 그리기 셰이더도 없다.
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = layouts;
    desc.permutation.dimensions = dimensions;
    return desc;
}

inline constexpr shader::ShaderTypeDesc FlattenComputeDesc =
    MakeType(MotionBlurFlattenComputeType, FlattenSource, shader::ShaderStageCompute,
             FlattenLayouts, Span<const shader::ShaderPermutationDimension>());
inline constexpr shader::ShaderTypeDesc TileReduceComputeDesc =
    MakeType(MotionBlurTileReduceComputeType, TileReduceSource, shader::ShaderStageCompute,
             TileReduceLayouts, DirectionsDimensions);
inline constexpr shader::ShaderTypeDesc TileGatherComputeDesc =
    MakeType(MotionBlurTileGatherComputeType, TileGatherSource, shader::ShaderStageCompute,
             TileGatherLayouts, DirectionsDimensions);
inline constexpr shader::ShaderTypeDesc TileScatterVertexDesc =
    MakeType(MotionBlurTileScatterVertexType, TileScatterSource, shader::ShaderStageVertex,
             TileScatterLayouts, Span<const shader::ShaderPermutationDimension>());
inline constexpr shader::ShaderTypeDesc TileScatterPixelDesc =
    MakeType(MotionBlurTileScatterPixelType, TileScatterSource, shader::ShaderStagePixel,
             TileScatterLayouts, Span<const shader::ShaderPermutationDimension>());
inline constexpr shader::ShaderTypeDesc FilterComputeDesc =
    MakeType(MotionBlurFilterComputeType, FilterSource, shader::ShaderStageCompute, FilterLayouts,
             DirectionsDimensions);

} // namespace rocks::render::motion_blur
