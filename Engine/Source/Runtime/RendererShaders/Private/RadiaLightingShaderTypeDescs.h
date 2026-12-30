#pragma once

#include <RendererShaders/RadiaLightingShaderParameters.h>
#include <RendererShaders/RadiaLightingShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>

#include "RadiaShaderTypeDescs.h"

// Radia surface cache 조명의 엔진 셰이더 타입 desc다(Docs/Design/Renderer 37.5h·37.5i·37.5k절).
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
inline constexpr shader::ShaderParameterLayout RayHitLightingLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<RadiaRayHitLightingParameters>(),
    shader::ShaderParameterLayoutOf<RadiaRayHitLightingConstants>()};
inline constexpr shader::ShaderPermutationDimension RayHitLightingDimensions[] = {
    shader::ShaderPermutationDimension::Bool(RadiaRayPathsDimension)};
// 튕긴 광선은 빛 대신 하늘을 읽는다.
inline constexpr shader::ShaderParameterLayout RayBounceTraceLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<RadiaRayHitLightingParameters>(),
    shader::ShaderParameterLayoutOf<RadiaRayHitLightingConstants>()};
inline constexpr shader::ShaderParameterLayout LightingCombineLayouts[] = {
    shader::ShaderParameterLayoutOf<RadiaLightingCombineParameters>(),
    shader::ShaderParameterLayoutOf<RadiaLightingCombineConstants>()};

inline constexpr shader::ShaderParameterLayout ShadowGridLayouts[] = {
    shader::ShaderParameterLayoutOf<RadiaShadowGridParameters>(),
    shader::ShaderParameterLayoutOf<RadiaShadowGridConstants>()};
inline constexpr shader::ShaderPermutationDimension LightShadowDimensions[] = {
    shader::ShaderPermutationDimension::Bool(RadiaMeshShadowsDimension)};
inline constexpr shader::ShaderPermutationDimension LightingCombineDimensions[] = {
    shader::ShaderPermutationDimension::Bool(RadiaStoreIndirectDimension)};
inline constexpr shader::ShaderParameterLayout RadiosityLayouts[] = {
    shader::ShaderParameterLayoutOf<RadiaRadiosityParameters>(),
    shader::ShaderParameterLayoutOf<RadiaRadiosityConstants>()};
// 광선만 카메라와 하늘을 읽는다.
inline constexpr shader::ShaderParameterLayout RadiosityTraceLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<RadiaRadiosityParameters>(),
    shader::ShaderParameterLayoutOf<RadiaRadiosityConstants>()};

constexpr shader::ShaderTypeDesc MakeLightShadowType() noexcept {
    shader::ShaderTypeDesc desc =
        MakeType(RadiaLightShadowComputeType, "/Engine/Private/Radia/RadiaLightShadow.rsf",
                 shader::ShaderStageCompute, LightingLayouts);
    desc.permutation.dimensions = LightShadowDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc MakeLightingCombineType() noexcept {
    shader::ShaderTypeDesc desc =
        MakeType(RadiaLightingCombineComputeType, "/Engine/Private/Radia/RadiaLightingCombine.rsf",
                 shader::ShaderStageCompute, LightingCombineLayouts);
    desc.permutation.dimensions = LightingCombineDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc MakeRayHitLightingType() noexcept {
    shader::ShaderTypeDesc desc =
        MakeRayType(RadiaRayHitLightingComputeType, "/Engine/Private/Radia/RadiaRayHitLighting.rsf",
                    RayHitLightingLayouts);
    desc.permutation.dimensions = RayHitLightingDimensions;
    return desc;
}

inline constexpr shader::ShaderTypeDesc RayHitLightingComputeDesc = MakeRayHitLightingType();
inline constexpr shader::ShaderTypeDesc RayBounceTraceComputeDesc =
    MakeRayType(RadiaRayBounceTraceComputeType, "/Engine/Private/Radia/RadiaRayBounceTrace.rsf",
                RayBounceTraceLayouts);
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
inline constexpr shader::ShaderTypeDesc LightShadowComputeDesc = MakeLightShadowType();
inline constexpr shader::ShaderTypeDesc LightRayShadowComputeDesc =
    MakeRayType(RadiaLightRayShadowComputeType, "/Engine/Private/Radia/RadiaLightRayShadow.rsf",
                LightingLayouts);
inline constexpr shader::ShaderTypeDesc DirectLightingComputeDesc =
    MakeType(RadiaDirectLightingComputeType, "/Engine/Private/Radia/RadiaDirectLighting.rsf",
             shader::ShaderStageCompute, LightingLayouts);
inline constexpr shader::ShaderTypeDesc LightingCombineComputeDesc = MakeLightingCombineType();
inline constexpr shader::ShaderTypeDesc RadiosityTilesComputeDesc =
    MakeType(RadiaRadiosityTilesComputeType, "/Engine/Private/Radia/RadiaRadiosityTiles.rsf",
             shader::ShaderStageCompute, RadiosityLayouts);
inline constexpr shader::ShaderTypeDesc RadiosityTraceComputeDesc =
    MakeType(RadiaRadiosityTraceComputeType, "/Engine/Private/Radia/RadiaRadiosityTrace.rsf",
             shader::ShaderStageCompute, RadiosityTraceLayouts);
inline constexpr shader::ShaderTypeDesc RadiosityRayTraceComputeDesc =
    MakeRayType(RadiaRadiosityRayTraceComputeType,
                "/Engine/Private/Radia/RadiaRadiosityRayTrace.rsf", RadiosityTraceLayouts);
inline constexpr shader::ShaderTypeDesc RadiosityFilterComputeDesc =
    MakeType(RadiaRadiosityFilterComputeType, "/Engine/Private/Radia/RadiaRadiosityFilter.rsf",
             shader::ShaderStageCompute, RadiosityLayouts);
inline constexpr shader::ShaderTypeDesc RadiosityProbesComputeDesc =
    MakeType(RadiaRadiosityProbesComputeType, "/Engine/Private/Radia/RadiaRadiosityProbes.rsf",
             shader::ShaderStageCompute, RadiosityLayouts);
inline constexpr shader::ShaderTypeDesc RadiosityIntegrateComputeDesc = MakeType(
    RadiaRadiosityIntegrateComputeType, "/Engine/Private/Radia/RadiaRadiosityIntegrate.rsf",
    shader::ShaderStageCompute, RadiosityLayouts);
inline constexpr shader::ShaderTypeDesc ShadowObjectsComputeDesc =
    MakeType(RadiaShadowObjectsComputeType, "/Engine/Private/Radia/RadiaShadowObjects.rsf",
             shader::ShaderStageCompute, ShadowGridLayouts);
inline constexpr shader::ShaderTypeDesc ShadowTilesComputeDesc =
    MakeType(RadiaShadowTilesComputeType, "/Engine/Private/Radia/RadiaShadowTiles.rsf",
             shader::ShaderStageCompute, ShadowGridLayouts);
inline constexpr shader::ShaderTypeDesc ShadowOffsetsComputeDesc =
    MakeType(RadiaShadowOffsetsComputeType, "/Engine/Private/Radia/RadiaShadowOffsets.rsf",
             shader::ShaderStageCompute, ShadowGridLayouts);

} // namespace rocks::render::radia
