#pragma once

#include <RendererShaders/RadiaLightingShaderParameters.h>
#include <RendererShaders/RadiaLightingShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

#include "RadiaShaderTypeDescs.h"

// Radia surface cache 직접광의 엔진 셰이더 타입 desc다(Docs/Design/Renderer 37.5h절).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다.
namespace rocks::render::radia {

inline constexpr shader::ShaderParameterLayout LightingMoveLayouts[] = {
    shader::ShaderParameterLayoutOf<RadiaLightingMoveParameters>(),
    shader::ShaderParameterLayoutOf<RadiaLightingMoveConstants>()};
inline constexpr shader::ShaderParameterLayout LightingPlaceLayouts[] = {
    shader::ShaderParameterLayoutOf<RadiaLightingPlaceParameters>(),
    shader::ShaderParameterLayoutOf<RadiaLightingMoveConstants>()};
inline constexpr shader::ShaderParameterLayout LightingSelectLayouts[] = {
    shader::ShaderParameterLayoutOf<RadiaLightingSelectParameters>(),
    shader::ShaderParameterLayoutOf<RadiaLightingSelectConstants>()};
inline constexpr shader::ShaderParameterLayout LightingArgumentsLayouts[] = {
    shader::ShaderParameterLayoutOf<RadiaLightingArgumentsParameters>(),
    shader::ShaderParameterLayoutOf<RadiaLightingArgumentsConstants>()};
inline constexpr shader::ShaderParameterLayout LightingLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<RadiaLightingParameters>(),
    shader::ShaderParameterLayoutOf<RadiaLightingConstants>()};
inline constexpr shader::ShaderParameterLayout LightingCombineLayouts[] = {
    shader::ShaderParameterLayoutOf<RadiaLightingCombineParameters>(),
    shader::ShaderParameterLayoutOf<RadiaLightingCombineConstants>()};

inline constexpr shader::ShaderTypeDesc LightingMoveComputeDesc =
    MakeType(RadiaLightingMoveComputeType, "/Engine/Private/Radia/RadiaLightingMove.rsf",
             shader::ShaderStageCompute, LightingMoveLayouts);
inline constexpr shader::ShaderTypeDesc LightingPlaceComputeDesc =
    MakeType(RadiaLightingPlaceComputeType, "/Engine/Private/Radia/RadiaLightingPlace.rsf",
             shader::ShaderStageCompute, LightingPlaceLayouts);
inline constexpr shader::ShaderTypeDesc LightingHistogramComputeDesc =
    MakeType(RadiaLightingHistogramComputeType, "/Engine/Private/Radia/RadiaLightingHistogram.rsf",
             shader::ShaderStageCompute, LightingSelectLayouts);
inline constexpr shader::ShaderTypeDesc LightingBucketComputeDesc =
    MakeType(RadiaLightingBucketComputeType, "/Engine/Private/Radia/RadiaLightingBucket.rsf",
             shader::ShaderStageCompute, LightingSelectLayouts);
inline constexpr shader::ShaderTypeDesc LightingTilesComputeDesc =
    MakeType(RadiaLightingTilesComputeType, "/Engine/Private/Radia/RadiaLightingTiles.rsf",
             shader::ShaderStageCompute, LightingSelectLayouts);
inline constexpr shader::ShaderTypeDesc LightingArgumentsComputeDesc =
    MakeType(RadiaLightingArgumentsComputeType, "/Engine/Private/Radia/RadiaLightingArguments.rsf",
             shader::ShaderStageCompute, LightingArgumentsLayouts);
inline constexpr shader::ShaderTypeDesc TileLightsComputeDesc =
    MakeType(RadiaTileLightsComputeType, "/Engine/Private/Radia/RadiaTileLights.rsf",
             shader::ShaderStageCompute, LightingLayouts);
inline constexpr shader::ShaderTypeDesc LightShadowComputeDesc =
    MakeType(RadiaLightShadowComputeType, "/Engine/Private/Radia/RadiaLightShadow.rsf",
             shader::ShaderStageCompute, LightingLayouts);
inline constexpr shader::ShaderTypeDesc DirectLightingComputeDesc =
    MakeType(RadiaDirectLightingComputeType, "/Engine/Private/Radia/RadiaDirectLighting.rsf",
             shader::ShaderStageCompute, LightingLayouts);
inline constexpr shader::ShaderTypeDesc LightingCombineComputeDesc =
    MakeType(RadiaLightingCombineComputeType, "/Engine/Private/Radia/RadiaLightingCombine.rsf",
             shader::ShaderStageCompute, LightingCombineLayouts);

} // namespace rocks::render::radia
