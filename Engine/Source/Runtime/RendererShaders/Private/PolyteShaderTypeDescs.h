#pragma once

#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// Polyte 엔진 셰이더 타입 desc다(Docs/Design/Polyte 5장). RendererShaderTypes.cpp만 include해 타입
// 목록에 넣는다.
namespace rocks::render::polyte {

inline constexpr shader::ShaderParameterLayout CullLayouts[] = {
    shader::ShaderParameterLayoutOf<PolyteCullParameters>(),
    shader::ShaderParameterLayoutOf<PolyteCullConstants>()};
inline constexpr shader::ShaderParameterLayout RasterLayouts[] = {
    shader::ShaderParameterLayoutOf<PolyteRasterParameters>(),
    shader::ShaderParameterLayoutOf<PolyteRasterConstants>()};
inline constexpr shader::ShaderParameterLayout MaterialClusterLayouts[] = {
    shader::ShaderParameterLayoutOf<PolyteMaterialClusterParameters>(),
    shader::ShaderParameterLayoutOf<PolyteMaterialClusterConstants>()};
inline constexpr shader::ShaderParameterLayout TessellateLayouts[] = {
    shader::ShaderParameterLayoutOf<PolyteTessellateParameters>(),
    shader::ShaderParameterLayoutOf<PolyteTessellateConstants>()};
inline constexpr shader::ShaderParameterLayout PatchSplitLayouts[] = {
    shader::ShaderParameterLayoutOf<PolytePatchSplitParameters>(),
    shader::ShaderParameterLayoutOf<PolytePatchSplitConstants>()};
// 상수는 보통 메시의 그림자 pass와 같은 공유 slot에서 읽는다.
inline constexpr shader::ShaderParameterLayout ShadowDepthLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<ShadowDepthConstants>(),
    shader::ShaderParameterLayoutOf<PolyteListDrawParameters>(),
    shader::ShaderParameterLayoutOf<PolyteListDrawConstants>()};
inline constexpr shader::ShaderParameterLayout ViewDepthLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<PolyteListDrawParameters>(),
    shader::ShaderParameterLayoutOf<PolyteListDrawConstants>()};
inline constexpr shader::ShaderParameterLayout VirtualShadowLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<PolyteVirtualShadowParameters>(),
    shader::ShaderParameterLayoutOf<PolyteListDrawConstants>()};
inline constexpr shader::ShaderParameterLayout VirtualShadowRasterLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<PolyteVirtualShadowRasterParameters>(),
    shader::ShaderParameterLayoutOf<PolyteListDrawConstants>()};
inline constexpr shader::ShaderParameterLayout ExportLayouts[] = {
    shader::ShaderParameterLayoutOf<PolyteExportParameters>(),
    shader::ShaderParameterLayoutOf<PolyteExportConstants>()};
inline constexpr shader::ShaderParameterLayout ShadingLayouts[] = {
    shader::ShaderParameterLayoutOf<PolyteShadingParameters>(),
    shader::ShaderParameterLayoutOf<PolyteShadingConstants>()};
inline constexpr shader::ShaderParameterLayout VisualizeLayouts[] = {
    shader::ShaderParameterLayoutOf<PolyteVisualizeParameters>(),
    shader::ShaderParameterLayoutOf<PolyteVisualizeConstants>()};
inline constexpr shader::ShaderParameterLayout FallbackLayouts[] = {
    shader::ShaderParameterLayoutOf<PolyteFallbackParameters>(),
    shader::ShaderParameterLayoutOf<PolyteVisualizeConstants>()};

// 64 bit 이미지 원자 연산이 있는 backend만이다(PolyteCapsOf).
inline bool FormatHasPolyte(const shader::ShaderFormatFacts& format) noexcept {
    return format.backend == shader::ShaderBackend::D3D12 ||
           format.backend == shader::ShaderBackend::Vulkan;
}

inline bool ShouldCompile(shader::VertexInputTypeId, uint32,
                          const shader::ShaderFormatFacts& format) noexcept {
    return FormatHasPolyte(format);
}

// 가상 그림자의 풀에 그릴 수 있는 형식이다: 픽셀 셰이더가 텍스처에 원자 연산으로 쓴다
// (Docs/Design/VirtualShadows 결정 VSD5).
inline bool FormatHasVirtualShadows(const shader::ShaderFormatFacts& format) noexcept {
    return FormatHasPolyte(format) && (format.features & shader::ShaderFeaturePixelStorage) != 0;
}

inline bool ShouldCompileVirtualShadow(shader::VertexInputTypeId, uint32,
                                       const shader::ShaderFormatFacts& format) noexcept {
    return FormatHasVirtualShadows(format);
}

// 화면을 고르는 culling이다. 퍼뮤테이션 1이 가상 그림자의 view를 고른다.
inline constexpr shader::ShaderPermutationDimension ViewCullDimensions[] = {
    shader::ShaderPermutationDimension::Bool(PolyteVirtualShadowsDimension)};

inline bool ShouldCompileViewCull(shader::VertexInputTypeId, uint32 permutation,
                                  const shader::ShaderFormatFacts& format) noexcept {
    return permutation == 0 ? FormatHasPolyte(format) : FormatHasVirtualShadows(format);
}

constexpr shader::ShaderTypeDesc MakeRasterType(const shader::ShaderTypeName& type,
                                                const char* path, uint32 stage,
                                                uint32 features) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(type, path, type.name, stage, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = RasterLayouts;
    desc.shouldCompile = &ShouldCompile;
    desc.requiredFeatures = features;
    return desc;
}

constexpr shader::ShaderTypeDesc
MakeComputeType(const shader::ShaderTypeName& type, const char* path,
                Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        type, path, type.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    desc.shouldCompile = &ShouldCompile;
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    return desc;
}

// wave 32에 일을 나누는 CS다(Common/WorkDistribution.rsh). wave 크기를 정할 수 없는 형식에는 없다.
constexpr shader::ShaderTypeDesc
MakeWaveComputeType(const shader::ShaderTypeName& type, const char* path,
                    Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = MakeComputeType(type, path, layouts);
    desc.requiredFeatures |= shader::ShaderFeatureWaveOperations | shader::ShaderFeatureWaveSize32;
    return desc;
}

// 퍼뮤테이션 1은 가상 그림자에 그릴 patch를 나눈다.
constexpr shader::ShaderTypeDesc MakePatchSplitType() noexcept {
    shader::ShaderTypeDesc desc =
        MakeWaveComputeType(PolytePatchSplitComputeType,
                            "/Engine/Private/Polyte/PolytePatchSplit.rsf", PatchSplitLayouts);
    desc.permutation.dimensions = ViewCullDimensions;
    desc.shouldCompile = &ShouldCompileViewCull;
    return desc;
}

constexpr shader::ShaderTypeDesc MakeCullType(const shader::ShaderTypeName& type,
                                              const char* path) noexcept {
    return MakeComputeType(type, path, CullLayouts);
}

constexpr shader::ShaderTypeDesc MakeViewCullType(const shader::ShaderTypeName& type,
                                                  const char* path) noexcept {
    shader::ShaderTypeDesc desc = MakeCullType(type, path);
    desc.permutation.dimensions = ViewCullDimensions;
    desc.shouldCompile = &ShouldCompileViewCull;
    return desc;
}

constexpr shader::ShaderTypeDesc MakeVirtualShadowType(const shader::ShaderTypeName& type,
                                                       uint32 stage) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(type, "/Engine/Private/Polyte/PolyteVirtualShadowDepth.rsf",
                                   type.name, stage, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = VirtualShadowLayouts;
    desc.shouldCompile = &ShouldCompileVirtualShadow;
    desc.requiredFeatures = shader::ShaderFeaturePixelStorage;
    return desc;
}

constexpr shader::ShaderTypeDesc MakeVirtualShadowRasterType() noexcept {
    shader::ShaderTypeDesc desc = MakeComputeType(
        PolyteVirtualShadowRasterComputeType,
        "/Engine/Private/Polyte/PolyteVirtualShadowRaster.rsf", VirtualShadowRasterLayouts);
    desc.shouldCompile = &ShouldCompileVirtualShadow;
    return desc;
}

constexpr shader::ShaderTypeDesc
MakeShadowDepthType(const shader::ShaderTypeName& type, uint32 stage,
                    const char* path = "/Engine/Private/Polyte/PolyteShadowDepth.rsf") noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(type, path, type.name, stage, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = ShadowDepthLayouts;
    desc.shouldCompile = &ShouldCompile;
    return desc;
}

constexpr shader::ShaderTypeDesc
MakeViewDepthType(const shader::ShaderTypeName& type, uint32 stage,
                  const char* path = "/Engine/Private/Polyte/PolyteViewDepth.rsf") noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(type, path, type.name, stage, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = ViewDepthLayouts;
    desc.shouldCompile = &ShouldCompile;
    return desc;
}

// visibility buffer를 읽는 pass의 셰이더다.
constexpr shader::ShaderTypeDesc MakeSurfaceType(const shader::ShaderTypeName& type,
                                                 const char* path,
                                                 Span<const shader::ShaderParameterLayout> layouts,
                                                 uint32 stage = shader::ShaderStagePixel) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(type, path, type.name, stage, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    desc.shouldCompile = &ShouldCompile;
    return desc;
}

inline constexpr shader::ShaderTypeDesc InstanceCullComputeDesc = MakeViewCullType(
    PolyteInstanceCullComputeType, "/Engine/Private/Polyte/PolyteInstanceCull.rsf");
inline constexpr shader::ShaderTypeDesc NodeCullComputeDesc =
    MakeViewCullType(PolyteNodeCullComputeType, "/Engine/Private/Polyte/PolyteNodeCull.rsf");
inline constexpr shader::ShaderTypeDesc ClusterCullComputeDesc =
    MakeViewCullType(PolyteClusterCullComputeType, "/Engine/Private/Polyte/PolyteClusterCull.rsf");
inline constexpr shader::ShaderTypeDesc CullArgsComputeDesc =
    MakeCullType(PolyteCullArgsComputeType, "/Engine/Private/Polyte/PolyteCullArgs.rsf");
inline constexpr shader::ShaderTypeDesc CullCountersComputeDesc =
    MakeCullType(PolyteCullCountersComputeType, "/Engine/Private/Polyte/PolyteCullCounters.rsf");
inline constexpr shader::ShaderTypeDesc ClearComputeDesc =
    MakeRasterType(PolyteClearComputeType, "/Engine/Private/Polyte/PolyteClear.rsf",
                   shader::ShaderStageCompute, shader::ShaderFeatureCompute);
inline constexpr shader::ShaderTypeDesc RasterArgsComputeDesc =
    MakeRasterType(PolyteRasterArgsComputeType, "/Engine/Private/Polyte/PolyteRasterArgs.rsf",
                   shader::ShaderStageCompute, shader::ShaderFeatureCompute);
inline constexpr shader::ShaderTypeDesc RasterSoftwareComputeDesc = MakeRasterType(
    PolyteRasterSoftwareComputeType, "/Engine/Private/Polyte/PolyteRasterSoftware.rsf",
    shader::ShaderStageCompute, shader::ShaderFeatureCompute);
inline constexpr shader::ShaderTypeDesc RasterHardwareVertexDesc = MakeRasterType(
    PolyteRasterHardwareVertexType, "/Engine/Private/Polyte/PolyteRasterHardware.rsf",
    shader::ShaderStageVertex, shader::ShaderFeaturePixelStorage);
inline constexpr shader::ShaderTypeDesc RasterHardwarePixelDesc =
    MakeRasterType(PolyteRasterHardwarePixelType, "/Engine/Private/Polyte/PolyteRasterHardware.rsf",
                   shader::ShaderStagePixel, shader::ShaderFeaturePixelStorage);
inline constexpr shader::ShaderTypeDesc RasterVoxelVertexDesc =
    MakeRasterType(PolyteRasterVoxelVertexType, "/Engine/Private/Polyte/PolyteRasterVoxel.rsf",
                   shader::ShaderStageVertex, shader::ShaderFeaturePixelStorage);
inline constexpr shader::ShaderTypeDesc RasterVoxelPixelDesc =
    MakeRasterType(PolyteRasterVoxelPixelType, "/Engine/Private/Polyte/PolyteRasterVoxel.rsf",
                   shader::ShaderStagePixel, shader::ShaderFeaturePixelStorage);
inline constexpr shader::ShaderTypeDesc MaterialClusterCountComputeDesc =
    MakeComputeType(PolyteMaterialClusterCountComputeType,
                    "/Engine/Private/Polyte/PolyteMaterialClusters.rsf", MaterialClusterLayouts);
inline constexpr shader::ShaderTypeDesc MaterialClusterArgsComputeDesc =
    MakeComputeType(PolyteMaterialClusterArgsComputeType,
                    "/Engine/Private/Polyte/PolyteMaterialClusters.rsf", MaterialClusterLayouts);
inline constexpr shader::ShaderTypeDesc MaterialClusterListComputeDesc =
    MakeComputeType(PolyteMaterialClusterListComputeType,
                    "/Engine/Private/Polyte/PolyteMaterialClusters.rsf", MaterialClusterLayouts);
inline constexpr shader::ShaderTypeDesc TessellateClustersComputeDesc =
    MakeComputeType(PolyteTessellateClustersComputeType,
                    "/Engine/Private/Polyte/PolyteTessellate.rsf", TessellateLayouts);
inline constexpr shader::ShaderTypeDesc TessellateArgsComputeDesc =
    MakeComputeType(PolyteTessellateArgsComputeType, "/Engine/Private/Polyte/PolyteTessellate.rsf",
                    TessellateLayouts);
inline constexpr shader::ShaderTypeDesc TessellateTrianglesComputeDesc =
    MakeComputeType(PolyteTessellateTrianglesComputeType,
                    "/Engine/Private/Polyte/PolyteTessellate.rsf", TessellateLayouts);
inline constexpr shader::ShaderTypeDesc TessellateSplitComputeDesc =
    MakeComputeType(PolyteTessellateSplitComputeType, "/Engine/Private/Polyte/PolyteTessellate.rsf",
                    TessellateLayouts);
inline constexpr shader::ShaderTypeDesc TessellateRefitRowsComputeDesc =
    MakeComputeType(PolyteTessellateRefitRowsComputeType,
                    "/Engine/Private/Polyte/PolyteTessellate.rsf", TessellateLayouts);
inline constexpr shader::ShaderTypeDesc TessellateRowsComputeDesc =
    MakeComputeType(PolyteTessellateRowsComputeType, "/Engine/Private/Polyte/PolyteTessellate.rsf",
                    TessellateLayouts);
inline constexpr shader::ShaderTypeDesc TessellateListComputeDesc =
    MakeComputeType(PolyteTessellateListComputeType, "/Engine/Private/Polyte/PolyteTessellate.rsf",
                    TessellateLayouts);
inline constexpr shader::ShaderTypeDesc TessellateStatisticsComputeDesc =
    MakeComputeType(PolyteTessellateStatisticsComputeType,
                    "/Engine/Private/Polyte/PolyteTessellate.rsf", TessellateLayouts);
inline constexpr shader::ShaderTypeDesc PatchSplitArgsComputeDesc =
    MakeComputeType(PolytePatchSplitArgsComputeType, "/Engine/Private/Polyte/PolytePatchSplit.rsf",
                    PatchSplitLayouts);
inline constexpr shader::ShaderTypeDesc PatchSplitComputeDesc = MakePatchSplitType();
inline constexpr shader::ShaderTypeDesc PatchBinCountComputeDesc =
    MakeComputeType(PolytePatchBinCountComputeType, "/Engine/Private/Polyte/PolytePatchSplit.rsf",
                    PatchSplitLayouts);
inline constexpr shader::ShaderTypeDesc PatchBinRowsComputeDesc =
    MakeComputeType(PolytePatchBinRowsComputeType, "/Engine/Private/Polyte/PolytePatchSplit.rsf",
                    PatchSplitLayouts);
inline constexpr shader::ShaderTypeDesc PatchBinListComputeDesc =
    MakeComputeType(PolytePatchBinListComputeType, "/Engine/Private/Polyte/PolytePatchSplit.rsf",
                    PatchSplitLayouts);
inline constexpr shader::ShaderTypeDesc ShadowDepthVertexDesc =
    MakeShadowDepthType(PolyteShadowDepthVertexType, shader::ShaderStageVertex);
inline constexpr shader::ShaderTypeDesc ShadowDepthPixelDesc =
    MakeShadowDepthType(PolyteShadowDepthPixelType, shader::ShaderStagePixel);
inline constexpr shader::ShaderTypeDesc VirtualShadowVertexDesc =
    MakeVirtualShadowType(PolyteVirtualShadowVertexType, shader::ShaderStageVertex);
inline constexpr shader::ShaderTypeDesc VirtualShadowPixelDesc =
    MakeVirtualShadowType(PolyteVirtualShadowPixelType, shader::ShaderStagePixel);
inline constexpr shader::ShaderTypeDesc VirtualShadowVoxelVertexDesc =
    MakeVirtualShadowType(PolyteVirtualShadowVoxelVertexType, shader::ShaderStageVertex);
inline constexpr shader::ShaderTypeDesc VirtualShadowVoxelPixelDesc =
    MakeVirtualShadowType(PolyteVirtualShadowVoxelPixelType, shader::ShaderStagePixel);
inline constexpr shader::ShaderTypeDesc VirtualShadowRasterComputeDesc =
    MakeVirtualShadowRasterType();
inline constexpr shader::ShaderTypeDesc ViewDepthVertexDesc =
    MakeViewDepthType(PolyteViewDepthVertexType, shader::ShaderStageVertex);
inline constexpr shader::ShaderTypeDesc ViewDepthPixelDesc =
    MakeViewDepthType(PolyteViewDepthPixelType, shader::ShaderStagePixel);
inline constexpr shader::ShaderTypeDesc HitProxyPixelDesc =
    MakeViewDepthType(PolyteHitProxyPixelType, shader::ShaderStagePixel);
inline constexpr shader::ShaderTypeDesc EditorSelectionPixelDesc =
    MakeViewDepthType(PolyteEditorSelectionPixelType, shader::ShaderStagePixel);
inline constexpr const char* VoxelShadowDepthPath =
    "/Engine/Private/Polyte/PolyteVoxelShadowDepth.rsf";
inline constexpr const char* VoxelViewDepthPath = "/Engine/Private/Polyte/PolyteVoxelViewDepth.rsf";
inline constexpr shader::ShaderTypeDesc VoxelShadowVertexDesc = MakeShadowDepthType(
    PolyteVoxelShadowVertexType, shader::ShaderStageVertex, VoxelShadowDepthPath);
inline constexpr shader::ShaderTypeDesc VoxelShadowPixelDesc =
    MakeShadowDepthType(PolyteVoxelShadowPixelType, shader::ShaderStagePixel, VoxelShadowDepthPath);
inline constexpr shader::ShaderTypeDesc VoxelViewDepthVertexDesc = MakeViewDepthType(
    PolyteVoxelViewDepthVertexType, shader::ShaderStageVertex, VoxelViewDepthPath);
inline constexpr shader::ShaderTypeDesc VoxelViewDepthPixelDesc =
    MakeViewDepthType(PolyteVoxelViewDepthPixelType, shader::ShaderStagePixel, VoxelViewDepthPath);
inline constexpr shader::ShaderTypeDesc VoxelHitProxyPixelDesc =
    MakeViewDepthType(PolyteVoxelHitProxyPixelType, shader::ShaderStagePixel, VoxelViewDepthPath);
inline constexpr shader::ShaderTypeDesc VoxelEditorSelectionPixelDesc = MakeViewDepthType(
    PolyteVoxelEditorSelectionPixelType, shader::ShaderStagePixel, VoxelViewDepthPath);
inline constexpr shader::ShaderTypeDesc DepthExportPixelDesc = MakeSurfaceType(
    PolyteDepthExportPixelType, "/Engine/Private/Polyte/PolyteExport.rsf", ExportLayouts);
inline constexpr shader::ShaderTypeDesc VelocityExportPixelDesc = MakeSurfaceType(
    PolyteVelocityExportPixelType, "/Engine/Private/Polyte/PolyteExport.rsf", ExportLayouts);
inline constexpr shader::ShaderTypeDesc MaterialDepthPixelDesc = MakeSurfaceType(
    PolyteMaterialDepthPixelType, "/Engine/Private/Polyte/PolyteMaterialDepth.rsf", ShadingLayouts);
inline constexpr shader::ShaderTypeDesc ShadingStencilPixelDesc =
    MakeSurfaceType(PolyteShadingStencilPixelType, "/Engine/Private/Polyte/PolyteMaterialDepth.rsf",
                    ShadingLayouts);
inline constexpr shader::ShaderTypeDesc TileCountComputeDesc = MakeComputeType(
    PolyteTileCountComputeType, "/Engine/Private/Polyte/PolyteShadingTiles.rsf", ShadingLayouts);
inline constexpr shader::ShaderTypeDesc TileArgsComputeDesc = MakeComputeType(
    PolyteTileArgsComputeType, "/Engine/Private/Polyte/PolyteShadingTiles.rsf", ShadingLayouts);
inline constexpr shader::ShaderTypeDesc TileListComputeDesc = MakeComputeType(
    PolyteTileListComputeType, "/Engine/Private/Polyte/PolyteShadingTiles.rsf", ShadingLayouts);
inline constexpr shader::ShaderTypeDesc VisualizePixelDesc = MakeSurfaceType(
    PolyteVisualizePixelType, "/Engine/Private/Polyte/PolyteVisualize.rsf", VisualizeLayouts);
inline constexpr shader::ShaderTypeDesc OverdrawVertexDesc =
    MakeRasterType(PolyteOverdrawVertexType, "/Engine/Private/Polyte/PolyteOverdraw.rsf",
                   shader::ShaderStageVertex, 0);
inline constexpr shader::ShaderTypeDesc OverdrawPixelDesc =
    MakeRasterType(PolyteOverdrawPixelType, "/Engine/Private/Polyte/PolyteOverdraw.rsf",
                   shader::ShaderStagePixel, 0);
inline constexpr shader::ShaderTypeDesc OverdrawVoxelVertexDesc =
    MakeRasterType(PolyteOverdrawVoxelVertexType, "/Engine/Private/Polyte/PolyteOverdraw.rsf",
                   shader::ShaderStageVertex, 0);
inline constexpr shader::ShaderTypeDesc OverdrawVoxelPixelDesc =
    MakeRasterType(PolyteOverdrawVoxelPixelType, "/Engine/Private/Polyte/PolyteOverdraw.rsf",
                   shader::ShaderStagePixel, 0);
inline constexpr shader::ShaderTypeDesc FallbackVertexDesc =
    MakeSurfaceType(PolyteFallbackVertexType, "/Engine/Private/Polyte/PolyteFallback.rsf",
                    FallbackLayouts, shader::ShaderStageVertex);
inline constexpr shader::ShaderTypeDesc FallbackPixelDesc = MakeSurfaceType(
    PolyteFallbackPixelType, "/Engine/Private/Polyte/PolyteFallback.rsf", FallbackLayouts);

} // namespace rocks::render::polyte
