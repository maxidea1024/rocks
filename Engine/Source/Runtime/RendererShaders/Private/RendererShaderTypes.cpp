#include <RendererShaders/RendererShaderTypes.h>

#include <Core/Diagnostics/Log.h>
#include <MaterialRuntime/MaterialFormatTier.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/UiMaterialShaders.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderLibraryContents.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <Shared/StaticLightingPolicy.h>

#include "DepthOfFieldShaderTypeDescs.h"
#include "DistanceFieldTraceShaderTypeDescs.h"
#include "FrameInterpolationShaderTypeDescs.h"
#include "GlobalDistanceFieldTerrainShaderTypeDescs.h"
#include "FsrShaderTypeDescs.h"
#include "BloomShaderTypeDescs.h"
#include "ColorShaderTypeDescs.h"
#include "LensShaderTypeDescs.h"
#include "MotionBlurShaderTypeDescs.h"
#include "OpticalFlowShaderTypeDescs.h"
#include "PathTracingShaderTypeDescs.h"
#include "PolyteShaderTypeDescs.h"
#include "RadiaLightingShaderTypeDescs.h"
#include "RadiaProbeShaderTypeDescs.h"
#include "RadiaTranslucencyShaderTypeDescs.h"
#include "RadiaWorldProbeShaderTypeDescs.h"
#include "RadiaShaderTypeDescs.h"
#include "RaySceneShaderTypeDescs.h"
#include "RoughRefractionShaderTypeDescs.h"
#include "SuperResolutionShaderTypeDescs.h"
#include "VirtualTextureShaderTypeDescs.h"
#include "VolumeLightmapShaderTypeDescs.h"
#include "VirtualShadowShaderTypeDescs.h"

// 렌더러 셰이더 타입 desc와 거르기다(Docs/Design/Renderer 21.3–21.5절). 원문은 Engine/Shaders 아래
// /Engine/Private/BasePass(pass)·/Engine/Private/VertexInput(정점 입력)이다(엔진 셰이더 3장 배치).
namespace rocks::render {

namespace {

constexpr LogCategory LogRendererShaders{"RendererShaders"};

constexpr char DepthPassSource[] = "/Engine/Private/BasePass/DepthPasses.rsf";
constexpr char ForwardOpaqueSource[] = "/Engine/Private/BasePass/ForwardOpaquePass.rsf";
constexpr char GBufferSource[] = "/Engine/Private/BasePass/GBufferPass.rsf";
constexpr char LayeredGBufferSource[] = "/Engine/Private/BasePass/LayeredGBufferPass.rsf";
constexpr char DeferredLightingSource[] = "/Engine/Private/Deferred/DeferredLighting.rsf";
constexpr char DeferredToonLightingSource[] = "/Engine/Private/Deferred/DeferredToonLighting.rsf";
constexpr char ScreenSpaceReflectionsSource[] =
    "/Engine/Private/Deferred/ScreenSpaceReflections.rsf";
constexpr char ScreenSpaceReflectionsTemporalSource[] =
    "/Engine/Private/Deferred/ScreenSpaceReflectionsTemporal.rsf";
constexpr char RectLightAtlasSource[] = "/Engine/Private/Lighting/RectLightAtlas.rsf";
constexpr char LightProfileAtlasSource[] = "/Engine/Private/Lighting/LightProfileAtlas.rsf";
constexpr char ToonProfileAtlasSource[] = "/Engine/Private/Lighting/ToonProfileAtlas.rsf";
constexpr char SpecularProfileAtlasSource[] = "/Engine/Private/Lighting/SpecularProfileAtlas.rsf";
constexpr char SingleLayerWaterCompositeSource[] =
    "/Engine/Private/Deferred/SingleLayerWaterComposite.rsf";
constexpr char SubsurfaceRecombineSource[] = "/Engine/Private/Deferred/SubsurfaceRecombine.rsf";
constexpr char SubsurfaceTileMarkSource[] = "/Engine/Private/Deferred/SubsurfaceTileMark.rsf";
constexpr char SubsurfaceTileListSource[] = "/Engine/Private/Deferred/SubsurfaceTileList.rsf";
constexpr char SubsurfaceSeparableSource[] = "/Engine/Private/Deferred/SubsurfaceSeparable.rsf";
constexpr char SubsurfaceBurleySource[] = "/Engine/Private/Deferred/SubsurfaceBurley.rsf";
constexpr char AmbientOcclusionSetupSource[] =
    "/Engine/Private/AmbientOcclusion/AmbientOcclusionSetup.rsf";
constexpr char AmbientOcclusionSource[] = "/Engine/Private/AmbientOcclusion/AmbientOcclusion.rsf";
constexpr char GroundTruthOcclusionSource[] =
    "/Engine/Private/AmbientOcclusion/GroundTruthOcclusion.rsf";
constexpr char GroundTruthOcclusionTemporalSource[] =
    "/Engine/Private/AmbientOcclusion/GroundTruthOcclusionTemporal.rsf";
constexpr char HeightFogSource[] = "/Engine/Private/Fog/HeightFogPass.rsf";
constexpr char LightShaftSource[] = "/Engine/Private/Lighting/LightShaft.rsf";
constexpr char TranslucentSource[] = "/Engine/Private/BasePass/TranslucentPass.rsf";
constexpr char TranslucentVolumeSource[] = "/Engine/Private/BasePass/TranslucentVolumePass.rsf";
constexpr char DistortionSource[] = "/Engine/Private/BasePass/DistortionPass.rsf";
constexpr char SingleLayerWaterSource[] = "/Engine/Private/BasePass/SingleLayerWaterPass.rsf";
constexpr char DistortionApplySource[] = "/Engine/Private/Distortion/DistortionApply.rsf";
constexpr char DistortionApplyCompositeSource[] =
    "/Engine/Private/Distortion/DistortionApplyComposite.rsf";
constexpr char SceneColorCopySource[] = "/Engine/Private/Translucency/SceneColorCopy.rsf";
constexpr char MotionVectorOffsetSource[] = "/Engine/Private/BasePass/MotionVectorOffset.rsf";
constexpr char CustomStencilCopySource[] = "/Engine/Private/Utility/CustomStencilCopy.rsf";
constexpr char PostMaterialSource[] = "/Engine/Private/PostProcess/PostMaterial.rsf";
constexpr char PostMaterialCopySource[] = "/Engine/Private/PostProcess/PostMaterialCopy.rsf";
constexpr char TranslucencyComposeSource[] = "/Engine/Private/Translucency/TranslucencyCompose.rsf";
constexpr char TranslucentHoldoutSource[] = "/Engine/Private/Translucency/TranslucentHoldout.rsf";
constexpr char DeferredDecalVertexSource[] = "/Engine/Private/Decal/DeferredDecalVertex.rsf";
constexpr char DeferredDecalGBufferSource[] = "/Engine/Private/Decal/DeferredDecalGBuffer.rsf";
constexpr char LightFunctionAtlasRenderSource[] =
    "/Engine/Private/Lighting/LightFunctionAtlasRender.rsf";
constexpr char DBufferDecalSource[] = "/Engine/Private/Decal/DBufferDecal.rsf";
constexpr char VolumetricFogVoxelizeVertexSource[] =
    "/Engine/Private/Fog/VolumetricFogVoxelizeVertex.rsf";
constexpr char VolumetricFogVoxelizePixelSource[] =
    "/Engine/Private/Fog/VolumetricFogVoxelizePixel.rsf";
constexpr char VolumetricFogVoxelizeSpriteSource[] =
    "/Engine/Private/Fog/VolumetricFogVoxelizeSprite.rsf";
constexpr char VolumetricCloudTraceSource[] = "/Engine/Private/Fog/VolumetricCloudTrace.rsf";
constexpr char VolumetricCloudComposeSource[] = "/Engine/Private/Fog/VolumetricCloudCompose.rsf";
constexpr char HeterogeneousVolumeSingleScatteringSource[] =
    "/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumeSingleScattering.rsf";
constexpr char HeterogeneousVolumeComposeSource[] =
    "/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumeCompose.rsf";
constexpr char HeterogeneousVolumeUpsampleSource[] =
    "/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumeUpsample.rsf";
constexpr char HeterogeneousVolumeAvsmSource[] =
    "/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumeAvsm.rsf";
constexpr char HeterogeneousVolumePreshadedSource[] =
    "/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumePreshaded.rsf";
constexpr char HeterogeneousVolumeVoxelGridSource[] =
    "/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumeVoxelGrid.rsf";
constexpr char HeterogeneousVolumeVoxelGridShadowSource[] =
    "/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumeVoxelGridShadow.rsf";
constexpr char HeterogeneousVolumeVoxelGridMajorantSource[] =
    "/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumeVoxelGridMajorant.rsf";
constexpr char HeterogeneousVolumeVoxelGridDebugSource[] =
    "/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumeVoxelGridDebug.rsf";
constexpr char UpdateSparseVolumeTextureSource[] =
    "/Engine/Private/SparseVolumeTexture/UpdateSparseVolumeTexture.rsf";
constexpr char SparseVolumeTextureSampleSource[] =
    "/Engine/Private/SparseVolumeTexture/SparseVolumeTextureSample.rsf";
constexpr char DistanceFieldAtlasUploadSource[] =
    "/Engine/Private/DistanceField/DistanceFieldAtlasUpload.rsf";
constexpr char DistanceFieldAtlasCopySource[] =
    "/Engine/Private/DistanceField/DistanceFieldAtlasCopy.rsf";
constexpr char DistanceFieldSampleSource[] =
    "/Engine/Private/DistanceField/DistanceFieldSample.rsf";
constexpr char GlobalDistanceFieldObjectsSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldObjects.rsf";
constexpr char GlobalDistanceFieldPageTilesSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldPageTiles.rsf";
constexpr char GlobalDistanceFieldObjectGridSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldObjectGrid.rsf";
constexpr char GlobalDistanceFieldPagesSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldPages.rsf";
constexpr char GlobalDistanceFieldReturnArgumentsSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldReturnArguments.rsf";
constexpr char GlobalDistanceFieldReturnSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldReturn.rsf";
constexpr char GlobalDistanceFieldInitializeSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldInitialize.rsf";
constexpr char GlobalDistanceFieldPageObjectsSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldPageObjects.rsf";
constexpr char GlobalDistanceFieldCompositeSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldComposite.rsf";
constexpr char GlobalDistanceFieldMipSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldMip.rsf";
constexpr char GlobalDistanceFieldMipPropagateSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldMipPropagate.rsf";
constexpr char GlobalDistanceFieldSampleSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldSample.rsf";
constexpr char TranslucencyLightingVolumeClearSource[] =
    "/Engine/Private/Lighting/TranslucencyLightingVolumeClear.rsf";
constexpr char TranslucencyLightingVolumeProbeSource[] =
    "/Engine/Private/Lighting/TranslucencyLightingVolumeProbe.rsf";
constexpr char TranslucencyLightingVolumeInjectSource[] =
    "/Engine/Private/Lighting/TranslucencyLightingVolumeInject.rsf";
constexpr char TranslucencyLightingVolumeFilterSource[] =
    "/Engine/Private/Lighting/TranslucencyLightingVolumeFilter.rsf";
constexpr char TranslucencyLightingVolumeTemporalSource[] =
    "/Engine/Private/Lighting/TranslucencyLightingVolumeTemporal.rsf";
constexpr char TranslucencyLightingVolumeVisualizeSource[] =
    "/Engine/Private/Lighting/TranslucencyLightingVolumeVisualize.rsf";
constexpr char TranslucencyVolumeFrustumCullSource[] =
    "/Engine/Private/Lighting/TranslucencyVolumeFrustumCull.rsf";
constexpr char TranslucencyLightingVolumeDebugSource[] =
    "/Engine/Private/Lighting/TranslucencyLightingVolumeDebug.rsf";
constexpr char DebugPrintClearSource[] = "/Engine/Private/Debug/DebugPrintClear.rsf";
constexpr char DebugPrintExpandSource[] = "/Engine/Private/Debug/DebugPrintExpand.rsf";
constexpr char DebugPrintArgsSource[] = "/Engine/Private/Debug/DebugPrintArgs.rsf";
constexpr char DebugPrintPrimitiveSource[] = "/Engine/Private/Debug/DebugPrintPrimitive.rsf";
constexpr char DebugPrintTextSource[] = "/Engine/Private/Debug/DebugPrintText.rsf";
constexpr char TranslucencyLightingVolumeAmbientCubemapSource[] =
    "/Engine/Private/Lighting/TranslucencyLightingVolumeAmbientCubemap.rsf";
constexpr char TranslucentShadowDepthSource[] = "/Engine/Private/Shadow/TranslucentShadowDepth.rsf";
constexpr char TranslucencyVolumeMarkSource[] =
    "/Engine/Private/Lighting/TranslucencyVolumeMark.rsf";
constexpr char TranslucencyVolumeMarkDilateSource[] =
    "/Engine/Private/Lighting/TranslucencyVolumeMarkDilate.rsf";
constexpr char TranslucencyVolumeMarkGatherSource[] =
    "/Engine/Private/Lighting/TranslucencyVolumeMarkGather.rsf";
constexpr char TranslucencyVolumeMarkIndirectArgsSource[] =
    "/Engine/Private/Lighting/TranslucencyVolumeMarkIndirectArgs.rsf";
constexpr char TranslucencyVolumeMarkCopySource[] =
    "/Engine/Private/Lighting/TranslucencyVolumeMarkCopy.rsf";
constexpr char LayeredGBufferResolveSource[] = "/Engine/Private/Layered/LayeredGBufferResolve.rsf";
constexpr char LayeredRoughRefractionSource[] =
    "/Engine/Private/Layered/LayeredRoughRefraction.rsf";
constexpr char LayeredRadiaSurfaceSource[] = "/Engine/Private/Layered/LayeredRadiaSurface.rsf";
constexpr char LayeredVisualizeSource[] = "/Engine/Private/Layered/LayeredVisualize.rsf";
constexpr char LayeredClosureLightingSource[] =
    "/Engine/Private/Layered/LayeredClosureLighting.rsf";
constexpr char StaticAmbientOcclusionSource[] =
    "/Engine/Private/Deferred/StaticAmbientOcclusion.rsf";
constexpr char AmbientCubemapCompositeSource[] =
    "/Engine/Private/Deferred/AmbientCubemapComposite.rsf";
constexpr char VolumetricCloudDepthDownsampleSource[] =
    "/Engine/Private/Fog/VolumetricCloudDepthDownsample.rsf";
constexpr char VolumetricCloudReconstructSource[] =
    "/Engine/Private/Fog/VolumetricCloudReconstruct.rsf";
constexpr char VolumetricCloudReconstructFogSource[] =
    "/Engine/Private/Fog/VolumetricCloudReconstructFog.rsf";
constexpr char VolumetricCloudShadowSource[] = "/Engine/Private/Fog/VolumetricCloudShadow.rsf";
constexpr char VolumetricCloudAerialPerspectiveSource[] =
    "/Engine/Private/Sky/VolumetricCloudAerialPerspective.rsf";
constexpr char VolumetricCloudFogSource[] = "/Engine/Private/Fog/VolumetricCloudFog.rsf";
constexpr char VolumetricCloudShadowFilterSource[] =
    "/Engine/Private/Fog/VolumetricCloudShadowFilter.rsf";
constexpr char VolumetricCloudSkyAoFilterSource[] =
    "/Engine/Private/Fog/VolumetricCloudSkyAoFilter.rsf";
constexpr char DeferredDecalEmissiveSource[] = "/Engine/Private/Decal/DeferredDecalEmissive.rsf";
constexpr char DeferredDecalAmbientOcclusionSource[] =
    "/Engine/Private/Decal/DeferredDecalAmbientOcclusion.rsf";
constexpr char SkyAtmosphereLutsSource[] = "/Engine/Private/Sky/SkyAtmosphereLuts.rsf";
constexpr char VoxelizeSource[] = "/Engine/Private/VoxelConeTracing/Voxelize.rsf";
constexpr char VoxelizeTerrainSource[] = "/Engine/Private/VoxelConeTracing/VoxelizeTerrain.rsf";
constexpr char VoxelizeMaterialSource[] = "/Engine/Private/VoxelConeTracing/VoxelizeMaterial.rsf";
constexpr char VoxelGatherMaterialSource[] =
    "/Engine/Private/VoxelConeTracing/VoxelGatherMaterial.rsf";
constexpr char VoxelInjectLightSource[] = "/Engine/Private/VoxelConeTracing/VoxelInjectLight.rsf";
constexpr char VoxelReduceDirectionalSource[] =
    "/Engine/Private/VoxelConeTracing/VoxelReduceDirectional.rsf";
constexpr char VoxelAmbientOcclusionSource[] =
    "/Engine/Private/VoxelConeTracing/VoxelAmbientOcclusion.rsf";
constexpr char SkyLightCaptureSource[] = "/Engine/Private/Sky/SkyLightCapture.rsf";
constexpr char SkyCloudComposeSource[] = "/Engine/Private/Sky/SkyCloudCompose.rsf";
constexpr char SkyAtmospherePassSource[] = "/Engine/Private/Sky/SkyAtmospherePass.rsf";
constexpr char PostHistogramSource[] = "/Engine/Private/PostProcess/PostHistogram.rsf";
constexpr char ExposureIlluminanceSetupSource[] =
    "/Engine/Private/PostProcess/ExposureIlluminanceSetup.rsf";
constexpr char ExposureIlluminanceSource[] = "/Engine/Private/PostProcess/ExposureIlluminance.rsf";
constexpr char EyeAdaptationSource[] = "/Engine/Private/PostProcess/EyeAdaptation.rsf";
constexpr char BasicEyeAdaptationSource[] = "/Engine/Private/PostProcess/BasicEyeAdaptation.rsf";
constexpr char PostExposureReadbackSource[] =
    "/Engine/Private/PostProcess/PostExposureReadback.rsf";
constexpr char PostTonemapSource[] = "/Engine/Private/PostProcess/PostTonemap.rsf";
constexpr char BloomDownsampleSource[] = "/Engine/Private/PostProcess/BloomDownsample.rsf";
constexpr char BloomBlurSource[] = "/Engine/Private/PostProcess/BloomBlur.rsf";
constexpr char LocalExposureGridSource[] = "/Engine/Private/PostProcess/LocalExposureGrid.rsf";
constexpr char LocalExposureLogLuminanceSource[] =
    "/Engine/Private/PostProcess/LocalExposureLogLuminance.rsf";
constexpr char LocalExposureFusionSetupSource[] =
    "/Engine/Private/PostProcess/LocalExposureFusionSetup.rsf";
constexpr char LocalExposureFusionBlendSource[] =
    "/Engine/Private/PostProcess/LocalExposureFusionBlend.rsf";
constexpr char PostFxaaSource[] = "/Engine/Private/PostProcess/PostFxaa.rsf";
constexpr char PostSmaaSource[] = "/Engine/Private/PostProcess/PostSmaa.rsf";
constexpr char PostUpscaleSource[] = "/Engine/Private/PostProcess/PostUpscale.rsf";
constexpr char PostCanvasTextSource[] = "/Engine/Private/PostProcess/PostCanvasText.rsf";
constexpr char VisualizeLocalExposureSource[] =
    "/Engine/Private/PostProcess/VisualizeLocalExposure.rsf";
constexpr char VisualizeBufferSource[] = "/Engine/Private/PostProcess/VisualizeBuffer.rsf";
constexpr char VisualizeHdrSource[] = "/Engine/Private/PostProcess/VisualizeHdr.rsf";
constexpr char VisualizeMotionBlurSource[] = "/Engine/Private/PostProcess/VisualizeMotionBlur.rsf";
constexpr char VisualizeReprojectionSource[] =
    "/Engine/Private/PostProcess/VisualizeReprojection.rsf";
constexpr char VisualizeDepthOfFieldSource[] =
    "/Engine/Private/PostProcess/VisualizeDepthOfField.rsf";
constexpr char PostHistogramReduceSource[] = "/Engine/Private/PostProcess/PostHistogramReduce.rsf";
constexpr char PostTemporalAASource[] = "/Engine/Private/PostProcess/PostTemporalAA.rsf";
constexpr char PostTranslucencyComposeSource[] =
    "/Engine/Private/PostProcess/PostTranslucencyCompose.rsf";
constexpr char ShadowDepthMaterialSource[] = "/Engine/Private/Shadow/ShadowDepthMaterial.rsf";
constexpr char ShadowDepthPositionOnlySource[] =
    "/Engine/Private/Shadow/ShadowDepthPositionOnly.rsf";
constexpr char PositionOnlyDepthSource[] = "/Engine/Private/BasePass/PositionOnlyDepth.rsf";
constexpr char VelocityMaterialSource[] = "/Engine/Private/BasePass/VelocityMaterialPass.rsf";
constexpr char WireframeSource[] = "/Engine/Private/BasePass/WireframePass.rsf";
constexpr char WireframeMaterialSource[] = "/Engine/Private/BasePass/WireframeMaterialPass.rsf";
constexpr char LightmapDensitySource[] = "/Engine/Private/BasePass/LightmapDensityPass.rsf";
constexpr char StationaryLightOverlapSource[] =
    "/Engine/Private/Lighting/StationaryLightOverlap.rsf";
constexpr char LightmapDensityMaterialSource[] =
    "/Engine/Private/BasePass/LightmapDensityMaterialPass.rsf";
constexpr char HitProxySource[] = "/Engine/Private/Editor/HitProxyPass.rsf";
constexpr char HitProxyMaterialSource[] = "/Engine/Private/Editor/HitProxyMaterialPass.rsf";
constexpr char EditorPickSource[] = "/Engine/Private/Editor/EditorPick.rsf";
constexpr char SelectionOutlineSource[] = "/Engine/Private/Editor/SelectionOutline.rsf";
constexpr char VelocitySource[] = "/Engine/Private/BasePass/VelocityPass.rsf";
constexpr char HzbBuildSource[] = "/Engine/Private/Scene/BuildHzb.rsf";
constexpr char LightGridCountSource[] = "/Engine/Private/Lighting/LightGridCount.rsf";
constexpr char LightGridScanGroupSource[] = "/Engine/Private/Lighting/LightGridScanGroup.rsf";
constexpr char LightGridScanAddSource[] = "/Engine/Private/Lighting/LightGridScanAdd.rsf";
constexpr char LightGridWriteSource[] = "/Engine/Private/Lighting/LightGridWrite.rsf";
constexpr char LightGridFeedbackSource[] = "/Engine/Private/Lighting/LightGridFeedback.rsf";
constexpr char InstanceOcclusionCullSource[] = "/Engine/Private/Scene/InstanceOcclusionCull.rsf";
constexpr char InstanceListSelectSource[] = "/Engine/Private/Scene/InstanceListSelect.rsf";
constexpr char InstanceListWriteSource[] = "/Engine/Private/Scene/InstanceListWrite.rsf";
constexpr char IndirectArgsBuildSource[] = "/Engine/Private/Scene/IndirectArgsBuild.rsf";
constexpr char StaticMeshVertexInputSource[] =
    "/Engine/Private/VertexInput/StaticMeshVertexInput.rsh";
constexpr char SkinnedMeshVertexInputSource[] =
    "/Engine/Private/VertexInput/SkinnedMeshVertexInput.rsh";
constexpr char SkinnedMeshMorphVertexInputSource[] =
    "/Engine/Private/VertexInput/SkinnedMeshMorphVertexInput.rsh";
constexpr char MorphGatherSource[] = "/Engine/Private/Skinning/MorphGather.rsf";
constexpr char SkinnedMeshClothVertexInputSource[] =
    "/Engine/Private/VertexInput/SkinnedMeshClothVertexInput.rsh";
constexpr char ClothDeformSource[] = "/Engine/Private/Skinning/ClothDeform.rsf";
constexpr char TerrainVertexInputSource[] = "/Engine/Private/VertexInput/TerrainVertexInput.rsh";
constexpr char PlumeSpriteVertexInputSource[] =
    "/Engine/Private/VertexInput/PlumeSpriteVertexInput.rsh";
constexpr char PlumeRibbonVertexInputSource[] =
    "/Engine/Private/VertexInput/PlumeRibbonVertexInput.rsh";
constexpr char PlumeMeshVertexInputSource[] =
    "/Engine/Private/VertexInput/PlumeMeshVertexInput.rsh";
constexpr char PolyteVertexInputSource[] = "/Engine/Private/VertexInput/PolyteVertexInput.rsh";
constexpr char SplineMeshVertexInputSource[] =
    "/Engine/Private/VertexInput/SplineMeshVertexInput.rsh";
constexpr char RenderTargetQuadVertexInputSource[] =
    "/Engine/Private/VertexInput/RenderTargetQuadVertexInput.rsh";
constexpr char VolumetricFogSource[] = "/Engine/Private/Fog/VolumetricFog.rsf";
constexpr char SimpleElementSource[] = "/Engine/Private/Utility/SimpleElement.rsf";
constexpr char SimpleElementCompositeSource[] =
    "/Engine/Private/Utility/SimpleElementComposite.rsf";

// traits 바이트의 고정 부분을 할당 없이 읽는다(머티리얼 MSR20 — 조합마다 불린다, 21.4절). 묶음
// 소스(MaterialCook)이 묶음을 넣기 전에 traits를 읽기로 검사하므로(MaterialShaderBundle.traits
// 계약) 실패는 계약 위반이다(셰이더 시스템 SSD86 — Log Error와 false).
bool ReadTraits(Span<const uint8> bytes, material::MaterialShaderTraitsFixed& traits) noexcept {
    usize consumed = 0;
    const Result<void> read = material::ReadMaterialShaderTraitsFixed(bytes, traits, consumed);
    if (!read || consumed != bytes.Size()) {
        Log::Error(
            LogRendererShaders,
            "Material shader traits could not be read ({Error}, {Consumed} of {Size} bytes); "
            "the material pass type is not compiled",
            read ? StringView("trailing bytes") : StringView(ErrorCodeName(read.Error())),
            static_cast<uint64>(consumed), static_cast<uint64>(bytes.Size()));
        return false;
    }

    return true;
}

// 메시 정점 입력(StaticMesh·SkinnedMesh — 38.5a절 RS12a, SkinnedMeshMorph — 38.5c절 RS12c,
// SkinnedMeshCloth — 38.5e절 RS12e, SplineMesh — 56.5절)인가다.
bool IsMeshVertexInput(shader::VertexInputTypeId vertexInputType) noexcept {
    return vertexInputType == StaticMeshVertexInputName.hash ||
           vertexInputType == SkinnedMeshVertexInputName.hash ||
           vertexInputType == SkinnedMeshMorphVertexInputName.hash ||
           vertexInputType == SkinnedMeshClothVertexInputName.hash ||
           vertexInputType == SplineMeshVertexInputName.hash;
}

// 그리는 정점 입력(메시 다섯과 지형 — 45.2.8절 TNR1b2)인가다. 머티리얼 pass와 위치 전용
// depth, 그림자, Wireframe이 받는다. velocity는 메시 다섯만이다(지형은 velocity pass에 없다
// — 45.2.6절).
bool IsDrawnVertexInput(shader::VertexInputTypeId vertexInputType) noexcept {
    return IsMeshVertexInput(vertexInputType) || vertexInputType == TerrainVertexInputName.hash;
}

// 재질 voxel화를 하는 정점 입력인가다. 스플라인 메시는 VCT 장면에 넣지 않는다(56.7절).
bool IsVoxelizedVertexInput(shader::VertexInputTypeId vertexInputType) noexcept {
    return IsDrawnVertexInput(vertexInputType) && vertexInputType != SplineMeshVertexInputName.hash;
}

// 입자 정점 입력(53.13절 FU13 — PlumeSprite·PlumeRibbon·PlumeMesh)인가다. 정점이 view마다 달라
// 머티리얼 pass만 있다.
bool IsParticleVertexInput(shader::VertexInputTypeId vertexInputType) noexcept {
    return vertexInputType == PlumeSpriteVertexInputName.hash ||
           vertexInputType == PlumeRibbonVertexInputName.hash ||
           vertexInputType == PlumeMeshVertexInputName.hash;
}

// 머티리얼 pass의 정점 입력(그리는 정점 입력 여섯, 입자, Polyte)인가다. Polyte가 어느 pass를
// 갖는지는 그 정점 입력의 거르기가 정한다.
bool IsMaterialPassVertexInput(shader::VertexInputTypeId vertexInputType) noexcept {
    return IsDrawnVertexInput(vertexInputType) || IsParticleVertexInput(vertexInputType) ||
           vertexInputType == PolyteVertexInputName.hash;
}

// 머티리얼 pass 타입의 공통 거르기: 메시 정점 입력·지원 머티리얼, 그리고 pass 조건. 렌더 경로
// 조건은 desc의 renderPaths다(열거가 거르기 전에 본다 — ShaderTypeAvailableInFormat).
template <bool (*PassCondition)(const material::MaterialShaderTraitsFixed&)>
bool MaterialPassShouldCompile(Span<const uint8> traitsBytes,
                               shader::VertexInputTypeId vertexInputType, uint32,
                               const shader::ShaderFormatFacts& format) noexcept {
    if (!IsMaterialPassVertexInput(vertexInputType)) {
        return false;
    }

    material::MaterialShaderTraitsFixed traits;
    if (!ReadTraits(traitsBytes, traits) || !RendererSupportsMaterial(traits, format)) {
        return false;
    }

    // 메시 pass 타입은 Surface 영역만 그린다(decal 영역은 decal 타입 — 30.5절 개정 133).
    if (traits.domain != MaterialDomain::Surface) {
        return false;
    }

    // 엔진 기본 머티리얼은 pass 조건과 상관없이 모든 머티리얼 pass 타입을 컴파일한다(UE special
    // 머티리얼 — 21.4절, 쿠킹 완결 검사가 요구한다 — 투명 pass 타입도).
    return traits.engineDefaultMaterial ||
           PassCondition(MaterialTraitsForVertexInput(traits, vertexInputType));
}

// render target에 그리는 pass의 거르기다(Docs/Design/RenderTargetTexture 7.3절). 블렌드와 상관없이
// Surface 머티리얼이면 된다. 엔진 기본 머티리얼은 다른 머티리얼을 대신하지 않으므로 뺀다.
bool RenderTargetQuadPassShouldCompile(Span<const uint8> traitsBytes,
                                       shader::VertexInputTypeId vertexInputType, uint32,
                                       const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    return vertexInputType == RenderTargetQuadVertexInputName.hash &&
           ReadTraits(traitsBytes, traits) && traits.domain == MaterialDomain::Surface &&
           RenderTargetDrawSupported(traits, format);
}

// 불투명·마스크 머티리얼만이다(base pass 타입 — 투명은 투명 pass 타입이 그린다, 28.3절).
bool OpaquePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return !TranslucentPassNeeded(traits) && !SingleLayerWaterPassNeeded(traits);
}

// 물 pass 타입의 거르기다(32.13절 RS9d3a): 엔진 기본 머티리얼도 물 머티리얼일 때만이다(대체
// 머티리얼은 DefaultLit이라 물 pass를 그리지 않는다 — 다른 pass 타입의 "기본 머티리얼은 전부" 규칙
// 밖).
bool SingleLayerWaterPassShouldCompile(Span<const uint8> traitsBytes,
                                       shader::VertexInputTypeId vertexInputType,
                                       uint32 permutationId,
                                       const shader::ShaderFormatFacts& format) noexcept {
    if (!MaterialPassShouldCompile<&SingleLayerWaterPassNeeded>(traitsBytes, vertexInputType,
                                                                permutationId, format)) {
        return false;
    }

    material::MaterialShaderTraitsFixed traits;
    return ReadTraits(traitsBytes, traits) && SingleLayerWaterPassNeeded(traits);
}

// 광선이 맞은 표면을 그리는 pass의 거르기다. 이 출력이 없는 엔진 기본 머티리얼은 뺀다: 요청이 다른
// 머티리얼을 기본 머티리얼로 대신 그리지 않는다.
bool SurfaceMaterialTraceShouldCompile(Span<const uint8> traitsBytes,
                                       shader::VertexInputTypeId vertexInputType,
                                       uint32 permutationId,
                                       const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    return MaterialPassShouldCompile<&SurfaceMaterialTraceNeeded>(traitsBytes, vertexInputType,
                                                                  permutationId, format) &&
           ReadTraits(traitsBytes, traits) && SurfaceMaterialTraceNeeded(traits);
}

// GBuffer base pass 타입의 거르기다: 불투명 pass 조건에 더해 GBuffer D 모델 머티리얼은 MRT 5가 되는
// 형식만 (32.3절 RS9a1 — GLES MRT 4는 Forward+ view에서만, 결정 RN4).
bool GBufferPassShouldCompile(Span<const uint8> traitsBytes,
                              shader::VertexInputTypeId vertexInputType, uint32 permutationId,
                              const shader::ShaderFormatFacts& format) noexcept {
    if (!MaterialPassShouldCompile<&OpaquePassNeeded>(traitsBytes, vertexInputType, permutationId,
                                                      format)) {
        return false;
    }

    material::MaterialShaderTraitsFixed traits;
    return ReadTraits(traitsBytes, traits) && GBufferPassFitsFormat(traits, format);
}

// 정적 조명 정책 차원이 있는 pass 타입의 거르기다: 정책 없음은 BaseFilter 그대로, 나머지는 받을 수
// 있는 조합만이다. 엔진 기본 머티리얼은 불투명 pass에서만 정책을 갖는다.
template <shader::ShaderMaterialShouldCompileFunction BaseFilter, StaticLightingPass Pass>
bool StaticLightingPassShouldCompile(Span<const uint8> traitsBytes,
                                     shader::VertexInputTypeId vertexInputType,
                                     uint32 permutationId,
                                     const shader::ShaderFormatFacts& format) noexcept {
    if (!BaseFilter(traitsBytes, vertexInputType, permutationId, format)) {
        return false;
    }

    material::MaterialShaderTraitsFixed traits;
    return permutationId == static_cast<uint32>(StaticLightingPolicy::None) ||
           (ReadTraits(traitsBytes, traits) &&
            StaticLightingPolicyNeeded(Pass, static_cast<StaticLightingPolicy>(permutationId),
                                       traits, vertexInputType, format));
}

constexpr StringView StaticLightingPolicyNames[] = {"None", "Lightmap", "Volume"};
static_assert(sizeof(StaticLightingPolicyNames) / sizeof(StaticLightingPolicyNames[0]) ==
                  StaticLightingPolicyCount,
              "StaticLightingPolicyNames must list every StaticLightingPolicy");
static_assert(static_cast<uint32>(StaticLightingPolicy::None) == STATIC_LIGHTING_POLICY_NONE &&
                  static_cast<uint32>(StaticLightingPolicy::Lightmap) ==
                      STATIC_LIGHTING_POLICY_LIGHTMAP &&
                  static_cast<uint32>(StaticLightingPolicy::Volume) ==
                      STATIC_LIGHTING_POLICY_VOLUME,
              "StaticLightingPolicy matches Shared/StaticLightingPolicy.h");
constexpr shader::ShaderPermutationDimension StaticLightingPolicyDimensions[] = {
    shader::ShaderPermutationDimension::Enum("STATIC_LIGHTING_POLICY", StaticLightingPolicyNames)};

// 피드백을 적는 픽셀 셰이더의 차원이다(Docs/Design/VirtualTexture 7.8절).
constexpr shader::ShaderPermutationDimension VirtualTextureFeedbackDimensions[] = {
    shader::ShaderPermutationDimension::Bool("VIRTUAL_TEXTURE_FEEDBACK")};
constexpr shader::ShaderPermutationDimension StaticLightingFeedbackDimensions[] = {
    StaticLightingPolicyDimensions[0], VirtualTextureFeedbackDimensions[0]};

// 피드백 차원을 더한 타입의 거르기다. BaseCount는 앞 차원의 퍼뮤테이션 수다. 적지 않는 쪽은
// BaseFilter 그대로다.
template <shader::ShaderMaterialShouldCompileFunction BaseFilter, uint32 BaseCount>
bool FeedbackPassShouldCompile(Span<const uint8> traitsBytes,
                               shader::VertexInputTypeId vertexInputType, uint32 permutationId,
                               const shader::ShaderFormatFacts& format) noexcept {
    if (!BaseFilter(traitsBytes, vertexInputType, permutationId % BaseCount, format)) {
        return false;
    }

    if (permutationId < BaseCount) {
        return true;
    }

    material::MaterialShaderTraitsFixed traits;
    return ReadTraits(traitsBytes, traits) && VirtualTextureFeedbackPassNeeded(traits, format);
}

// 적는 쪽만 픽셀 단계의 저장 이미지가 필요하다. 이 기능이 없는 형식에서도 나머지는 남는다.
template <uint32 BaseCount>
uint32 FeedbackPassFeatures(Span<const uint8>, shader::VertexInputTypeId, uint32 permutationId,
                            const shader::ShaderFormatFacts& format) noexcept {
    return permutationId < BaseCount ? 0u : format.features & shader::ShaderFeaturePixelStorage;
}

// 픽셀 셰이더 타입 desc에 피드백 차원을 더한다. BaseFilter는 desc의 거르기다.
template <shader::ShaderMaterialShouldCompileFunction BaseFilter>
constexpr shader::ShaderTypeDesc WithVirtualTextureFeedback(shader::ShaderTypeDesc desc) noexcept {
    desc.materialShouldCompile = &FeedbackPassShouldCompile<BaseFilter, 1>;
    desc.materialFeatures = &FeedbackPassFeatures<1>;
    desc.permutation.dimensions = VirtualTextureFeedbackDimensions;
    return desc;
}

// 정적 조명 정책 차원이 있는 타입이다.
template <shader::ShaderMaterialShouldCompileFunction BaseFilter>
constexpr shader::ShaderTypeDesc WithStaticLightingFeedback(shader::ShaderTypeDesc desc) noexcept {
    desc.materialShouldCompile = &FeedbackPassShouldCompile<BaseFilter, StaticLightingPolicyCount>;
    desc.materialFeatures = &FeedbackPassFeatures<StaticLightingPolicyCount>;
    desc.permutation.dimensions = StaticLightingFeedbackDimensions;
    return desc;
}

// 엔진 메시 타입의 거르기: 메시 정점
// 입력(StaticMesh·SkinnedMesh·SkinnedMeshMorph·SkinnedMeshCloth)만(velocity).
bool MeshVertexInputOnly(shader::VertexInputTypeId vertexInputType, uint32,
                         const shader::ShaderFormatFacts&) noexcept {
    return IsMeshVertexInput(vertexInputType);
}

// 엔진 메시 타입의 거르기: 그리는 정점 입력(메시 다섯과 Terrain — 위치 전용
// depth·그림자·Wireframe).
bool DrawnVertexInputOnly(shader::VertexInputTypeId vertexInputType, uint32,
                          const shader::ShaderFormatFacts&) noexcept {
    return IsDrawnVertexInput(vertexInputType);
}

constexpr shader::ShaderParameterLayout MeshPassLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<ForwardScreenSpaceReflectionConstants>(),
    shader::ShaderParameterLayoutOf<VirtualTextureFeedbackConstants>()};

// renderPaths는 ShaderRenderPathBits(0 — 두 경로가 같이 쓰는 depth pass)다.
constexpr shader::ShaderTypeDesc
MakeMaterialPass(shader::ShaderTypeName name, StringView source, StringView entry, uint32 stage,
                 shader::ShaderMaterialShouldCompileFunction filter, uint32 renderPaths) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, source, entry, stage, shader::ShaderTypeOwner::Engine);
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeVertexInputAxis;
    desc.materialShouldCompile = filter;
    desc.renderPaths = renderPaths;
    desc.parameterLayouts = MeshPassLayouts;
    return desc;
}

// 정적 조명 정책 차원이 있는 pass다(30.6.4절 RS7e1·30.7절 RS7e5b).
constexpr shader::ShaderTypeDesc
MakeStaticLightingPass(shader::ShaderTypeName name, StringView source, StringView entry,
                       uint32 stage, shader::ShaderMaterialShouldCompileFunction filter,
                       uint32 renderPaths) noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(name, source, entry, stage, filter, renderPaths);
    desc.permutation.dimensions = StaticLightingPolicyDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc MakeEngineMeshPass(shader::ShaderTypeName name, StringView source,
                                                    StringView entry, uint32 stage) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, source, entry, stage, shader::ShaderTypeOwner::Engine);
    desc.flags = shader::ShaderTypeVertexInputAxis;
    desc.shouldCompile = &DrawnVertexInputOnly;
    desc.parameterLayouts = MeshPassLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc DepthPassVertexDesc = MakeMaterialPass(
    DepthPassVertexType, DepthPassSource, "DepthPassVertex", shader::ShaderStageVertex,
    &MaterialPassShouldCompile<&CustomDepthMaterialNeeded>, 0);
constexpr shader::ShaderTypeDesc DepthPassPixelDesc = MakeMaterialPass(
    DepthPassPixelType, DepthPassSource, "DepthPassPixel", shader::ShaderStagePixel,
    &MaterialPassShouldCompile<&CustomDepthPixelNeeded>, 0);
constexpr shader::ShaderTypeDesc ForwardOpaqueVertexDesc = MakeStaticLightingPass(
    ForwardOpaqueVertexType, ForwardOpaqueSource, "ForwardOpaqueVertex", shader::ShaderStageVertex,
    &StaticLightingPassShouldCompile<&MaterialPassShouldCompile<&OpaquePassNeeded>,
                                     StaticLightingPass::ForwardOpaque>,
    shader::ShaderRenderPathForwardPlus);
constexpr shader::ShaderTypeDesc ForwardOpaquePixelDesc =
    WithStaticLightingFeedback<&StaticLightingPassShouldCompile<
        &MaterialPassShouldCompile<&OpaquePassNeeded>, StaticLightingPass::ForwardOpaque>>(
        MakeStaticLightingPass(
            ForwardOpaquePixelType, ForwardOpaqueSource, "ForwardOpaquePixel",
            shader::ShaderStagePixel,
            &StaticLightingPassShouldCompile<&MaterialPassShouldCompile<&OpaquePassNeeded>,
                                             StaticLightingPass::ForwardOpaque>,
            shader::ShaderRenderPathForwardPlus));
// GBuffer 거르기는 ForwardOpaque에 형식 조건을 더한 것이다(지원 머티리얼 — 모든 shading model이 두
// 경로를 가진다, 14.2절. 다만 GBuffer D 모델은 MRT 5가 되는 형식만 — 32.3절 RS9a1).
// 메시 pass 자원에 Polyte 정점 입력이 보이는 표면을 되찾는 자원을 더한 것이다(Docs/Design/Polyte
// 6.2.3절).
constexpr shader::ShaderParameterLayout PolyteSurfacePassLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<ForwardScreenSpaceReflectionConstants>(),
    shader::ShaderParameterLayoutOf<PolyteSurfaceParameters>(),
    shader::ShaderParameterLayoutOf<VirtualTextureFeedbackConstants>()};

constexpr shader::ShaderTypeDesc MakeGBufferPass(shader::ShaderTypeName name, StringView entry,
                                                 uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = MakeStaticLightingPass(
        name, GBufferSource, entry, stage,
        &StaticLightingPassShouldCompile<&GBufferPassShouldCompile, StaticLightingPass::GBuffer>,
        shader::ShaderRenderPathDeferred);
    desc.parameterLayouts = PolyteSurfacePassLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc GBufferVertexDesc =
    MakeGBufferPass(GBufferVertexType, "GBufferVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc GBufferPixelDesc = WithStaticLightingFeedback<
    &StaticLightingPassShouldCompile<&GBufferPassShouldCompile, StaticLightingPass::GBuffer>>(
    MakeGBufferPass(GBufferPixelType, "GBufferPixel", shader::ShaderStagePixel));

// 메시 pass 자원에 visibility buffer로 래스터하는 자원을 더한 것이다(Docs/Design/Polyte 5.7절).
constexpr shader::ShaderParameterLayout PolyteMaterialRasterLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<ForwardScreenSpaceReflectionConstants>(),
    shader::ShaderParameterLayoutOf<PolyteMaterialRasterParameters>()};

// 정점 입력 Polyte의 머티리얼 래스터 타입이다. 엔진 기본 머티리얼도 깊이를 정할 때만이다(고정 기능
// 래스터가 그린다).
bool PolyteMaterialRasterShouldCompile(Span<const uint8> traitsBytes,
                                       shader::VertexInputTypeId vertexInputType,
                                       uint32 permutationId,
                                       const shader::ShaderFormatFacts& format) noexcept {
    if (vertexInputType != PolyteVertexInputName.hash ||
        !MaterialPassShouldCompile<&DepthPassVertexNeeded>(traitsBytes, vertexInputType,
                                                           permutationId, format)) {
        return false;
    }

    material::MaterialShaderTraitsFixed traits;
    return ReadTraits(traitsBytes, traits) &&
           DepthPassVertexNeeded(MaterialTraitsForVertexInput(traits, vertexInputType));
}

// Polyte는 Deferred view만 그린다. 저장 이미지는 PS만 쓴다.
constexpr shader::ShaderTypeDesc MakePolyteMaterialRaster(shader::ShaderTypeName name,
                                                          StringView entry, uint32 stage,
                                                          uint32 requiredFeatures) noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(
        name, "/Engine/Private/BasePass/PolyteMaterialRasterPass.rsf", entry, stage,
        &PolyteMaterialRasterShouldCompile,
        shader::ShaderRenderPathDeferred | shader::ShaderRenderPathDeferredLayered);
    desc.requiredFeatures = requiredFeatures;
    // 깊이를 정하지 않는 엔진 기본 머티리얼은 고정 기능 래스터가 그려 이 타입이 없다.
    desc.flags |= shader::ShaderTypeDomainSpecific;
    desc.parameterLayouts = PolyteMaterialRasterLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc PolyteMaterialRasterVertexDesc = MakePolyteMaterialRaster(
    PolyteMaterialRasterVertexType, "PolyteMaterialRasterVertex", shader::ShaderStageVertex, 0);
constexpr shader::ShaderTypeDesc PolyteMaterialRasterPixelDesc =
    MakePolyteMaterialRaster(PolyteMaterialRasterPixelType, "PolyteMaterialRasterPixel",
                             shader::ShaderStagePixel, shader::ShaderFeaturePixelStorage);

// 표면을 미는 머티리얼을 compute로 그리는 타입의 자원이다(Docs/Design/Polyte 13.4절).
constexpr shader::ShaderParameterLayout PolyteMaterialComputeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<ForwardScreenSpaceReflectionConstants>(),
    shader::ShaderParameterLayoutOf<PolyteMaterialComputeParameters>()};

// 표면을 미는 머티리얼만이다. 나머지는 PolyteMaterialRasterPass가 그린다.
bool PolyteMaterialComputeShouldCompile(Span<const uint8> traitsBytes,
                                        shader::VertexInputTypeId vertexInputType,
                                        uint32 permutationId,
                                        const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    return PolyteMaterialRasterShouldCompile(traitsBytes, vertexInputType, permutationId, format) &&
           ReadTraits(traitsBytes, traits) &&
           MaterialTraitsForVertexInput(traits, vertexInputType).usesDisplacement;
}

constexpr shader::ShaderTypeDesc MakePolyteMaterialCompute(shader::ShaderTypeName name,
                                                           const char* path, StringView entry,
                                                           uint32 waveFeatures) noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(
        name, path, entry, shader::ShaderStageCompute, &PolyteMaterialComputeShouldCompile,
        shader::ShaderRenderPathDeferred | shader::ShaderRenderPathDeferredLayered);
    desc.requiredFeatures = shader::ShaderFeatureCompute | waveFeatures;
    desc.flags |= shader::ShaderTypeDomainSpecific;
    desc.parameterLayouts = PolyteMaterialComputeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc PolyteMaterialRasterClusterComputeDesc = MakePolyteMaterialCompute(
    PolyteMaterialRasterClusterComputeType,
    "/Engine/Private/BasePass/PolyteMaterialRasterCluster.rsf",
    "PolyteMaterialRasterClusterCompute",
    shader::ShaderFeatureWaveOperations | shader::ShaderFeatureWaveSize32);
// wave 연산을 쓰지 않지만 cluster 셰이더가 만든 patch만 그리므로 함께 있거나 함께 없다.
constexpr shader::ShaderTypeDesc PolyteMaterialRasterPatchComputeDesc = MakePolyteMaterialCompute(
    PolyteMaterialRasterPatchComputeType, "/Engine/Private/BasePass/PolyteMaterialRasterPatch.rsf",
    "PolyteMaterialRasterPatchCompute",
    shader::ShaderFeatureWaveOperations | shader::ShaderFeatureWaveSize32);

// 정점 입력 Polyte의 그림자 타입이다(Docs/Design/Polyte 5.8.2절).
constexpr shader::ShaderParameterLayout PolyteShadowMaterialLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<ShadowDepthConstants>(),
    shader::ShaderParameterLayoutOf<PolyteClusterListParameters>()};

bool PolyteShadowMaterialShouldCompile(Span<const uint8> traitsBytes,
                                       shader::VertexInputTypeId vertexInputType,
                                       uint32 permutationId,
                                       const shader::ShaderFormatFacts& format) noexcept {
    if (vertexInputType != PolyteVertexInputName.hash ||
        !MaterialPassShouldCompile<&PolyteMaterialShadowNeeded>(traitsBytes, vertexInputType,
                                                                permutationId, format)) {
        return false;
    }

    material::MaterialShaderTraitsFixed traits;
    return ReadTraits(traitsBytes, traits) &&
           PolyteMaterialShadowNeeded(MaterialTraitsForVertexInput(traits, vertexInputType));
}

// 그림자 머티리얼의 픽셀 셰이더는 가상 그림자의 풀에 쓰는 형식에서만 저장 이미지가
// 필요하다(Docs/Design/VirtualShadows 5.6절). 나머지 형식에서는 atlas에만 그린다.
uint32 ShadowMaterialFeatures(Span<const uint8>, shader::VertexInputTypeId, uint32,
                              const shader::ShaderFormatFacts& format) noexcept {
    return polyte::FormatHasVirtualShadows(format) ? shader::ShaderFeaturePixelStorage : 0u;
}

constexpr shader::ShaderTypeDesc MakePolyteShadowMaterial(shader::ShaderTypeName name,
                                                          StringView entry, uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(
        name, "/Engine/Private/BasePass/PolyteShadowMaterialPass.rsf", entry, stage,
        &PolyteShadowMaterialShouldCompile,
        shader::ShaderRenderPathDeferred | shader::ShaderRenderPathDeferredLayered);
    // 깊이를 정하지 않는 엔진 기본 머티리얼은 고정 기능 래스터가 그려 이 타입이 없다.
    desc.flags |= shader::ShaderTypeDomainSpecific;
    desc.parameterLayouts = PolyteShadowMaterialLayouts;
    if (stage == shader::ShaderStagePixel) {
        desc.materialFeatures = &ShadowMaterialFeatures;
    }

    return desc;
}

constexpr shader::ShaderTypeDesc PolyteShadowMaterialVertexDesc = MakePolyteShadowMaterial(
    PolyteShadowMaterialVertexType, "PolyteShadowMaterialVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc PolyteShadowMaterialPixelDesc = MakePolyteShadowMaterial(
    PolyteShadowMaterialPixelType, "PolyteShadowMaterialPixel", shader::ShaderStagePixel);

// 표면을 미는 머티리얼을 가상 그림자의 풀에 compute로 그리는 타입이다(Docs/Design/Polyte 13.4.3절).
// 화면에 그리는 둘과 같은 셰이더 파일이고 진입 함수의 이름도 같다.
constexpr shader::ShaderParameterLayout PolyteShadowMaterialComputeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<ShadowDepthConstants>(),
    shader::ShaderParameterLayoutOf<PolyteShadowMaterialComputeParameters>()};

bool PolyteShadowMaterialComputeShouldCompile(Span<const uint8> traitsBytes,
                                              shader::VertexInputTypeId vertexInputType,
                                              uint32 permutationId,
                                              const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    return polyte::FormatHasVirtualShadows(format) &&
           PolyteShadowMaterialShouldCompile(traitsBytes, vertexInputType, permutationId, format) &&
           ReadTraits(traitsBytes, traits) &&
           MaterialTraitsForVertexInput(traits, vertexInputType).usesDisplacement;
}

constexpr shader::ShaderTypeDesc MakePolyteShadowMaterialCompute(shader::ShaderTypeName name,
                                                                 const char* path,
                                                                 StringView entry) noexcept {
    shader::ShaderTypeDesc desc = MakePolyteMaterialCompute(
        name, path, entry, shader::ShaderFeatureWaveOperations | shader::ShaderFeatureWaveSize32);
    desc.materialShouldCompile = &PolyteShadowMaterialComputeShouldCompile;
    desc.parameterLayouts = PolyteShadowMaterialComputeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc PolyteShadowMaterialClusterComputeDesc =
    MakePolyteShadowMaterialCompute(PolyteShadowMaterialClusterComputeType,
                                    "/Engine/Private/BasePass/PolyteShadowMaterialCluster.rsf",
                                    "PolyteMaterialRasterClusterCompute");
constexpr shader::ShaderTypeDesc PolyteShadowMaterialPatchComputeDesc =
    MakePolyteShadowMaterialCompute(PolyteShadowMaterialPatchComputeType,
                                    "/Engine/Private/BasePass/PolyteShadowMaterialPatch.rsf",
                                    "PolyteMaterialRasterPatchCompute");

// 정점 입력 Polyte의 custom depth, 집기, 선택 깊이 타입이다(Docs/Design/Polyte 5.8.3절). 머티리얼
// 래스터가 필요한 머티리얼이면 넷 모두 있다.
constexpr shader::ShaderParameterLayout PolyteViewDepthMaterialLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<ForwardScreenSpaceReflectionConstants>(),
    shader::ShaderParameterLayoutOf<PolyteClusterListParameters>(),
    shader::ShaderParameterLayoutOf<VirtualTextureFeedbackConstants>()};

constexpr shader::ShaderTypeDesc MakePolyteViewDepthMaterial(shader::ShaderTypeName name,
                                                             uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(
        name, "/Engine/Private/BasePass/PolyteViewDepthMaterialPass.rsf", name.name, stage,
        &PolyteMaterialRasterShouldCompile,
        shader::ShaderRenderPathDeferred | shader::ShaderRenderPathDeferredLayered);
    // 깊이를 정하지 않는 엔진 기본 머티리얼은 고정 기능 래스터가 그려 이 타입이 없다.
    desc.flags |= shader::ShaderTypeDomainSpecific;
    desc.parameterLayouts = PolyteViewDepthMaterialLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc PolyteViewDepthMaterialVertexDesc =
    MakePolyteViewDepthMaterial(PolyteViewDepthMaterialVertexType, shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc PolyteViewDepthMaterialPixelDesc =
    MakePolyteViewDepthMaterial(PolyteViewDepthMaterialPixelType, shader::ShaderStagePixel);
constexpr shader::ShaderTypeDesc PolyteHitProxyMaterialPixelDesc =
    MakePolyteViewDepthMaterial(PolyteHitProxyMaterialPixelType, shader::ShaderStagePixel);
constexpr shader::ShaderTypeDesc PolyteEditorSelectionMaterialPixelDesc =
    MakePolyteViewDepthMaterial(PolyteEditorSelectionMaterialPixelType, shader::ShaderStagePixel);

// 다층 표면 base pass(LayeredSurface 8.6절 LS2c — DeferredLayered만, 기능 adaptiveSurface). 저장
// 이미지는 머티리얼에 따라 쓰지만 요구 기능은 타입 단위이므로 PS에 늘 적는다.
constexpr shader::ShaderTypeDesc MakeLayeredGBufferPass(shader::ShaderTypeName name,
                                                        StringView entry, uint32 stage,
                                                        uint32 requiredFeatures) noexcept {
    shader::ShaderTypeDesc desc = MakeStaticLightingPass(
        name, LayeredGBufferSource, entry, stage,
        &StaticLightingPassShouldCompile<&MaterialPassShouldCompile<&OpaquePassNeeded>,
                                         StaticLightingPass::GBuffer>,
        shader::ShaderRenderPathDeferredLayered);
    desc.requiredFeatures = requiredFeatures;
    desc.parameterLayouts = PolyteSurfacePassLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc LayeredGBufferVertexDesc =
    MakeLayeredGBufferPass(LayeredGBufferVertexType, "LayeredGBufferVertex",
                           shader::ShaderStageVertex, shader::ShaderFeatureAdaptiveSurface);
constexpr shader::ShaderTypeDesc LayeredGBufferPixelDesc =
    WithStaticLightingFeedback<&StaticLightingPassShouldCompile<
        &MaterialPassShouldCompile<&OpaquePassNeeded>, StaticLightingPass::GBuffer>>(
        MakeLayeredGBufferPass(
            LayeredGBufferPixelType, "LayeredGBufferPixel", shader::ShaderStagePixel,
            shader::ShaderFeatureAdaptiveSurface | shader::ShaderFeaturePixelStorage));
constexpr shader::ShaderTypeDesc DepthPositionOnlyVertexDesc =
    MakeEngineMeshPass(DepthPositionOnlyVertexType, PositionOnlyDepthSource,
                       "DepthPositionOnlyVertex", shader::ShaderStageVertex);
// velocity는 메시 다섯만이다(지형은 velocity pass에 없다 — 45.2.6절).
constexpr shader::ShaderTypeDesc MakeVelocityPass(shader::ShaderTypeName name, StringView entry,
                                                  uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = MakeEngineMeshPass(name, VelocitySource, entry, stage);
    desc.shouldCompile = &MeshVertexInputOnly;
    return desc;
}

constexpr shader::ShaderTypeDesc VelocityPositionOnlyVertexDesc = MakeVelocityPass(
    VelocityPositionOnlyVertexType, "VelocityPositionOnlyVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc VelocityPositionOnlyPixelDesc = MakeVelocityPass(
    VelocityPositionOnlyPixelType, "VelocityPositionOnlyPixel", shader::ShaderStagePixel);

// 기본 머티리얼은 다른 pass처럼 늘 컴파일하고(쿠킹의 완결 검사), 나머지는 velocity를 바꿀
// 때만이다(Docs/Design/Polyte 6.1.2절·6.2.5절).
bool PolyteVelocityShouldCompile(Span<const uint8> traitsBytes) noexcept {
    material::MaterialShaderTraitsFixed traits;
    return ReadTraits(traitsBytes, traits) &&
           (traits.engineDefaultMaterial ||
            PolyteMaterialVelocityNeeded(
                MaterialTraitsForVertexInput(traits, PolyteVertexInputName.hash)));
}

// 머티리얼 velocity의 거르기다(53.5절 FU5·54.6절 TS5a): 메시와 입자 정점 입력만이다(지형은
// velocity pass에 없다).
bool VelocityMaterialShouldCompile(Span<const uint8> traitsBytes,
                                   shader::VertexInputTypeId vertexInputType, uint32 permutationId,
                                   const shader::ShaderFormatFacts& format) noexcept {
    if (vertexInputType == PolyteVertexInputName.hash &&
        !PolyteVelocityShouldCompile(traitsBytes)) {
        return false;
    }

    return (IsMeshVertexInput(vertexInputType) || IsParticleVertexInput(vertexInputType) ||
            vertexInputType == PolyteVertexInputName.hash) &&
           MaterialPassShouldCompile<&VelocityMaterialNeeded>(traitsBytes, vertexInputType,
                                                              permutationId, format);
}

constexpr shader::ShaderTypeDesc MakeVelocityMaterialPass(shader::ShaderTypeName name,
                                                          StringView entry, uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(name, VelocityMaterialSource, entry, stage,
                                                   &VelocityMaterialShouldCompile, 0);
    desc.parameterLayouts = PolyteSurfacePassLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VelocityMaterialVertexDesc = MakeVelocityMaterialPass(
    VelocityMaterialVertexType, "VelocityMaterialVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc VelocityMaterialPixelDesc = MakeVelocityMaterialPass(
    VelocityMaterialPixelType, "VelocityMaterialPixel", shader::ShaderStagePixel);
// 편집 Wireframe(42.5c절 RN6c)이다: 엔진 타입 둘(정점 입력 축)과 WPO 머티리얼 타입 둘이다.
constexpr shader::ShaderTypeDesc WireframeVertexDesc = MakeEngineMeshPass(
    WireframeVertexType, WireframeSource, "WireframeVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc WireframePixelDesc = MakeEngineMeshPass(
    WireframePixelType, WireframeSource, "WireframePixel", shader::ShaderStagePixel);
constexpr shader::ShaderTypeDesc WireframeMaterialVertexDesc = MakeMaterialPass(
    WireframeMaterialVertexType, WireframeMaterialSource, "WireframeMaterialVertex",
    shader::ShaderStageVertex, &MaterialPassShouldCompile<&WireframeMaterialNeeded>, 0);
constexpr shader::ShaderTypeDesc WireframeMaterialPixelDesc = MakeMaterialPass(
    WireframeMaterialPixelType, WireframeMaterialSource, "WireframeMaterialPixel",
    shader::ShaderStagePixel, &MaterialPassShouldCompile<&WireframeMaterialNeeded>, 0);
// 편집 Lightmap Density(Ignis 14.19.3절)다: 엔진 타입 둘과 마스크·WPO 머티리얼 타입 둘이다. 모두
// 개발 전용이고 진단 버퍼를 쓰지 않는다.
constexpr shader::ShaderTypeDesc AsViewModePass(shader::ShaderTypeDesc desc) noexcept {
    desc.flags |= shader::ShaderTypeDevelopmentOnly | shader::ShaderTypeWithoutDebugBuffer;
    return desc;
}

constexpr shader::ShaderTypeDesc LightmapDensityVertexDesc =
    AsViewModePass(MakeEngineMeshPass(LightmapDensityVertexType, LightmapDensitySource,
                                      "LightmapDensityVertex", shader::ShaderStageVertex));
constexpr shader::ShaderTypeDesc LightmapDensityPixelDesc =
    AsViewModePass(MakeEngineMeshPass(LightmapDensityPixelType, LightmapDensitySource,
                                      "LightmapDensityPixel", shader::ShaderStagePixel));
constexpr shader::ShaderTypeDesc LightmapDensityMaterialVertexDesc = AsViewModePass(
    MakeMaterialPass(LightmapDensityMaterialVertexType, LightmapDensityMaterialSource,
                     "LightmapDensityMaterialVertex", shader::ShaderStageVertex,
                     &MaterialPassShouldCompile<&LightmapDensityMaterialNeeded>, 0));
constexpr shader::ShaderTypeDesc LightmapDensityMaterialPixelDesc = AsViewModePass(MakeMaterialPass(
    LightmapDensityMaterialPixelType, LightmapDensityMaterialSource, "LightmapDensityMaterialPixel",
    shader::ShaderStagePixel, &MaterialPassShouldCompile<&LightmapDensityMaterialNeeded>, 0));
// 편집 hit proxy·선택 깊이(49.4·49.5절 SP-RN2)다: 엔진 타입 셋(정점 입력 축)과 머티리얼 타입
// 셋이다.
constexpr shader::ShaderTypeDesc HitProxyVertexDesc = MakeEngineMeshPass(
    HitProxyVertexType, HitProxySource, "HitProxyVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc HitProxyPixelDesc = MakeEngineMeshPass(
    HitProxyPixelType, HitProxySource, "HitProxyPixel", shader::ShaderStagePixel);
constexpr shader::ShaderTypeDesc EditorSelectionPixelDesc = MakeEngineMeshPass(
    EditorSelectionPixelType, HitProxySource, "EditorSelectionPixel", shader::ShaderStagePixel);
constexpr shader::ShaderTypeDesc HitProxyMaterialVertexDesc = MakeMaterialPass(
    HitProxyMaterialVertexType, HitProxyMaterialSource, "HitProxyMaterialVertex",
    shader::ShaderStageVertex, &MaterialPassShouldCompile<&HitProxyMaterialNeeded>, 0);
constexpr shader::ShaderTypeDesc HitProxyMaterialPixelDesc = MakeMaterialPass(
    HitProxyMaterialPixelType, HitProxyMaterialSource, "HitProxyMaterialPixel",
    shader::ShaderStagePixel, &MaterialPassShouldCompile<&HitProxyMaterialNeeded>, 0);
constexpr shader::ShaderTypeDesc EditorSelectionMaterialPixelDesc = MakeMaterialPass(
    EditorSelectionMaterialPixelType, HitProxyMaterialSource, "EditorSelectionMaterialPixel",
    shader::ShaderStagePixel, &MaterialPassShouldCompile<&HitProxyMaterialNeeded>, 0);

// 지형 grass map(55.7절)이다. 엔진 기본 머티리얼에는 GrassWeight 출력이 없다.
constexpr shader::ShaderTypeDesc MakeTerrainGrassPass(shader::ShaderTypeName name,
                                                      uint32 stage) noexcept {
    shader::ShaderTypeDesc desc =
        MakeMaterialPass(name, "/Engine/Private/BasePass/TerrainGrassPass.rsf", name.name, stage,
                         &MaterialPassShouldCompile<&TerrainGrassMaterialNeeded>, 0);
    desc.flags |= shader::ShaderTypeDomainSpecific;
    return desc;
}

// 런타임 가상 텍스처의 페이지를 그리는 정점 입력인가다(Docs/Design/VirtualTexture 6.3절).
bool IsVirtualTextureVertexInput(shader::VertexInputTypeId vertexInputType) noexcept {
    return vertexInputType == StaticMeshVertexInputName.hash ||
           vertexInputType == SplineMeshVertexInputName.hash ||
           vertexInputType == TerrainVertexInputName.hash;
}

bool RuntimeVirtualTexturePixelShouldCompile(Span<const uint8> traitsBytes,
                                             shader::VertexInputTypeId vertexInputType,
                                             uint32 permutationId,
                                             const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    return MaterialPassShouldCompile<&RuntimeVirtualTexturePassNeeded>(traitsBytes, vertexInputType,
                                                                       permutationId, format) &&
           ReadTraits(traitsBytes, traits) &&
           RuntimeVirtualTexturePixelNeeded(traits, permutationId);
}

constexpr shader::ShaderParameterLayout RuntimeVirtualTexturePassLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<ForwardScreenSpaceReflectionConstants>(),
    shader::ShaderParameterLayoutOf<RuntimeVirtualTexturePassConstants>()};

// 셰이더는 저장 이미지를 쓰지 않는다. 가상 텍스처를 읽을 수 없는 형식(VTD14)에서 굽지 않으려고
// 요구한다.
constexpr shader::ShaderTypeDesc
MakeRuntimeVirtualTexturePass(shader::ShaderTypeName name, uint32 stage,
                              shader::ShaderMaterialShouldCompileFunction filter) noexcept {
    shader::ShaderTypeDesc desc =
        MakeMaterialPass(name, "/Engine/Private/VirtualTexture/RuntimeVirtualTexturePass.rsf",
                         name.name, stage, filter, 0);
    desc.requiredFeatures = shader::ShaderFeaturePixelStorage;
    desc.parameterLayouts = RuntimeVirtualTexturePassLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc MakeRuntimeVirtualTexturePixelPass() noexcept {
    shader::ShaderTypeDesc desc =
        MakeRuntimeVirtualTexturePass(RuntimeVirtualTexturePixelType, shader::ShaderStagePixel,
                                      &RuntimeVirtualTexturePixelShouldCompile);
    desc.permutation.dimensions = virtual_texture::OutputDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc RuntimeVirtualTextureVertexDesc =
    MakeRuntimeVirtualTexturePass(RuntimeVirtualTextureVertexType, shader::ShaderStageVertex,
                                  &MaterialPassShouldCompile<&RuntimeVirtualTexturePassNeeded>);
constexpr shader::ShaderTypeDesc RuntimeVirtualTexturePixelDesc =
    MakeRuntimeVirtualTexturePixelPass();

constexpr shader::ShaderTypeDesc TerrainGrassVertexDesc =
    MakeTerrainGrassPass(TerrainGrassVertexType, shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc TerrainGrassPixelDesc =
    MakeTerrainGrassPass(TerrainGrassPixelType, shader::ShaderStagePixel);

// 광선이 맞은 표면의 물리 재질이다(Docs/Design/MaterialSystem 21.6절).
constexpr shader::ShaderTypeDesc MakeSurfaceMaterialTracePass(shader::ShaderTypeName name,
                                                              uint32 stage) noexcept {
    shader::ShaderTypeDesc desc =
        MakeMaterialPass(name, "/Engine/Private/BasePass/SurfaceMaterialTracePass.rsf", name.name,
                         stage, &SurfaceMaterialTraceShouldCompile, 0);
    desc.flags |= shader::ShaderTypeDomainSpecific;
    return desc;
}

constexpr shader::ShaderTypeDesc SurfaceMaterialTraceVertexDesc =
    MakeSurfaceMaterialTracePass(SurfaceMaterialTraceVertexType, shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc SurfaceMaterialTracePixelDesc =
    MakeSurfaceMaterialTracePass(SurfaceMaterialTracePixelType, shader::ShaderStagePixel);

// 머티리얼을 render target에 그리는 pass다(Docs/Design/RenderTargetTexture 7.3절).
constexpr shader::ShaderTypeDesc MakeRenderTargetQuadPass(shader::ShaderTypeName name,
                                                          uint32 stage) noexcept {
    shader::ShaderTypeDesc desc =
        MakeMaterialPass(name, "/Engine/Private/BasePass/RenderTargetQuadPass.rsf", name.name,
                         stage, &RenderTargetQuadPassShouldCompile, 0);
    desc.flags |= shader::ShaderTypeDomainSpecific;
    return desc;
}

constexpr shader::ShaderTypeDesc RenderTargetQuadVertexDesc =
    MakeRenderTargetQuadPass(RenderTargetQuadVertexType, shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc RenderTargetQuadPixelDesc =
    MakeRenderTargetQuadPass(RenderTargetQuadPixelType, shader::ShaderStagePixel);

// 그림자 depth 타입(26.6절 RS3b): 메시 pass 파라미터 넷 + ShadowDepth다.
constexpr shader::ShaderParameterLayout ShadowPassLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<ShadowDepthConstants>()};
// 머티리얼 타입은 가상 그림자의 풀에도 그린다(Docs/Design/VirtualShadows 5.6절).
constexpr shader::ShaderParameterLayout ShadowMaterialLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<ShadowDepthConstants>(),
    shader::ShaderParameterLayoutOf<VirtualShadowDrawParameters>()};

constexpr shader::ShaderTypeDesc ShadowMaterialPass(shader::ShaderTypeName name, StringView entry,
                                                    uint32 stage) noexcept {
    shader::ShaderTypeDesc desc =
        MakeMaterialPass(name, ShadowDepthMaterialSource, entry, stage,
                         &MaterialPassShouldCompile<&ShadowDepthMaterialNeeded>, 0);
    desc.parameterLayouts = ShadowMaterialLayouts;
    if (stage == shader::ShaderStagePixel) {
        desc.materialFeatures = &ShadowMaterialFeatures;
    }

    return desc;
}

constexpr shader::ShaderTypeDesc ShadowEnginePass(shader::ShaderTypeName name, StringView entry,
                                                  uint32 stage) noexcept {
    shader::ShaderTypeDesc desc =
        MakeEngineMeshPass(name, ShadowDepthPositionOnlySource, entry, stage);
    desc.parameterLayouts = ShadowPassLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc ShadowDepthVertexDesc =
    ShadowMaterialPass(ShadowDepthVertexType, "ShadowDepthVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc ShadowDepthPixelDesc =
    ShadowMaterialPass(ShadowDepthPixelType, "ShadowDepthPixel", shader::ShaderStagePixel);
// VoxelConeTracing 재질 voxel화 타입(36.4b절 VC4a): 메시 pass 파라미터 넷 + VoxelMaterial이다.
// 불투명· 마스크 Surface 머티리얼(기본 머티리얼 포함)이 컴파일한다.
constexpr shader::ShaderParameterLayout VoxelMaterialPassLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<VoxelMaterialConstants>()};

// 입자(53.13절)와 스플라인 메시(56.7절)는 재질 voxel화에 넣지 않는다.
bool VoxelMaterialShouldCompile(Span<const uint8> traitsBytes,
                                shader::VertexInputTypeId vertexInputType, uint32 permutationId,
                                const shader::ShaderFormatFacts& format) noexcept {
    return IsVoxelizedVertexInput(vertexInputType) &&
           MaterialPassShouldCompile<&OpaquePassNeeded>(traitsBytes, vertexInputType, permutationId,
                                                        format);
}

constexpr shader::ShaderTypeDesc VoxelMaterialPass(shader::ShaderTypeName name, StringView entry,
                                                   uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(name, VoxelizeMaterialSource, entry, stage,
                                                   &VoxelMaterialShouldCompile, 0);
    desc.parameterLayouts = VoxelMaterialPassLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VoxelMaterialVertexDesc =
    VoxelMaterialPass(VoxelMaterialVertexType, "VoxelMaterialVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc VoxelMaterialPixelDesc =
    VoxelMaterialPass(VoxelMaterialPixelType, "VoxelMaterialPixel", shader::ShaderStagePixel);

// 카드를 갖는 정점 입력이다: 정적 메시와 지형(37.5s절 4).
constexpr bool IsRadiaCardVertexInput(uint64 vertexInputType) noexcept {
    return vertexInputType == StaticMeshVertexInputName.hash ||
           vertexInputType == TerrainVertexInputName.hash;
}

// Radia 카드 캡처(37.5g절 3.1)의 거르기다. OpenGL에는 Radia가 없다.
bool RadiaCardCaptureShouldCompile(Span<const uint8> traitsBytes,
                                   shader::VertexInputTypeId vertexInputType, uint32 permutationId,
                                   const shader::ShaderFormatFacts& format) noexcept {
    return format.backend != shader::ShaderBackend::OpenGL &&
           IsRadiaCardVertexInput(vertexInputType) &&
           MaterialPassShouldCompile<&OpaquePassNeeded>(traitsBytes, vertexInputType, permutationId,
                                                        format);
}

constexpr bool IsRayDeformVertexInput(uint64 vertexInputType) noexcept {
    return IsMeshVertexInput(vertexInputType) || vertexInputType == TerrainVertexInputName.hash;
}

// 광선 추적 장면의 움직이는 정점(Docs/Design/RayScene 4.7절)의 거르기다. WPO가 없는 머티리얼의
// 섹션은 엔진 기본 머티리얼의 셰이더로 skin, 곡선, 지형 높이만 계산한다. 메시 정점 입력 다섯과
// 지형이다.
bool RayVertexDeformShouldCompile(Span<const uint8> traitsBytes,
                                  shader::VertexInputTypeId vertexInputType, uint32 permutationId,
                                  const shader::ShaderFormatFacts& format) noexcept {
    return IsRayDeformVertexInput(vertexInputType) &&
           MaterialPassShouldCompile<&RayVertexDeformNeeded>(traitsBytes, vertexInputType,
                                                             permutationId, format);
}

constexpr shader::ShaderTypeDesc MakeRayVertexDeform() noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(
        RayVertexDeformComputeType, "/Engine/Private/RayTracing/RayVertexDeform.rsf",
        "RayVertexDeformCompute", shader::ShaderStageCompute, &RayVertexDeformShouldCompile, 0);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureRayQuery;
    return desc;
}

constexpr shader::ShaderTypeDesc RayVertexDeformComputeDesc = MakeRayVertexDeform();

// skinned 메시의 마스크도 StaticMesh 정점 입력으로 읽는다.
constexpr bool IsRayOpacityVertexInput(uint64 vertexInputType) noexcept {
    return vertexInputType == StaticMeshVertexInputName.hash ||
           vertexInputType == TerrainVertexInputName.hash;
}

// 마스크의 불투명도 테이블(Docs/Design/RayScene 8.2.3절)과 반투명의 투과 테이블(10.13.4절)의
// 거르기다.
bool RayOpacityShouldCompile(Span<const uint8> traitsBytes,
                             shader::VertexInputTypeId vertexInputType, uint32 permutationId,
                             const shader::ShaderFormatFacts& format) noexcept {
    if (!IsRayOpacityVertexInput(vertexInputType)) {
        return false;
    }

    return MaterialPassShouldCompile<&RayOpacityNeeded>(traitsBytes, vertexInputType, permutationId,
                                                        format) ||
           (format.rayHitMaterials && MaterialPassShouldCompile<&RayTransmissionNeeded>(
                                          traitsBytes, vertexInputType, permutationId, format));
}

constexpr shader::ShaderTypeDesc MakeRayOpacity() noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(
        RayOpacityComputeType, "/Engine/Private/RayTracing/RayOpacity.rsf", "RayOpacityCompute",
        shader::ShaderStageCompute, &RayOpacityShouldCompile, 0);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureRayQuery;
    return desc;
}

constexpr shader::ShaderTypeDesc RayOpacityComputeDesc = MakeRayOpacity();

// 히트에서 표면을 구하는 CS(Docs/Design/RayScene 8.3.3절)의 거르기다. 프로젝트가 켠 쿠킹에만 있다.
bool RayHitSurfaceShouldCompile(Span<const uint8> traitsBytes,
                                shader::VertexInputTypeId vertexInputType, uint32 permutationId,
                                const shader::ShaderFormatFacts& format) noexcept {
    return format.rayHitMaterials && IsRayDeformVertexInput(vertexInputType) &&
           MaterialPassShouldCompile<&RayHitSurfaceNeeded>(traitsBytes, vertexInputType,
                                                           permutationId, format);
}

constexpr shader::ShaderTypeDesc MakeRayHitSurface() noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(
        RayHitSurfaceComputeType, "/Engine/Private/RayTracing/RayHitSurface.rsf",
        "RayHitSurfaceCompute", shader::ShaderStageCompute, &RayHitSurfaceShouldCompile, 0);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureRayQuery;
    return desc;
}

constexpr shader::ShaderTypeDesc RayHitSurfaceComputeDesc = MakeRayHitSurface();

constexpr char RadiaCardCaptureSource[] = "/Engine/Private/Radia/RadiaCardCapture.rsf";
constexpr shader::ShaderTypeDesc RadiaCardCaptureVertexDesc =
    MakeMaterialPass(RadiaCardCaptureVertexType, RadiaCardCaptureSource, "RadiaCardCaptureVertex",
                     shader::ShaderStageVertex, &RadiaCardCaptureShouldCompile, 0);
constexpr shader::ShaderTypeDesc RadiaCardCapturePixelDesc =
    WithVirtualTextureFeedback<&RadiaCardCaptureShouldCompile>(
        MakeMaterialPass(RadiaCardCapturePixelType, RadiaCardCaptureSource, "RadiaCardCapturePixel",
                         shader::ShaderStagePixel, &RadiaCardCaptureShouldCompile, 0));

// 정점 입력 Polyte의 카드 캡처다(Docs/Design/Polyte 5.8.4절). 불투명과 마스크 머티리얼이면 늘 있다.
bool PolyteRadiaCardShouldCompile(Span<const uint8> traitsBytes,
                                  shader::VertexInputTypeId vertexInputType, uint32 permutationId,
                                  const shader::ShaderFormatFacts& format) noexcept {
    return vertexInputType == PolyteVertexInputName.hash &&
           MaterialPassShouldCompile<&OpaquePassNeeded>(traitsBytes, vertexInputType, permutationId,
                                                        format);
}

constexpr shader::ShaderTypeDesc MakePolyteRadiaCard(shader::ShaderTypeName name,
                                                     uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(
        name, "/Engine/Private/Radia/PolyteRadiaCardCapture.rsf", name.name, stage,
        &PolyteRadiaCardShouldCompile,
        shader::ShaderRenderPathDeferred | shader::ShaderRenderPathDeferredLayered);
    desc.parameterLayouts = PolyteViewDepthMaterialLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc PolyteRadiaCardVertexDesc =
    MakePolyteRadiaCard(PolyteRadiaCardVertexType, shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc PolyteRadiaCardPixelDesc =
    WithVirtualTextureFeedback<&PolyteRadiaCardShouldCompile>(
        MakePolyteRadiaCard(PolyteRadiaCardPixelType, shader::ShaderStagePixel));

// 앞층 반사의 표면(37.5r절 4.1)의 거르기다. OpenGL에는 Radia가 없다.
bool RadiaFrontLayerShouldCompile(Span<const uint8> traitsBytes,
                                  shader::VertexInputTypeId vertexInputType, uint32 permutationId,
                                  const shader::ShaderFormatFacts& format) noexcept {
    return format.backend != shader::ShaderBackend::OpenGL &&
           MaterialPassShouldCompile<&RadiaFrontLayerPassNeeded>(traitsBytes, vertexInputType,
                                                                 permutationId, format);
}

constexpr char RadiaFrontLayerSource[] = "/Engine/Private/Radia/RadiaFrontLayer.rsf";
constexpr shader::ShaderTypeDesc RadiaFrontLayerVertexDesc = MakeMaterialPass(
    RadiaFrontLayerVertexType, RadiaFrontLayerSource, "RadiaFrontLayerVertex",
    shader::ShaderStageVertex, &RadiaFrontLayerShouldCompile, shader::DeferredShaderRenderPaths);
constexpr shader::ShaderTypeDesc RadiaFrontLayerPixelDesc = MakeMaterialPass(
    RadiaFrontLayerPixelType, RadiaFrontLayerSource, "RadiaFrontLayerPixel",
    shader::ShaderStagePixel, &RadiaFrontLayerShouldCompile, shader::DeferredShaderRenderPaths);

constexpr shader::ShaderTypeDesc ShadowDepthPositionOnlyVertexDesc = ShadowEnginePass(
    ShadowDepthPositionOnlyVertexType, "ShadowDepthPositionOnlyVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc ShadowDepthLinearPixelDesc = ShadowEnginePass(
    ShadowDepthLinearPixelType, "ShadowDepthLinearPixel", shader::ShaderStagePixel);

// 머티리얼이 필요 없는 메시를 가상 그림자의 풀에 그린다(Docs/Design/VirtualShadows 5.5절).
constexpr shader::ShaderParameterLayout VirtualShadowDepthLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<VirtualShadowDrawParameters>()};

bool VirtualShadowDepthShouldCompile(shader::VertexInputTypeId vertexInputType, uint32,
                                     const shader::ShaderFormatFacts& format) noexcept {
    return (IsMeshVertexInput(vertexInputType) || vertexInputType == TerrainVertexInputName.hash) &&
           polyte::FormatHasVirtualShadows(format);
}

constexpr shader::ShaderTypeDesc VirtualShadowDepthPass(shader::ShaderTypeName name, uint32 stage,
                                                        uint32 features) noexcept {
    shader::ShaderTypeDesc desc = MakeEngineMeshPass(
        name, "/Engine/Private/VirtualShadow/VirtualShadowDepth.rsf", name.name, stage);
    desc.shouldCompile = &VirtualShadowDepthShouldCompile;
    desc.requiredFeatures = features;
    desc.parameterLayouts = VirtualShadowDepthLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VirtualShadowDepthVertexDesc =
    VirtualShadowDepthPass(VirtualShadowDepthVertexType, shader::ShaderStageVertex, 0);
constexpr shader::ShaderTypeDesc VirtualShadowDepthPixelDesc = VirtualShadowDepthPass(
    VirtualShadowDepthPixelType, shader::ShaderStagePixel, shader::ShaderFeaturePixelStorage);

// 그림자 캐시 복사 PS(43.5c절 BW3a)다.
constexpr shader::ShaderParameterLayout ShadowCacheCopyLayouts[] = {
    shader::ShaderParameterLayoutOf<ShadowCacheCopyConstants>(),
    shader::ShaderParameterLayoutOf<ShadowCacheCopyParameters>()};
constexpr shader::ShaderTypeDesc MakeShadowCacheCopyPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        ShadowCacheCopyPixelType, "/Engine/Private/Shadow/ShadowCacheCopy.rsf",
        "ShadowCacheCopyPixel", shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = ShadowCacheCopyLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc ShadowCacheCopyPixelDesc = MakeShadowCacheCopyPixel();

// illuminance 계 stamp PS 둘(51.4.5절 PP1e4 — GBuffer D 없는·있는 base pass 대상)이다. D 판은
// 색 대상 다섯이라 GLES(대상 넷까지 — ShaderSystem 7.2절 4항, GLES는 GBuffer D 모델을 그리지
// 않는다)에서 뺀다.
bool IlluminanceMeterStampGBufferDShouldCompile(shader::VertexInputTypeId, uint32,
                                                const shader::ShaderFormatFacts& format) noexcept {
    return format.backend != shader::ShaderBackend::OpenGL;
}

constexpr shader::ShaderParameterLayout IlluminanceMeterStampLayouts[] = {
    shader::ShaderParameterLayoutOf<IlluminanceMeterStampConstants>()};
constexpr shader::ShaderTypeDesc MakeIlluminanceMeterStampPixel(shader::ShaderTypeName name,
                                                                StringView entry,
                                                                bool gbufferD) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, "/Engine/Private/Deferred/DebugProbes.rsf", entry,
                                   shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = IlluminanceMeterStampLayouts;
    if (gbufferD) {
        desc.shouldCompile = &IlluminanceMeterStampGBufferDShouldCompile;
    }

    return desc;
}

constexpr shader::ShaderTypeDesc IlluminanceMeterStampPixelDesc = MakeIlluminanceMeterStampPixel(
    IlluminanceMeterStampPixelType, "IlluminanceMeterStampPixel", false);
constexpr shader::ShaderTypeDesc IlluminanceMeterStampGBufferDPixelDesc =
    MakeIlluminanceMeterStampPixel(IlluminanceMeterStampGBufferDPixelType,
                                   "IlluminanceMeterStampGBufferDPixel", true);

// 편집 picking 모음 CS(49.4절 SP-RN2a — 모든 형식, 단계 퍼뮤테이션)다.
constexpr shader::ShaderParameterLayout EditorPickLayouts[] = {
    shader::ShaderParameterLayoutOf<EditorPickConstants>(),
    shader::ShaderParameterLayoutOf<EditorPickParameters>()};
constexpr shader::ShaderPermutationDimension EditorPickDimensions[] = {
    shader::ShaderPermutationDimension::IntRange("EDITOR_PICK_STEP", 0, EditorPickStepCount)};
constexpr shader::ShaderTypeDesc MakeEditorPickCompute() noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(EditorPickComputeType, EditorPickSource, "EditorPickCompute",
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.permutation.dimensions = EditorPickDimensions;
    desc.parameterLayouts = EditorPickLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc EditorPickComputeDesc = MakeEditorPickCompute();

// 선택 외곽선 합성 PS(49.5절 SP-RN2b)다.
constexpr shader::ShaderParameterLayout SelectionOutlineLayouts[] = {
    shader::ShaderParameterLayoutOf<SelectionOutlineConstants>(),
    shader::ShaderParameterLayoutOf<SelectionOutlineParameters>()};
constexpr shader::ShaderTypeDesc MakeSelectionOutlinePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SelectionOutlinePixelType, SelectionOutlineSource, "SelectionOutlinePixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = SelectionOutlineLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SelectionOutlinePixelDesc = MakeSelectionOutlinePixel();

// HZB 형식 퍼뮤테이션 이름이다(HzbFormat 순서).
constexpr StringView HzbFormatNames[] = {"R16f", "R32f"};
static_assert(sizeof(HzbFormatNames) / sizeof(HzbFormatNames[0]) == HzbFormatCount,
              "HzbFormatNames must list every HzbFormat");
constexpr shader::ShaderPermutationDimension HzbBuildDimensions[] = {
    shader::ShaderPermutationDimension::Enum("HZB_FORMAT", HzbFormatNames)};

// HzbBuildCompute 거르기다: GLES 3.2 core image 형식에 r16f가 없어 GLES는 R32f만(22.9.1절).
bool HzbBuildShouldCompile(shader::VertexInputTypeId, uint32 permutation,
                           const shader::ShaderFormatFacts& format) noexcept {
    return format.backend != shader::ShaderBackend::OpenGL ||
           permutation == static_cast<uint32>(HzbFormat::R32f);
}

constexpr shader::ShaderParameterLayout HzbBuildLayouts[] = {
    shader::ShaderParameterLayoutOf<HzbBuildConstants>()};

constexpr shader::ShaderTypeDesc MakeHzbBuildCompute() noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(HzbBuildComputeType, HzbBuildSource, "HzbBuildCompute",
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.permutation.dimensions = HzbBuildDimensions;
    desc.shouldCompile = &HzbBuildShouldCompile;
    desc.parameterLayouts = HzbBuildLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HzbBuildComputeDesc = MakeHzbBuildCompute();

// light grid CS다(24.4절 RS1c2 — 퍼뮤테이션 없음, 모든 형식).
constexpr shader::ShaderParameterLayout LightGridLayouts[] = {
    shader::ShaderParameterLayoutOf<LightGridConstants>()};
constexpr shader::ShaderParameterLayout LightGridScanLayouts[] = {
    shader::ShaderParameterLayoutOf<LightGridScanConstants>()};

constexpr shader::ShaderTypeDesc MakeLightGridCompute(const shader::ShaderTypeName& type,
                                                      const char* source, const char* entry,
                                                      bool scan) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        type, source, entry, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    if (scan) {
        desc.parameterLayouts = LightGridScanLayouts;
    } else {
        desc.parameterLayouts = LightGridLayouts;
    }

    return desc;
}

constexpr shader::ShaderTypeDesc LightGridCountComputeDesc = MakeLightGridCompute(
    LightGridCountComputeType, LightGridCountSource, "LightGridCountCompute", false);
constexpr shader::ShaderTypeDesc LightGridScanGroupComputeDesc = MakeLightGridCompute(
    LightGridScanGroupComputeType, LightGridScanGroupSource, "LightGridScanGroupCompute", true);
constexpr shader::ShaderTypeDesc LightGridScanAddComputeDesc = MakeLightGridCompute(
    LightGridScanAddComputeType, LightGridScanAddSource, "LightGridScanAddCompute", true);
constexpr shader::ShaderTypeDesc LightGridWriteComputeDesc = MakeLightGridCompute(
    LightGridWriteComputeType, LightGridWriteSource, "LightGridWriteCompute", false);
constexpr shader::ShaderTypeDesc LightGridFeedbackComputeDesc = MakeLightGridCompute(
    LightGridFeedbackComputeType, LightGridFeedbackSource, "LightGridFeedbackCompute", false);

// 인스턴스 occlusion culling·간추리기·간접 인자 CS다(27.6절 RS4b — 퍼뮤테이션 없음, 모든 형식).
constexpr shader::ShaderParameterLayout InstanceCullLayouts[] = {
    shader::ShaderParameterLayoutOf<InstanceCullConstants>()};
constexpr shader::ShaderParameterLayout InstanceListLayouts[] = {
    shader::ShaderParameterLayoutOf<InstanceListConstants>()};

constexpr shader::ShaderTypeDesc MakeInstanceCompute(const shader::ShaderTypeName& type,
                                                     const char* source, const char* entry,
                                                     bool cull) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        type, source, entry, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    if (cull) {
        desc.parameterLayouts = InstanceCullLayouts;
    } else {
        desc.parameterLayouts = InstanceListLayouts;
    }

    return desc;
}

constexpr shader::ShaderTypeDesc InstanceOcclusionCullComputeDesc =
    MakeInstanceCompute(InstanceOcclusionCullComputeType, InstanceOcclusionCullSource,
                        "InstanceOcclusionCullCompute", true);
constexpr shader::ShaderTypeDesc InstanceListSelectComputeDesc = MakeInstanceCompute(
    InstanceListSelectComputeType, InstanceListSelectSource, "InstanceListSelectCompute", false);
constexpr shader::ShaderTypeDesc InstanceListWriteComputeDesc = MakeInstanceCompute(
    InstanceListWriteComputeType, InstanceListWriteSource, "InstanceListWriteCompute", false);
constexpr shader::ShaderTypeDesc IndirectArgsBuildComputeDesc = MakeInstanceCompute(
    IndirectArgsBuildComputeType, IndirectArgsBuildSource, "IndirectArgsBuildCompute", false);

// morph gather CS다(38.5c절 RS12c — 퍼뮤테이션 없음, 모든 형식).
constexpr shader::ShaderParameterLayout MorphGatherLayouts[] = {
    shader::ShaderParameterLayoutOf<MorphGatherConstants>()};

constexpr shader::ShaderTypeDesc MakeMorphGatherCompute() noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(MorphGatherComputeType, MorphGatherSource, "MorphGatherCompute",
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = MorphGatherLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc MorphGatherComputeDesc = MakeMorphGatherCompute();

// 천 변형 CS다(38.5e절 RS12e — 퍼뮤테이션 없음, 모든 형식).
constexpr shader::ShaderParameterLayout ClothDeformLayouts[] = {
    shader::ShaderParameterLayoutOf<ClothDeformConstants>()};

constexpr shader::ShaderTypeDesc MakeClothDeformCompute() noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(ClothDeformComputeType, ClothDeformSource, "ClothDeformCompute",
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = ClothDeformLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc ClothDeformComputeDesc = MakeClothDeformCompute();

// 볼륨 안개 CS 셋(40.5b절 VF2 — 퍼뮤테이션 없음, 모든 경로)이다. LightScattering의 구름 그림자
// 표본 값(44.5d절 VC4b4)은 상수 slot이 아니라 파라미터 구조체의 buffer다(GLES uniform 상한).
constexpr shader::ShaderParameterLayout VolumetricFogLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricFogParameters>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>()};

constexpr shader::ShaderTypeDesc MakeVolumetricFogCompute(shader::ShaderTypeName name) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, VolumetricFogSource, name.name, shader::ShaderStageCompute,
                                   shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = VolumetricFogLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VolumetricFogConservativeDepthComputeDesc =
    MakeVolumetricFogCompute(VolumetricFogConservativeDepthComputeType);
constexpr shader::ShaderTypeDesc VolumetricFogMaterialSetupComputeDesc =
    MakeVolumetricFogCompute(VolumetricFogMaterialSetupComputeType);
constexpr shader::ShaderTypeDesc VolumetricFogLightScatteringComputeDesc =
    MakeVolumetricFogCompute(VolumetricFogLightScatteringComputeType);
constexpr shader::ShaderTypeDesc VolumetricFogFinalIntegrationComputeDesc =
    MakeVolumetricFogCompute(VolumetricFogFinalIntegrationComputeType);

// 단순 요소 VS·PS다(39.5a절 RS13a — 모든 경로, PS는 출력 부호화·sprite 텍스처·hit proxy Bool 차원 —
// 39.5c절 RS13c·49.8절 SP-RN2c).
constexpr shader::ShaderPermutationDimension SimpleElementDimensions[] = {
    shader::ShaderPermutationDimension::Bool("SIMPLE_ELEMENT_LINEAR_OUTPUT"),
    shader::ShaderPermutationDimension::Bool("SIMPLE_ELEMENT_TEXTURED"),
    shader::ShaderPermutationDimension::Bool("SIMPLE_ELEMENT_HIT_PROXY")};

// hit proxy 그림은 id byte를 그대로 쓰므로 선형 출력과 겹치지 않는다.
bool SimpleElementPixelShouldCompile(shader::VertexInputTypeId, uint32 permutation,
                                     const shader::ShaderFormatFacts&) noexcept {
    return (permutation & SimpleElementHitProxyPermutationBit) == 0 ||
           (permutation & SimpleElementLinearOutputPermutation) == 0;
}

constexpr shader::ShaderTypeDesc SimpleElementVertexDesc =
    shader::MakeShaderTypeDesc(SimpleElementVertexType, SimpleElementSource, "SimpleElementVertex",
                               shader::ShaderStageVertex, shader::ShaderTypeOwner::Engine);

constexpr shader::ShaderTypeDesc MakeSimpleElementPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SimpleElementPixelType, SimpleElementSource, "SimpleElementPixel", shader::ShaderStagePixel,
        shader::ShaderTypeOwner::Engine);
    desc.permutation.dimensions = SimpleElementDimensions;
    desc.shouldCompile = &SimpleElementPixelShouldCompile;
    return desc;
}

constexpr shader::ShaderTypeDesc SimpleElementPixelDesc = MakeSimpleElementPixel();

// 그룹 깊이 pass의 빈 PS다(39.5f절 — 퍼뮤테이션 없음, 모든 경로).
constexpr shader::ShaderTypeDesc SimpleElementDepthPixelDesc = shader::MakeShaderTypeDesc(
    SimpleElementDepthPixelType, SimpleElementSource, "SimpleElementDepthPixel",
    shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);

// 단순 요소 합성 PS다(39.5b절 RS13b — 모든 경로, sprite 텍스처 Bool 차원 — 39.5c절 RS13c, 그룹
// 깊이 Bool 차원 — 39.5f절).
constexpr shader::ShaderParameterLayout SimpleElementCompositeLayouts[] = {
    shader::ShaderParameterLayoutOf<SimpleElementCompositeConstants>()};
constexpr shader::ShaderPermutationDimension SimpleElementCompositeDimensions[] = {
    shader::ShaderPermutationDimension::Bool("SIMPLE_ELEMENT_TEXTURED"),
    shader::ShaderPermutationDimension::Bool("SIMPLE_ELEMENT_GROUP_DEPTH")};

constexpr shader::ShaderTypeDesc MakeSimpleElementCompositePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SimpleElementCompositePixelType, SimpleElementCompositeSource,
        "SimpleElementCompositePixel", shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = SimpleElementCompositeLayouts;
    desc.permutation.dimensions = SimpleElementCompositeDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc SimpleElementCompositePixelDesc =
    MakeSimpleElementCompositePixel();

// Deferred 조명 PS다(25.4절 RS2b — 정점 입력 축 없음, 렌더 경로 Deferred일 때만). 구름 그림자
// 표본(44.5d절 VC4b3)은 CloudShadowSampling을 읽는다.
constexpr shader::ShaderParameterLayout DeferredLightingLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<DeferredLightingParameters>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>()};

// ClearCoat 아래 법선 차원이다(32.4절 RS9a2 — 엔진 라이브러리는 프로젝트 없이 쿠킹되므로 두 값을 다
// 컴파일하고 렌더러가 프로젝트 설정으로 고른다).
constexpr shader::ShaderPermutationDimension DeferredLightingDimensions[] = {
    shader::ShaderPermutationDimension::Bool("CLEAR_COAT_BOTTOM_NORMAL"),
    shader::ShaderPermutationDimension::Bool("IRIS_NORMAL")};
// Toon 전용 차원(ToonShading 6.2·6.3절)은 뒤에 붙어 앞 비트를 바꾸지 않는다.
constexpr shader::ShaderPermutationDimension DeferredToonLightingDimensions[] = {
    shader::ShaderPermutationDimension::Bool("CLEAR_COAT_BOTTOM_NORMAL"),
    shader::ShaderPermutationDimension::Bool("IRIS_NORMAL"),
    shader::ShaderPermutationDimension::Bool("TOON_UNIFIED_DIFFUSE")};
constexpr shader::ShaderPermutationDimension ReflectionEnvironmentToonDimensions[] = {
    shader::ShaderPermutationDimension::Bool("CLEAR_COAT_BOTTOM_NORMAL"),
    shader::ShaderPermutationDimension::Bool("IRIS_NORMAL"),
    shader::ShaderPermutationDimension::Bool("TOON_REFLECTION_QUANTIZATION")};

constexpr shader::ShaderTypeDesc
MakeDeferredLightingPixel(shader::ShaderTypeName name,
                          const char* source = DeferredLightingSource) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = DeferredLightingLayouts;
    desc.permutation.dimensions = DeferredLightingDimensions;
    return desc;
}

// Mask 밖의 비트를 켠 퍼뮤테이션은 결과가 같아 컴파일하지 않는다(ShaderSystem 16.7절 SSD112).
template <uint32 Mask>
bool KeepsLightingPermutation(shader::VertexInputTypeId, uint32 permutationId,
                              const shader::ShaderFormatFacts&) noexcept {
    return (permutationId & ~Mask) == 0;
}

template <uint32 Mask>
constexpr shader::ShaderTypeDesc WithLightingPermutations(shader::ShaderTypeDesc desc) noexcept {
    desc.shouldCompile = &KeepsLightingPermutation<Mask>;
    return desc;
}

constexpr shader::ShaderTypeDesc DeferredLightingPixelDesc =
    MakeDeferredLightingPixel(DeferredLightingPixelType);
constexpr shader::ShaderTypeDesc DeferredDefaultLitPixelDesc =
    WithLightingPermutations<DeferredLightingPermutationMask(DeferredDefaultLitPixelType)>(
        MakeDeferredLightingPixel(DeferredDefaultLitPixelType));
// Toon 픽셀의 조명·반사 PS(ToonShading 6.5절)다.
constexpr shader::ShaderTypeDesc
MakeDeferredToonPixel(shader::ShaderTypeName name,
                      Span<const shader::ShaderPermutationDimension> dimensions) noexcept {
    shader::ShaderTypeDesc desc = MakeDeferredLightingPixel(name, DeferredToonLightingSource);
    desc.permutation.dimensions = dimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc DeferredToonLightingPixelDesc =
    WithLightingPermutations<DeferredLightingPermutationMask(DeferredToonLightingPixelType)>(
        MakeDeferredToonPixel(DeferredToonLightingPixelType, DeferredToonLightingDimensions));
constexpr shader::ShaderTypeDesc ReflectionEnvironmentToonPixelDesc =
    WithLightingPermutations<DeferredLightingPermutationMask(ReflectionEnvironmentToonPixelType)>(
        MakeDeferredToonPixel(ReflectionEnvironmentToonPixelType,
                              ReflectionEnvironmentToonDimensions));
// screen-space 반사 PS(34.2절 RS10b — Deferred만, 품질 퍼뮤테이션 1–4)다.
constexpr shader::ShaderParameterLayout ScreenSpaceReflectionLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<ScreenSpaceReflectionConstants>(),
    shader::ShaderParameterLayoutOf<ScreenSpaceReflectionParameters>()};
constexpr shader::ShaderPermutationDimension ScreenSpaceReflectionDimensions[] = {
    shader::ShaderPermutationDimension::IntRange("SSR_QUALITY", 1, 4)};

constexpr shader::ShaderTypeDesc MakeScreenSpaceReflectionsPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        ScreenSpaceReflectionsPixelType, ScreenSpaceReflectionsSource,
        "ScreenSpaceReflectionsPixel", shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = ScreenSpaceReflectionLayouts;
    desc.permutation.dimensions = ScreenSpaceReflectionDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc ScreenSpaceReflectionsPixelDesc =
    MakeScreenSpaceReflectionsPixel();
// SSR 시간 필터 PS(34.2절 RS10c — Deferred만, 퍼뮤테이션 없음)다.
constexpr shader::ShaderParameterLayout ScreenSpaceReflectionTemporalLayouts[] = {
    shader::ShaderParameterLayoutOf<ScreenSpaceReflectionTemporalConstants>(),
    shader::ShaderParameterLayoutOf<ScreenSpaceReflectionTemporalParameters>()};

constexpr shader::ShaderTypeDesc MakeScreenSpaceReflectionsTemporalPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        ScreenSpaceReflectionsTemporalPixelType, ScreenSpaceReflectionsTemporalSource,
        "ScreenSpaceReflectionsTemporalPixel", shader::ShaderStagePixel,
        shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = ScreenSpaceReflectionTemporalLayouts;
    return desc;
}

// VoxelConeTracing voxel화 CS 둘(36.2절 VC2b — 퍼뮤테이션 없음, 모든 형식)이다.
constexpr shader::ShaderParameterLayout VoxelizeLayouts[] = {
    shader::ShaderParameterLayoutOf<VoxelizeConstants>(),
    shader::ShaderParameterLayoutOf<VoxelizeParameters>()};

constexpr shader::ShaderTypeDesc MakeVoxelizeCompute(shader::ShaderTypeName name,
                                                     StringView entry) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, VoxelizeSource, entry, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = VoxelizeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VoxelClearBrickComputeDesc =
    MakeVoxelizeCompute(VoxelClearBrickComputeType, "VoxelClearBrickCompute");
constexpr shader::ShaderTypeDesc VoxelizeOpacityComputeDesc =
    MakeVoxelizeCompute(VoxelizeOpacityComputeType, "VoxelizeOpacityCompute");

// 지형 voxel화 CS(45.2.12절 TNR1d3c — 퍼뮤테이션 없음, 모든 형식)다.
constexpr shader::ShaderParameterLayout VoxelizeTerrainLayouts[] = {
    shader::ShaderParameterLayoutOf<VoxelizeTerrainConstants>(),
    shader::ShaderParameterLayoutOf<VoxelizeTerrainParameters>()};

constexpr shader::ShaderTypeDesc MakeVoxelizeTerrainCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        VoxelizeTerrainOpacityComputeType, VoxelizeTerrainSource, "VoxelizeTerrainOpacityCompute",
        shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = VoxelizeTerrainLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VoxelizeTerrainOpacityComputeDesc = MakeVoxelizeTerrainCompute();

// VoxelConeTracing voxel AO CS(36.4a절 VC3b — 퍼뮤테이션 없음, 모든 형식)다.
constexpr shader::ShaderParameterLayout VoxelAmbientOcclusionLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VoxelAmbientOcclusionConstants>(),
    shader::ShaderParameterLayoutOf<VoxelAmbientOcclusionParameters>()};

constexpr shader::ShaderTypeDesc MakeVoxelAmbientOcclusionCompute(shader::ShaderTypeName name,
                                                                  StringView entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, VoxelAmbientOcclusionSource, entry,
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = VoxelAmbientOcclusionLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VoxelAmbientOcclusionComputeDesc =
    MakeVoxelAmbientOcclusionCompute(VoxelAmbientOcclusionComputeType,
                                     "VoxelAmbientOcclusionCompute");
constexpr shader::ShaderTypeDesc VoxelAmbientOcclusionUpsampleComputeDesc =
    MakeVoxelAmbientOcclusionCompute(VoxelAmbientOcclusionUpsampleComputeType,
                                     "VoxelAmbientOcclusionUpsampleCompute");

// 재질 모으기 CS(36.4b절 VC4a — 퍼뮤테이션 없음, 모든 형식)다.
constexpr shader::ShaderParameterLayout VoxelGatherMaterialLayouts[] = {
    shader::ShaderParameterLayoutOf<VoxelGatherConstants>(),
    shader::ShaderParameterLayoutOf<VoxelGatherParameters>()};

constexpr shader::ShaderTypeDesc MakeVoxelGatherMaterialCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        VoxelGatherMaterialComputeType, VoxelGatherMaterialSource, "VoxelGatherMaterialCompute",
        shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = VoxelGatherMaterialLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VoxelGatherMaterialComputeDesc = MakeVoxelGatherMaterialCompute();

// 직접광 주입 CS(36.4b절 VC4b — 퍼뮤테이션 없음, 모든 형식)다.
constexpr shader::ShaderParameterLayout VoxelInjectLightLayouts[] = {
    shader::ShaderParameterLayoutOf<VoxelInjectConstants>(),
    shader::ShaderParameterLayoutOf<VoxelInjectParameters>()};

constexpr shader::ShaderTypeDesc MakeVoxelInjectLightCompute(shader::ShaderTypeName name,
                                                             StringView entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, VoxelInjectLightSource, entry, shader::ShaderStageCompute,
                                   shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = VoxelInjectLightLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VoxelInjectLightComputeDesc =
    MakeVoxelInjectLightCompute(VoxelInjectLightComputeType, "VoxelInjectLightCompute");
constexpr shader::ShaderTypeDesc VoxelBounceComputeDesc =
    MakeVoxelInjectLightCompute(VoxelBounceComputeType, "VoxelBounceCompute");

// 6방향 축소 CS(36.6d절 BW5d — 퍼뮤테이션 없음, 모든 형식)다.
constexpr shader::ShaderParameterLayout VoxelReduceDirectionalLayouts[] = {
    shader::ShaderParameterLayoutOf<VoxelReduceConstants>(),
    shader::ShaderParameterLayoutOf<VoxelReduceParameters>()};

constexpr shader::ShaderTypeDesc MakeVoxelReduceDirectionalCompute() noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(VoxelReduceDirectionalComputeType, VoxelReduceDirectionalSource,
                                   "VoxelReduceDirectionalCompute", shader::ShaderStageCompute,
                                   shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = VoxelReduceDirectionalLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VoxelReduceDirectionalComputeDesc =
    MakeVoxelReduceDirectionalCompute();

constexpr shader::ShaderTypeDesc ScreenSpaceReflectionsTemporalPixelDesc =
    MakeScreenSpaceReflectionsTemporalPixel();

// 반사 합성 PS(34.2절 RS10a — 같은 원문·파라미터·퍼뮤테이션)다.
constexpr shader::ShaderTypeDesc ReflectionEnvironmentPixelDesc =
    MakeDeferredLightingPixel(ReflectionEnvironmentPixelType);

// 물 반사 합성 PS(32.13절 RS9d3c — Deferred 경로만)다.
constexpr shader::ShaderParameterLayout SingleLayerWaterCompositeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SingleLayerWaterCompositeParameters>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>()};

constexpr shader::ShaderTypeDesc MakeSingleLayerWaterCompositePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SingleLayerWaterCompositePixelType, SingleLayerWaterCompositeSource,
        "SingleLayerWaterCompositePixel", shader::ShaderStagePixel,
        shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = SingleLayerWaterCompositeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SingleLayerWaterCompositePixelDesc =
    MakeSingleLayerWaterCompositePixel();

// rect light atlas 채우기·필터 PS(32.14.5절 RS9e2c — 두 경로, 퍼뮤테이션 없음)다.
constexpr shader::ShaderParameterLayout RectLightAtlasLayouts[] = {
    shader::ShaderParameterLayoutOf<RectLightAtlasConstants>(),
    shader::ShaderParameterLayoutOf<RectLightAtlasParameters>()};

constexpr shader::ShaderTypeDesc MakeRectLightAtlasPixel(shader::ShaderTypeName name,
                                                         const char* entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, RectLightAtlasSource, entry, shader::ShaderStagePixel,
                                   shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = RectLightAtlasLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc RectLightAtlasFillPixelDesc =
    MakeRectLightAtlasPixel(RectLightAtlasFillPixelType, "RectLightAtlasFillPixel");
constexpr shader::ShaderTypeDesc RectLightAtlasFilterPixelDesc =
    MakeRectLightAtlasPixel(RectLightAtlasFilterPixelType, "RectLightAtlasFilterPixel");

// 광원 profile atlas 채우기 PS(32.14.6절 RS9e3 — 두 경로, 퍼뮤테이션 없음)다.
constexpr shader::ShaderParameterLayout LightProfileAtlasLayouts[] = {
    shader::ShaderParameterLayoutOf<LightProfileAtlasConstants>(),
    shader::ShaderParameterLayoutOf<LightProfileAtlasParameters>()};

constexpr shader::ShaderTypeDesc MakeLightProfileAtlasPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        LightProfileAtlasFillPixelType, LightProfileAtlasSource, "LightProfileAtlasFillPixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = LightProfileAtlasLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc LightProfileAtlasFillPixelDesc = MakeLightProfileAtlasPixel();

// toon profile atlas 채우기 PS(Docs/Design/ToonShading 5절 — 두 경로, 퍼뮤테이션 없음)다.
constexpr shader::ShaderParameterLayout ToonProfileAtlasLayouts[] = {
    shader::ShaderParameterLayoutOf<ToonProfileAtlasConstants>(),
    shader::ShaderParameterLayoutOf<ToonProfileAtlasParameters>()};

constexpr shader::ShaderTypeDesc MakeToonProfileAtlasPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        ToonProfileAtlasFillPixelType, ToonProfileAtlasSource, "ToonProfileAtlasFillPixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = ToonProfileAtlasLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc ToonProfileAtlasFillPixelDesc = MakeToonProfileAtlasPixel();

// specular profile atlas 채우기 PS(Docs/Design/LayeredSurface 12.3절 — 두 경로, 퍼뮤테이션 없음)다.
constexpr shader::ShaderParameterLayout SpecularProfileAtlasLayouts[] = {
    shader::ShaderParameterLayoutOf<SpecularProfileAtlasConstants>(),
    shader::ShaderParameterLayoutOf<SpecularProfileAtlasParameters>()};

constexpr shader::ShaderTypeDesc MakeSpecularProfileAtlasPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SpecularProfileAtlasFillPixelType, SpecularProfileAtlasSource,
        "SpecularProfileAtlasFillPixel", shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = SpecularProfileAtlasLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SpecularProfileAtlasFillPixelDesc =
    MakeSpecularProfileAtlasPixel();

// SubsurfaceProfile 재합성 PS다(32.6.13절 RS9b2b·32.8.5절 RS9b3c — 정점 입력 축·퍼뮤테이션 없음,
// 모드는 draw 상수, 렌더 경로 Deferred일 때만).
constexpr shader::ShaderParameterLayout SubsurfaceRecombineLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SubsurfaceRecombineConstants>(),
    shader::ShaderParameterLayoutOf<SubsurfaceRecombineParameters>()};

constexpr shader::ShaderTypeDesc MakeSubsurfaceRecombinePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SubsurfaceRecombinePixelType, SubsurfaceRecombineSource, "SubsurfaceRecombinePixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = SubsurfaceRecombineLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SubsurfaceRecombinePixelDesc = MakeSubsurfaceRecombinePixel();

// 화면 공간 산란 타일 분류 CS 둘이다(32.8.3절 RS9b3a — 렌더 경로 Deferred일 때만, 퍼뮤테이션 없음).
constexpr shader::ShaderParameterLayout SubsurfaceTileLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SubsurfaceTileConstants>(),
    shader::ShaderParameterLayoutOf<SubsurfaceTileParameters>()};

constexpr shader::ShaderTypeDesc MakeSubsurfaceTileCompute(shader::ShaderTypeName name,
                                                           StringView source,
                                                           StringView entry) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, entry, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = SubsurfaceTileLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SubsurfaceTileMarkComputeDesc = MakeSubsurfaceTileCompute(
    SubsurfaceTileMarkComputeType, SubsurfaceTileMarkSource, "SubsurfaceTileMarkCompute");
constexpr shader::ShaderTypeDesc SubsurfaceTileListComputeDesc = MakeSubsurfaceTileCompute(
    SubsurfaceTileListComputeType, SubsurfaceTileListSource, "SubsurfaceTileListCompute");
constexpr shader::ShaderTypeDesc SubsurfaceTileTypeListComputeDesc = MakeSubsurfaceTileCompute(
    SubsurfaceTileTypeListComputeType, SubsurfaceTileListSource, "SubsurfaceTileTypeListCompute");

// 화면 공간 산란 setup·분리형 CS 둘이다(32.8.4절 RS9b3b — 렌더 경로 Deferred일 때만, 퍼뮤테이션
// 없음).
constexpr shader::ShaderParameterLayout SubsurfaceSeparableLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SubsurfaceSeparableConstants>(),
    shader::ShaderParameterLayoutOf<SubsurfaceSeparableParameters>()};

constexpr shader::ShaderTypeDesc MakeSubsurfaceSeparableCompute(shader::ShaderTypeName name,
                                                                StringView entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, SubsurfaceSeparableSource, entry,
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = SubsurfaceSeparableLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SubsurfaceSetupComputeDesc =
    MakeSubsurfaceSeparableCompute(SubsurfaceSetupComputeType, "SubsurfaceSetupCompute");
constexpr shader::ShaderTypeDesc SubsurfaceSeparableComputeDesc =
    MakeSubsurfaceSeparableCompute(SubsurfaceSeparableComputeType, "SubsurfaceSeparableCompute");
constexpr shader::ShaderTypeDesc SubsurfaceBurleySetupComputeDesc = MakeSubsurfaceSeparableCompute(
    SubsurfaceBurleySetupComputeType, "SubsurfaceBurleySetupCompute");

// 화면 공간 산란 Burley AFIS CS 넷이다(32.9절 RS9b4 — 렌더 경로 Deferred일 때만, 퍼뮤테이션 없음).
constexpr shader::ShaderParameterLayout SubsurfaceBurleyLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SubsurfaceBurleyConstants>(),
    shader::ShaderParameterLayoutOf<SubsurfaceBurleyPassParameters>()};

constexpr shader::ShaderTypeDesc MakeSubsurfaceBurleyCompute(shader::ShaderTypeName name,
                                                             StringView entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, SubsurfaceBurleySource, entry, shader::ShaderStageCompute,
                                   shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = SubsurfaceBurleyLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SubsurfaceBurleyProfileIdClearComputeDesc =
    MakeSubsurfaceBurleyCompute(SubsurfaceBurleyProfileIdClearComputeType,
                                "SubsurfaceBurleyProfileIdClearCompute");
constexpr shader::ShaderTypeDesc SubsurfaceBurleyMipComputeDesc =
    MakeSubsurfaceBurleyCompute(SubsurfaceBurleyMipComputeType, "SubsurfaceBurleyMipCompute");
constexpr shader::ShaderTypeDesc SubsurfaceBurleySampleComputeDesc =
    MakeSubsurfaceBurleyCompute(SubsurfaceBurleySampleComputeType, "SubsurfaceBurleySampleCompute");
constexpr shader::ShaderTypeDesc SubsurfaceBurleyVarianceComputeDesc = MakeSubsurfaceBurleyCompute(
    SubsurfaceBurleyVarianceComputeType, "SubsurfaceBurleyVarianceCompute");

// 화면 AO CS 둘이다(30.4절 RS7c1 — 정점 입력 축·퍼뮤테이션 없음, 렌더 경로 Deferred일 때만).
constexpr shader::ShaderParameterLayout AmbientOcclusionSetupLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<AmbientOcclusionSetupConstants>(),
    shader::ShaderParameterLayoutOf<AmbientOcclusionParameters>()};
constexpr shader::ShaderParameterLayout AmbientOcclusionPassLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<AmbientOcclusionPassConstants>(),
    shader::ShaderParameterLayoutOf<AmbientOcclusionParameters>()};

constexpr shader::ShaderTypeDesc
MakeAmbientOcclusionCompute(shader::ShaderTypeName name, StringView source, StringView entry,
                            Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, entry, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = layouts;
    return desc;
}

constexpr shader::ShaderTypeDesc AmbientOcclusionSetupComputeDesc =
    MakeAmbientOcclusionCompute(AmbientOcclusionSetupComputeType, AmbientOcclusionSetupSource,
                                "AmbientOcclusionSetupCompute", AmbientOcclusionSetupLayouts);
constexpr shader::ShaderTypeDesc AmbientOcclusionComputeDesc =
    MakeAmbientOcclusionCompute(AmbientOcclusionComputeType, AmbientOcclusionSource,
                                "AmbientOcclusionCompute", AmbientOcclusionPassLayouts);

// Deferred GTAO CS 셋이다(30.4절 RS7c3 — 같은 원문·상수·자원).
constexpr shader::ShaderParameterLayout GroundTruthOcclusionLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<GroundTruthOcclusionConstants>(),
    shader::ShaderParameterLayoutOf<AmbientOcclusionParameters>()};
constexpr shader::ShaderTypeDesc GtaoCombinedComputeDesc =
    MakeAmbientOcclusionCompute(GtaoCombinedComputeType, GroundTruthOcclusionSource,
                                "GtaoCombinedCompute", GroundTruthOcclusionLayouts);
constexpr shader::ShaderTypeDesc GtaoSpatialFilterComputeDesc =
    MakeAmbientOcclusionCompute(GtaoSpatialFilterComputeType, GroundTruthOcclusionSource,
                                "GtaoSpatialFilterCompute", GroundTruthOcclusionLayouts);
constexpr shader::ShaderTypeDesc GtaoUpsampleComputeDesc =
    MakeAmbientOcclusionCompute(GtaoUpsampleComputeType, GroundTruthOcclusionSource,
                                "GtaoUpsampleCompute", GroundTruthOcclusionLayouts);
// 시간 필터(RS7c3b)는 상수 묶음이 달라 원문을 나눈다.
constexpr shader::ShaderParameterLayout GtaoTemporalLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<GtaoTemporalConstants>(),
    shader::ShaderParameterLayoutOf<AmbientOcclusionParameters>()};
constexpr shader::ShaderTypeDesc GtaoTemporalFilterComputeDesc =
    MakeAmbientOcclusionCompute(GtaoTemporalFilterComputeType, GroundTruthOcclusionTemporalSource,
                                "GtaoTemporalFilterCompute", GtaoTemporalLayouts);

// height fog PS다(28.2절 RS5a — 정점 입력 축 없음, 두 렌더 경로).
constexpr shader::ShaderParameterLayout HeightFogLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogParameters>()};

constexpr shader::ShaderTypeDesc MakeHeightFogPixel() noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(HeightFogPixelType, HeightFogSource, "HeightFogPixel",
                                   shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = HeightFogLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeightFogPixelDesc = MakeHeightFogPixel();

// 광선 축 PS 여섯이다(40.5g절 LS1b — 정점 입력 축 없음, 두 렌더 경로, 퍼뮤테이션 없음).
constexpr shader::ShaderParameterLayout LightShaftLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<LightShaftConstants>(),
    shader::ShaderParameterLayoutOf<LightShaftPassParameters>()};

constexpr shader::ShaderTypeDesc MakeLightShaftPixel(shader::ShaderTypeName type,
                                                     StringView entry) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        type, LightShaftSource, entry, shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = LightShaftLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc LightShaftDownsampleOcclusionPixelDesc = MakeLightShaftPixel(
    LightShaftDownsampleOcclusionPixelType, "LightShaftDownsampleOcclusionPixel");
constexpr shader::ShaderTypeDesc LightShaftDownsampleBloomPixelDesc =
    MakeLightShaftPixel(LightShaftDownsampleBloomPixelType, "LightShaftDownsampleBloomPixel");
constexpr shader::ShaderTypeDesc LightShaftPrefilterPixelDesc =
    MakeLightShaftPixel(LightShaftPrefilterPixelType, "LightShaftPrefilterPixel");
constexpr shader::ShaderTypeDesc LightShaftBlurPixelDesc =
    MakeLightShaftPixel(LightShaftBlurPixelType, "LightShaftBlurPixel");
constexpr shader::ShaderTypeDesc LightShaftFinishOcclusionPixelDesc =
    MakeLightShaftPixel(LightShaftFinishOcclusionPixelType, "LightShaftFinishOcclusionPixel");
constexpr shader::ShaderTypeDesc LightShaftApplyPixelDesc =
    MakeLightShaftPixel(LightShaftApplyPixelType, "LightShaftApplyPixel");

// 투명 pass(28.3절 RS5b — 머티리얼 pass, 두 경로, 메시 pass 넷 + Fog, 28.5절 RS5d3
// SkyAtmosphere, 44.5d절 VC4b3b CloudShadowSampling — 정점 구름 그림자)다.
constexpr shader::ShaderParameterLayout TranslucentLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<VirtualTextureFeedbackConstants>()};

constexpr shader::ShaderTypeDesc MakeTranslucentPass(shader::ShaderTypeName name, StringView entry,
                                                     uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = MakeStaticLightingPass(
        name, TranslucentSource, entry, stage,
        &StaticLightingPassShouldCompile<&MaterialPassShouldCompile<&TranslucentPassNeeded>,
                                         StaticLightingPass::Translucent>,
        0);
    desc.parameterLayouts = TranslucentLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc TranslucentVertexDesc =
    MakeTranslucentPass(TranslucentVertexType, "TranslucentVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc TranslucentPixelDesc =
    WithStaticLightingFeedback<&StaticLightingPassShouldCompile<
        &MaterialPassShouldCompile<&TranslucentPassNeeded>, StaticLightingPass::Translucent>>(
        MakeTranslucentPass(TranslucentPixelType, "TranslucentPixel", shader::ShaderStagePixel));

// 볼륨 조명 투명 pass(52.12절 TLV6a — 머티리얼 pass, Deferred만, 투명 pass 레이아웃 +
// TranslucencyLightingVolume, 엔트리는 투명 pass와 같은 이름)다.
constexpr shader::ShaderParameterLayout TranslucentVolumeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeConstants>(),
    shader::ShaderParameterLayoutOf<VirtualTextureFeedbackConstants>()};

constexpr shader::ShaderTypeDesc
MakeTranslucentVolumePass(shader::ShaderTypeName name, StringView entry, uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = MakeStaticLightingPass(
        name, TranslucentVolumeSource, entry, stage,
        &StaticLightingPassShouldCompile<&MaterialPassShouldCompile<&TranslucentVolumePassNeeded>,
                                         StaticLightingPass::TranslucentVolume>,
        shader::DeferredShaderRenderPaths);
    desc.parameterLayouts = TranslucentVolumeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc TranslucentVolumeVertexDesc = MakeTranslucentVolumePass(
    TranslucentVolumeVertexType, "TranslucentVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc TranslucentVolumePixelDesc = WithStaticLightingFeedback<
    &StaticLightingPassShouldCompile<&MaterialPassShouldCompile<&TranslucentVolumePassNeeded>,
                                     StaticLightingPass::TranslucentVolume>>(
    MakeTranslucentVolumePass(TranslucentVolumePixelType, "TranslucentPixel",
                              shader::ShaderStagePixel));

// 반투명 조명 볼륨 voxel 표지(52.11절 TLV5b2 — 머티리얼 pass, Deferred만, 메시 pass 넷 +
// TranslucencyLightingVolume·TranslucencyVolumeMark, 요구 기능 pixelStorage)다.
constexpr shader::ShaderParameterLayout TranslucencyVolumeMarkLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeConstants>(),
    shader::ShaderParameterLayoutOf<TranslucencyVolumeMarkConstants>()};

constexpr shader::ShaderTypeDesc MakeTranslucencyVolumeMarkPass(shader::ShaderTypeName name,
                                                                StringView entry,
                                                                uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(
        name, TranslucencyVolumeMarkSource, entry, stage,
        &MaterialPassShouldCompile<&TranslucentPassNeeded>, shader::DeferredShaderRenderPaths);
    desc.requiredFeatures = shader::ShaderFeaturePixelStorage;
    desc.parameterLayouts = TranslucencyVolumeMarkLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc TranslucencyVolumeMarkVertexDesc = MakeTranslucencyVolumeMarkPass(
    TranslucencyVolumeMarkVertexType, "TranslucencyVolumeMarkVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc TranslucencyVolumeMarkPixelDesc = MakeTranslucencyVolumeMarkPass(
    TranslucencyVolumeMarkPixelType, "TranslucencyVolumeMarkPixel", shader::ShaderStagePixel);

// 물체별 반투명 그림자 깊이(52.12절 TLV6c2 — 머티리얼 pass, 두 경로, 메시 pass 넷 +
// TranslucentShadowDepth)다.
constexpr shader::ShaderParameterLayout TranslucentShadowDepthLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<TranslucentShadowDepthConstants>()};

constexpr shader::ShaderTypeDesc MakeTranslucentShadowDepthPass(shader::ShaderTypeName name,
                                                                StringView entry,
                                                                uint32 stage) noexcept {
    shader::ShaderTypeDesc desc =
        MakeMaterialPass(name, TranslucentShadowDepthSource, entry, stage,
                         &MaterialPassShouldCompile<&TranslucentPassNeeded>, 0);
    desc.parameterLayouts = TranslucentShadowDepthLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc TranslucentShadowDepthVertexDesc = MakeTranslucentShadowDepthPass(
    TranslucentShadowDepthVertexType, "TranslucentShadowDepthVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc TranslucentShadowDepthPixelDesc = MakeTranslucentShadowDepthPass(
    TranslucentShadowDepthPixelType, "TranslucentShadowDepthPixel", shader::ShaderStagePixel);

// 굴절 누적 pass(28.4절 RS5c — 머티리얼 pass, 두 경로, 메시 pass 넷 + Fog — 47.5e절 HV6c1 이종
// 볼륨 굴절 문턱)다.
constexpr shader::ShaderParameterLayout DistortionLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>()};

// 물 pass(32.13절 RS9d3a — 머티리얼 pass, 메시 pass 여섯 + CloudShadowSampling — 44.5d절 VC4b3b
// 정점 구름 그림자)다. shading model 전용 타입이라 엔진 기본 머티리얼 완결 검사 밖이다
// (ShaderTypeDomainSpecific).
constexpr shader::ShaderParameterLayout SingleLayerWaterLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<ForwardScreenSpaceReflectionConstants>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<VirtualTextureFeedbackConstants>()};

constexpr shader::ShaderTypeDesc MakeWaterPass(shader::ShaderTypeName name, StringView entry,
                                               uint32 stage, uint32 renderPaths) noexcept {
    shader::ShaderTypeDesc desc = MakeStaticLightingPass(
        name, SingleLayerWaterSource, entry, stage,
        &StaticLightingPassShouldCompile<&SingleLayerWaterPassShouldCompile,
                                         StaticLightingPass::SingleLayerWater>,
        renderPaths);
    desc.flags |= shader::ShaderTypeDomainSpecific;
    desc.parameterLayouts = SingleLayerWaterLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SingleLayerWaterVertexDesc = MakeWaterPass(
    SingleLayerWaterVertexType, "SingleLayerWaterVertex", shader::ShaderStageVertex, 0);
constexpr shader::ShaderTypeDesc SingleLayerWaterForwardPixelDesc =
    WithStaticLightingFeedback<&StaticLightingPassShouldCompile<
        &SingleLayerWaterPassShouldCompile, StaticLightingPass::SingleLayerWater>>(
        MakeWaterPass(SingleLayerWaterForwardPixelType, "SingleLayerWaterForwardPixel",
                      shader::ShaderStagePixel, shader::ShaderRenderPathForwardPlus));
constexpr shader::ShaderTypeDesc SingleLayerWaterGBufferPixelDesc =
    WithStaticLightingFeedback<&StaticLightingPassShouldCompile<
        &SingleLayerWaterPassShouldCompile, StaticLightingPass::SingleLayerWater>>(
        MakeWaterPass(SingleLayerWaterGBufferPixelType, "SingleLayerWaterGBufferPixel",
                      shader::ShaderStagePixel, shader::DeferredShaderRenderPaths));

constexpr shader::ShaderTypeDesc MakeDistortionPass(shader::ShaderTypeName name, StringView entry,
                                                    uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = MakeMaterialPass(
        name, DistortionSource, entry, stage, &MaterialPassShouldCompile<&DistortionPassNeeded>, 0);
    desc.parameterLayouts = DistortionLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc DistortionVertexDesc =
    MakeDistortionPass(DistortionVertexType, "DistortionVertex", shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc DistortionPixelDesc =
    MakeDistortionPass(DistortionPixelType, "DistortionPixel", shader::ShaderStagePixel);

// deferred decal(30.5절 개정 136): PS는 DeferredDecal 영역 전용 머티리얼 타입(정점 입력 축 없음),
// 파라미터는 메시 pass 넷(머티리얼 공급이 GPU Scene 읽기를 include한다) + Decal이다.
constexpr shader::ShaderParameterLayout DecalLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<DecalConstants>(),
    shader::ShaderParameterLayoutOf<VirtualTextureFeedbackConstants>()};

constexpr shader::ShaderParameterLayout DecalVertexLayouts[] = {
    shader::ShaderParameterLayoutOf<DecalConstants>()};

// decal PS 거르기: 지원 DeferredDecal 머티리얼이고 그 stage가 desc에 있다(엔진 기본 머티리얼은 영역
// 전용 마커로 빠진다).
template <bool (*StageCondition)(const material::MaterialShaderTraitsFixed&)>
bool DecalPassShouldCompile(Span<const uint8> traitsBytes, shader::VertexInputTypeId, uint32,
                            const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    if (!ReadTraits(traitsBytes, traits) || !RendererSupportsMaterial(traits, format)) {
        return false;
    }

    return StageCondition(traits);
}

template <shader::ShaderMaterialShouldCompileFunction Filter>
constexpr shader::ShaderTypeDesc MakeDecalPixel(shader::ShaderTypeName name, StringView source,
                                                uint32 renderPaths) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.renderPaths = renderPaths;
    desc.parameterLayouts = DecalLayouts;
    return WithVirtualTextureFeedback<Filter>(desc);
}

constexpr shader::ShaderTypeDesc MakeDecalVertex() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        DeferredDecalVertexType, DeferredDecalVertexSource, "DeferredDecalVertex",
        shader::ShaderStageVertex, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = DecalVertexLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc DeferredDecalVertexDesc = MakeDecalVertex();
constexpr shader::ShaderTypeDesc DeferredDecalPixelDesc =
    MakeDecalPixel<&DecalPassShouldCompile<&DeferredDecalPassNeeded>>(
        DeferredDecalPixelType, DeferredDecalGBufferSource, shader::ShaderRenderPathDeferred);
constexpr shader::ShaderTypeDesc DBufferDecalPixelDesc =
    MakeDecalPixel<&DecalPassShouldCompile<&DBufferDecalPassNeeded>>(
        DBufferDecalPixelType, DBufferDecalSource, shader::DBufferShaderRenderPaths);
constexpr shader::ShaderTypeDesc DeferredDecalEmissivePixelDesc =
    MakeDecalPixel<&DecalPassShouldCompile<&DecalEmissivePassNeeded>>(
        DeferredDecalEmissivePixelType, DeferredDecalEmissiveSource,
        shader::DBufferShaderRenderPaths);
constexpr shader::ShaderTypeDesc DeferredDecalAmbientOcclusionPixelDesc =
    MakeDecalPixel<&DecalPassShouldCompile<&DecalAmbientOcclusionPassNeeded>>(
        DeferredDecalAmbientOcclusionPixelType, DeferredDecalAmbientOcclusionSource,
        shader::DeferredShaderRenderPaths);

// 광선이 맞은 자리에 쌓는 CS(Docs/Design/RayScene 10.15.3절)의 거르기다. 히트의 표면과 같은
// 쿠킹에만 있다.
bool RayDecalSurfaceShouldCompile(Span<const uint8> traitsBytes,
                                  shader::VertexInputTypeId vertexInputType, uint32 permutationId,
                                  const shader::ShaderFormatFacts& format) noexcept {
    return format.rayHitMaterials && DecalPassShouldCompile<&RayDecalPassNeeded>(
                                         traitsBytes, vertexInputType, permutationId, format);
}

constexpr shader::ShaderTypeDesc MakeRayDecalSurface() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        RayDecalSurfaceComputeType, "/Engine/Private/RayTracing/RayDecalSurface.rsf",
        "RayDecalSurfaceCompute", shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &RayDecalSurfaceShouldCompile;
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureRayQuery;
    desc.parameterLayouts = DecalLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc RayDecalSurfaceComputeDesc = MakeRayDecalSurface();

// 광원 함수 atlas slot PS(32.14.7절 RS9e4)다: LightFunction 영역 전용 머티리얼 타입(정점 입력 축
// 없음, 경로 무관), 파라미터는 메시 pass 넷(머티리얼 공급이 GPU Scene 읽기를 include한다)이다.
constexpr shader::ShaderParameterLayout LightFunctionAtlasLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>()};

// 광원 함수 atlas PS 거르기: 형식 등급이 맞는 atlas 호환 LightFunction 머티리얼이다.
bool LightFunctionAtlasPassShouldCompile(Span<const uint8> traitsBytes, shader::VertexInputTypeId,
                                         uint32, const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    if (!ReadTraits(traitsBytes, traits) || !LightFunctionAtlasPassNeeded(traits)) {
        return false;
    }

    return static_cast<uint8>(material::MaterialCapabilityTierOf(format)) >=
           static_cast<uint8>(traits.minimumTier);
}

constexpr shader::ShaderTypeDesc MakeLightFunctionAtlasPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        LightFunctionAtlasPixelType, LightFunctionAtlasRenderSource, "LightFunctionAtlasPixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &LightFunctionAtlasPassShouldCompile;
    desc.parameterLayouts = LightFunctionAtlasLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc LightFunctionAtlasPixelDesc = MakeLightFunctionAtlasPixel();

// 후처리 머티리얼 PS(51.9.6절 PP6c)다: PostProcess 영역 전용 머티리얼 타입(정점 입력 축 없음, 경로
// 무관), 파라미터는 메시 pass 넷과 pass별 상수다.
constexpr shader::ShaderParameterLayout PostMaterialLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<PostMaterialConstants>()};
constexpr shader::ShaderParameterLayout PostMaterialCopyLayouts[] = {
    shader::ShaderParameterLayoutOf<PostMaterialCopyConstants>()};

bool PostMaterialPassShouldCompile(Span<const uint8> traitsBytes, shader::VertexInputTypeId, uint32,
                                   const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    if (!ReadTraits(traitsBytes, traits) || !PostMaterialPassNeeded(traits)) {
        return false;
    }

    return static_cast<uint8>(material::MaterialCapabilityTierOf(format)) >=
           static_cast<uint8>(traits.minimumTier);
}

constexpr shader::ShaderTypeDesc MakePostMaterialPixel() noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(PostMaterialPixelType, PostMaterialSource, "PostMaterialPixel",
                                   shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &PostMaterialPassShouldCompile;
    desc.parameterLayouts = PostMaterialLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc MakePostMaterialCopyPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        PostMaterialCopyPixelType, PostMaterialCopySource, "PostMaterialCopyPixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = PostMaterialCopyLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc PostMaterialPixelDesc = MakePostMaterialPixel();
constexpr shader::ShaderTypeDesc PostMaterialCopyPixelDesc = MakePostMaterialCopyPixel();

// 볼륨 머티리얼 voxel화(40.5i절 VF5)다: 엔진 VS와 Volume 영역 전용 머티리얼 PS(정점 입력 축 없음,
// 경로 무관), 파라미터는 메시 pass 넷과 Fog(격자 — HeightFogConstants)다.
constexpr shader::ShaderParameterLayout VolumetricFogVoxelizeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>()};

bool VolumetricFogVoxelizeShouldCompile(Span<const uint8> traitsBytes, shader::VertexInputTypeId,
                                        uint32, const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    if (!ReadTraits(traitsBytes, traits) || !VolumetricFogVoxelizePassNeeded(traits)) {
        return false;
    }

    return static_cast<uint8>(material::MaterialCapabilityTierOf(format)) >=
           static_cast<uint8>(traits.minimumTier);
}

constexpr shader::ShaderTypeDesc MakeVolumetricFogVoxelizeVertex() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        VolumetricFogVoxelizeVertexType, VolumetricFogVoxelizeVertexSource,
        "VolumetricFogVoxelizeVertex", shader::ShaderStageVertex, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = VolumetricFogVoxelizeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc MakeVolumetricFogVoxelizePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        VolumetricFogVoxelizePixelType, VolumetricFogVoxelizePixelSource,
        "VolumetricFogVoxelizePixel", shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &VolumetricFogVoxelizeShouldCompile;
    desc.parameterLayouts = VolumetricFogVoxelizeLayouts;
    return desc;
}

bool VolumetricFogVoxelizeSpriteShouldCompile(Span<const uint8> traitsBytes,
                                              shader::VertexInputTypeId vertexInputType,
                                              uint32 permutationId,
                                              const shader::ShaderFormatFacts& format) noexcept {
    return vertexInputType == PlumeSpriteVertexInputName.hash &&
           VolumetricFogVoxelizeShouldCompile(traitsBytes, vertexInputType, permutationId, format);
}

constexpr shader::ShaderTypeDesc MakeVolumetricFogVoxelizeSprite(shader::ShaderTypeName name,
                                                                 uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, VolumetricFogVoxelizeSpriteSource, name.name, stage, shader::ShaderTypeOwner::Engine);
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeVertexInputAxis |
                 shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &VolumetricFogVoxelizeSpriteShouldCompile;
    desc.parameterLayouts = VolumetricFogVoxelizeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VolumetricFogVoxelizeSpriteVertexDesc =
    MakeVolumetricFogVoxelizeSprite(VolumetricFogVoxelizeSpriteVertexType,
                                    shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc VolumetricFogVoxelizeSpritePixelDesc =
    MakeVolumetricFogVoxelizeSprite(VolumetricFogVoxelizeSpritePixelType, shader::ShaderStagePixel);
constexpr shader::ShaderTypeDesc VolumetricFogVoxelizeVertexDesc =
    MakeVolumetricFogVoxelizeVertex();
constexpr shader::ShaderTypeDesc VolumetricFogVoxelizePixelDesc = MakeVolumetricFogVoxelizePixel();

// 볼륨 구름 추적(44.5b절 VC2)이다: Volume 영역 전용 머티리얼 PS(정점 입력 축 없음, 경로 무관),
// 파라미터는 메시 pass 넷(1/2 깊이는 sceneDepth, sky SH는 forwardLight)·SkyLight·VolumetricCloud·
// CloudShadowSampling(44.5d절 VC4b — 그림자 맵 경로)이다.
constexpr shader::ShaderParameterLayout VolumetricCloudTraceLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudConstants>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>()};

bool VolumetricCloudTraceShouldCompile(Span<const uint8> traitsBytes, shader::VertexInputTypeId,
                                       uint32, const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    if (!ReadTraits(traitsBytes, traits) || !VolumetricCloudTracePassNeeded(traits)) {
        return false;
    }

    return static_cast<uint8>(material::MaterialCapabilityTierOf(format)) >=
           static_cast<uint8>(traits.minimumTier);
}

constexpr shader::ShaderTypeDesc MakeVolumetricCloudTracePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        VolumetricCloudTracePixelType, VolumetricCloudTraceSource, "VolumetricCloudTracePixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &VolumetricCloudTraceShouldCompile;
    desc.parameterLayouts = VolumetricCloudTraceLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VolumetricCloudTracePixelDesc = MakeVolumetricCloudTracePixel();

// 추적 CS의 local 광원 차원이다(44.5h절 VC7b — UE FCloudSampleLocalLights, 빈 공간 건너뛰기 CS는
// 없다).
constexpr shader::ShaderPermutationDimension VolumetricCloudTraceComputeDimensions[] = {
    shader::ShaderPermutationDimension::Bool(VolumetricCloudTraceLocalLightsDefine)};

// 볼륨 구름 추적 CS(44.5g절 VC8a)다: PS와 같은 원문·거르기·파라미터, compute 단계, UE typed UAV
// load 조건(ShouldUseComputeForCloudTracing — GLES 형식은 컴파일하지 않는다). localLights면 local
// 광원 차원을 단다(VC7b).
constexpr shader::ShaderTypeDesc MakeVolumetricCloudTraceCompute(shader::ShaderTypeName type,
                                                                 bool localLights) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(type, VolumetricCloudTraceSource, type.name,
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad;
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &VolumetricCloudTraceShouldCompile;
    desc.parameterLayouts = VolumetricCloudTraceLayouts;
    if (localLights) {
        desc.permutation.dimensions = VolumetricCloudTraceComputeDimensions;
    }

    return desc;
}

constexpr shader::ShaderTypeDesc VolumetricCloudTraceComputeDesc =
    MakeVolumetricCloudTraceCompute(VolumetricCloudTraceComputeType, true);
// min/max 깊이 추적 CS(44.5g절 VC8c — UE FCloudMinAndMaxDepth)다.
constexpr shader::ShaderTypeDesc VolumetricCloudTraceMinMaxComputeDesc =
    MakeVolumetricCloudTraceCompute(VolumetricCloudTraceMinMaxComputeType, true);
// 빈 공간 건너뛰기 CS(44.5h절 VC7a — UE FRenderVolumetricCloudEmptySpaceSkippingCS)다.
constexpr shader::ShaderTypeDesc VolumetricCloudEmptySpaceSkippingComputeDesc =
    MakeVolumetricCloudTraceCompute(VolumetricCloudEmptySpaceSkippingComputeType, false);

// 경로가 지나는 구름의 CS 셋(Docs/Design/RayScene 13.9절)이다. 구름을 추적할 수 있는 머티리얼을
// 경로 추적이 있는 형식에만 컴파일한다.
constexpr shader::ShaderParameterLayout PathTracingCloudLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudConstants>(),
    shader::ShaderParameterLayoutOf<PathTracingCloudConstants>()};

bool PathTracingCloudShouldCompile(Span<const uint8> traits, shader::VertexInputTypeId vertexInput,
                                   uint32 permutation,
                                   const shader::ShaderFormatFacts& format) noexcept {
    return format.rayHitMaterials &&
           VolumetricCloudTraceShouldCompile(traits, vertexInput, permutation, format);
}

constexpr shader::ShaderTypeDesc MakePathTracingCloudCompute(shader::ShaderTypeName type) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        type, "/Engine/Private/PathTracing/PathTracingCloud.rsf", type.name,
        shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureRayQuery;
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &PathTracingCloudShouldCompile;
    desc.parameterLayouts = PathTracingCloudLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc PathTracingCloudMapComputeDesc =
    MakePathTracingCloudCompute(PathTracingCloudMapComputeType);
constexpr shader::ShaderTypeDesc PathTracingCloudWalkComputeDesc =
    MakePathTracingCloudCompute(PathTracingCloudWalkComputeType);
constexpr shader::ShaderTypeDesc PathTracingCloudShadowComputeDesc =
    MakePathTracingCloudCompute(PathTracingCloudShadowComputeType);

// 이종 볼륨 단일 산란 CS(47.5b절 HV2)다: 파라미터는 메시 pass 넷(장면 깊이는 sceneDepth, 광원은
// forwardLight, 광원 번호 목록은
// heterogeneousVolumeLights)·HeterogeneousVolume(PerDraw)·Fog(47.5d절 HV5 — 공유 slot Fog, 반투명
// pass와 같은 묶음)다.
constexpr shader::ShaderParameterLayout HeterogeneousVolumeSingleScatteringLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>()};

bool HeterogeneousVolumeShouldCompile(Span<const uint8> traitsBytes, shader::VertexInputTypeId,
                                      uint32, const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    if (!ReadTraits(traitsBytes, traits) || !HeterogeneousVolumePassNeeded(traits)) {
        return false;
    }

    return static_cast<uint8>(material::MaterialCapabilityTierOf(format)) >=
           static_cast<uint8>(traits.minimumTier);
}

// compute·typed UAV load 형식만 컴파일한다(UE DoesPlatformSupportHeterogeneousVolumes — SM5,
// 휘도 타깃 읽고 쓰기 — GLES 형식은 없다).
constexpr shader::ShaderTypeDesc MakeHeterogeneousVolumeSingleScatteringCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        HeterogeneousVolumeSingleScatteringComputeType, HeterogeneousVolumeSingleScatteringSource,
        "HeterogeneousVolumeSingleScatteringCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad;
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &HeterogeneousVolumeShouldCompile;
    desc.parameterLayouts = HeterogeneousVolumeSingleScatteringLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeSingleScatteringComputeDesc =
    MakeHeterogeneousVolumeSingleScatteringCompute();

// 이종 볼륨 조명 캐시 CS(47.5c절 HV3 — UE FRenderLightingCacheWithLiveShadingCS)다.
// 거르기·파라미터는 단일 산란 CS와 같다(캐시 읽고 쓰기 — typed UAV load).
constexpr shader::ShaderTypeDesc MakeHeterogeneousVolumeLightingCacheCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        HeterogeneousVolumeLightingCacheComputeType, HeterogeneousVolumeSingleScatteringSource,
        "HeterogeneousVolumeLightingCacheCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad;
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &HeterogeneousVolumeShouldCompile;
    desc.parameterLayouts = HeterogeneousVolumeSingleScatteringLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeLightingCacheComputeDesc =
    MakeHeterogeneousVolumeLightingCacheCompute();

// 이종 볼륨 Beer 그림자 맵 CS(47.5e절 HV6a — UE
// RenderVolumetricShadowMapForLightWithLiveShadingCS)다. 거르기·파라미터는 단일 산란 CS와 같다(맵
// 읽고 쓰기 — typed UAV load).
constexpr shader::ShaderTypeDesc MakeHeterogeneousVolumeShadowMapCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        HeterogeneousVolumeShadowMapComputeType, HeterogeneousVolumeSingleScatteringSource,
        "HeterogeneousVolumeShadowMapCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad;
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &HeterogeneousVolumeShouldCompile;
    desc.parameterLayouts = HeterogeneousVolumeSingleScatteringLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeShadowMapComputeDesc =
    MakeHeterogeneousVolumeShadowMapCompute();

// 이종 볼륨 AVSM 그림자 맵 CS(47.5e절 HV6b)다. 거르기·파라미터는 Beer CS와 같다(list 노드를 읽고
// 고친다 — R32Uint typed UAV load).
constexpr shader::ShaderTypeDesc MakeHeterogeneousVolumeAvsmShadowMapCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        HeterogeneousVolumeAvsmShadowMapComputeType, HeterogeneousVolumeSingleScatteringSource,
        "HeterogeneousVolumeAvsmShadowMapCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad;
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &HeterogeneousVolumeShouldCompile;
    desc.parameterLayouts = HeterogeneousVolumeSingleScatteringLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeAvsmShadowMapComputeDesc =
    MakeHeterogeneousVolumeAvsmShadowMapCompute();

// 격자 래스터 CS(47.5f절 HV7b1 — UE RasterizeBottomLevelOrthoGridCS)다. 거르기·파라미터는 단일
// 산란 CS와 같다(격자 buffer를 읽고 고친다 — R32Uint typed UAV load·atomics).
constexpr shader::ShaderTypeDesc MakeHeterogeneousVolumeVoxelGridRasterizeCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        HeterogeneousVolumeVoxelGridRasterizeComputeType, HeterogeneousVolumeSingleScatteringSource,
        "HeterogeneousVolumeVoxelGridRasterizeCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad;
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &HeterogeneousVolumeShouldCompile;
    desc.parameterLayouts = HeterogeneousVolumeSingleScatteringLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeVoxelGridRasterizeComputeDesc =
    MakeHeterogeneousVolumeVoxelGridRasterizeCompute();

// 굽기 형식 퍼뮤테이션 이름이다(HeterogeneousVolumeBakeFormat 순서).
constexpr StringView HeterogeneousVolumeBakeFormatNames[] = {"R16Float", "R11G11B10Float",
                                                             "Rgba16Float"};
static_assert(sizeof(HeterogeneousVolumeBakeFormatNames) /
                      sizeof(HeterogeneousVolumeBakeFormatNames[0]) ==
                  HeterogeneousVolumeBakeFormatCount,
              "HeterogeneousVolumeBakeFormatNames must list every HeterogeneousVolumeBakeFormat");
constexpr shader::ShaderPermutationDimension HeterogeneousVolumeBakeDimensions[] = {
    shader::ShaderPermutationDimension::Enum("HETEROGENEOUS_VOLUME_BAKE_FORMAT",
                                             HeterogeneousVolumeBakeFormatNames)};

// 이종 볼륨 머티리얼 굽기 CS(47.5f절 HV7a — UE FHeterogeneousVolumesBakeMaterialCS)다. 거르기·
// 파라미터는 단일 산란 CS와 같고 형식마다 퍼뮤테이션이 하나다(쓰기만 — 장치 형식 능력은 그리는
// view가 본다).
constexpr shader::ShaderTypeDesc MakeHeterogeneousVolumeBakeMaterialCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        HeterogeneousVolumeBakeMaterialComputeType, HeterogeneousVolumeSingleScatteringSource,
        "HeterogeneousVolumeBakeMaterialCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad;
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.permutation.dimensions = HeterogeneousVolumeBakeDimensions;
    desc.materialShouldCompile = &HeterogeneousVolumeShouldCompile;
    desc.parameterLayouts = HeterogeneousVolumeSingleScatteringLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeBakeMaterialComputeDesc =
    MakeHeterogeneousVolumeBakeMaterialCompute();

// preshaded 조명 캐시·단일 산란 엔진 CS(47.5f절 HV7a)다. 머티리얼 없이 구운 텍스처를 읽고
// 파라미터·요구 기능은 머티리얼 판과 같다(캐시·휘도 타깃 읽고 쓰기 — typed UAV load).
constexpr shader::ShaderTypeDesc
MakeHeterogeneousVolumePreshadedType(const shader::ShaderTypeName& type,
                                     const char* entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(type, HeterogeneousVolumePreshadedSource, entry,
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad;
    desc.parameterLayouts = HeterogeneousVolumeSingleScatteringLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumePreshadedLightingCacheComputeDesc =
    MakeHeterogeneousVolumePreshadedType(HeterogeneousVolumePreshadedLightingCacheComputeType,
                                         "HeterogeneousVolumeLightingCacheCompute");
constexpr shader::ShaderTypeDesc HeterogeneousVolumePreshadedSingleScatteringComputeDesc =
    MakeHeterogeneousVolumePreshadedType(HeterogeneousVolumePreshadedSingleScatteringComputeType,
                                         "HeterogeneousVolumeSingleScatteringCompute");

// 이종 볼륨 합성 엔진 PS(47.5b절 HV2)다.
constexpr shader::ShaderParameterLayout HeterogeneousVolumeComposeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeComposeParameters>(),
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeComposeConstants>()};

constexpr shader::ShaderTypeDesc MakeHeterogeneousVolumeComposePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        HeterogeneousVolumeComposePixelType, HeterogeneousVolumeComposeSource,
        "HeterogeneousVolumeComposePixel", shader::ShaderStagePixel,
        shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = HeterogeneousVolumeComposeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeComposePixelDesc =
    MakeHeterogeneousVolumeComposePixel();

// holdout alpha 합성 PS(47.5d절 HV5)다(같은 원문·파라미터).
constexpr shader::ShaderTypeDesc MakeHeterogeneousVolumeHoldoutComposePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        HeterogeneousVolumeHoldoutComposePixelType, HeterogeneousVolumeComposeSource,
        "HeterogeneousVolumeHoldoutComposePixel", shader::ShaderStagePixel,
        shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = HeterogeneousVolumeComposeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeHoldoutComposePixelDesc =
    MakeHeterogeneousVolumeHoldoutComposePixel();

// 업샘플·필터 엔진 CS(47.5d절 HV5)다. 휘도 타깃처럼 compute만 요구한다(원본은 Load, 대상은 쓰기만).
constexpr shader::ShaderParameterLayout HeterogeneousVolumeUpsampleLayouts[] = {
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeUpsampleParameters>(),
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeUpsampleConstants>()};

constexpr shader::ShaderTypeDesc
MakeHeterogeneousVolumeUpsampleType(const shader::ShaderTypeName& type,
                                    const char* entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(type, HeterogeneousVolumeUpsampleSource, entry,
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = HeterogeneousVolumeUpsampleLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeUpsampleComputeDesc =
    MakeHeterogeneousVolumeUpsampleType(HeterogeneousVolumeUpsampleComputeType,
                                        "HeterogeneousVolumeUpsampleCompute");
constexpr shader::ShaderTypeDesc HeterogeneousVolumeFilterComputeDesc =
    MakeHeterogeneousVolumeUpsampleType(HeterogeneousVolumeFilterComputeType,
                                        "HeterogeneousVolumeFilterCompute");

// AVSM 합치기·압축 엔진 CS(47.5e절 HV6b)다. 합치기는 출력 list를 읽고 고친다(typed UAV load).
constexpr shader::ShaderParameterLayout HeterogeneousVolumeAvsmLayouts[] = {
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeAvsmParameters>(),
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeAvsmConstants>()};

constexpr shader::ShaderTypeDesc MakeHeterogeneousVolumeAvsmType(const shader::ShaderTypeName& type,
                                                                 const char* entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(type, HeterogeneousVolumeAvsmSource, entry,
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad;
    desc.parameterLayouts = HeterogeneousVolumeAvsmLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeAvsmCombineComputeDesc =
    MakeHeterogeneousVolumeAvsmType(HeterogeneousVolumeAvsmCombineComputeType,
                                    "HeterogeneousVolumeAvsmCombineCompute");
constexpr shader::ShaderTypeDesc HeterogeneousVolumeAvsmCompressComputeDesc =
    MakeHeterogeneousVolumeAvsmType(HeterogeneousVolumeAvsmCompressComputeType,
                                    "HeterogeneousVolumeAvsmCompressCompute");
// Beer 카메라 텍스처 → AVSM 카메라 구역 변환 CS(47.5e절 HV6c1 — 같은 원문·파라미터)다.
constexpr shader::ShaderTypeDesc HeterogeneousVolumeBeerToAvsmComputeDesc =
    MakeHeterogeneousVolumeAvsmType(HeterogeneousVolumeBeerToAvsmComputeType,
                                    "HeterogeneousVolumeBeerToAvsmCompute");

// voxel 격자 만들기 엔진 CS(47.5f절 HV7b1)다. 칸 값을 읽고 고친다(typed UAV load·atomics).
constexpr shader::ShaderParameterLayout HeterogeneousVolumeVoxelGridLayouts[] = {
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridParameters>(),
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridConstants>()};

constexpr shader::ShaderTypeDesc
MakeHeterogeneousVolumeVoxelGridType(const shader::ShaderTypeName& type,
                                     const char* entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(type, HeterogeneousVolumeVoxelGridSource, entry,
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad;
    desc.parameterLayouts = HeterogeneousVolumeVoxelGridLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeVoxelGridVoxelSizeComputeDesc =
    MakeHeterogeneousVolumeVoxelGridType(HeterogeneousVolumeVoxelGridVoxelSizeComputeType,
                                         "HeterogeneousVolumeVoxelGridVoxelSizeCompute");
constexpr shader::ShaderTypeDesc HeterogeneousVolumeVoxelGridAllocateComputeDesc =
    MakeHeterogeneousVolumeVoxelGridType(HeterogeneousVolumeVoxelGridAllocateComputeType,
                                         "HeterogeneousVolumeVoxelGridAllocateCompute");
constexpr shader::ShaderTypeDesc HeterogeneousVolumeVoxelGridRasterTilesComputeDesc =
    MakeHeterogeneousVolumeVoxelGridType(HeterogeneousVolumeVoxelGridRasterTilesComputeType,
                                         "HeterogeneousVolumeVoxelGridRasterTilesCompute");
constexpr shader::ShaderTypeDesc HeterogeneousVolumeVoxelGridIndirectArgsComputeDesc =
    MakeHeterogeneousVolumeVoxelGridType(HeterogeneousVolumeVoxelGridIndirectArgsComputeType,
                                         "HeterogeneousVolumeVoxelGridIndirectArgsCompute");

// 격자 광원·카메라 맵 엔진 CS(47.5f절 HV7b1)다. list 노드를 읽고 고친다(typed UAV load).
constexpr shader::ShaderParameterLayout HeterogeneousVolumeVoxelGridShadowLayouts[] = {
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridShadowParameters>(),
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridShadowConstants>()};

constexpr shader::ShaderTypeDesc MakeHeterogeneousVolumeVoxelGridShadowMapCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        HeterogeneousVolumeVoxelGridShadowMapComputeType, HeterogeneousVolumeVoxelGridShadowSource,
        "HeterogeneousVolumeVoxelGridShadowMapCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad;
    desc.parameterLayouts = HeterogeneousVolumeVoxelGridShadowLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeVoxelGridShadowMapComputeDesc =
    MakeHeterogeneousVolumeVoxelGridShadowMapCompute();

// majorant 격자 엔진 CS(47.5f절 HV7b2)다. 읽기는 모두 buffer view라 typed UAV load가 필요 없다.
constexpr shader::ShaderParameterLayout HeterogeneousVolumeVoxelGridMajorantLayouts[] = {
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridMajorantParameters>(),
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridMajorantConstants>()};

constexpr shader::ShaderTypeDesc
MakeHeterogeneousVolumeVoxelGridMajorantType(const shader::ShaderTypeName& type,
                                             const char* entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(type, HeterogeneousVolumeVoxelGridMajorantSource, entry,
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = HeterogeneousVolumeVoxelGridMajorantLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeVoxelGridMajorantComputeDesc =
    MakeHeterogeneousVolumeVoxelGridMajorantType(HeterogeneousVolumeVoxelGridMajorantComputeType,
                                                 "HeterogeneousVolumeVoxelGridMajorantCompute");
constexpr shader::ShaderTypeDesc HeterogeneousVolumeVoxelGridMajorantDownsampleComputeDesc =
    MakeHeterogeneousVolumeVoxelGridMajorantType(
        HeterogeneousVolumeVoxelGridMajorantDownsampleComputeType,
        "HeterogeneousVolumeVoxelGridMajorantDownsampleCompute");
constexpr shader::ShaderTypeDesc HeterogeneousVolumeVoxelGridMajorantCopyComputeDesc =
    MakeHeterogeneousVolumeVoxelGridMajorantType(
        HeterogeneousVolumeVoxelGridMajorantCopyComputeType,
        "HeterogeneousVolumeVoxelGridMajorantCopyCompute");

// 격자 디버그 보기 엔진 CS(47.5f절 HV7b2)다. View 상수로 광선을 만든다.
constexpr shader::ShaderParameterLayout HeterogeneousVolumeVoxelGridDebugLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridDebugParameters>(),
    shader::ShaderParameterLayoutOf<HeterogeneousVolumeVoxelGridDebugConstants>()};

constexpr shader::ShaderTypeDesc MakeHeterogeneousVolumeVoxelGridDebugCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        HeterogeneousVolumeVoxelGridDebugComputeType, HeterogeneousVolumeVoxelGridDebugSource,
        "HeterogeneousVolumeVoxelGridDebugCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = HeterogeneousVolumeVoxelGridDebugLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc HeterogeneousVolumeVoxelGridDebugComputeDesc =
    shader::CreatedOnUse(MakeHeterogeneousVolumeVoxelGridDebugCompute());

// sparse volume texture tile 올리기 형식 퍼뮤테이션 이름이다(SparseVolumeTextureUploadFormat 순서).
constexpr StringView SparseVolumeTextureUploadFormatNames[] = {
    "R8",   "Rg8",   "Rgba8",   "R16f",    "Rg16f",     "Rgba16f",
    "R32f", "Rg32f", "Rgba32f", "Rgb10a2", "R11g11b10f"};
static_assert(
    sizeof(SparseVolumeTextureUploadFormatNames) /
            sizeof(SparseVolumeTextureUploadFormatNames[0]) ==
        SparseVolumeTextureUploadFormatCount,
    "SparseVolumeTextureUploadFormatNames must list every SparseVolumeTextureUploadFormat");
constexpr shader::ShaderPermutationDimension SparseVolumeTextureUploadDimensions[] = {
    shader::ShaderPermutationDimension::Enum("SPARSE_VOLUME_TEXTURE_UPLOAD_FORMAT",
                                             SparseVolumeTextureUploadFormatNames)};

// tile 올리기 CS 거르기다(48.8절 4): GLES 3.2 core image 형식(rgba8·rgba16f·rgba32f·r32f)만이다.
bool SparseVolumeTextureUploadShouldCompile(shader::VertexInputTypeId, uint32 permutation,
                                            const shader::ShaderFormatFacts& format) noexcept {
    if (format.backend != shader::ShaderBackend::OpenGL) {
        return true;
    }

    const auto upload = static_cast<SparseVolumeTextureUploadFormat>(permutation);
    return upload == SparseVolumeTextureUploadFormat::Rgba8 ||
           upload == SparseVolumeTextureUploadFormat::Rgba16f ||
           upload == SparseVolumeTextureUploadFormat::Rgba32f ||
           upload == SparseVolumeTextureUploadFormat::R32f;
}

// sparse volume texture 엔진 CS(48.8절 8)다.
constexpr shader::ShaderParameterLayout SparseVolumeTextureUploadLayouts[] = {
    shader::ShaderParameterLayoutOf<SparseVolumeTextureUploadParameters>(),
    shader::ShaderParameterLayoutOf<SparseVolumeTextureUploadConstants>()};

constexpr shader::ShaderTypeDesc MakeSparseVolumeTextureUploadTilesCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SparseVolumeTextureUploadTilesComputeType, UpdateSparseVolumeTextureSource,
        "SparseVolumeTextureUploadTilesCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.permutation.dimensions = SparseVolumeTextureUploadDimensions;
    desc.shouldCompile = &SparseVolumeTextureUploadShouldCompile;
    desc.parameterLayouts = SparseVolumeTextureUploadLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SparseVolumeTextureUploadTilesComputeDesc =
    MakeSparseVolumeTextureUploadTilesCompute();

constexpr shader::ShaderParameterLayout SparseVolumeTexturePageTableUpdateLayouts[] = {
    shader::ShaderParameterLayoutOf<SparseVolumeTexturePageTableUpdateParameters>(),
    shader::ShaderParameterLayoutOf<SparseVolumeTexturePageTableUpdateConstants>()};

constexpr shader::ShaderTypeDesc MakeSparseVolumeTexturePageTableUpdateCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SparseVolumeTexturePageTableUpdateComputeType, UpdateSparseVolumeTextureSource,
        "SparseVolumeTexturePageTableUpdateCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = SparseVolumeTexturePageTableUpdateLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SparseVolumeTexturePageTableUpdateComputeDesc =
    MakeSparseVolumeTexturePageTableUpdateCompute();

// SVT 표본 대조 CS(48.10절 5)다.
constexpr shader::ShaderParameterLayout SparseVolumeTextureSampleLayouts[] = {
    shader::ShaderParameterLayoutOf<SparseVolumeTextureSampleParameters>(),
    shader::ShaderParameterLayoutOf<SparseVolumeTextureSampleConstants>()};

constexpr shader::ShaderTypeDesc MakeSparseVolumeTextureSampleCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SparseVolumeTextureSampleComputeType, SparseVolumeTextureSampleSource,
        "SparseVolumeTextureSampleCompute", shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = SparseVolumeTextureSampleLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SparseVolumeTextureSampleComputeDesc =
    shader::CreatedOnUse(MakeSparseVolumeTextureSampleCompute());

// 장면 거리장 CS 셋(37.5b절 3.4)이다. OpenGL은 r8 image가 없고 거리장을 쓰지 않는다(RDD16).
bool DistanceFieldShouldCompile(shader::VertexInputTypeId, uint32,
                                const shader::ShaderFormatFacts& format) noexcept {
    return format.backend != shader::ShaderBackend::OpenGL;
}

constexpr shader::ShaderParameterLayout DistanceFieldAtlasUploadLayouts[] = {
    shader::ShaderParameterLayoutOf<DistanceFieldAtlasUploadParameters>(),
    shader::ShaderParameterLayoutOf<DistanceFieldAtlasUploadConstants>()};
constexpr shader::ShaderParameterLayout DistanceFieldAtlasCopyLayouts[] = {
    shader::ShaderParameterLayoutOf<DistanceFieldAtlasCopyParameters>()};
constexpr shader::ShaderParameterLayout DistanceFieldSampleLayouts[] = {
    shader::ShaderParameterLayoutOf<DistanceFieldSampleParameters>(),
    shader::ShaderParameterLayoutOf<DistanceFieldSampleConstants>()};

constexpr shader::ShaderTypeDesc
MakeDistanceFieldCompute(const shader::ShaderTypeName& type, const char* source, const char* entry,
                         Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        type, source, entry, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.shouldCompile = &DistanceFieldShouldCompile;
    desc.parameterLayouts = layouts;
    return desc;
}

constexpr shader::ShaderTypeDesc DistanceFieldAtlasUploadComputeDesc =
    MakeDistanceFieldCompute(DistanceFieldAtlasUploadComputeType, DistanceFieldAtlasUploadSource,
                             "DistanceFieldAtlasUploadCompute", DistanceFieldAtlasUploadLayouts);
constexpr shader::ShaderTypeDesc DistanceFieldAtlasCopyComputeDesc =
    MakeDistanceFieldCompute(DistanceFieldAtlasCopyComputeType, DistanceFieldAtlasCopySource,
                             "DistanceFieldAtlasCopyCompute", DistanceFieldAtlasCopyLayouts);
constexpr shader::ShaderTypeDesc DistanceFieldSampleComputeDesc = shader::CreatedOnUse(
    MakeDistanceFieldCompute(DistanceFieldSampleComputeType, DistanceFieldSampleSource,
                             "DistanceFieldSampleCompute", DistanceFieldSampleLayouts));

// 전역 거리장 CS들(37.5c절 3.3)이다. 형식 조건은 장면 거리장과 같다.
constexpr shader::ShaderParameterLayout GlobalDistanceFieldObjectsLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldObjectsParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldUpdateConstants>()};
constexpr shader::ShaderParameterLayout GlobalDistanceFieldPageTilesLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldPageTilesParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldUpdateConstants>()};
constexpr shader::ShaderParameterLayout GlobalDistanceFieldObjectGridLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldObjectGridParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldUpdateConstants>()};
constexpr shader::ShaderParameterLayout GlobalDistanceFieldPagesLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldPagesParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldUpdateConstants>()};
constexpr shader::ShaderParameterLayout GlobalDistanceFieldReturnArgumentsLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldReturnArgumentsParameters>()};
constexpr shader::ShaderParameterLayout GlobalDistanceFieldReturnLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldReturnParameters>()};
constexpr shader::ShaderParameterLayout GlobalDistanceFieldInitializeLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldInitializeParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldInitializeConstants>()};
constexpr shader::ShaderParameterLayout GlobalDistanceFieldPageObjectsLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldPageObjectsParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldUpdateConstants>()};
constexpr shader::ShaderParameterLayout GlobalDistanceFieldCompositeLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldCompositeParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldUpdateConstants>()};
constexpr shader::ShaderParameterLayout GlobalDistanceFieldMipLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldMipParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldMipConstants>()};
constexpr shader::ShaderParameterLayout GlobalDistanceFieldMipPropagateLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldMipPropagateParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldMipConstants>()};
constexpr shader::ShaderParameterLayout GlobalDistanceFieldSampleLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldSampleParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldSampleConstants>()};

constexpr shader::ShaderTypeDesc GlobalDistanceFieldObjectsComputeDesc = MakeDistanceFieldCompute(
    GlobalDistanceFieldObjectsComputeType, GlobalDistanceFieldObjectsSource,
    "GlobalDistanceFieldObjectsCompute", GlobalDistanceFieldObjectsLayouts);
constexpr shader::ShaderTypeDesc GlobalDistanceFieldPageTilesComputeDesc = MakeDistanceFieldCompute(
    GlobalDistanceFieldPageTilesComputeType, GlobalDistanceFieldPageTilesSource,
    "GlobalDistanceFieldPageTilesCompute", GlobalDistanceFieldPageTilesLayouts);
constexpr shader::ShaderTypeDesc GlobalDistanceFieldObjectGridComputeDesc =
    MakeDistanceFieldCompute(
        GlobalDistanceFieldObjectGridComputeType, GlobalDistanceFieldObjectGridSource,
        "GlobalDistanceFieldObjectGridCompute", GlobalDistanceFieldObjectGridLayouts);
constexpr shader::ShaderTypeDesc GlobalDistanceFieldPagesComputeDesc =
    MakeDistanceFieldCompute(GlobalDistanceFieldPagesComputeType, GlobalDistanceFieldPagesSource,
                             "GlobalDistanceFieldPagesCompute", GlobalDistanceFieldPagesLayouts);
constexpr shader::ShaderTypeDesc GlobalDistanceFieldReturnArgumentsComputeDesc =
    MakeDistanceFieldCompute(
        GlobalDistanceFieldReturnArgumentsComputeType, GlobalDistanceFieldReturnArgumentsSource,
        "GlobalDistanceFieldReturnArgumentsCompute", GlobalDistanceFieldReturnArgumentsLayouts);
constexpr shader::ShaderTypeDesc GlobalDistanceFieldReturnComputeDesc =
    MakeDistanceFieldCompute(GlobalDistanceFieldReturnComputeType, GlobalDistanceFieldReturnSource,
                             "GlobalDistanceFieldReturnCompute", GlobalDistanceFieldReturnLayouts);
constexpr shader::ShaderTypeDesc GlobalDistanceFieldInitializeComputeDesc =
    MakeDistanceFieldCompute(
        GlobalDistanceFieldInitializeComputeType, GlobalDistanceFieldInitializeSource,
        "GlobalDistanceFieldInitializeCompute", GlobalDistanceFieldInitializeLayouts);
constexpr shader::ShaderTypeDesc GlobalDistanceFieldCompositeComputeDesc = MakeDistanceFieldCompute(
    GlobalDistanceFieldCompositeComputeType, GlobalDistanceFieldCompositeSource,
    "GlobalDistanceFieldCompositeCompute", GlobalDistanceFieldCompositeLayouts);
constexpr shader::ShaderTypeDesc GlobalDistanceFieldPageObjectsComputeDesc =
    MakeDistanceFieldCompute(
        GlobalDistanceFieldPageObjectsComputeType, GlobalDistanceFieldPageObjectsSource,
        "GlobalDistanceFieldPageObjectsCompute", GlobalDistanceFieldPageObjectsLayouts);
constexpr shader::ShaderTypeDesc GlobalDistanceFieldMipComputeDesc =
    MakeDistanceFieldCompute(GlobalDistanceFieldMipComputeType, GlobalDistanceFieldMipSource,
                             "GlobalDistanceFieldMipCompute", GlobalDistanceFieldMipLayouts);
constexpr shader::ShaderTypeDesc GlobalDistanceFieldMipPropagateComputeDesc =
    MakeDistanceFieldCompute(
        GlobalDistanceFieldMipPropagateComputeType, GlobalDistanceFieldMipPropagateSource,
        "GlobalDistanceFieldMipPropagateCompute", GlobalDistanceFieldMipPropagateLayouts);
constexpr shader::ShaderTypeDesc GlobalDistanceFieldSampleComputeDesc = shader::CreatedOnUse(
    MakeDistanceFieldCompute(GlobalDistanceFieldSampleComputeType, GlobalDistanceFieldSampleSource,
                             "GlobalDistanceFieldSampleCompute", GlobalDistanceFieldSampleLayouts));

// 반투명 조명 볼륨 clear·표본 대조 CS(52.5절 TLV1 — Deferred만, 볼륨은 Deferred view만 만든다)다.
constexpr shader::ShaderParameterLayout TranslucencyLightingVolumeClearLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeClearParameters>()};
constexpr shader::ShaderParameterLayout TranslucencyLightingVolumeProbeLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeProbeParameters>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeProbeConstants>()};

// 표지 소비 퍼뮤테이션(52.11절 TLV5b3 — Bool, 모든 값 출시)이다: 주입 CS의 표지된 voxel 목록
// 간접 갈래와 temporal·필터 CS의 표지 갈래다.
constexpr shader::ShaderPermutationDimension TranslucencyVolumeIndirectVoxelsDimensions[] = {
    shader::ShaderPermutationDimension::Bool(TranslucencyVolumeIndirectVoxelsDefine)};
constexpr shader::ShaderPermutationDimension TranslucencyVolumeMarkTextureDimensions[] = {
    shader::ShaderPermutationDimension::Bool(TranslucencyVolumeMarkTextureDefine)};

constexpr shader::ShaderTypeDesc MakeTranslucencyLightingVolumeCompute(
    shader::ShaderTypeName name, const char* source,
    Span<const shader::ShaderParameterLayout> layouts,
    Span<const shader::ShaderPermutationDimension> dimensions = {}) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = layouts;
    desc.permutation.dimensions = dimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc TranslucencyLightingVolumeClearComputeDesc =
    MakeTranslucencyLightingVolumeCompute(TranslucencyLightingVolumeClearComputeType,
                                          TranslucencyLightingVolumeClearSource,
                                          TranslucencyLightingVolumeClearLayouts);
constexpr shader::ShaderTypeDesc TranslucencyLightingVolumeProbeComputeDesc =
    shader::CreatedOnUse(MakeTranslucencyLightingVolumeCompute(
        TranslucencyLightingVolumeProbeComputeType, TranslucencyLightingVolumeProbeSource,
        TranslucencyLightingVolumeProbeLayouts));
// 광원 주입 CS(52.6절 TLV2)는 View·TranslucencyLightingVolume slot을, 구름 그림자(52.8절 TLV3b)는
// CloudShadowSampling slot을 읽는다.
constexpr shader::ShaderParameterLayout TranslucencyLightingVolumeInjectLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeConstants>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeInjectParameters>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeInjectConstants>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>()};
constexpr shader::ShaderTypeDesc TranslucencyLightingVolumeInjectComputeDesc =
    MakeTranslucencyLightingVolumeCompute(
        TranslucencyLightingVolumeInjectComputeType, TranslucencyLightingVolumeInjectSource,
        TranslucencyLightingVolumeInjectLayouts, TranslucencyVolumeIndirectVoxelsDimensions);
// 공간 필터 CS(52.9절 TLV4a)다.
constexpr shader::ShaderParameterLayout TranslucencyLightingVolumeFilterLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeFilterParameters>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeFilterConstants>()};
constexpr shader::ShaderTypeDesc TranslucencyLightingVolumeFilterComputeDesc =
    MakeTranslucencyLightingVolumeCompute(
        TranslucencyLightingVolumeFilterComputeType, TranslucencyLightingVolumeFilterSource,
        TranslucencyLightingVolumeFilterLayouts, TranslucencyVolumeMarkTextureDimensions);
// temporal CS(52.10절 TLV5a)다.
constexpr shader::ShaderParameterLayout TranslucencyLightingVolumeTemporalLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeTemporalParameters>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeTemporalConstants>()};
constexpr shader::ShaderTypeDesc TranslucencyLightingVolumeTemporalComputeDesc =
    MakeTranslucencyLightingVolumeCompute(
        TranslucencyLightingVolumeTemporalComputeType, TranslucencyLightingVolumeTemporalSource,
        TranslucencyLightingVolumeTemporalLayouts, TranslucencyVolumeMarkTextureDimensions);
// ambient cubemap 주입 CS(52.9절 TLV4b)다.
constexpr shader::ShaderParameterLayout TranslucencyLightingVolumeAmbientCubemapLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeAmbientCubemapParameters>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeAmbientCubemapConstants>()};
constexpr shader::ShaderTypeDesc TranslucencyLightingVolumeAmbientCubemapComputeDesc =
    MakeTranslucencyLightingVolumeCompute(TranslucencyLightingVolumeAmbientCubemapComputeType,
                                          TranslucencyLightingVolumeAmbientCubemapSource,
                                          TranslucencyLightingVolumeAmbientCubemapLayouts);
// voxel 표지 소비 CS 넷(52.11절 TLV5b3 — dilate·gather·간접 인자·표지 밖 복사, 타입마다 원문 하나 —
// 타입은 자기 파라미터 헤더만 받는다)이다.
constexpr shader::ShaderParameterLayout TranslucencyVolumeMarkDilateLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyVolumeMarkDilateParameters>()};
constexpr shader::ShaderParameterLayout TranslucencyVolumeMarkGatherLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyVolumeMarkGatherParameters>()};
constexpr shader::ShaderParameterLayout TranslucencyVolumeMarkIndirectArgsLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyVolumeMarkIndirectArgsParameters>()};
constexpr shader::ShaderParameterLayout TranslucencyVolumeMarkCopyLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyVolumeMarkCopyParameters>()};
constexpr shader::ShaderTypeDesc TranslucencyVolumeMarkDilateComputeDesc =
    MakeTranslucencyLightingVolumeCompute(TranslucencyVolumeMarkDilateComputeType,
                                          TranslucencyVolumeMarkDilateSource,
                                          TranslucencyVolumeMarkDilateLayouts);
constexpr shader::ShaderTypeDesc TranslucencyVolumeMarkGatherComputeDesc =
    MakeTranslucencyLightingVolumeCompute(TranslucencyVolumeMarkGatherComputeType,
                                          TranslucencyVolumeMarkGatherSource,
                                          TranslucencyVolumeMarkGatherLayouts);
constexpr shader::ShaderTypeDesc TranslucencyVolumeMarkIndirectArgsComputeDesc =
    MakeTranslucencyLightingVolumeCompute(TranslucencyVolumeMarkIndirectArgsComputeType,
                                          TranslucencyVolumeMarkIndirectArgsSource,
                                          TranslucencyVolumeMarkIndirectArgsLayouts);
constexpr shader::ShaderTypeDesc TranslucencyVolumeMarkCopyComputeDesc =
    MakeTranslucencyLightingVolumeCompute(TranslucencyVolumeMarkCopyComputeType,
                                          TranslucencyVolumeMarkCopySource,
                                          TranslucencyVolumeMarkCopyLayouts);

// voxel 구 시각화 VS·PS(52.12절 TLV7a — Deferred만, 퍼뮤테이션 없음)다.
constexpr shader::ShaderParameterLayout TranslucencyLightingVolumeVisualizeLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeVisualizeParameters>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeVisualizeConstants>()};

constexpr shader::ShaderTypeDesc
MakeTranslucencyLightingVolumeVisualize(shader::ShaderTypeName name, uint32 stage) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, TranslucencyLightingVolumeVisualizeSource, name.name,
                                   stage, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = TranslucencyLightingVolumeVisualizeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc TranslucencyLightingVolumeVisualizeVertexDesc =
    MakeTranslucencyLightingVolumeVisualize(TranslucencyLightingVolumeVisualizeVertexType,
                                            shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc TranslucencyLightingVolumeVisualizePixelDesc =
    MakeTranslucencyLightingVolumeVisualize(TranslucencyLightingVolumeVisualizePixelType,
                                            shader::ShaderStagePixel);

// 보이는 voxel 수·debug 출력 CS(52.12절 TLV7b2 — Deferred만)다.
constexpr shader::ShaderParameterLayout TranslucencyVolumeFrustumCullLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyVolumeFrustumCullParameters>(),
    shader::ShaderParameterLayoutOf<TranslucencyVolumeFrustumCullConstants>()};
constexpr shader::ShaderTypeDesc TranslucencyVolumeFrustumCullComputeDesc =
    MakeTranslucencyLightingVolumeCompute(TranslucencyVolumeFrustumCullComputeType,
                                          TranslucencyVolumeFrustumCullSource,
                                          TranslucencyVolumeFrustumCullLayouts);
constexpr shader::ShaderParameterLayout TranslucencyLightingVolumeDebugLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeDebugParameters>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeDebugConstants>()};
constexpr shader::ShaderTypeDesc TranslucencyLightingVolumeDebugComputeDesc =
    shader::CreatedOnUse(MakeTranslucencyLightingVolumeCompute(
        TranslucencyLightingVolumeDebugComputeType, TranslucencyLightingVolumeDebugSource,
        TranslucencyLightingVolumeDebugLayouts));

// 셰이더 print(52.12절 TLV7b1 — 두 렌더 경로, 퍼뮤테이션 없음)다. 머티리얼 view와 무관한 표시
// 단계라 경로를 나누지 않는다.
constexpr shader::ShaderTypeDesc
MakeDebugPrint(shader::ShaderTypeName name, const char* source, uint32 stage,
               Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, source, name.name, stage, shader::ShaderTypeOwner::Engine);
    // 항목은 CS가 쓰므로 CS 없는 형식에는 그릴 것도 없다.
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = layouts;
    return desc;
}

constexpr shader::ShaderParameterLayout DebugPrintClearLayouts[] = {
    shader::ShaderParameterLayoutOf<DebugPrintClearParameters>(),
    shader::ShaderParameterLayoutOf<DebugPrintClearConstants>()};
constexpr shader::ShaderParameterLayout DebugPrintExpandLayouts[] = {
    shader::ShaderParameterLayoutOf<DebugPrintExpandParameters>()};
constexpr shader::ShaderParameterLayout DebugPrintArgsLayouts[] = {
    shader::ShaderParameterLayoutOf<DebugPrintArgsParameters>()};
constexpr shader::ShaderParameterLayout DebugPrintPrimitiveLayouts[] = {
    shader::ShaderParameterLayoutOf<DebugPrintPrimitiveParameters>(),
    shader::ShaderParameterLayoutOf<DebugPrintPrimitiveConstants>()};
constexpr shader::ShaderParameterLayout DebugPrintTextLayouts[] = {
    shader::ShaderParameterLayoutOf<DebugPrintTextParameters>()};
constexpr shader::ShaderTypeDesc DebugPrintClearComputeDesc =
    shader::CreatedOnUse(MakeDebugPrint(DebugPrintClearComputeType, DebugPrintClearSource,
                                        shader::ShaderStageCompute, DebugPrintClearLayouts));
constexpr shader::ShaderTypeDesc DebugPrintExpandComputeDesc =
    shader::CreatedOnUse(MakeDebugPrint(DebugPrintExpandComputeType, DebugPrintExpandSource,
                                        shader::ShaderStageCompute, DebugPrintExpandLayouts));
constexpr shader::ShaderTypeDesc DebugPrintArgsComputeDesc =
    shader::CreatedOnUse(MakeDebugPrint(DebugPrintArgsComputeType, DebugPrintArgsSource,
                                        shader::ShaderStageCompute, DebugPrintArgsLayouts));
constexpr shader::ShaderTypeDesc DebugPrintPrimitiveVertexDesc =
    MakeDebugPrint(DebugPrintPrimitiveVertexType, DebugPrintPrimitiveSource,
                   shader::ShaderStageVertex, DebugPrintPrimitiveLayouts);
constexpr shader::ShaderTypeDesc DebugPrintPrimitivePixelDesc =
    MakeDebugPrint(DebugPrintPrimitivePixelType, DebugPrintPrimitiveSource,
                   shader::ShaderStagePixel, DebugPrintPrimitiveLayouts);
constexpr shader::ShaderTypeDesc DebugPrintTextVertexDesc =
    MakeDebugPrint(DebugPrintTextVertexType, DebugPrintTextSource, shader::ShaderStageVertex,
                   DebugPrintTextLayouts);
constexpr shader::ShaderTypeDesc DebugPrintTextPixelDesc = MakeDebugPrint(
    DebugPrintTextPixelType, DebugPrintTextSource, shader::ShaderStagePixel, DebugPrintTextLayouts);

// ambient cubemap 합성 PS(52.9절 TLV4b — Deferred만, Deferred 조명과 같은 퍼뮤테이션)다.
constexpr shader::ShaderParameterLayout AmbientCubemapCompositeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<AmbientCubemapCompositeParameters>(),
    shader::ShaderParameterLayoutOf<AmbientCubemapCompositeConstants>()};

constexpr shader::ShaderTypeDesc MakeAmbientCubemapCompositePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        AmbientCubemapCompositePixelType, AmbientCubemapCompositeSource,
        "AmbientCubemapCompositePixel", shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = AmbientCubemapCompositeLayouts;
    desc.permutation.dimensions = DeferredLightingDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc AmbientCubemapCompositePixelDesc =
    MakeAmbientCubemapCompositePixel();

// 구운 조명에 화면 AO를 곱하는 PS(30.6.8절 RS7e3 — Deferred만, 퍼뮤테이션 없음)다.
constexpr shader::ShaderParameterLayout StaticAmbientOcclusionLayouts[] = {
    shader::ShaderParameterLayoutOf<StaticAmbientOcclusionParameters>(),
    shader::ShaderParameterLayoutOf<StaticAmbientOcclusionConstants>()};

constexpr shader::ShaderTypeDesc MakeStaticAmbientOcclusionPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        StaticAmbientOcclusionPixelType, StaticAmbientOcclusionSource,
        "StaticAmbientOcclusionPixel", shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = StaticAmbientOcclusionLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc StaticAmbientOcclusionPixelDesc =
    MakeStaticAmbientOcclusionPixel();

// 편집 보기 모드 Stationary Light Overlap PS(Ignis 14.19.4절 — 퍼뮤테이션 없음, 개발 전용)다.
constexpr shader::ShaderParameterLayout StationaryLightOverlapLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<StationaryLightOverlapParameters>(),
    shader::ShaderParameterLayoutOf<StationaryLightOverlapConstants>()};

constexpr shader::ShaderTypeDesc MakeStationaryLightOverlapPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        StationaryLightOverlapPixelType, StationaryLightOverlapSource,
        "StationaryLightOverlapPixel", shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = StationaryLightOverlapLayouts;
    return AsViewModePass(desc);
}

constexpr shader::ShaderTypeDesc StationaryLightOverlapPixelDesc =
    MakeStationaryLightOverlapPixel();

// 다층 표면 화소 데이터 해독 PS(LayeredSurface 8.7절 — DeferredLayered만)다.
constexpr shader::ShaderParameterLayout LayeredGBufferResolveLayouts[] = {
    shader::ShaderParameterLayoutOf<LayeredGBufferResolveParameters>()};

constexpr StringView LayeredGBufferResolveTargetNames[] = {"Base", "CustomData", "StaticShadow"};
constexpr shader::ShaderPermutationDimension LayeredGBufferResolveDimensions[] = {
    shader::ShaderPermutationDimension::Bool("CLEAR_COAT_BOTTOM_NORMAL"),
    shader::ShaderPermutationDimension::Bool("IRIS_NORMAL"),
    shader::ShaderPermutationDimension::Enum("LAYERED_RESOLVE_TARGETS",
                                             LayeredGBufferResolveTargetNames)};

constexpr shader::ShaderTypeDesc MakeLayeredGBufferResolvePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        LayeredGBufferResolvePixelType, LayeredGBufferResolveSource, "LayeredGBufferResolvePixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::ShaderRenderPathDeferredLayered;
    desc.requiredFeatures = shader::ShaderFeatureAdaptiveSurface;
    desc.parameterLayouts = LayeredGBufferResolveLayouts;
    desc.permutation.dimensions = LayeredGBufferResolveDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc LayeredGBufferResolvePixelDesc = MakeLayeredGBufferResolvePixel();

// 여러 겹 화소의 조명 PS 둘이다(LayeredSurface 8.7절 — DeferredLayered만). 자원과 퍼뮤테이션은
// GBuffer 조명과 같고 draw 상수(더할 빛 — 11.2절)가 더 있다.
constexpr shader::ShaderParameterLayout LayeredClosureLightingLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<DeferredLightingParameters>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<LayeredClosureLightingConstants>()};

constexpr shader::ShaderTypeDesc
MakeLayeredClosureLightingPixel(shader::ShaderTypeName name) noexcept {
    shader::ShaderTypeDesc desc = MakeDeferredLightingPixel(name);
    desc.sourcePath = LayeredClosureLightingSource;
    desc.parameterLayouts = LayeredClosureLightingLayouts;
    desc.renderPaths = shader::ShaderRenderPathDeferredLayered;
    desc.requiredFeatures = shader::ShaderFeatureAdaptiveSurface;
    return desc;
}

constexpr shader::ShaderTypeDesc LayeredClosureLightingPixelDesc =
    WithLightingPermutations<DeferredLightingPermutationMask(LayeredClosureLightingPixelType)>(
        MakeLayeredClosureLightingPixel(LayeredClosureLightingPixelType));
constexpr shader::ShaderTypeDesc LayeredClosureReflectionPixelDesc =
    WithLightingPermutations<DeferredLightingPermutationMask(LayeredClosureReflectionPixelType)>(
        MakeLayeredClosureLightingPixel(LayeredClosureReflectionPixelType));

// 겉층의 거친 굴절을 흐리는 PS(LayeredSurface 11.2절 — DeferredLayered만)다.
constexpr shader::ShaderParameterLayout LayeredRoughRefractionLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<LayeredRoughRefractionConstants>(),
    shader::ShaderParameterLayoutOf<LayeredRoughRefractionParameters>()};

constexpr shader::ShaderTypeDesc MakeLayeredRoughRefractionPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        LayeredRoughRefractionPixelType, LayeredRoughRefractionSource,
        "LayeredRoughRefractionPixel", shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::ShaderRenderPathDeferredLayered;
    desc.requiredFeatures = shader::ShaderFeatureAdaptiveSurface;
    desc.parameterLayouts = LayeredRoughRefractionLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc LayeredRoughRefractionPixelDesc =
    MakeLayeredRoughRefractionPixel();

// closure 하나를 Radia의 GBuffer 칸으로 옮기는 PS(LayeredSurface 14.2절 — DeferredLayered만)다.
constexpr shader::ShaderParameterLayout LayeredRadiaSurfaceLayouts[] = {
    shader::ShaderParameterLayoutOf<LayeredRadiaSurfaceParameters>(),
    shader::ShaderParameterLayoutOf<LayeredRadiaSurfaceConstants>()};

constexpr shader::ShaderPermutationDimension LayeredRadiaSurfaceDimensions[] = {
    shader::ShaderPermutationDimension::Bool("LAYERED_RADIA_CUSTOM_DATA")};

constexpr shader::ShaderTypeDesc MakeLayeredRadiaSurfacePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        LayeredRadiaSurfacePixelType, LayeredRadiaSurfaceSource, "LayeredRadiaSurfacePixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::ShaderRenderPathDeferredLayered;
    desc.requiredFeatures = shader::ShaderFeatureAdaptiveSurface;
    desc.parameterLayouts = LayeredRadiaSurfaceLayouts;
    desc.permutation.dimensions = LayeredRadiaSurfaceDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc LayeredRadiaSurfacePixelDesc = MakeLayeredRadiaSurfacePixel();

// 표면 저장 시각화 PS(LayeredSurface 13.4절)다. GBuffer 저장 view도 쓴다.
constexpr shader::ShaderParameterLayout LayeredVisualizeLayouts[] = {
    shader::ShaderParameterLayoutOf<LayeredVisualizeParameters>(),
    shader::ShaderParameterLayoutOf<LayeredVisualizeConstants>()};

constexpr shader::ShaderTypeDesc MakeLayeredVisualizePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        LayeredVisualizePixelType, LayeredVisualizeSource, "LayeredVisualizePixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.parameterLayouts = LayeredVisualizeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc LayeredVisualizePixelDesc = MakeLayeredVisualizePixel();

// 볼륨 구름 그림자 맵 추적(44.5d절 VC4)이다: 추적 PS와 같은 거르기(Volume 영역)의 머티리얼 PS,
// 파라미터는 메시 pass 넷·VolumetricCloudShadow(층 기하 포함)다.
constexpr shader::ShaderParameterLayout VolumetricCloudShadowLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<MeshDrawConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudShadowConstants>()};

constexpr shader::ShaderTypeDesc MakeVolumetricCloudShadowPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        VolumetricCloudShadowPixelType, VolumetricCloudShadowSource, "VolumetricCloudShadowPixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.flags = shader::ShaderTypeMaterialShader | shader::ShaderTypeDomainSpecific;
    desc.materialShouldCompile = &VolumetricCloudTraceShouldCompile;
    desc.parameterLayouts = VolumetricCloudShadowLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VolumetricCloudShadowPixelDesc = MakeVolumetricCloudShadowPixel();

// 그림자 맵 2×2 축소·1/2 추적 복제 CS(44.5d절 VC4 — 엔진 타입, 퍼뮤테이션 없음, 모든 경로)다.
constexpr shader::ShaderParameterLayout VolumetricCloudShadowFilterLayouts[] = {
    shader::ShaderParameterLayoutOf<VolumetricCloudShadowFilterParameters>()};

constexpr shader::ShaderTypeDesc
MakeVolumetricCloudShadowCompute(shader::ShaderTypeName name) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, VolumetricCloudShadowFilterSource, name.name,
                                   shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = VolumetricCloudShadowFilterLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VolumetricCloudShadowFilterComputeDesc =
    MakeVolumetricCloudShadowCompute(VolumetricCloudShadowFilterComputeType);
constexpr shader::ShaderTypeDesc VolumetricCloudShadowTemporalComputeDesc =
    MakeVolumetricCloudShadowCompute(VolumetricCloudShadowTemporalComputeType);

// sky AO 필터 CS(44.5e절 VC5b — 엔진 타입, 퍼뮤테이션 없음, 모든 경로)다.
constexpr shader::ShaderParameterLayout VolumetricCloudSkyAoFilterLayouts[] = {
    shader::ShaderParameterLayoutOf<VolumetricCloudSkyAoFilterConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudShadowFilterParameters>()};

constexpr shader::ShaderTypeDesc MakeVolumetricCloudSkyAoFilterCompute() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        VolumetricCloudSkyAoFilterComputeType, VolumetricCloudSkyAoFilterSource,
        VolumetricCloudSkyAoFilterComputeType.name, shader::ShaderStageCompute,
        shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = VolumetricCloudSkyAoFilterLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VolumetricCloudSkyAoFilterComputeDesc =
    MakeVolumetricCloudSkyAoFilterCompute();

// 볼륨 구름 1/2 깊이·합성 PS(44.5b절 VC2 — 엔진 타입, 두 렌더 경로, 퍼뮤테이션 없음)다.
constexpr shader::ShaderParameterLayout VolumetricCloudDepthDownsampleLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudDepthDownsampleParameters>()};
constexpr shader::ShaderParameterLayout VolumetricCloudComposeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudComposeParameters>()};
// 재구성 PS(44.5c절 VC3)다.
constexpr shader::ShaderParameterLayout VolumetricCloudReconstructLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudReconstructParameters>()};
// 재구성 PS 안개 판(44.5f절 VC6h3)이다.
constexpr shader::ShaderParameterLayout VolumetricCloudReconstructFogLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudReconstructFogParameters>()};

constexpr shader::ShaderTypeDesc
MakeVolumetricCloudEnginePixel(shader::ShaderTypeName type, StringView source, StringView entry,
                               Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        type, source, entry, shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    return desc;
}

constexpr shader::ShaderTypeDesc VolumetricCloudDepthDownsamplePixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudDepthDownsamplePixelType, VolumetricCloudDepthDownsampleSource,
        "VolumetricCloudDepthDownsamplePixel", VolumetricCloudDepthDownsampleLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudComposePixelDesc =
    MakeVolumetricCloudEnginePixel(VolumetricCloudComposePixelType, VolumetricCloudComposeSource,
                                   "VolumetricCloudComposePixel", VolumetricCloudComposeLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudReconstructPixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudReconstructPixelType, VolumetricCloudReconstructSource,
        "VolumetricCloudReconstructPixel", VolumetricCloudReconstructLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudReconstructFogPixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudReconstructFogPixelType, VolumetricCloudReconstructFogSource,
        "VolumetricCloudReconstructFogPixel", VolumetricCloudReconstructFogLayouts);
// min/max 판(44.5g절 VC8c — 같은 원문·layout, 진입점만 다르다)이다.
constexpr shader::ShaderTypeDesc VolumetricCloudDepthMinMaxPixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudDepthMinMaxPixelType, VolumetricCloudDepthDownsampleSource,
        "VolumetricCloudDepthMinMaxPixel", VolumetricCloudDepthDownsampleLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudDepthMinMaxReducePixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudDepthMinMaxReducePixelType, VolumetricCloudDepthDownsampleSource,
        "VolumetricCloudDepthMinMaxReducePixel", VolumetricCloudDepthDownsampleLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudComposeMinMaxPixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudComposeMinMaxPixelType, VolumetricCloudComposeSource,
        "VolumetricCloudComposeMinMaxPixel", VolumetricCloudComposeLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudReconstructMinMaxPixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudReconstructMinMaxPixelType, VolumetricCloudReconstructSource,
        "VolumetricCloudReconstructMinMaxPixel", VolumetricCloudReconstructLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudReconstructMinMaxFogPixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudReconstructMinMaxFogPixelType, VolumetricCloudReconstructFogSource,
        "VolumetricCloudReconstructMinMaxFogPixel", VolumetricCloudReconstructFogLayouts);
// 한 표본 합성과 Mode 2 재구성(44.5g절 VC8e1 — 같은 원문·layout, 진입점만 다르다)이다.
constexpr shader::ShaderTypeDesc VolumetricCloudComposeNearestPixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudComposeNearestPixelType, VolumetricCloudComposeSource,
        "VolumetricCloudComposeNearestPixel", VolumetricCloudComposeLayouts);
// 덮개 합성(44.5g절 VC8e2 — 같은 원문·layout)이다.
constexpr shader::ShaderTypeDesc VolumetricCloudComposeHoldoutPixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudComposeHoldoutPixelType, VolumetricCloudComposeSource,
        "VolumetricCloudComposeHoldoutPixel", VolumetricCloudComposeLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudReconstructFullPixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudReconstructFullPixelType, VolumetricCloudReconstructSource,
        "VolumetricCloudReconstructFullPixel", VolumetricCloudReconstructLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudReconstructFullFogPixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudReconstructFullFogPixelType, VolumetricCloudReconstructFogSource,
        "VolumetricCloudReconstructFullFogPixel", VolumetricCloudReconstructFogLayouts);

// 구름 위 고품질 공중 원근·안개 PS(44.5f절 VC6h1)다.
constexpr shader::ShaderParameterLayout VolumetricCloudAerialPerspectiveLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudAerialPerspectiveParameters>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<CloudSkyAoSamplingConstants>()};
constexpr shader::ShaderParameterLayout VolumetricCloudFogLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudFogParameters>()};
constexpr shader::ShaderTypeDesc VolumetricCloudAerialPerspectivePixelDesc =
    MakeVolumetricCloudEnginePixel(
        VolumetricCloudAerialPerspectivePixelType, VolumetricCloudAerialPerspectiveSource,
        "VolumetricCloudAerialPerspectivePixel", VolumetricCloudAerialPerspectiveLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudFogPixelDesc =
    MakeVolumetricCloudEnginePixel(VolumetricCloudFogPixelType, VolumetricCloudFogSource,
                                   "VolumetricCloudFogPixel", VolumetricCloudFogLayouts);

// 굴절 적용 PS(28.4절 — 정점 입력 축 없음, 두 렌더 경로)다.
constexpr shader::ShaderParameterLayout DistortionApplyLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<DistortionApplyParameters>()};

constexpr shader::ShaderTypeDesc MakeDistortionApplyPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        DistortionApplyPixelType, DistortionApplySource, "DistortionApplyPixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = DistortionApplyLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc DistortionApplyPixelDesc = MakeDistortionApplyPixel();

// 굴절 적용 합성판 PS(28.4.1절 RS5c2 — 분리 반투명 합성, 1표본, 두 렌더 경로)다.
constexpr shader::ShaderParameterLayout DistortionApplyCompositeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<DistortionApplyCompositeParameters>()};

constexpr shader::ShaderTypeDesc MakeDistortionApplyCompositePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        DistortionApplyCompositePixelType, DistortionApplyCompositeSource,
        "DistortionApplyCompositePixel", shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = DistortionApplyCompositeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc DistortionApplyCompositePixelDesc =
    MakeDistortionApplyCompositePixel();

// 장면 색 복사 PS(28.7절 RS5f — 정점 입력 축 없음, 두 렌더 경로)와 MSAA 판(표본별 resolve 뒤 부호화
// — 픽셀 빈도라 요구 기능 없음, Forward+만 — MSAA는 Forward+ 경로)이다.
constexpr shader::ShaderParameterLayout SceneColorCopyLayouts[] = {
    shader::ShaderParameterLayoutOf<SceneColorCopyParameters>()};
constexpr shader::ShaderParameterLayout SceneColorCopyMsaaLayouts[] = {
    shader::ShaderParameterLayoutOf<SceneColorCopyMsaaParameters>()};
constexpr shader::ShaderPermutationDimension SceneColorCopyMsaaDimensions[] = {
    shader::ShaderPermutationDimension::SparseInt("MSAA_SAMPLE_COUNT", MsaaShaderSampleCounts)};

constexpr shader::ShaderTypeDesc MakeSceneColorCopyPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SceneColorCopyPixelType, SceneColorCopySource, "SceneColorCopyPixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = SceneColorCopyLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc MakeSceneColorCopyMsaaPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SceneColorCopyMsaaPixelType, SceneColorCopySource, "SceneColorCopyMsaaPixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = SceneColorCopyMsaaLayouts;
    desc.permutation.dimensions = SceneColorCopyMsaaDimensions;
    desc.renderPaths = shader::ShaderRenderPathForwardPlus;
    return desc;
}

constexpr shader::ShaderTypeDesc SceneColorCopyPixelDesc = MakeSceneColorCopyPixel();
constexpr shader::ShaderTypeDesc SceneColorCopyMsaaPixelDesc = MakeSceneColorCopyMsaaPixel();

// motion vector offset 합치기 PS(54.7절 TS5b — 정점 입력 축 없음, 두 렌더 경로)다.
constexpr shader::ShaderParameterLayout MotionVectorOffsetLayouts[] = {
    shader::ShaderParameterLayoutOf<MotionVectorOffsetConstants>()};

constexpr shader::ShaderTypeDesc MakeMotionVectorOffsetPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        MotionVectorOffsetPixelType, MotionVectorOffsetSource, "MotionVectorOffsetPixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = MotionVectorOffsetLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc MotionVectorOffsetPixelDesc = MakeMotionVectorOffsetPixel();

// custom stencil 복사 PS(51.9.5절 PP6b — 정점 입력 축 없음, 두 렌더 경로)다.
constexpr shader::ShaderParameterLayout CustomStencilCopyLayouts[] = {
    shader::ShaderParameterLayoutOf<CustomStencilCopyParameters>()};

constexpr shader::ShaderTypeDesc MakeCustomStencilCopyPixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        CustomStencilCopyPixelType, CustomStencilCopySource, "CustomStencilCopyPixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = CustomStencilCopyLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc CustomStencilCopyPixelDesc = MakeCustomStencilCopyPixel();

// sky atmosphere LUT CS 다섯과 하늘 pass PS(28.5절 RS5d2·28.8절 RS5g — 정점 입력 축·퍼뮤테이션
// 없음, 모든 형식)다. 구름 그림자 표본 값(44.5d절 VC4b5)은 LUT CS가 buffer로(GLES compute uniform
// 상한), 하늘 PS가 공유 slot CloudShadowSampling으로 읽는다.
constexpr shader::ShaderParameterLayout SkyAtmosphereLutLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereLutParameters>()};

constexpr shader::ShaderTypeDesc MakeSkyAtmosphereLutCompute(shader::ShaderTypeName name,
                                                             StringView entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, SkyAtmosphereLutsSource, entry, shader::ShaderStageCompute,
                                   shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = SkyAtmosphereLutLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SkyTransmittanceLutComputeDesc =
    MakeSkyAtmosphereLutCompute(SkyTransmittanceLutComputeType, "SkyTransmittanceLutCompute");
constexpr shader::ShaderTypeDesc SkyMultiScatteringLutComputeDesc =
    MakeSkyAtmosphereLutCompute(SkyMultiScatteringLutComputeType, "SkyMultiScatteringLutCompute");
constexpr shader::ShaderTypeDesc SkyViewLutComputeDesc =
    MakeSkyAtmosphereLutCompute(SkyViewLutComputeType, "SkyViewLutCompute");
constexpr shader::ShaderTypeDesc SkyAerialPerspectiveVolumeComputeDesc =
    MakeSkyAtmosphereLutCompute(SkyAerialPerspectiveVolumeComputeType,
                                "SkyAerialPerspectiveVolumeCompute");
constexpr shader::ShaderTypeDesc SkyDistantLightLutComputeDesc =
    MakeSkyAtmosphereLutCompute(SkyDistantLightLutComputeType, "SkyDistantLightLutCompute");

// sky light capture CS 넷(30.2절 RS7a1 — 정점 입력 축·퍼뮤테이션 없음, 모든 형식)이다. capture는
// SkyAtmosphere·Fog 상수(capture 위치 값)와 대기 LUT를, 축소·필터·SH는 cube 원본과 대상을 쓴다.
constexpr shader::ShaderParameterLayout SkyLightCaptureLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightPassConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightParameters>()};

constexpr shader::ShaderTypeDesc MakeSkyLightCaptureCompute(shader::ShaderTypeName name,
                                                            StringView entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, SkyLightCaptureSource, entry, shader::ShaderStageCompute,
                                   shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = SkyLightCaptureLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SkyCaptureComputeDesc =
    MakeSkyLightCaptureCompute(SkyCaptureComputeType, "SkyCaptureCompute");
constexpr shader::ShaderTypeDesc SkyCubeDownsampleComputeDesc =
    MakeSkyLightCaptureCompute(SkyCubeDownsampleComputeType, "SkyCubeDownsampleCompute");
constexpr shader::ShaderTypeDesc SkyCubeFilterComputeDesc =
    MakeSkyLightCaptureCompute(SkyCubeFilterComputeType, "SkyCubeFilterCompute");
constexpr shader::ShaderTypeDesc SkyIrradianceComputeDesc =
    MakeSkyLightCaptureCompute(SkyIrradianceComputeType, "SkyIrradianceCompute");
constexpr shader::ShaderTypeDesc ReflectionCaptureFaceComputeDesc =
    MakeSkyLightCaptureCompute(ReflectionCaptureFaceComputeType, "ReflectionCaptureFaceCompute");
constexpr shader::ShaderTypeDesc ReflectionCaptureCopyComputeDesc =
    MakeSkyLightCaptureCompute(ReflectionCaptureCopyComputeType, "ReflectionCaptureCopyCompute");
constexpr shader::ShaderTypeDesc ReflectionCaptureBrightnessComputeDesc =
    MakeSkyLightCaptureCompute(ReflectionCaptureBrightnessComputeType,
                               "ReflectionCaptureBrightnessCompute");
constexpr shader::ShaderTypeDesc SkyIrradianceRowsComputeDesc =
    MakeSkyLightCaptureCompute(SkyIrradianceRowsComputeType, "SkyIrradianceRowsCompute");
constexpr shader::ShaderTypeDesc SkyCubemapCopyComputeDesc =
    MakeSkyLightCaptureCompute(SkyCubemapCopyComputeType, "SkyCubemapCopyCompute");

// 실시간 sky light capture 구름 합성 PS(44.5f절 VC6d1 — 엔진 타입, 퍼뮤테이션 없음, 모든 형식)다.
constexpr shader::ShaderParameterLayout SkyCloudComposeLayouts[] = {
    shader::ShaderParameterLayoutOf<SkyLightPassConstants>(),
    shader::ShaderParameterLayoutOf<SkyCloudComposeParameters>()};

constexpr shader::ShaderTypeDesc MakeSkyCloudComposePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SkyCloudComposePixelType, SkyCloudComposeSource, "SkyCloudComposePixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = SkyCloudComposeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SkyCloudComposePixelDesc = MakeSkyCloudComposePixel();

constexpr shader::ShaderParameterLayout SkyAtmospherePassLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmospherePassParameters>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<CloudSkyAoSamplingConstants>()};

constexpr shader::ShaderTypeDesc MakeSkyAtmospherePixel() noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        SkyAtmospherePixelType, SkyAtmospherePassSource, "SkyAtmospherePixel",
        shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = SkyAtmospherePassLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc SkyAtmospherePixelDesc = MakeSkyAtmospherePixel();

// 표본별 판(31.9절 RS8b1 — 하늘·안개·굴절 적용, 정점 입력 축 없음, 두 렌더 경로)이다. 1표본 판과
// 같은 원문이고 퍼뮤테이션 MSAA_SAMPLE_COUNT {4, 2}(RenderBase MSAA resolve와 같은 번호), 요구 기능
// sampleRateShading(SV_SampleIndex — ShaderSystem 7.2절 7항), 렌더 경로 Forward+만(MSAA는 Forward+
// 경로 — Deferred는 1표본으로 강제한다, 31.3절·UE도 같다)이다.
constexpr shader::ShaderPermutationDimension MsaaSampleCountDimensions[] = {
    shader::ShaderPermutationDimension::SparseInt("MSAA_SAMPLE_COUNT", MsaaShaderSampleCounts)};
constexpr shader::ShaderParameterLayout HeightFogMsaaLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogMsaaParameters>()};
constexpr shader::ShaderParameterLayout SkyAtmospherePassMsaaLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmospherePassMsaaParameters>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<CloudSkyAoSamplingConstants>()};
constexpr shader::ShaderParameterLayout DistortionApplyMsaaLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<DistortionApplyMsaaParameters>()};
// 볼륨 구름 합성 표본별 판(44.5f절 VC6g)이다.
constexpr shader::ShaderParameterLayout VolumetricCloudComposeMsaaLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudConstants>(),
    shader::ShaderParameterLayoutOf<HeightFogConstants>(),
    shader::ShaderParameterLayoutOf<VolumetricCloudComposeMsaaParameters>()};

constexpr shader::ShaderTypeDesc
MakeMsaaPassPixel(shader::ShaderTypeName name, StringView source, StringView entry,
                  Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, entry, shader::ShaderStagePixel, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    desc.permutation.dimensions = MsaaSampleCountDimensions;
    desc.requiredFeatures = shader::ShaderFeatureSampleRateShading;
    desc.renderPaths = shader::ShaderRenderPathForwardPlus;
    return desc;
}

constexpr shader::ShaderTypeDesc HeightFogMsaaPixelDesc = MakeMsaaPassPixel(
    HeightFogMsaaPixelType, HeightFogSource, "HeightFogMsaaPixel", HeightFogMsaaLayouts);
constexpr shader::ShaderTypeDesc SkyAtmosphereMsaaPixelDesc =
    MakeMsaaPassPixel(SkyAtmosphereMsaaPixelType, SkyAtmospherePassSource, "SkyAtmosphereMsaaPixel",
                      SkyAtmospherePassMsaaLayouts);
constexpr shader::ShaderTypeDesc DistortionApplyMsaaPixelDesc =
    MakeMsaaPassPixel(DistortionApplyMsaaPixelType, DistortionApplySource,
                      "DistortionApplyMsaaPixel", DistortionApplyMsaaLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudComposeMsaaPixelDesc =
    MakeMsaaPassPixel(VolumetricCloudComposeMsaaPixelType, VolumetricCloudComposeSource,
                      "VolumetricCloudComposeMsaaPixel", VolumetricCloudComposeMsaaLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudComposeMinMaxMsaaPixelDesc =
    MakeMsaaPassPixel(VolumetricCloudComposeMinMaxMsaaPixelType, VolumetricCloudComposeSource,
                      "VolumetricCloudComposeMinMaxMsaaPixel", VolumetricCloudComposeMsaaLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudComposeNearestMsaaPixelDesc =
    MakeMsaaPassPixel(VolumetricCloudComposeNearestMsaaPixelType, VolumetricCloudComposeSource,
                      "VolumetricCloudComposeNearestMsaaPixel", VolumetricCloudComposeMsaaLayouts);
constexpr shader::ShaderTypeDesc VolumetricCloudComposeHoldoutMsaaPixelDesc =
    MakeMsaaPassPixel(VolumetricCloudComposeHoldoutMsaaPixelType, VolumetricCloudComposeSource,
                      "VolumetricCloudComposeHoldoutMsaaPixel", VolumetricCloudComposeMsaaLayouts);

// 분리 반투명 합성 PS(28.4.2절 RS5c3 — 정점 입력 축 없음, 두 렌더 경로)와 표본별
// 판(Forward+만)이다.
constexpr shader::ShaderParameterLayout TranslucencyComposeLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyComposeParameters>()};
constexpr shader::ShaderParameterLayout TranslucencyComposeMsaaLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucencyComposeMsaaParameters>()};

constexpr shader::ShaderTypeDesc MakeTranslucencyComposePixel(shader::ShaderTypeName name,
                                                              StringView entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, TranslucencyComposeSource, entry, shader::ShaderStagePixel,
                                   shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = TranslucencyComposeLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc TranslucencyComposePixelDesc =
    MakeTranslucencyComposePixel(TranslucencyComposePixelType, "TranslucencyComposePixel");
constexpr shader::ShaderTypeDesc TranslucencyComposeMsaaPixelDesc =
    MakeMsaaPassPixel(TranslucencyComposeMsaaPixelType, TranslucencyComposeSource,
                      "TranslucencyComposeMsaaPixel", TranslucencyComposeMsaaLayouts);
// alpha 통과 판(46.8절 HO5)이다.
constexpr shader::ShaderTypeDesc TranslucencyComposePassthroughPixelDesc =
    MakeTranslucencyComposePixel(TranslucencyComposePassthroughPixelType,
                                 "TranslucencyComposePassthroughPixel");
constexpr shader::ShaderTypeDesc TranslucencyComposePassthroughMsaaPixelDesc =
    MakeMsaaPassPixel(TranslucencyComposePassthroughMsaaPixelType, TranslucencyComposeSource,
                      "TranslucencyComposePassthroughMsaaPixel", TranslucencyComposeMsaaLayouts);

// 반투명 holdout 초기화·합성 PS(46.7절 HO4 — 정점 입력 축 없음, 두 렌더 경로)와 표본별
// 판(Forward+만)이다.
constexpr shader::ShaderParameterLayout TranslucentHoldoutLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucentHoldoutInputParameters>()};
constexpr shader::ShaderParameterLayout TranslucentHoldoutMsaaLayouts[] = {
    shader::ShaderParameterLayoutOf<TranslucentHoldoutInputMsaaParameters>()};

constexpr shader::ShaderTypeDesc MakeTranslucentHoldoutPixel(shader::ShaderTypeName name,
                                                             StringView entry) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, TranslucentHoldoutSource, entry, shader::ShaderStagePixel,
                                   shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = TranslucentHoldoutLayouts;
    return desc;
}

constexpr shader::ShaderTypeDesc TranslucentHoldoutInitPixelDesc =
    MakeTranslucentHoldoutPixel(TranslucentHoldoutInitPixelType, "TranslucentHoldoutInitPixel");
constexpr shader::ShaderTypeDesc TranslucentHoldoutInitMsaaPixelDesc =
    MakeMsaaPassPixel(TranslucentHoldoutInitMsaaPixelType, TranslucentHoldoutSource,
                      "TranslucentHoldoutInitMsaaPixel", TranslucentHoldoutMsaaLayouts);
constexpr shader::ShaderTypeDesc TranslucentHoldoutComposePixelDesc = MakeTranslucentHoldoutPixel(
    TranslucentHoldoutComposePixelType, "TranslucentHoldoutComposePixel");
constexpr shader::ShaderTypeDesc TranslucentHoldoutComposeMsaaPixelDesc =
    MakeMsaaPassPixel(TranslucentHoldoutComposeMsaaPixelType, TranslucentHoldoutSource,
                      "TranslucentHoldoutComposeMsaaPixel", TranslucentHoldoutMsaaLayouts);

// 후처리 사슬(29장 RS6a — histogram 진단 출력(51.4.6절 PP1f4) 말고는 퍼뮤테이션 없음, 모든
// 형식)이다.
constexpr shader::ShaderParameterLayout PostHistogramLayouts[] = {
    shader::ShaderParameterLayoutOf<PostHistogramConstants>()};
constexpr shader::ShaderPermutationDimension PostHistogramDimensions[] = {
    shader::ShaderPermutationDimension::Bool(PostHistogramDebugOutputDefine)};
// illuminance 노출 CS 둘(51.4.6절 PP1f4)이다.
constexpr shader::ShaderParameterLayout ExposureIlluminanceSetupLayouts[] = {
    shader::ShaderParameterLayoutOf<ExposureIlluminanceSetupParameters>(),
    shader::ShaderParameterLayoutOf<ExposureIlluminanceSetupConstants>()};
constexpr shader::ShaderParameterLayout ExposureIlluminanceLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeConstants>(),
    shader::ShaderParameterLayoutOf<ExposureIlluminanceParameters>(),
    shader::ShaderParameterLayoutOf<ExposureIlluminanceConstants>()};
// 노출 CS 둘은 지역 노출 상수 블록(51.4.3절 PP1c1)을 같이 읽는다.
constexpr shader::ShaderParameterLayout EyeAdaptationLayouts[] = {
    shader::ShaderParameterLayoutOf<EyeAdaptationConstants>(),
    shader::ShaderParameterLayoutOf<LocalExposureConstants>()};
constexpr shader::ShaderParameterLayout BasicEyeAdaptationLayouts[] = {
    shader::ShaderParameterLayoutOf<BasicEyeAdaptationConstants>(),
    shader::ShaderParameterLayoutOf<LocalExposureConstants>()};
constexpr shader::ShaderParameterLayout LocalExposureGridLayouts[] = {
    shader::ShaderParameterLayoutOf<LocalExposureGridConstants>()};
constexpr shader::ShaderParameterLayout LocalExposureLogLuminanceLayouts[] = {
    shader::ShaderParameterLayoutOf<LocalExposureLogLuminanceConstants>()};
constexpr shader::ShaderParameterLayout LocalExposureFusionSetupLayouts[] = {
    shader::ShaderParameterLayoutOf<LocalExposureFusionSetupConstants>()};
constexpr shader::ShaderParameterLayout LocalExposureFusionBlendLayouts[] = {
    shader::ShaderParameterLayoutOf<LocalExposureFusionBlendConstants>()};
// tone map·bloom 축소는 지역 노출 상수 블록(51.4.3절 PP1c2)을, tone map은 렌즈 상수 블록(51.7.3절
// PP4a)도 같이 읽는다.
constexpr shader::ShaderParameterLayout PostTonemapLayouts[] = {
    shader::ShaderParameterLayoutOf<PostTonemapConstants>(),
    shader::ShaderParameterLayoutOf<LocalExposureConstants>(),
    shader::ShaderParameterLayoutOf<PostLensConstants>()};
constexpr shader::ShaderParameterLayout BloomDownsampleLayouts[] = {
    shader::ShaderParameterLayoutOf<BloomDownsampleConstants>(),
    shader::ShaderParameterLayoutOf<LocalExposureConstants>()};
constexpr shader::ShaderParameterLayout BloomBlurLayouts[] = {
    shader::ShaderParameterLayoutOf<BloomBlurConstants>()};
constexpr shader::ShaderParameterLayout PostFxaaLayouts[] = {
    shader::ShaderParameterLayoutOf<PostFxaaConstants>()};
constexpr shader::ShaderParameterLayout PostSmaaLayouts[] = {
    shader::ShaderParameterLayoutOf<PostSmaaConstants>()};
constexpr shader::ShaderParameterLayout PostUpscaleLayouts[] = {
    shader::ShaderParameterLayoutOf<PostUpscaleConstants>()};
constexpr shader::ShaderParameterLayout PostCanvasTextLayouts[] = {
    shader::ShaderParameterLayoutOf<PostCanvasTextConstants>()};
// 지역 노출 가시화는 지역 노출 상수 블록(51.4.5절 PP1e2)을 같이 읽는다.
constexpr shader::ShaderParameterLayout VisualizeLocalExposureLayouts[] = {
    shader::ShaderParameterLayoutOf<VisualizeLocalExposureConstants>(),
    shader::ShaderParameterLayoutOf<LocalExposureConstants>()};
constexpr shader::ShaderParameterLayout VisualizeBufferLayouts[] = {
    shader::ShaderParameterLayoutOf<VisualizeBufferConstants>()};
constexpr shader::ShaderParameterLayout VisualizeHdrLayouts[] = {
    shader::ShaderParameterLayoutOf<VisualizeHdrConstants>()};
constexpr shader::ShaderParameterLayout VisualizeDepthOfFieldLayouts[] = {
    shader::ShaderParameterLayoutOf<VisualizeDepthOfFieldConstants>()};
constexpr shader::ShaderParameterLayout VisualizeMotionLayouts[] = {
    shader::ShaderParameterLayoutOf<VisualizeMotionConstants>()};
constexpr shader::ShaderParameterLayout PostHistogramReduceLayouts[] = {
    shader::ShaderParameterLayoutOf<PostHistogramReduceConstants>()};
constexpr shader::ShaderParameterLayout PostTemporalAALayouts[] = {
    shader::ShaderParameterLayoutOf<PostTemporalAAConstants>()};
constexpr shader::ShaderParameterLayout PostTranslucencyComposeLayouts[] = {
    shader::ShaderParameterLayoutOf<PostTranslucencyComposeConstants>()};

constexpr shader::ShaderTypeDesc
MakePostChainType(shader::ShaderTypeName name, StringView source, StringView entry, uint32 stage,
                  Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, source, entry, stage, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    return desc;
}

constexpr shader::ShaderTypeDesc MakePostHistogramCompute() noexcept {
    shader::ShaderTypeDesc desc =
        MakePostChainType(PostHistogramComputeType, PostHistogramSource, "PostHistogramCompute",
                          shader::ShaderStageCompute, PostHistogramLayouts);
    desc.permutation.dimensions = PostHistogramDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc PostHistogramComputeDesc = MakePostHistogramCompute();
constexpr shader::ShaderTypeDesc ExposureIlluminanceSetupComputeDesc = MakePostChainType(
    ExposureIlluminanceSetupComputeType, ExposureIlluminanceSetupSource,
    "ExposureIlluminanceSetupCompute", shader::ShaderStageCompute, ExposureIlluminanceSetupLayouts);

constexpr shader::ShaderTypeDesc MakeExposureIlluminanceCompute() noexcept {
    shader::ShaderTypeDesc desc = MakePostChainType(
        ExposureIlluminanceComputeType, ExposureIlluminanceSource, "ExposureIlluminanceCompute",
        shader::ShaderStageCompute, ExposureIlluminanceLayouts);
    desc.renderPaths = shader::DeferredShaderRenderPaths;
    desc.permutation.dimensions = DeferredLightingDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc ExposureIlluminanceComputeDesc = MakeExposureIlluminanceCompute();
constexpr shader::ShaderTypeDesc EyeAdaptationComputeDesc =
    MakePostChainType(EyeAdaptationComputeType, EyeAdaptationSource, "EyeAdaptationCompute",
                      shader::ShaderStageCompute, EyeAdaptationLayouts);
constexpr shader::ShaderTypeDesc BasicEyeAdaptationComputeDesc = MakePostChainType(
    BasicEyeAdaptationComputeType, BasicEyeAdaptationSource, "BasicEyeAdaptationCompute",
    shader::ShaderStageCompute, BasicEyeAdaptationLayouts);
// readback 판 CS는 상수가 없다(51.4.3절 PP1c1 — 평균 지역 노출을 텍스처로 읽는다).
constexpr shader::ShaderTypeDesc PostExposureReadbackComputeDesc = MakePostChainType(
    PostExposureReadbackComputeType, PostExposureReadbackSource, "PostExposureReadbackCompute",
    shader::ShaderStageCompute, Span<const shader::ShaderParameterLayout>());
constexpr shader::ShaderTypeDesc LocalExposureGridComputeDesc = MakePostChainType(
    LocalExposureGridComputeType, LocalExposureGridSource, "LocalExposureGridCompute",
    shader::ShaderStageCompute, LocalExposureGridLayouts);
constexpr shader::ShaderTypeDesc LocalExposureLogLuminanceComputeDesc =
    MakePostChainType(LocalExposureLogLuminanceComputeType, LocalExposureLogLuminanceSource,
                      "LocalExposureLogLuminanceCompute", shader::ShaderStageCompute,
                      LocalExposureLogLuminanceLayouts);
constexpr shader::ShaderTypeDesc LocalExposureFusionSetupComputeDesc = MakePostChainType(
    LocalExposureFusionSetupComputeType, LocalExposureFusionSetupSource,
    "LocalExposureFusionSetupCompute", shader::ShaderStageCompute, LocalExposureFusionSetupLayouts);
constexpr shader::ShaderTypeDesc LocalExposureFusionBlendComputeDesc = MakePostChainType(
    LocalExposureFusionBlendComputeType, LocalExposureFusionBlendSource,
    "LocalExposureFusionBlendCompute", shader::ShaderStageCompute, LocalExposureFusionBlendLayouts);
constexpr shader::ShaderTypeDesc PostTonemapPixelDesc =
    MakePostChainType(PostTonemapPixelType, PostTonemapSource, "PostTonemapPixel",
                      shader::ShaderStagePixel, PostTonemapLayouts);
constexpr shader::ShaderTypeDesc BloomDownsampleComputeDesc =
    MakePostChainType(BloomDownsampleComputeType, BloomDownsampleSource, "BloomDownsampleCompute",
                      shader::ShaderStageCompute, BloomDownsampleLayouts);
constexpr shader::ShaderTypeDesc BloomBlurComputeDesc =
    MakePostChainType(BloomBlurComputeType, BloomBlurSource, "BloomBlurCompute",
                      shader::ShaderStageCompute, BloomBlurLayouts);
constexpr shader::ShaderTypeDesc PostTemporalAAUpsampleComputeDesc = MakePostChainType(
    PostTemporalAAUpsampleComputeType, PostTemporalAASource, "PostTemporalAAUpsampleCompute",
    shader::ShaderStageCompute, PostTemporalAALayouts);
constexpr shader::ShaderTypeDesc PostTemporalAAMainComputeDesc = MakePostChainType(
    PostTemporalAAMainComputeType, PostTemporalAASource, "PostTemporalAAMainCompute",
    shader::ShaderStageCompute, PostTemporalAALayouts);
constexpr shader::ShaderTypeDesc PostTemporalAALightShaftComputeDesc = MakePostChainType(
    PostTemporalAALightShaftComputeType, PostTemporalAASource, "PostTemporalAALightShaftCompute",
    shader::ShaderStageCompute, PostTemporalAALayouts);
constexpr shader::ShaderTypeDesc PostFxaaPixelDesc = MakePostChainType(
    PostFxaaPixelType, PostFxaaSource, "PostFxaaPixel", shader::ShaderStagePixel, PostFxaaLayouts);
constexpr shader::ShaderTypeDesc PostSmaaEdgePixelDesc =
    MakePostChainType(PostSmaaEdgePixelType, PostSmaaSource, "PostSmaaEdgePixel",
                      shader::ShaderStagePixel, PostSmaaLayouts);
constexpr shader::ShaderTypeDesc PostSmaaWeightPixelDesc =
    MakePostChainType(PostSmaaWeightPixelType, PostSmaaSource, "PostSmaaWeightPixel",
                      shader::ShaderStagePixel, PostSmaaLayouts);
constexpr shader::ShaderTypeDesc PostSmaaBlendPixelDesc =
    MakePostChainType(PostSmaaBlendPixelType, PostSmaaSource, "PostSmaaBlendPixel",
                      shader::ShaderStagePixel, PostSmaaLayouts);
constexpr shader::ShaderTypeDesc PostUpscalePixelDesc =
    MakePostChainType(PostUpscalePixelType, PostUpscaleSource, "PostUpscalePixel",
                      shader::ShaderStagePixel, PostUpscaleLayouts);
constexpr shader::ShaderTypeDesc PostCanvasTextPixelDesc =
    MakePostChainType(PostCanvasTextPixelType, PostCanvasTextSource, "PostCanvasTextPixel",
                      shader::ShaderStagePixel, PostCanvasTextLayouts);
constexpr shader::ShaderTypeDesc VisualizeLocalExposurePixelDesc = MakePostChainType(
    VisualizeLocalExposurePixelType, VisualizeLocalExposureSource, "VisualizeLocalExposurePixel",
    shader::ShaderStagePixel, VisualizeLocalExposureLayouts);
constexpr shader::ShaderTypeDesc VisualizeBufferPixelDesc =
    MakePostChainType(VisualizeBufferPixelType, VisualizeBufferSource, "VisualizeBufferPixel",
                      shader::ShaderStagePixel, VisualizeBufferLayouts);
constexpr shader::ShaderTypeDesc VisualizeHdrPixelDesc =
    MakePostChainType(VisualizeHdrPixelType, VisualizeHdrSource, "VisualizeHdrPixel",
                      shader::ShaderStagePixel, VisualizeHdrLayouts);
constexpr shader::ShaderTypeDesc VisualizeMotionBlurPixelDesc =
    MakePostChainType(VisualizeMotionBlurPixelType, VisualizeMotionBlurSource,
                      "VisualizeMotionBlurPixel", shader::ShaderStagePixel, VisualizeMotionLayouts);
constexpr shader::ShaderTypeDesc VisualizeReprojectionPixelDesc = MakePostChainType(
    VisualizeReprojectionPixelType, VisualizeReprojectionSource, "VisualizeReprojectionPixel",
    shader::ShaderStagePixel, VisualizeMotionLayouts);
constexpr shader::ShaderTypeDesc VisualizeDepthOfFieldPixelDesc = MakePostChainType(
    VisualizeDepthOfFieldPixelType, VisualizeDepthOfFieldSource, "VisualizeDepthOfFieldPixel",
    shader::ShaderStagePixel, VisualizeDepthOfFieldLayouts);
constexpr shader::ShaderTypeDesc PostHistogramReduceComputeDesc = MakePostChainType(
    PostHistogramReduceComputeType, PostHistogramReduceSource, "PostHistogramReduceCompute",
    shader::ShaderStageCompute, PostHistogramReduceLayouts);
constexpr shader::ShaderTypeDesc PostTranslucencyComposeComputeDesc = MakePostChainType(
    PostTranslucencyComposeComputeType, PostTranslucencyComposeSource,
    "PostTranslucencyComposeCompute", shader::ShaderStageCompute, PostTranslucencyComposeLayouts);

constexpr const shader::ShaderTypeDesc* Types[] = {
    &DepthPassVertexDesc,
    &DepthPassPixelDesc,
    &ForwardOpaqueVertexDesc,
    &ForwardOpaquePixelDesc,
    &GBufferVertexDesc,
    &GBufferPixelDesc,
    &LayeredGBufferVertexDesc,
    &LayeredGBufferPixelDesc,
    &PolyteMaterialRasterVertexDesc,
    &PolyteMaterialRasterPixelDesc,
    &PolyteMaterialRasterClusterComputeDesc,
    &PolyteMaterialRasterPatchComputeDesc,
    &PolyteShadowMaterialVertexDesc,
    &PolyteShadowMaterialPixelDesc,
    &PolyteShadowMaterialClusterComputeDesc,
    &PolyteShadowMaterialPatchComputeDesc,
    &PolyteViewDepthMaterialVertexDesc,
    &PolyteViewDepthMaterialPixelDesc,
    &PolyteHitProxyMaterialPixelDesc,
    &PolyteEditorSelectionMaterialPixelDesc,
    &PolyteRadiaCardVertexDesc,
    &PolyteRadiaCardPixelDesc,
    &DepthPositionOnlyVertexDesc,
    &VelocityPositionOnlyVertexDesc,
    &VelocityPositionOnlyPixelDesc,
    &VelocityMaterialVertexDesc,
    &VelocityMaterialPixelDesc,
    &WireframeVertexDesc,
    &WireframePixelDesc,
    &WireframeMaterialVertexDesc,
    &WireframeMaterialPixelDesc,
    &LightmapDensityVertexDesc,
    &LightmapDensityPixelDesc,
    &LightmapDensityMaterialVertexDesc,
    &LightmapDensityMaterialPixelDesc,
    &StationaryLightOverlapPixelDesc,
    &HitProxyVertexDesc,
    &HitProxyPixelDesc,
    &EditorSelectionPixelDesc,
    &HitProxyMaterialVertexDesc,
    &HitProxyMaterialPixelDesc,
    &EditorSelectionMaterialPixelDesc,
    &TerrainGrassVertexDesc,
    &TerrainGrassPixelDesc,
    &SurfaceMaterialTraceVertexDesc,
    &SurfaceMaterialTracePixelDesc,
    &RuntimeVirtualTextureVertexDesc,
    &RuntimeVirtualTexturePixelDesc,
    &RenderTargetQuadVertexDesc,
    &RenderTargetQuadPixelDesc,
    &HzbBuildComputeDesc,
    &LightGridCountComputeDesc,
    &LightGridScanGroupComputeDesc,
    &LightGridScanAddComputeDesc,
    &LightGridWriteComputeDesc,
    &LightGridFeedbackComputeDesc,
    &DeferredLightingPixelDesc,
    &DeferredDefaultLitPixelDesc,
    &DeferredToonLightingPixelDesc,
    &ReflectionEnvironmentToonPixelDesc,
    &ReflectionEnvironmentPixelDesc,
    &ScreenSpaceReflectionsPixelDesc,
    &ScreenSpaceReflectionsTemporalPixelDesc,
    &VoxelClearBrickComputeDesc,
    &VoxelizeOpacityComputeDesc,
    &VoxelizeTerrainOpacityComputeDesc,
    &VoxelAmbientOcclusionComputeDesc,
    &VoxelAmbientOcclusionUpsampleComputeDesc,
    &VoxelGatherMaterialComputeDesc,
    &VoxelInjectLightComputeDesc,
    &VoxelBounceComputeDesc,
    &VoxelReduceDirectionalComputeDesc,
    &VoxelMaterialVertexDesc,
    &VoxelMaterialPixelDesc,
    &SingleLayerWaterCompositePixelDesc,
    &RectLightAtlasFillPixelDesc,
    &RectLightAtlasFilterPixelDesc,
    &LightProfileAtlasFillPixelDesc,
    &ToonProfileAtlasFillPixelDesc,
    &SpecularProfileAtlasFillPixelDesc,
    &SubsurfaceRecombinePixelDesc,
    &SubsurfaceTileMarkComputeDesc,
    &SubsurfaceTileListComputeDesc,
    &SubsurfaceSetupComputeDesc,
    &SubsurfaceSeparableComputeDesc,
    &SubsurfaceTileTypeListComputeDesc,
    &SubsurfaceBurleySetupComputeDesc,
    &SubsurfaceBurleyProfileIdClearComputeDesc,
    &SubsurfaceBurleyMipComputeDesc,
    &SubsurfaceBurleySampleComputeDesc,
    &SubsurfaceBurleyVarianceComputeDesc,
    &AmbientOcclusionSetupComputeDesc,
    &AmbientOcclusionComputeDesc,
    &GtaoCombinedComputeDesc,
    &GtaoSpatialFilterComputeDesc,
    &GtaoTemporalFilterComputeDesc,
    &GtaoUpsampleComputeDesc,
    &HeightFogPixelDesc,
    &LightShaftDownsampleOcclusionPixelDesc,
    &LightShaftDownsampleBloomPixelDesc,
    &LightShaftPrefilterPixelDesc,
    &LightShaftBlurPixelDesc,
    &LightShaftFinishOcclusionPixelDesc,
    &LightShaftApplyPixelDesc,
    &TranslucentVertexDesc,
    &TranslucentPixelDesc,
    &TranslucentVolumeVertexDesc,
    &TranslucentVolumePixelDesc,
    &DistortionVertexDesc,
    &DistortionPixelDesc,
    &SingleLayerWaterVertexDesc,
    &SingleLayerWaterForwardPixelDesc,
    &SingleLayerWaterGBufferPixelDesc,
    &DistortionApplyPixelDesc,
    &DistortionApplyCompositePixelDesc,
    &SceneColorCopyPixelDesc,
    &CustomStencilCopyPixelDesc,
    &MotionVectorOffsetPixelDesc,
    &SceneColorCopyMsaaPixelDesc,
    &DeferredDecalVertexDesc,
    &DeferredDecalPixelDesc,
    &DBufferDecalPixelDesc,
    &DeferredDecalEmissivePixelDesc,
    &DeferredDecalAmbientOcclusionPixelDesc,
    &LightFunctionAtlasPixelDesc,
    &PostMaterialPixelDesc,
    &PostMaterialCopyPixelDesc,
    &VolumetricFogVoxelizeVertexDesc,
    &VolumetricFogVoxelizePixelDesc,
    &VolumetricFogVoxelizeSpriteVertexDesc,
    &VolumetricFogVoxelizeSpritePixelDesc,
    &VolumetricCloudTracePixelDesc,
    &VolumetricCloudTraceComputeDesc,
    &VolumetricCloudTraceMinMaxComputeDesc,
    &VolumetricCloudEmptySpaceSkippingComputeDesc,
    &PathTracingCloudMapComputeDesc,
    &PathTracingCloudWalkComputeDesc,
    &PathTracingCloudShadowComputeDesc,
    &HeterogeneousVolumeSingleScatteringComputeDesc,
    &HeterogeneousVolumeLightingCacheComputeDesc,
    &HeterogeneousVolumeShadowMapComputeDesc,
    &HeterogeneousVolumeAvsmShadowMapComputeDesc,
    &HeterogeneousVolumeBakeMaterialComputeDesc,
    &HeterogeneousVolumeVoxelGridRasterizeComputeDesc,
    &HeterogeneousVolumePreshadedLightingCacheComputeDesc,
    &HeterogeneousVolumePreshadedSingleScatteringComputeDesc,
    &HeterogeneousVolumeComposePixelDesc,
    &HeterogeneousVolumeHoldoutComposePixelDesc,
    &HeterogeneousVolumeUpsampleComputeDesc,
    &HeterogeneousVolumeFilterComputeDesc,
    &HeterogeneousVolumeAvsmCombineComputeDesc,
    &HeterogeneousVolumeAvsmCompressComputeDesc,
    &HeterogeneousVolumeBeerToAvsmComputeDesc,
    &HeterogeneousVolumeVoxelGridVoxelSizeComputeDesc,
    &HeterogeneousVolumeVoxelGridAllocateComputeDesc,
    &HeterogeneousVolumeVoxelGridRasterTilesComputeDesc,
    &HeterogeneousVolumeVoxelGridIndirectArgsComputeDesc,
    &HeterogeneousVolumeVoxelGridShadowMapComputeDesc,
    &HeterogeneousVolumeVoxelGridMajorantComputeDesc,
    &HeterogeneousVolumeVoxelGridMajorantDownsampleComputeDesc,
    &HeterogeneousVolumeVoxelGridMajorantCopyComputeDesc,
    &HeterogeneousVolumeVoxelGridDebugComputeDesc,
    &SparseVolumeTextureUploadTilesComputeDesc,
    &SparseVolumeTexturePageTableUpdateComputeDesc,
    &SparseVolumeTextureSampleComputeDesc,
    &volume_lightmap::UploadComputeDesc,
    &volume_lightmap::CopyComputeDesc,
    &volume_lightmap::IndirectionComputeDesc,
    &volume_lightmap::SamplesVertexDesc,
    &volume_lightmap::SamplesPixelDesc,
    &DistanceFieldAtlasUploadComputeDesc,
    &DistanceFieldAtlasCopyComputeDesc,
    &DistanceFieldSampleComputeDesc,
    &GlobalDistanceFieldObjectsComputeDesc,
    &GlobalDistanceFieldPageTilesComputeDesc,
    &GlobalDistanceFieldObjectGridComputeDesc,
    &GlobalDistanceFieldPagesComputeDesc,
    &GlobalDistanceFieldReturnArgumentsComputeDesc,
    &GlobalDistanceFieldReturnComputeDesc,
    &GlobalDistanceFieldInitializeComputeDesc,
    &GlobalDistanceFieldCompositeComputeDesc,
    &GlobalDistanceFieldPageObjectsComputeDesc,
    &GlobalDistanceFieldMipComputeDesc,
    &GlobalDistanceFieldMipPropagateComputeDesc,
    &GlobalDistanceFieldSampleComputeDesc,
    // 거리장 추적과 시각화(37.5d절 RD2c)다.
    &distance_field_trace::TraceSampleComputeDesc,
    &distance_field_trace::GlobalTraceSampleComputeDesc,
    &distance_field_trace::VisualizeGlobalComputeDesc,
    &distance_field_trace::VisualizeMeshComputeDesc,
    &distance_field_trace::VisualizeApplyPixelDesc,
    // 지형을 전역 거리장에 합치는 CS다(37.5s절).
    &global_field_terrain::PagesComputeDesc,
    &global_field_terrain::CompositeComputeDesc,
    &global_field_terrain::ObjectsComputeDesc,
    // 광선 추적 장면을 만들고 대조하고 그리는 CS, 히트의 표면 CS, 그림자의
    // CS다(Docs/Design/RayScene 4·7·8장).
    &ray_scene::TriangleBuildComputeDesc,
    &ray_scene::InstanceFillComputeDesc,
    &RayVertexDeformComputeDesc,
    &RayOpacityComputeDesc,
    &RayHitSurfaceComputeDesc,
    &ray_scene::HitCountComputeDesc,
    &ray_scene::HitPlaceComputeDesc,
    &ray_scene::HitListComputeDesc,
    &ray_scene::DecalPrepareComputeDesc,
    &RayDecalSurfaceComputeDesc,
    &ray_scene::HitTraceViewComputeDesc,
    &ray_scene::SurfaceVisualizeComputeDesc,
    &ray_scene::TraceSampleComputeDesc,
    &ray_scene::VisualizeComputeDesc,
    &ray_scene::ShadowTraceComputeDesc,
    &ray_scene::ShadowSurfaceErrorComputeDesc,
    &ray_scene::ShadowSurfaceComputeDesc,
    &ray_scene::ShadowPrepareComputeDesc,
    &ray_scene::ShadowFilterComputeDesc,
    &ray_scene::ShadowTemporalComputeDesc,
    &ray_scene::ShadowResolveComputeDesc,
    &path_tracing::CameraRaysComputeDesc,
    &path_tracing::TraceComputeDesc,
    &path_tracing::SegmentLightsComputeDesc,
    &path_tracing::ShadeComputeDesc,
    &path_tracing::AccumulateComputeDesc,
    &path_tracing::StartMediumTraceComputeDesc,
    &path_tracing::StartMediumGatherComputeDesc,
    &path_tracing::SkyTableComputeDesc,
    &path_tracing::StatsReduceComputeDesc,
    &path_tracing::SubsurfaceComputeDesc,
    &path_tracing::CompositePixelDesc,
    // Radia 장면 표의 대조와 카드 배치 시각화(37.5f절 RD3b2)다.
    &radia::SceneSampleComputeDesc,
    &radia::CardPlacementVertexDesc,
    &radia::CardPlacementPixelDesc,
    &radia::VisualizeSceneComputeDesc,
    // Radia 카드 캡처(37.5g절 RD3c)다.
    &RadiaCardCaptureVertexDesc,
    &RadiaCardCapturePixelDesc,
    &RadiaFrontLayerVertexDesc,
    &RadiaFrontLayerPixelDesc,
    &radia::SurfaceUpdateVertexDesc,
    &radia::SurfaceUpdatePixelDesc,
    // Radia surface cache 직접광(37.5h절 RD4a)이다.
    &radia::LightingMoveComputeDesc,
    &radia::LightingPlaceComputeDesc,
    &radia::LightingHistogramComputeDesc,
    &radia::LightingBucketComputeDesc,
    &radia::LightingTilesComputeDesc,
    &radia::LightingArgumentsComputeDesc,
    &radia::TileLightsComputeDesc,
    &radia::LightShadowComputeDesc,
    &radia::ShadowObjectsComputeDesc,
    &radia::ShadowTilesComputeDesc,
    &radia::ShadowOffsetsComputeDesc,
    &radia::DirectLightingComputeDesc,
    &radia::LightingCombineComputeDesc,
    &radia::RadiosityTilesComputeDesc,
    &radia::RadiosityTraceComputeDesc,
    &radia::RadiosityFilterComputeDesc,
    &radia::RadiosityProbesComputeDesc,
    &radia::RadiosityIntegrateComputeDesc,
    // Radia 화면 probe(37.5m절)다.
    &radia::ProbePlaceComputeDesc,
    &radia::ProbeAdaptiveComputeDesc,
    &radia::ProbeArgumentsComputeDesc,
    &radia::ProbeRaysComputeDesc,
    &radia::ProbeScreenTraceComputeDesc,
    &radia::ProbeCompactComputeDesc,
    &radia::ProbeFieldTraceComputeDesc,
    &radia::ProbeCompositeComputeDesc,
    &radia::ProbeFilterComputeDesc,
    &radia::ProbeIrradianceComputeDesc,
    &radia::ProbeRoughComputeDesc,
    &radia::ProbeIntegrateComputeDesc,
    &radia::GatherTemporalComputeDesc,
    &radia::ShortRangeOcclusionComputeDesc,
    &radia::ReflectionTilesComputeDesc,
    &radia::ReflectionRaysComputeDesc,
    &radia::ReflectionScreenTraceComputeDesc,
    &radia::ReflectionCompactComputeDesc,
    &radia::ReflectionFieldTraceComputeDesc,
    &radia::ReflectionResolveComputeDesc,
    &radia::ReflectionTemporalComputeDesc,
    &radia::ReflectionSpatialComputeDesc,
    &radia::SceneDepthComputeDesc,
    // 거리장 추적 대신 쓰는 하드웨어 광선 추적이다(Docs/Design/RayScene 5장).
    &radia::ProbeRayTraceComputeDesc,
    &radia::ReflectionRayTraceComputeDesc,
    &radia::ShortRangeRayOcclusionComputeDesc,
    &radia::LightRayShadowComputeDesc,
    &radia::RadiosityRayTraceComputeDesc,
    &radia::WorldProbeRayTraceComputeDesc,
    &radia::RayHitLightingComputeDesc,
    &radia::RayBounceTraceComputeDesc,
    &radia::RayTracedGiRaysComputeDesc,
    &radia::RayTracedGiTemporalComputeDesc,
    &radia::RayTracedGiSpatialComputeDesc,
    &radia::RayTracedGiIntegrateComputeDesc,
    &radia::RayTracedGiFilterComputeDesc,
    &radia::TranslucencyRayTraceComputeDesc,
    &radia::WorldProbeMarkComputeDesc,
    &radia::WorldProbeReuseComputeDesc,
    &radia::WorldProbeAllocateComputeDesc,
    &radia::WorldProbeSettleComputeDesc,
    &radia::WorldProbeRankComputeDesc,
    &radia::WorldProbeBudgetComputeDesc,
    &radia::WorldProbeSelectComputeDesc,
    &radia::WorldProbeTraceComputeDesc,
    &radia::WorldProbeFilterComputeDesc,
    &radia::TranslucencyMarkComputeDesc,
    &radia::TranslucencyTraceComputeDesc,
    &radia::TranslucencyFilterComputeDesc,
    &radia::TranslucencyTemporalComputeDesc,
    &radia::TranslucencyPackComputeDesc,
    &polyte::InstanceCullComputeDesc,
    &polyte::NodeCullComputeDesc,
    &polyte::ClusterCullComputeDesc,
    &polyte::CullArgsComputeDesc,
    &polyte::CullCountersComputeDesc,
    &polyte::ClearComputeDesc,
    &polyte::RasterArgsComputeDesc,
    &polyte::RasterSoftwareComputeDesc,
    &polyte::RasterHardwareVertexDesc,
    &polyte::RasterHardwarePixelDesc,
    &polyte::RasterVoxelVertexDesc,
    &polyte::RasterVoxelPixelDesc,
    &polyte::ShadowDepthVertexDesc,
    &polyte::ShadowDepthPixelDesc,
    &polyte::VirtualShadowVertexDesc,
    &polyte::VirtualShadowPixelDesc,
    &polyte::VirtualShadowVoxelVertexDesc,
    &polyte::VirtualShadowVoxelPixelDesc,
    &polyte::VirtualShadowRasterComputeDesc,
    &polyte::ViewDepthVertexDesc,
    &polyte::ViewDepthPixelDesc,
    &polyte::HitProxyPixelDesc,
    &polyte::EditorSelectionPixelDesc,
    &polyte::VoxelShadowVertexDesc,
    &polyte::VoxelShadowPixelDesc,
    &polyte::VoxelViewDepthVertexDesc,
    &polyte::VoxelViewDepthPixelDesc,
    &polyte::VoxelHitProxyPixelDesc,
    &polyte::VoxelEditorSelectionPixelDesc,
    &polyte::MaterialClusterCountComputeDesc,
    &polyte::MaterialClusterArgsComputeDesc,
    &polyte::MaterialClusterListComputeDesc,
    &polyte::TessellateClustersComputeDesc,
    &polyte::TessellateArgsComputeDesc,
    &polyte::TessellateTrianglesComputeDesc,
    &polyte::TessellateSplitComputeDesc,
    &polyte::TessellateRefitRowsComputeDesc,
    &polyte::TessellateRowsComputeDesc,
    &polyte::TessellateListComputeDesc,
    &polyte::TessellateStatisticsComputeDesc,
    &polyte::PatchSplitArgsComputeDesc,
    &polyte::PatchSplitComputeDesc,
    &polyte::PatchBinCountComputeDesc,
    &polyte::PatchBinRowsComputeDesc,
    &polyte::PatchBinListComputeDesc,
    &polyte::DepthExportPixelDesc,
    &polyte::VelocityExportPixelDesc,
    &polyte::MaterialDepthPixelDesc,
    &polyte::ShadingStencilPixelDesc,
    &polyte::TileCountComputeDesc,
    &polyte::TileArgsComputeDesc,
    &polyte::TileListComputeDesc,
    &polyte::VisualizePixelDesc,
    &polyte::OverdrawVertexDesc,
    &polyte::OverdrawPixelDesc,
    &polyte::OverdrawVoxelVertexDesc,
    &polyte::OverdrawVoxelPixelDesc,
    &polyte::FallbackVertexDesc,
    &polyte::FallbackPixelDesc,
    &virtual_shadow::MarkPagesDesc,
    &virtual_shadow::InvalidateDesc,
    &virtual_shadow::NoteOverflowDesc,
    &virtual_shadow::PlanRedrawDesc,
    &virtual_shadow::UpdatePagesDesc,
    &virtual_shadow::SortPagesDesc,
    &virtual_shadow::CountRequestsDesc,
    &virtual_shadow::AllocatePagesDesc,
    &virtual_shadow::LinkPagesDesc,
    &virtual_shadow::PreparePagesDesc,
    &virtual_shadow::InitPagesDesc,
    &virtual_shadow::MergePagesDesc,
    &virtual_shadow::StatsDesc,
    &virtual_shadow::SelectHzbDesc,
    &virtual_shadow::BuildHzbDesc,
    &virtual_shadow::RequestDesc,
    &virtual_shadow::DirectionalMaskDesc,
    &virtual_shadow::LocalMaskDesc,
    &virtual_shadow::VisualizeDesc,
    &virtual_shadow::MeshCullDesc,
    &virtual_shadow::MeshArgsDesc,
    &virtual_shadow::MeshSortDesc,
    &VirtualShadowDepthVertexDesc,
    &VirtualShadowDepthPixelDesc,
    &TranslucencyLightingVolumeClearComputeDesc,
    &TranslucencyLightingVolumeProbeComputeDesc,
    &TranslucencyLightingVolumeInjectComputeDesc,
    &TranslucencyLightingVolumeFilterComputeDesc,
    &TranslucencyLightingVolumeTemporalComputeDesc,
    &TranslucencyLightingVolumeAmbientCubemapComputeDesc,
    &TranslucencyVolumeMarkDilateComputeDesc,
    &TranslucencyVolumeMarkGatherComputeDesc,
    &TranslucencyVolumeMarkIndirectArgsComputeDesc,
    &TranslucencyVolumeMarkCopyComputeDesc,
    &TranslucencyLightingVolumeVisualizeVertexDesc,
    &TranslucencyLightingVolumeVisualizePixelDesc,
    &TranslucencyVolumeFrustumCullComputeDesc,
    &TranslucencyLightingVolumeDebugComputeDesc,
    &DebugPrintClearComputeDesc,
    &DebugPrintExpandComputeDesc,
    &DebugPrintArgsComputeDesc,
    &DebugPrintPrimitiveVertexDesc,
    &DebugPrintPrimitivePixelDesc,
    &DebugPrintTextVertexDesc,
    &DebugPrintTextPixelDesc,
    &AmbientCubemapCompositePixelDesc,
    &StaticAmbientOcclusionPixelDesc,
    &LayeredGBufferResolvePixelDesc,
    &LayeredClosureLightingPixelDesc,
    &LayeredClosureReflectionPixelDesc,
    &LayeredRoughRefractionPixelDesc,
    &LayeredRadiaSurfacePixelDesc,
    &LayeredVisualizePixelDesc,
    &TranslucencyVolumeMarkVertexDesc,
    &TranslucencyVolumeMarkPixelDesc,
    &TranslucentShadowDepthVertexDesc,
    &TranslucentShadowDepthPixelDesc,
    &VolumetricCloudDepthDownsamplePixelDesc,
    &VolumetricCloudDepthMinMaxPixelDesc,
    &VolumetricCloudDepthMinMaxReducePixelDesc,
    &VolumetricCloudComposePixelDesc,
    &VolumetricCloudComposeMinMaxPixelDesc,
    &VolumetricCloudReconstructPixelDesc,
    &VolumetricCloudReconstructFogPixelDesc,
    &VolumetricCloudReconstructMinMaxPixelDesc,
    &VolumetricCloudReconstructMinMaxFogPixelDesc,
    &VolumetricCloudComposeNearestPixelDesc,
    &VolumetricCloudComposeHoldoutPixelDesc,
    &VolumetricCloudReconstructFullPixelDesc,
    &VolumetricCloudReconstructFullFogPixelDesc,
    &VolumetricCloudAerialPerspectivePixelDesc,
    &VolumetricCloudFogPixelDesc,
    &VolumetricCloudShadowPixelDesc,
    &VolumetricCloudShadowFilterComputeDesc,
    &VolumetricCloudShadowTemporalComputeDesc,
    &VolumetricCloudSkyAoFilterComputeDesc,
    &SkyTransmittanceLutComputeDesc,
    &SkyMultiScatteringLutComputeDesc,
    &SkyViewLutComputeDesc,
    &SkyAerialPerspectiveVolumeComputeDesc,
    &SkyDistantLightLutComputeDesc,
    &SkyAtmospherePixelDesc,
    &HeightFogMsaaPixelDesc,
    &SkyAtmosphereMsaaPixelDesc,
    &DistortionApplyMsaaPixelDesc,
    &VolumetricCloudComposeMsaaPixelDesc,
    &VolumetricCloudComposeMinMaxMsaaPixelDesc,
    &VolumetricCloudComposeNearestMsaaPixelDesc,
    &VolumetricCloudComposeHoldoutMsaaPixelDesc,
    &TranslucencyComposePixelDesc,
    &TranslucencyComposeMsaaPixelDesc,
    &TranslucencyComposePassthroughPixelDesc,
    &TranslucencyComposePassthroughMsaaPixelDesc,
    &TranslucentHoldoutInitPixelDesc,
    &TranslucentHoldoutInitMsaaPixelDesc,
    &TranslucentHoldoutComposePixelDesc,
    &TranslucentHoldoutComposeMsaaPixelDesc,
    &SkyCaptureComputeDesc,
    &SkyCubeDownsampleComputeDesc,
    &SkyCubeFilterComputeDesc,
    &SkyIrradianceComputeDesc,
    &ReflectionCaptureFaceComputeDesc,
    &ReflectionCaptureCopyComputeDesc,
    &ReflectionCaptureBrightnessComputeDesc,
    &SkyIrradianceRowsComputeDesc,
    &SkyCubemapCopyComputeDesc,
    &SkyCloudComposePixelDesc,
    &PostHistogramComputeDesc,
    &ExposureIlluminanceSetupComputeDesc,
    &ExposureIlluminanceComputeDesc,
    &EyeAdaptationComputeDesc,
    &BasicEyeAdaptationComputeDesc,
    &PostExposureReadbackComputeDesc,
    &LocalExposureGridComputeDesc,
    &LocalExposureLogLuminanceComputeDesc,
    &LocalExposureFusionSetupComputeDesc,
    &LocalExposureFusionBlendComputeDesc,
    &PostTonemapPixelDesc,
    &BloomDownsampleComputeDesc,
    &BloomBlurComputeDesc,
    &PostFxaaPixelDesc,
    &PostSmaaEdgePixelDesc,
    &PostSmaaWeightPixelDesc,
    &PostSmaaBlendPixelDesc,
    &PostUpscalePixelDesc,
    &PostCanvasTextPixelDesc,
    &VisualizeLocalExposurePixelDesc,
    &VisualizeBufferPixelDesc,
    &VisualizeHdrPixelDesc,
    &VisualizeDepthOfFieldPixelDesc,
    &VisualizeMotionBlurPixelDesc,
    &VisualizeReprojectionPixelDesc,
    &PostHistogramReduceComputeDesc,
    &PostTemporalAAUpsampleComputeDesc,
    &PostTemporalAAMainComputeDesc,
    &PostTemporalAALightShaftComputeDesc,
    &PostTranslucencyComposeComputeDesc,
    &ShadowDepthVertexDesc,
    &ShadowDepthPixelDesc,
    &ShadowDepthPositionOnlyVertexDesc,
    &ShadowDepthLinearPixelDesc,
    &ShadowCacheCopyPixelDesc,
    &IlluminanceMeterStampPixelDesc,
    &IlluminanceMeterStampGBufferDPixelDesc,
    &EditorPickComputeDesc,
    &SelectionOutlinePixelDesc,
    &InstanceOcclusionCullComputeDesc,
    &InstanceListSelectComputeDesc,
    &InstanceListWriteComputeDesc,
    &IndirectArgsBuildComputeDesc,
    &MorphGatherComputeDesc,
    &ClothDeformComputeDesc,
    &VolumetricFogConservativeDepthComputeDesc,
    &VolumetricFogMaterialSetupComputeDesc,
    &VolumetricFogLightScatteringComputeDesc,
    &VolumetricFogFinalIntegrationComputeDesc,
    &SimpleElementVertexDesc,
    &SimpleElementPixelDesc,
    &SimpleElementDepthPixelDesc,
    &SimpleElementCompositePixelDesc,
    // DOF(51.5절 PP2)다.
    &depth_of_field::SetupComputeDesc,
    &depth_of_field::TemporalComputeDesc,
    &depth_of_field::CocFlattenComputeDesc,
    &depth_of_field::CocDilateComputeDesc,
    &depth_of_field::DownsampleComputeDesc,
    &depth_of_field::ReduceComputeDesc,
    &depth_of_field::BokehLutComputeDesc,
    &depth_of_field::GatherComputeDesc,
    &depth_of_field::PostfilterComputeDesc,
    &depth_of_field::ScatterSelectComputeDesc,
    &depth_of_field::ScatterPackComputeDesc,
    &depth_of_field::ScatterVertexDesc,
    &depth_of_field::ScatterPixelDesc,
    &depth_of_field::RecombineComputeDesc,
    &motion_blur::FlattenComputeDesc,
    &motion_blur::TileReduceComputeDesc,
    &motion_blur::TileGatherComputeDesc,
    &motion_blur::TileScatterVertexDesc,
    &motion_blur::TileScatterPixelDesc,
    &motion_blur::FilterComputeDesc,
    &bloom::KernelReduceComputeDesc,
    &bloom::KernelFilterComputeDesc,
    &bloom::KernelResizeComputeDesc,
    &bloom::ApplyComputeDesc,
    &bloom::FftComputeDesc,
    &color::CombineLutComputeDesc,
    &color::AcesOutputLut1ComputeDesc,
    &color::AcesOutputLut2ComputeDesc,
    &color::VisualizeColorGradingBinComputeDesc,
    &color::VisualizeColorGradingDrawComputeDesc,
    &lens::FilmGrainReduceComputeDesc,
    &lens::LensFlareBlurVertexDesc,
    &lens::LensFlareBlurPixelDesc,
    &lens::LensFlareCompositeComputeDesc,
    &lens::LensDistortionLutComputeDesc,
    &lens::LensDistortionPixelDesc,
    &lens::HitProxyDistortComputeDesc,
    &lens::LensWarpComputeDesc,
    // 거친 굴절(53.10절 FU10)이다.
    &rough_refraction::CopyComputeDesc,
    &rough_refraction::FilterComputeDesc,
    &rough_refraction::ApplyPixelDesc,
    &rough_refraction::ApplyCompositePixelDesc,
    &rough_refraction::ApplyMsaaPixelDesc,
    // 가상 텍스처의 페이지 테이블(VirtualTexture 4.2절)과 페이지의 압축과 정리(6.5절)다.
    &virtual_texture::PageTableVertexDesc,
    &virtual_texture::PageTablePixelDesc,
    &virtual_texture::CompressComputeDesc,
    &virtual_texture::PackComputeDesc,
    // FSR 3.1 업스케일러(50.6절 UP2b)다.
    &fsr::PrepareMotionComputeDesc,
    &fsr::PrepareInputsComputeDesc,
    &fsr::LumaPyramidComputeDesc,
    &fsr::ShadingChangePyramidComputeDesc,
    &fsr::ShadingChangeComputeDesc,
    &fsr::PrepareReactivityComputeDesc,
    &fsr::LumaInstabilityComputeDesc,
    &fsr::AccumulateComputeDesc,
    &fsr::RcasComputeDesc,
    &fsr::GenerateReactiveComputeDesc,
    // 프레임 생성 보간(57.5절 FG2)이다.
    &frame_interpolation::PrepareComputeDesc,
    &frame_interpolation::SetupComputeDesc,
    &frame_interpolation::MiddleDepthComputeDesc,
    &frame_interpolation::MotionFieldComputeDesc,
    &frame_interpolation::MotionPyramidComputeDesc,
    &frame_interpolation::FlowFieldComputeDesc,
    &frame_interpolation::DisocclusionComputeDesc,
    &frame_interpolation::BlendComputeDesc,
    &frame_interpolation::FillPyramidComputeDesc,
    &frame_interpolation::FillComputeDesc,
    &frame_interpolation::VisualizeComputeDesc,
    // 프레임 생성 optical flow(57.5절 FG1b)다.
    &optical_flow::PrepareLumaComputeDesc,
    &optical_flow::LumaPyramidComputeDesc,
    &optical_flow::SceneHistogramComputeDesc,
    &optical_flow::SceneChangeComputeDesc,
    &optical_flow::SearchComputeDesc,
    &optical_flow::FilterComputeDesc,
    &optical_flow::UpscaleComputeDesc,
    // temporal super resolution(54.2절 TS2)이다.
    &super_resolution::DilateVelocityComputeDesc,
    &super_resolution::DecimateHistoryComputeDesc,
    &super_resolution::DetectThinGeometryComputeDesc,
    &super_resolution::MeasureFlickerComputeDesc,
    &super_resolution::RejectShadingComputeDesc,
    &super_resolution::SpatialAntiAliasingComputeDesc,
    &super_resolution::UpdateHistoryComputeDesc,
    &super_resolution::ResolveHistoryComputeDesc,
    &super_resolution::VisualizeComputeDesc,
};

// Polyte 정점 입력에만 있는 머티리얼 pass다: 머티리얼이 깊이를 정하는 섹션을 visibility buffer에
// 그리는 pass(Docs/Design/Polyte 5.7절), 깊이만 그리는 pass(5.8절), Radia 카드.
bool IsPolyteOnlyMaterialType(const shader::ShaderTypeDesc& type) noexcept {
    return type.nameHash == PolyteMaterialRasterVertexType.hash ||
           type.nameHash == PolyteMaterialRasterPixelType.hash ||
           type.nameHash == PolyteMaterialRasterClusterComputeType.hash ||
           type.nameHash == PolyteMaterialRasterPatchComputeType.hash ||
           type.nameHash == PolyteShadowMaterialVertexType.hash ||
           type.nameHash == PolyteShadowMaterialPixelType.hash ||
           type.nameHash == PolyteShadowMaterialClusterComputeType.hash ||
           type.nameHash == PolyteShadowMaterialPatchComputeType.hash ||
           type.nameHash == PolyteViewDepthMaterialVertexType.hash ||
           type.nameHash == PolyteViewDepthMaterialPixelType.hash ||
           type.nameHash == PolyteHitProxyMaterialPixelType.hash ||
           type.nameHash == PolyteEditorSelectionMaterialPixelType.hash ||
           type.nameHash == PolyteRadiaCardVertexType.hash ||
           type.nameHash == PolyteRadiaCardPixelType.hash;
}

// render target에 그리는 pass의 타입인가다. RenderTargetQuad 정점 입력만 짝이 된다.
bool IsRenderTargetQuadType(const shader::ShaderTypeDesc& type) noexcept {
    return type.nameHash == RenderTargetQuadVertexType.hash ||
           type.nameHash == RenderTargetQuadPixelType.hash;
}

bool RenderTargetQuadInputShouldCompile(const shader::ShaderTypeDesc& type, uint32,
                                        const shader::ShaderFormatFacts&) noexcept {
    return IsRenderTargetQuadType(type);
}

// 정점 입력마다 없는 머티리얼 pass다. 머티리얼과 상관없는 사실이라 여기서 거른다(쿠킹의 완결 검사
// DefaultMaterialComplete가 이 거르기를 읽는다). 지형은 움직이지 않아 velocity가 없고(45.2.6절),
// 입자와 스플라인 메시는 재질 voxel화에 넣지 않으며(53.13·56.7절), Radia 카드는 정적 메시에만
// 있다(37.5g절 3.1). grass map(55.7절)은 지형만, 표면 물리 재질(MaterialSystem 21.6절)은 메시만
// 그리고, 가상 텍스처의 페이지(VirtualTexture 6.3절)는 정적 메시, 스플라인 메시, 지형만 그린다.
// Polyte 전용 pass는 다른 정점 입력에 없고, sprite 입자 voxel화(53.13d절)는 PlumeSprite만이며,
// OpenGL에는 Radia가 없다.
template <uint64 Input>
bool MaterialVertexInputShouldCompile(const shader::ShaderTypeDesc& type, uint32,
                                      const shader::ShaderFormatFacts& format) noexcept {
    if (IsPolyteOnlyMaterialType(type) || IsRenderTargetQuadType(type)) {
        return false;
    }

    if (type.nameHash == VolumetricFogVoxelizeSpriteVertexType.hash ||
        type.nameHash == VolumetricFogVoxelizeSpritePixelType.hash) {
        return Input == PlumeSpriteVertexInputName.hash;
    }

    if (type.nameHash == TerrainGrassVertexType.hash ||
        type.nameHash == TerrainGrassPixelType.hash) {
        return Input == TerrainVertexInputName.hash;
    }

    if (type.nameHash == SurfaceMaterialTraceVertexType.hash ||
        type.nameHash == SurfaceMaterialTracePixelType.hash) {
        return IsMeshVertexInput(Input);
    }

    if (type.nameHash == RuntimeVirtualTextureVertexType.hash ||
        type.nameHash == RuntimeVirtualTexturePixelType.hash) {
        return IsVirtualTextureVertexInput(Input);
    }

    const bool radia = format.backend != shader::ShaderBackend::OpenGL;
    if (type.nameHash == VelocityMaterialVertexType.hash ||
        type.nameHash == VelocityMaterialPixelType.hash) {
        return Input != TerrainVertexInputName.hash;
    }

    if (type.nameHash == VoxelMaterialVertexType.hash ||
        type.nameHash == VoxelMaterialPixelType.hash) {
        return IsVoxelizedVertexInput(Input);
    }

    if (type.nameHash == RadiaCardCaptureVertexType.hash ||
        type.nameHash == RadiaCardCapturePixelType.hash) {
        return radia && IsRadiaCardVertexInput(Input);
    }

    if (type.nameHash == RayVertexDeformComputeType.hash) {
        return IsRayDeformVertexInput(Input);
    }

    if (type.nameHash == RayHitSurfaceComputeType.hash) {
        return format.rayHitMaterials && IsRayDeformVertexInput(Input);
    }

    if (type.nameHash == RayOpacityComputeType.hash) {
        return IsRayOpacityVertexInput(Input);
    }

    if (type.nameHash == RadiaFrontLayerVertexType.hash ||
        type.nameHash == RadiaFrontLayerPixelType.hash) {
        return radia;
    }

    return true;
}

// Polyte는 visibility buffer를 GBuffer로 옮기는 base pass(Docs/Design/Polyte 6.2.3절), 머티리얼
// velocity(6.1.2절)와 Polyte 전용 pass만 있다. Polyte는 Deferred view에서만 그린다.
bool PolyteVertexInputShouldCompile(const shader::ShaderTypeDesc& type, uint32,
                                    const shader::ShaderFormatFacts& format) noexcept {
    const bool pass =
        type.nameHash == GBufferVertexType.hash || type.nameHash == GBufferPixelType.hash ||
        type.nameHash == LayeredGBufferVertexType.hash ||
        type.nameHash == LayeredGBufferPixelType.hash ||
        type.nameHash == VelocityMaterialVertexType.hash ||
        type.nameHash == VelocityMaterialPixelType.hash || IsPolyteOnlyMaterialType(type);
    return pass && (format.renderPaths & shader::DeferredShaderRenderPaths) != 0 &&
           polyte::FormatHasPolyte(format);
}

constexpr shader::ShaderVertexInputType VertexInputs[] = {
    shader::MakeMaterialVertexInputType(
        StaticMeshVertexInputName, StaticMeshVertexInputSource, shader::ShaderTypeOwner::Engine,
        &MaterialVertexInputShouldCompile<StaticMeshVertexInputName.hash>),
    shader::MakeMaterialVertexInputType(
        SkinnedMeshVertexInputName, SkinnedMeshVertexInputSource, shader::ShaderTypeOwner::Engine,
        &MaterialVertexInputShouldCompile<SkinnedMeshVertexInputName.hash>),
    shader::MakeMaterialVertexInputType(
        SkinnedMeshMorphVertexInputName, SkinnedMeshMorphVertexInputSource,
        shader::ShaderTypeOwner::Engine,
        &MaterialVertexInputShouldCompile<SkinnedMeshMorphVertexInputName.hash>),
    shader::MakeMaterialVertexInputType(
        SkinnedMeshClothVertexInputName, SkinnedMeshClothVertexInputSource,
        shader::ShaderTypeOwner::Engine,
        &MaterialVertexInputShouldCompile<SkinnedMeshClothVertexInputName.hash>),
    shader::MakeMaterialVertexInputType(
        TerrainVertexInputName, TerrainVertexInputSource, shader::ShaderTypeOwner::Engine,
        &MaterialVertexInputShouldCompile<TerrainVertexInputName.hash>),
    shader::MakeMaterialVertexInputType(
        PlumeSpriteVertexInputName, PlumeSpriteVertexInputSource, shader::ShaderTypeOwner::Engine,
        &MaterialVertexInputShouldCompile<PlumeSpriteVertexInputName.hash>),
    shader::MakeMaterialVertexInputType(
        PlumeRibbonVertexInputName, PlumeRibbonVertexInputSource, shader::ShaderTypeOwner::Engine,
        &MaterialVertexInputShouldCompile<PlumeRibbonVertexInputName.hash>),
    shader::MakeMaterialVertexInputType(
        PlumeMeshVertexInputName, PlumeMeshVertexInputSource, shader::ShaderTypeOwner::Engine,
        &MaterialVertexInputShouldCompile<PlumeMeshVertexInputName.hash>),
    shader::MakeMaterialVertexInputType(PolyteVertexInputName, PolyteVertexInputSource,
                                        shader::ShaderTypeOwner::Engine,
                                        &PolyteVertexInputShouldCompile),
    shader::MakeMaterialVertexInputType(
        SplineMeshVertexInputName, SplineMeshVertexInputSource, shader::ShaderTypeOwner::Engine,
        &MaterialVertexInputShouldCompile<SplineMeshVertexInputName.hash>),
    shader::MakeMaterialVertexInputType(
        RenderTargetQuadVertexInputName, RenderTargetQuadVertexInputSource,
        shader::ShaderTypeOwner::Engine, &RenderTargetQuadInputShouldCompile)};

} // namespace

bool RendererSupportsMaterial(const material::MaterialShaderTraitsFixed& traits,
                              const shader::ShaderFormatFacts& format) noexcept {
    const bool formatFits = static_cast<uint8>(material::MaterialCapabilityTierOf(format)) >=
                            static_cast<uint8>(traits.minimumTier);
    // decal은 블렌드 모드를 desc가 바꾸고(UE FinalizeBlendDesc) shading model은 DefaultLit
    // 고정이다(30.5절 개정 133).
    if (traits.domain == MaterialDomain::DeferredDecal) {
        return formatFits;
    }

    // 광원 함수는 emissive만 쓴다(32.14.7절 RS9e4 — atlas 호환은 렌더러 배정이 따로 본다).
    if (traits.domain == MaterialDomain::LightFunction) {
        return formatFits;
    }

    // 후처리 머티리얼은 emissive와 opacity만 쓴다(51.9.6절 PP6c — 섞기는 pass가 정한다).
    if (traits.domain == MaterialDomain::PostProcess) {
        return formatFits;
    }

    // Volume은 볼륨 안개 voxel화만 쓴다(40.5i절 VF5 — albedo·extinction·emissive, shading model
    // 무관).
    if (traits.domain == MaterialDomain::Volume) {
        return formatFits;
    }

    if (traits.domain != MaterialDomain::Surface ||
        (traits.blendMode != BlendMode::Opaque && traits.blendMode != BlendMode::Masked &&
         !TranslucentPassNeeded(traits))) {
        return false;
    }

    if (traits.shadingModels == 0 ||
        (traits.shadingModels & ~RendererSupportedShadingModels) != 0) {
        return false;
    }

    return formatFits;
}

bool LightFunctionAtlasPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::LightFunction && traits.lightFunctionAtlasCompatible;
}

bool PostMaterialPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::PostProcess;
}

bool VolumetricFogVoxelizePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Volume;
}

bool VolumetricCloudTracePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Volume;
}

bool HeterogeneousVolumePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Volume;
}

bool TranslucentPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.blendMode == BlendMode::Translucent ||
           traits.blendMode == BlendMode::TranslucentColoredTransmittance ||
           traits.blendMode == BlendMode::Additive || traits.blendMode == BlendMode::Modulate ||
           traits.blendMode == BlendMode::AlphaComposite ||
           traits.blendMode == BlendMode::AlphaHoldout;
}

namespace {

bool IsDecal(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::DeferredDecal;
}

// base color·법선·roughness 중 하나를 쓴다(AlphaComposite는 법선을 버린다 — UE FinalizeBlendDesc).
bool DecalWritesSurface(const material::MaterialShaderTraitsFixed& traits) noexcept {
    const bool normal = (traits.decalWrites & material::MaterialDecalWriteNormal) != 0 &&
                        traits.blendMode != BlendMode::AlphaComposite;
    return (traits.decalWrites &
            (material::MaterialDecalWriteBaseColor | material::MaterialDecalWriteRoughness)) != 0 ||
           normal;
}

} // namespace

bool DeferredDecalPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return IsDecal(traits) && (DecalWritesSurface(traits) ||
                               (traits.decalWrites & material::MaterialDecalWriteEmissive) != 0);
}

bool DBufferDecalPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return IsDecal(traits) && DecalWritesSurface(traits);
}

bool DecalEmissivePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return IsDecal(traits) && (traits.decalWrites & material::MaterialDecalWriteEmissive) != 0;
}

bool RayDecalPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return DBufferDecalPassNeeded(traits) || DecalEmissivePassNeeded(traits);
}

bool DecalAmbientOcclusionPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return IsDecal(traits) &&
           (traits.decalWrites & material::MaterialDecalWriteAmbientOcclusion) != 0;
}

bool DistortionPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return TranslucentPassNeeded(traits) && traits.usesDistortion;
}

bool TranslucentVolumePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return TranslucentPassNeeded(traits) &&
           traits.translucencyLightingMode !=
               material::TranslucencyLightingMode::SurfacePerPixelLighting;
}

bool RadiaFrontLayerPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    const bool surfaceLighting =
        traits.translucencyLightingMode ==
            material::TranslucencyLightingMode::SurfacePerPixelLighting ||
        traits.translucencyLightingMode == material::TranslucencyLightingMode::Surface;
    return TranslucentPassNeeded(traits) && traits.frontLayerTranslucency && surfaceLighting &&
           traits.translucencyPass != material::TranslucencyPass::AfterMotionBlur &&
           (traits.shadingModels & ~ShadingModelBit(ShadingModel::Unlit)) != 0;
}

bool SingleLayerWaterPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface &&
           (traits.blendMode == BlendMode::Opaque || traits.blendMode == BlendMode::Masked) &&
           traits.shadingModels == ShadingModelBit(ShadingModel::SingleLayerWater);
}

bool SkyPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.isSky && traits.domain == MaterialDomain::Surface &&
           (traits.blendMode == BlendMode::Opaque || traits.blendMode == BlendMode::Masked);
}

bool StaticLightingPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface && !SkyPassNeeded(traits) &&
           (traits.shadingModels & ~ShadingModelBit(ShadingModel::Unlit)) != 0;
}

bool HasLightmapPolicy(shader::VertexInputTypeId vertexInputType) noexcept {
    return vertexInputType == StaticMeshVertexInputName.hash ||
           vertexInputType == SplineMeshVertexInputName.hash;
}

bool StaticLightingPassFitsFormat(StaticLightingPass pass,
                                  shader::VertexInputTypeId vertexInputType,
                                  const shader::ShaderFormatFacts& format) noexcept {
    // 투명 Forward는 정책 없이도 조명 자원 12장을 묶는다. 라이트맵 자원을 더하면 sky 조도를 광원
    // 데이터에서 읽어도 머티리얼 텍스처의 자리가 거의 남지 않는다.
    // 지형 Forward+는 조명 11장과 DBuffer 3장에 높이와 가중치 맵이 있어 처음부터 들지 않는다.
    constexpr uint32 LimitedSampledTextures = 16;
    const bool isCrowded =
        pass == StaticLightingPass::Translucent || (pass == StaticLightingPass::ForwardOpaque &&
                                                    vertexInputType == TerrainVertexInputName.hash);
    return !isCrowded || format.limits.sampledTextures > LimitedSampledTextures;
}

bool StaticLightingPolicyNeeded(StaticLightingPass pass, StaticLightingPolicy policy,
                                const material::MaterialShaderTraitsFixed& traits,
                                shader::VertexInputTypeId vertexInputType,
                                const shader::ShaderFormatFacts& format) noexcept {
    if (policy == StaticLightingPolicy::None) {
        return true;
    }

    if (!format.staticLighting || !StaticLightingPassNeeded(traits) ||
        !StaticLightingPassFitsFormat(pass, vertexInputType, format)) {
        return false;
    }

    bool drawn = false;
    // 지형은 불투명 pass 둘에만, Polyte는 GBuffer pass에만 있다.
    bool drawsVertexInput =
        IsMeshVertexInput(vertexInputType) || IsParticleVertexInput(vertexInputType);
    switch (pass) {
    case StaticLightingPass::ForwardOpaque:
        drawn = OpaquePassNeeded(traits);
        drawsVertexInput = drawsVertexInput || vertexInputType == TerrainVertexInputName.hash;
        break;
    case StaticLightingPass::GBuffer:
        drawn = OpaquePassNeeded(traits);
        drawsVertexInput = drawsVertexInput || vertexInputType == TerrainVertexInputName.hash ||
                           vertexInputType == PolyteVertexInputName.hash;
        break;
    case StaticLightingPass::Translucent:
        drawn = TranslucentPassNeeded(traits);
        break;
    case StaticLightingPass::TranslucentVolume:
        drawn = TranslucentVolumePassNeeded(traits);
        break;
    case StaticLightingPass::SingleLayerWater:
        drawn = SingleLayerWaterPassNeeded(traits);
        break;
    }

    if (policy == StaticLightingPolicy::Lightmap) {
        return drawn && (HasLightmapPolicy(vertexInputType) ||
                         (vertexInputType == PolyteVertexInputName.hash && drawsVertexInput));
    }

    return drawn && drawsVertexInput;
}

bool GBufferPassFitsFormat(const material::MaterialShaderTraitsFixed& traits,
                           const shader::ShaderFormatFacts& format) noexcept {
    return (traits.shadingModels & GBufferCustomDataShadingModels) == 0 ||
           format.limits.renderTargets >= GBufferPassTargetsWithCustomData;
}

bool DepthPassVertexNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return !TranslucentPassNeeded(traits) && !SingleLayerWaterPassNeeded(traits) &&
           (traits.usesWpo || traits.usesPdo || traits.usesOpacityMask);
}

bool TranslucentVelocityPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return TranslucentPassNeeded(traits) && traits.writesVelocity;
}

bool OpaqueMaterialVelocityNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return DepthPassVertexNeeded(traits) ||
           ((traits.usesTemporalResponsiveness || traits.usesMotionVectorOffset) &&
            !TranslucentPassNeeded(traits) && !SingleLayerWaterPassNeeded(traits) &&
            !SkyPassNeeded(traits));
}

bool MotionVectorOffsetPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.usesMotionVectorOffset && OpaqueMaterialVelocityNeeded(traits) &&
           !SkyPassNeeded(traits);
}

bool PolyteMaterialVelocityNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return OpaqueMaterialVelocityNeeded(traits) &&
           (traits.usesWpo || traits.usesPdo || traits.usesTemporalResponsiveness ||
            traits.usesMotionVectorOffset);
}

bool PolyteMaterialShadowNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return DepthPassVertexNeeded(traits) && (traits.usesWpo || traits.usesOpacityMask);
}

bool VelocityMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return OpaqueMaterialVelocityNeeded(traits) || TranslucentVelocityPassNeeded(traits);
}

bool WireframeMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface && traits.usesWpo;
}

bool LightmapDensityMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface && !TranslucentPassNeeded(traits) &&
           !SingleLayerWaterPassNeeded(traits) && !SkyPassNeeded(traits) &&
           (traits.usesOpacityMask || traits.usesWpo);
}

bool RayVertexDeformNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface && traits.usesWpo;
}

bool RayOpacityNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface && traits.usesOpacityMask;
}

bool RayTransmissionNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface && TranslucentPassNeeded(traits) &&
           traits.blendMode != BlendMode::Additive;
}

bool RayHitSurfaceNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface && !SkyPassNeeded(traits);
}

bool HitProxyMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface &&
           (traits.usesOpacityMask || traits.twoSided || traits.usesWpo || traits.usesPdo);
}

bool TerrainGrassMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface && traits.usesTerrainGrass;
}

bool SurfaceMaterialTraceNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface && traits.usesSurfaceMaterialTrace;
}

bool RuntimeVirtualTexturePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface &&
           (traits.engineDefaultMaterial || traits.virtualTextureOutputs != 0);
}

bool VirtualTextureFeedbackPassNeeded(const material::MaterialShaderTraitsFixed& traits,
                                      const shader::ShaderFormatFacts& format) noexcept {
    return traits.usesVirtualTexture && (format.features & shader::ShaderFeaturePixelStorage) != 0;
}

bool RuntimeVirtualTexturePixelNeeded(const material::MaterialShaderTraitsFixed& traits,
                                      uint32 permutationId) noexcept {
    const uint8 outputs = RuntimeVirtualTexturePassOutputs(
        static_cast<RuntimeVirtualTexturePassOutput>(permutationId));
    return RuntimeVirtualTexturePassNeeded(traits) &&
           (traits.engineDefaultMaterial || (traits.virtualTextureOutputs & outputs) != 0);
}

bool DepthPassPixelNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return !TranslucentPassNeeded(traits) && !SingleLayerWaterPassNeeded(traits) &&
           (traits.usesOpacityMask || traits.usesPdo);
}

bool CustomDepthPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain == MaterialDomain::Surface &&
           (!TranslucentPassNeeded(traits) || traits.translucentCustomDepthWrites);
}

bool CustomDepthMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return CustomDepthPassNeeded(traits) &&
           (traits.usesWpo || traits.usesPdo || traits.usesOpacityMask ||
            TranslucentPassNeeded(traits));
}

bool CustomDepthPixelNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return CustomDepthPassNeeded(traits) &&
           (traits.usesPdo || traits.usesOpacityMask || TranslucentPassNeeded(traits));
}

bool ShadowDepthMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return !TranslucentPassNeeded(traits) &&
           (traits.usesWpo || traits.usesPdo || traits.usesOpacityMask);
}

material::MaterialShaderTraitsFixed
MaterialTraitsForVertexInput(const material::MaterialShaderTraitsFixed& traits,
                             shader::VertexInputTypeId vertexInputType) noexcept {
    material::MaterialShaderTraitsFixed result = traits;
    result.usesWpo = traits.usesWpo || IsParticleVertexInput(vertexInputType);
    if (vertexInputType == PolyteVertexInputName.hash) {
        result.usesWpo = result.usesWpo || traits.usesDisplacement;
        result.usesPdo = traits.usesPdo && !traits.usesDisplacement;
    } else {
        result.usesDisplacement = false;
    }

    return result;
}

MaterialBundleState
MaterialBundlePasses(const ShaderSet& set, uint64 bundleId,
                     shader::VertexInputTypeId vertexInputType,
                     const material::MaterialShaderTraitsFixed& materialTraits) noexcept {
    const material::MaterialShaderTraitsFixed traits =
        MaterialTraitsForVertexInput(materialTraits, vertexInputType);
    // 집합 라이브러리의 형식에서 쓰이지 않는 타입(쿠킹하지 않은 렌더 경로의 base pass — 25.2절)은
    // 요구하지 않는다. 쓰이는 타입은 needed일 때 있어야 한다.
    const shader::ShaderFormatFacts& facts = set.Library().Facts();
    const auto present = [&](const shader::ShaderTypeDesc& type, bool needed) noexcept {
        return !needed || !shader::ShaderTypeAvailableInFormat(type, facts) ||
               set.FindMaterialEntry(bundleId, type.nameHash, vertexInputType).IsOk();
    };

    // 피드백을 적을 수 있는 픽셀 셰이더다(Docs/Design/VirtualTexture 7.8절). 가상 텍스처를 읽는
    // 머티리얼은 적는 쪽도 있어야 한다.
    const bool feedback = VirtualTextureFeedbackPassNeeded(traits, facts);
    const auto presentFeedback = [&](const shader::ShaderTypeDesc& type, bool needed,
                                     uint32 permutation) noexcept {
        return !needed || !feedback || !shader::ShaderTypeAvailableInFormat(type, facts) ||
               set.FindMaterialEntry(bundleId, type.nameHash,
                                     traits.domain == MaterialDomain::DeferredDecal
                                         ? shader::NoVertexInputType
                                         : vertexInputType,
                                     permutation)
                   .IsOk();
    };
    constexpr uint32 Writes = VirtualTextureFeedbackPermutation(true);

    // 정적 조명 정책 퍼뮤테이션(30.6.4절 RS7e1·30.6.10절 RS7e4c)이다.
    const auto presentPolicy = [&](StaticLightingPass pass, StaticLightingPolicy policy,
                                   const shader::ShaderTypeDesc& type) noexcept {
        return !StaticLightingPolicyNeeded(pass, policy, traits, vertexInputType, facts) ||
               !shader::ShaderTypeAvailableInFormat(type, facts) ||
               set.FindMaterialEntry(bundleId, type.nameHash, vertexInputType,
                                     static_cast<uint32>(policy))
                   .IsOk();
    };
    const auto presentStaticLighting = [&](StaticLightingPass pass,
                                           const shader::ShaderTypeDesc& type) noexcept {
        return presentPolicy(pass, StaticLightingPolicy::Lightmap, type) &&
               presentPolicy(pass, StaticLightingPolicy::Volume, type);
    };

    // decal 영역은 경로마다 desc stage의 PS(정점 입력 축 없음)가 있어야 한다(30.5절 개정 136). 다른
    // 영역은 메시 pass 타입이 없어 그릴 수 없다.
    if (traits.domain == MaterialDomain::DeferredDecal) {
        const auto decal = [&](const shader::ShaderTypeDesc& type, bool needed) noexcept {
            return presentFeedback(type, needed, Writes) &&
                   (!needed || !shader::ShaderTypeAvailableInFormat(type, facts) ||
                    set.FindMaterialEntry(bundleId, type.nameHash, shader::NoVertexInputType)
                        .IsOk());
        };
        const bool complete =
            decal(DeferredDecalPixelDesc, DeferredDecalPassNeeded(traits)) &&
            decal(DBufferDecalPixelDesc, DBufferDecalPassNeeded(traits)) &&
            decal(DeferredDecalEmissivePixelDesc, DecalEmissivePassNeeded(traits)) &&
            decal(DeferredDecalAmbientOcclusionPixelDesc, DecalAmbientOcclusionPassNeeded(traits));
        return complete ? MaterialBundleState::Complete : MaterialBundleState::Incomplete;
    }

    // 광원 함수 영역은 atlas 호환이면 slot PS가 있어야 한다(32.14.7절 RS9e4 — 비호환은 그릴 타입이
    // 없다).
    if (traits.domain == MaterialDomain::LightFunction) {
        const bool needed = LightFunctionAtlasPassNeeded(traits);
        const bool complete =
            !needed || !shader::ShaderTypeAvailableInFormat(LightFunctionAtlasPixelDesc, facts) ||
            set.FindMaterialEntry(bundleId, LightFunctionAtlasPixelDesc.nameHash,
                                  shader::NoVertexInputType)
                .IsOk();
        return complete ? MaterialBundleState::Complete : MaterialBundleState::Incomplete;
    }

    // 후처리 영역은 전체 화면 PS가 있어야 한다(51.9.6절 PP6c — 정점 입력 축 없음).
    if (traits.domain == MaterialDomain::PostProcess) {
        const bool complete = !shader::ShaderTypeAvailableInFormat(PostMaterialPixelDesc, facts) ||
                              set.FindMaterialEntry(bundleId, PostMaterialPixelDesc.nameHash,
                                                    shader::NoVertexInputType)
                                  .IsOk();
        return complete ? MaterialBundleState::Complete : MaterialBundleState::Incomplete;
    }

    // Volume 영역은 볼륨 안개 voxel화 PS가 있어야 한다(40.5i절 VF5 — 정점 입력 축 없음).
    if (traits.domain == MaterialDomain::Volume) {
        const bool complete =
            !shader::ShaderTypeAvailableInFormat(VolumetricFogVoxelizePixelDesc, facts) ||
            set.FindMaterialEntry(bundleId, VolumetricFogVoxelizePixelDesc.nameHash,
                                  shader::NoVertexInputType)
                .IsOk();
        return complete ? MaterialBundleState::Complete : MaterialBundleState::Incomplete;
    }

    if (traits.domain != MaterialDomain::Surface) {
        return MaterialBundleState::Incomplete;
    }

    // render target에 그리는 사각형에는 자기 pass의 셰이더 둘만 있다.
    if (vertexInputType == RenderTargetQuadVertexInputName.hash) {
        const bool complete =
            present(RenderTargetQuadVertexDesc, true) && present(RenderTargetQuadPixelDesc, true);
        return complete ? MaterialBundleState::Complete : MaterialBundleState::Incomplete;
    }

    const bool all = traits.engineDefaultMaterial;
    const bool translucent = TranslucentPassNeeded(traits);
    const bool water = SingleLayerWaterPassNeeded(traits);
    // GBuffer pass는 거르기와 같은 형식 조건이다(GBuffer D 모델 + MRT 4 형식은 GBuffer pass가 없다
    // — Deferred view가 그 그리기를 Error와 함께 뺀다, 32.3절 RS9a1 결정 RN4).
    const bool gbuffer = !translucent && !water && GBufferPassFitsFormat(traits, facts);
    const bool translucentVolume = TranslucentVolumePassNeeded(traits);
    const bool velocity =
        (IsMeshVertexInput(vertexInputType) || IsParticleVertexInput(vertexInputType)) &&
        (all || VelocityMaterialNeeded(traits));
    // 페이지를 그리는 PS는 머티리얼이 내는 출력마다다(VirtualTexture 6.3절).
    const bool virtualTexture =
        IsVirtualTextureVertexInput(vertexInputType) && RuntimeVirtualTexturePassNeeded(traits);
    bool virtualTexturePixels = true;
    for (uint32 output = 0; virtualTexture && output < RuntimeVirtualTexturePassOutputCount;
         ++output) {
        virtualTexturePixels =
            virtualTexturePixels &&
            (!RuntimeVirtualTexturePixelNeeded(traits, output) ||
             !shader::ShaderTypeAvailableInFormat(RuntimeVirtualTexturePixelDesc, facts) ||
             set.FindMaterialEntry(bundleId, RuntimeVirtualTexturePixelType.hash, vertexInputType,
                                   output)
                 .IsOk());
    }

    const bool opaque = !translucent && !water;
    // 피드백을 적는 쪽도 정적 조명 정책마다 있어야 한다.
    const auto presentPixelFeedback =
        [&](StaticLightingPass pass, const shader::ShaderTypeDesc& type, bool needed) noexcept {
            const auto writes = [&](StaticLightingPolicy policy) noexcept {
                return presentFeedback(type,
                                       needed && StaticLightingPolicyNeeded(pass, policy, traits,
                                                                            vertexInputType, facts),
                                       StaticLightingFeedbackPermutation(policy, true));
            };
            return writes(StaticLightingPolicy::None) && writes(StaticLightingPolicy::Lightmap) &&
                   writes(StaticLightingPolicy::Volume);
        };
    const bool feedbackPixels =
        presentPixelFeedback(StaticLightingPass::ForwardOpaque, ForwardOpaquePixelDesc, opaque) &&
        presentPixelFeedback(StaticLightingPass::GBuffer, GBufferPixelDesc, gbuffer) &&
        presentPixelFeedback(StaticLightingPass::GBuffer, LayeredGBufferPixelDesc, opaque) &&
        presentPixelFeedback(StaticLightingPass::SingleLayerWater, SingleLayerWaterForwardPixelDesc,
                             water) &&
        presentPixelFeedback(StaticLightingPass::SingleLayerWater, SingleLayerWaterGBufferPixelDesc,
                             water) &&
        presentPixelFeedback(StaticLightingPass::Translucent, TranslucentPixelDesc, translucent) &&
        presentPixelFeedback(StaticLightingPass::TranslucentVolume, TranslucentVolumePixelDesc,
                             translucentVolume);

    const bool complete =
        present(RuntimeVirtualTextureVertexDesc, virtualTexture) && virtualTexturePixels &&
        feedbackPixels && present(ForwardOpaqueVertexDesc, !translucent && !water) &&
        present(ForwardOpaquePixelDesc, !translucent && !water) &&
        present(SingleLayerWaterVertexDesc, water) &&
        present(SingleLayerWaterForwardPixelDesc, water) &&
        present(SingleLayerWaterGBufferPixelDesc, water) && present(GBufferVertexDesc, gbuffer) &&
        present(GBufferPixelDesc, gbuffer) &&
        presentStaticLighting(StaticLightingPass::ForwardOpaque, ForwardOpaqueVertexDesc) &&
        presentStaticLighting(StaticLightingPass::ForwardOpaque, ForwardOpaquePixelDesc) &&
        (!gbuffer || presentStaticLighting(StaticLightingPass::GBuffer, GBufferVertexDesc)) &&
        (!gbuffer || presentStaticLighting(StaticLightingPass::GBuffer, GBufferPixelDesc)) &&
        present(LayeredGBufferVertexDesc, !translucent && !water) &&
        present(LayeredGBufferPixelDesc, !translucent && !water) &&
        presentStaticLighting(StaticLightingPass::GBuffer, LayeredGBufferVertexDesc) &&
        presentStaticLighting(StaticLightingPass::GBuffer, LayeredGBufferPixelDesc) &&
        present(TranslucentVertexDesc, translucent) && present(TranslucentPixelDesc, translucent) &&
        presentStaticLighting(StaticLightingPass::Translucent, TranslucentVertexDesc) &&
        presentStaticLighting(StaticLightingPass::Translucent, TranslucentPixelDesc) &&
        present(TranslucentVolumeVertexDesc, translucentVolume) &&
        present(TranslucentVolumePixelDesc, translucentVolume) &&
        presentStaticLighting(StaticLightingPass::TranslucentVolume, TranslucentVolumeVertexDesc) &&
        presentStaticLighting(StaticLightingPass::TranslucentVolume, TranslucentVolumePixelDesc) &&
        presentStaticLighting(StaticLightingPass::SingleLayerWater, SingleLayerWaterVertexDesc) &&
        presentStaticLighting(StaticLightingPass::SingleLayerWater,
                              SingleLayerWaterForwardPixelDesc) &&
        presentStaticLighting(StaticLightingPass::SingleLayerWater,
                              SingleLayerWaterGBufferPixelDesc) &&
        present(DistortionVertexDesc, DistortionPassNeeded(traits)) &&
        present(DistortionPixelDesc, DistortionPassNeeded(traits)) &&
        present(DepthPassVertexDesc, all || CustomDepthMaterialNeeded(traits)) &&
        present(DepthPassPixelDesc, all || CustomDepthPixelNeeded(traits)) &&
        present(VelocityMaterialVertexDesc, velocity) &&
        present(VelocityMaterialPixelDesc, velocity) &&
        present(ShadowDepthVertexDesc, all || ShadowDepthMaterialNeeded(traits)) &&
        present(ShadowDepthPixelDesc, all || ShadowDepthMaterialNeeded(traits)) &&
        present(WireframeMaterialVertexDesc, WireframeMaterialNeeded(traits)) &&
        present(WireframeMaterialPixelDesc, WireframeMaterialNeeded(traits)) &&
        present(HitProxyMaterialVertexDesc, HitProxyMaterialNeeded(traits)) &&
        present(HitProxyMaterialPixelDesc, HitProxyMaterialNeeded(traits)) &&
        present(EditorSelectionMaterialPixelDesc, HitProxyMaterialNeeded(traits));
    return complete ? MaterialBundleState::Complete : MaterialBundleState::Incomplete;
}

bool MaterialHasPolytePasses(const ShaderSet& set, uint64 bundleId,
                             const material::MaterialShaderTraitsFixed& materialTraits) noexcept {
    const material::MaterialShaderTraitsFixed traits =
        MaterialTraitsForVertexInput(materialTraits, PolyteVertexInputName.hash);
    const shader::ShaderFormatFacts& facts = set.Library().Facts();
    if (!polyte::FormatHasPolyte(facts) || traits.domain != MaterialDomain::Surface ||
        !OpaquePassNeeded(traits)) {
        return false;
    }

    const auto found = [&](const shader::ShaderTypeDesc& type) noexcept {
        return set.FindMaterialEntry(bundleId, type.nameHash, PolyteVertexInputName.hash).IsOk();
    };
    // base pass는 정적 조명 정책도 있어야 한다(Renderer 30.7.13절, 30.8.3절). 없으면 그 표면만 구운
    // 조명을 잃는다.
    const auto foundPolicy = [&](const shader::ShaderTypeDesc& type,
                                 StaticLightingPolicy policy) noexcept {
        return !StaticLightingPolicyNeeded(StaticLightingPass::GBuffer, policy, traits,
                                           PolyteVertexInputName.hash, facts) ||
               set.FindMaterialEntry(bundleId, type.nameHash, PolyteVertexInputName.hash,
                                     static_cast<uint32>(policy))
                   .IsOk();
    };
    const auto foundBasePass = [&](const shader::ShaderTypeDesc& type) noexcept {
        return found(type) && foundPolicy(type, StaticLightingPolicy::Lightmap) &&
               foundPolicy(type, StaticLightingPolicy::Volume);
    };
    const bool gbuffer = shader::ShaderTypeAvailableInFormat(GBufferPixelDesc, facts) &&
                         GBufferPassFitsFormat(traits, facts);
    const bool layered = shader::ShaderTypeAvailableInFormat(LayeredGBufferPixelDesc, facts);
    const bool raster = DepthPassVertexNeeded(traits);
    // 가상 텍스처를 읽는 머티리얼은 피드백을 적는 픽셀 셰이더도 있어야 한다.
    const bool feedback = VirtualTextureFeedbackPassNeeded(traits, facts);
    const auto foundFeedback = [&](const shader::ShaderTypeDesc& type,
                                   uint32 permutation) noexcept {
        return !feedback || set.FindMaterialEntry(bundleId, type.nameHash,
                                                  PolyteVertexInputName.hash, permutation)
                                .IsOk();
    };
    const auto foundBaseFeedback = [&](const shader::ShaderTypeDesc& type) noexcept {
        const auto writes = [&](StaticLightingPolicy policy) noexcept {
            return !StaticLightingPolicyNeeded(StaticLightingPass::GBuffer, policy, traits,
                                               PolyteVertexInputName.hash, facts) ||
                   foundFeedback(type, StaticLightingFeedbackPermutation(policy, true));
        };
        return writes(StaticLightingPolicy::None) && writes(StaticLightingPolicy::Lightmap) &&
               writes(StaticLightingPolicy::Volume);
    };
    return (gbuffer || layered) && found(PolyteRadiaCardVertexDesc) &&
           found(PolyteRadiaCardPixelDesc) &&
           foundFeedback(PolyteRadiaCardPixelDesc, VirtualTextureFeedbackPermutation(true)) &&
           (!gbuffer || foundBaseFeedback(GBufferPixelDesc)) &&
           (!layered || foundBaseFeedback(LayeredGBufferPixelDesc)) &&
           (!raster ||
            (found(PolyteMaterialRasterVertexDesc) && found(PolyteMaterialRasterPixelDesc) &&
             found(PolyteViewDepthMaterialVertexDesc) && found(PolyteViewDepthMaterialPixelDesc) &&
             found(PolyteHitProxyMaterialPixelDesc) &&
             found(PolyteEditorSelectionMaterialPixelDesc))) &&
           (!traits.usesDisplacement ||
            !shader::ShaderTypeAvailableInFormat(PolyteMaterialRasterClusterComputeDesc, facts) ||
            (found(PolyteMaterialRasterClusterComputeDesc) &&
             found(PolyteMaterialRasterPatchComputeDesc) &&
             (!polyte::FormatHasVirtualShadows(facts) ||
              (found(PolyteShadowMaterialClusterComputeDesc) &&
               found(PolyteShadowMaterialPatchComputeDesc))))) &&
           (!PolyteMaterialVelocityNeeded(traits) ||
            (found(VelocityMaterialVertexDesc) && found(VelocityMaterialPixelDesc))) &&
           (!PolyteMaterialShadowNeeded(traits) ||
            (found(PolyteShadowMaterialVertexDesc) && found(PolyteShadowMaterialPixelDesc))) &&
           (!gbuffer || (foundBasePass(GBufferVertexDesc) && foundBasePass(GBufferPixelDesc))) &&
           (!layered ||
            (foundBasePass(LayeredGBufferVertexDesc) && foundBasePass(LayeredGBufferPixelDesc)));
}

bool RenderTargetDrawSupported(const material::MaterialShaderTraitsFixed& traits,
                               const shader::ShaderFormatFacts& format) noexcept {
    if (traits.engineDefaultMaterial) {
        return false;
    }

    if (traits.domain == MaterialDomain::UserInterface) {
        return traits.blendMode != BlendMode::TranslucentColoredTransmittance &&
               static_cast<uint8>(material::MaterialCapabilityTierOf(format)) >=
                   static_cast<uint8>(traits.minimumTier);
    }

    return traits.domain == MaterialDomain::Surface && RendererSupportsMaterial(traits, format);
}

bool MaterialHasRenderTargetDrawPasses(const ShaderSet& set, uint64 bundleId,
                                       const material::MaterialShaderTraitsFixed& traits) noexcept {
    if (!RenderTargetDrawSupported(traits, set.Library().Facts())) {
        return false;
    }

    if (traits.domain == MaterialDomain::UserInterface) {
        const uint32 pixel = UiMaterialPixelPermutation(UiMaterialShape::Default, false);
        return set.FindMaterialEntry(bundleId, UiMaterialVertexType.hash, shader::NoVertexInputType)
                   .IsOk() &&
               set.FindMaterialEntry(bundleId, UiMaterialPixelType.hash, shader::NoVertexInputType,
                                     pixel)
                   .IsOk();
    }

    return MaterialBundlePasses(set, bundleId, RenderTargetQuadVertexInputName.hash, traits) ==
           MaterialBundleState::Complete;
}

Span<const shader::ShaderTypeDesc* const> RendererShaderTypes() noexcept {
    return Span<const shader::ShaderTypeDesc* const>(Types);
}

Span<const shader::ShaderVertexInputType> RendererVertexInputTypes() noexcept {
    return Span<const shader::ShaderVertexInputType>(VertexInputs);
}

Span<const SharedConstantSlotDesc> RendererSharedConstantSlots() noexcept {
    static const SharedConstantSlotDesc Slots[] = {
        {"View", &shader::ShaderParameterLayoutOf<ViewConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"Scene", &shader::ShaderParameterLayoutOf<SceneConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"ShadowDepth", &shader::ShaderParameterLayoutOf<ShadowDepthConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"RuntimeVirtualTexturePass",
         &shader::ShaderParameterLayoutOf<RuntimeVirtualTexturePassConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"Fog", &shader::ShaderParameterLayoutOf<HeightFogConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"SkyAtmosphere", &shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"SkyLight", &shader::ShaderParameterLayoutOf<SkyLightConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"ForwardScreenSpaceReflections",
         &shader::ShaderParameterLayoutOf<ForwardScreenSpaceReflectionConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"VoxelMaterial", &shader::ShaderParameterLayoutOf<VoxelMaterialConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"VolumetricCloud", &shader::ShaderParameterLayoutOf<VolumetricCloudConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"VolumetricCloudShadow",
         &shader::ShaderParameterLayoutOf<VolumetricCloudShadowConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"CloudShadowSampling", &shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"CloudSkyAoSampling", &shader::ShaderParameterLayoutOf<CloudSkyAoSamplingConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"TranslucencyLightingVolume",
         &shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"TranslucencyVolumeMark",
         &shader::ShaderParameterLayoutOf<TranslucencyVolumeMarkConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"TranslucentShadowDepth",
         &shader::ShaderParameterLayoutOf<TranslucentShadowDepthConstants>(),
         ConstantBlockLifetime::PerFrame},
        {"PostMaterial", &shader::ShaderParameterLayoutOf<PostMaterialConstants>(),
         ConstantBlockLifetime::PerFrame}};
    return Span<const SharedConstantSlotDesc>(Slots);
}

} // namespace rocks::render
