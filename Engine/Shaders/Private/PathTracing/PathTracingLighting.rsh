// 경로 추적의 CS가 Raster의 직접광과 셰이딩의 식을 쓰도록 자원의 이름과 기능을 정해 include한다(Docs/Design/RayScene 10.5·12.1절).
// 자원은 PathTracingParameters의 forwardLight다. 그 생성 HLSL과 ViewConstants, CloudShadowSamplingConstants를 먼저
// include해야 한다.
//
// 사용 예:
//   #include "/Engine/Private/PathTracing/PathTracingLighting.rsh"
//   const ForwardLight light = LoadForwardLight(index);
#pragma once

#include "/Engine/Private/Fog/VolumetricCloudShadowSample.rsh"

#define DIRECT_LIGHTING_LIGHT_DATA forwardLight_lightData
#define DIRECT_LIGHTING_LIGHT_GRID forwardLight_lightGrid
#define DIRECT_LIGHTING_SHADOW_ATLAS forwardLight_shadowAtlas
#define DIRECT_LIGHTING_SHADOW_SAMPLER forwardLight_shadowAtlasSampler
#define SUBSURFACE_PROFILE_ATLAS forwardLight_subsurfaceProfileAtlas
#define SPECULAR_PROFILE_ATLAS forwardLight_specularProfileAtlas
#define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS forwardLight_lightProfileAtlas
#define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS_SAMPLER forwardLight_lightProfileAtlasSampler
#define DIRECT_LIGHTING_RECT_ATLAS forwardLight_rectLightAtlas
#define DIRECT_LIGHTING_RECT_ATLAS_SAMPLER forwardLight_rectLightAtlasSampler
#define DIRECT_LIGHTING_CLOUD_SHADOW 1
#define DIRECT_LIGHTING_ATMOSPHERE_TRANSMITTANCE 1
#define DIRECT_LIGHTING_VOLUMETRIC 1
// 히트가 준 세부로 모든 모델을 평가한다(12.1절). 법선 둘은 늘 world 벡터로 온다.
#define LAYERED_SLAB_SHADING 1
#define CLEAR_COAT_BOTTOM_NORMAL 1
#define IRIS_NORMAL 1
#include "/Engine/Private/Lighting/DirectLighting.rsh"
#define PREINTEGRATED_GF_TABLE forwardLight_preintegratedGf
#include "/Engine/Private/Shading/PreintegratedGf.rsh"
#include "/Engine/Private/Layered/LayeredSlabParameters.rsh"
