#pragma once

#include "../../RenderBase/Tests/ParameterLayoutFill.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderType.h>

// 셰이더를 컴파일하지 않고 렌더러(RendererGpu)를 열어 프레임을 도는 시험의 셰이더 목록과 바인딩
// layout이다(RegistryShaderSet과 함께 쓴다). 그림은 나오지 않지만 pass의 차례, 묶는 자원, 자원의
// 상태를 실제 렌더러 코드로 확인할 수 있다.
//
// 사용 예:
//   Array<const shader::ShaderTypeDesc*> types(allocator);
//   (void)frame_shader_layouts::CollectFrameShaders(types);
//   (void)registry.Register(types.View());
//   testing::RegistryShaderSet shaders(allocator, device, registry,
//   &frame_shader_layouts::FillFrameLayout);
namespace rocks::render::frame_shader_layouts {

inline bool StartsWith(StringView text, StringView prefix) noexcept {
    return text.ByteCount() >= prefix.ByteCount() &&
           StringView(text.Data(), prefix.ByteCount()) == prefix;
}

// 없어도 렌더러가 열리는 기능의 셰이더다. 이름의 앞부분이다. 등록하지 않아 그 기능 없이 돈다.
inline constexpr StringView OptionalShaderPrefixes[] = {
    "Voxel",
    "EditorPick",
    "SelectionOutline",
    "Volumetric",
    "Heterogeneous",
    "SparseVolume",
    "DistanceField",
    "GlobalDistanceField",
    "Terrain",
    "DebugPrint",
    "Radia",
    "Ray",
    "PathTracing",
    "Layered",
    "Toon",
    "Subsurface",
    "TranslucentVolume",
    "TranslucentShadow",
    "TranslucencyVolume",
    "TranslucencyLighting",
    "Plume",
    "Water",
    "SingleLayerWater",
    "VolumeLightmap",
    "PolyteClear",
};

inline bool CollectFrameShaders(Array<const shader::ShaderTypeDesc*>& out) noexcept {
    for (const shader::ShaderTypeDesc* type : RendererShaderTypes()) {
        bool skipped = false;
        for (const StringView prefix : OptionalShaderPrefixes) {
            skipped = skipped || StartsWith(type->name, prefix);
        }

        if (!skipped && !out.TryPushBack(type)) {
            return false;
        }
    }

    return true;
}

// 셰이더 하나가 실제로 묶는 상수와 자원이다. root 상수를 읽으면 그 구조체의 이름도 적는다.
struct ShaderResourceNames {
    StringView type;
    StringView names[17];
};

// 파라미터 묶음 하나를 여럿이 나눠 쓰는 셰이더는 저마다 묶음의 일부만 읽는다. 실제 컴파일은
// 나머지를 빼고, 렌더러도 쓰는 것만 묶는다. dxc로 컴파일한 결과(정점은 StaticMesh 입력)를 옮겨
// 적었다. 셰이더가 읽는 자원을 바꾸면 여기도 바꾼다. 여기 없는 셰이더는 묶음의 자원을 모두 읽는
// 것으로 본다.
inline constexpr ShaderResourceNames CompiledResources[] = {
    {"SkyTransmittanceLutCompute", {"SkyAtmosphere", "lutTarget"}},
    {"SkyMultiScatteringLutCompute", {"SkyAtmosphere", "transmittanceLut", "lutTarget"}},
    {"SkyViewLutCompute",
     {"View", "SkyAtmosphere", "cloudShadowMaps_map0Sampler", "cloudShadowMaps_map1Sampler",
      "cloudSkyAoMapSampler", "transmittanceLut", "multiScatteringLut", "cloudShadowMaps_map0",
      "cloudShadowMaps_map1", "cloudShadowSamplingData", "cloudSkyAoMap", "opaqueShadowLightData",
      "opaqueShadowAtlas", "opaqueShadowPages", "opaqueShadowPool", "lutTarget"}},
    {"SkyAerialPerspectiveVolumeCompute",
     {"View", "SkyAtmosphere", "cloudShadowMaps_map0Sampler", "cloudShadowMaps_map1Sampler",
      "cloudSkyAoMapSampler", "transmittanceLut", "multiScatteringLut", "cloudShadowMaps_map0",
      "cloudShadowMaps_map1", "cloudShadowSamplingData", "cloudSkyAoMap", "opaqueShadowLightData",
      "opaqueShadowAtlas", "opaqueShadowPages", "opaqueShadowPool", "volumeTarget",
      "volumeTargetSeparated"}},
    {"SkyDistantLightLutCompute",
     {"SkyAtmosphere", "transmittanceLut", "multiScatteringLut", "lutTarget"}},
    {"SkyCaptureCompute",
     {"SkyLightPass", "SkyAtmosphere", "Fog", "cloudShadowMaps_map0Sampler",
      "cloudShadowMaps_map1Sampler", "cloudSkyAoMapSampler", "transmittanceLut",
      "multiScatteringLut", "skyDistantLightLut", "cloudShadowMaps_map0", "cloudShadowMaps_map1",
      "cloudShadowSamplingData", "cloudSkyAoMap", "captureTarget"}},
    {"SkyCubeDownsampleCompute", {"SkyLightPass", "cubeSourceSampler", "cubeSource", "cubeTarget"}},
    {"SkyCubeFilterCompute", {"SkyLightPass", "cubeSourceSampler", "cubeSource", "cubeTarget"}},
    {"SkyIrradianceCompute",
     {"SkyLightPass", "cubeSourceSampler", "cubeSource", "irradianceTarget"}},
    {"SkyIrradianceRowsCompute", {"irradianceSource", "irradianceRowsTarget"}},
    {"SkyCubemapCopyCompute", {"SkyLightPass", "cubeSourceSampler", "cubeSource", "captureTarget"}},
    {"ReflectionCaptureFaceCompute",
     {"SkyLightPass", "captureSceneColor", "captureSceneDepth", "captureTarget"}},
    {"ReflectionCaptureCopyCompute",
     {"SkyLightPass", "copySourceSampler", "copySource", "cubeTarget"}},
    {"ReflectionCaptureBrightnessCompute",
     {"SkyLightPass", "cubeSourceSampler", "cubeSource", "reflectionBrightnessTarget"}},
    {"PolyteRasterArgsCompute", {"polyteStateRead", "polyteRasterArguments"}},
    {"PolyteCullArgsCompute", {"PolyteCull", "polyteState", "polyteArguments"}},
    {"PolyteCullCountersCompute", {"polyteState", "polyteCounterTarget"}},
    {"PolyteMaterialClusterCountCompute",
     {"PolyteMaterialClusters", "polyteScene", "polytePages", "polyteSections", "polyteStateRead",
      "polyteVisibleRead", "polyteBinRemap", "polyteBinState"}},
    {"PolyteMaterialClusterArgsCompute",
     {"PolyteMaterialClusters", "polyteBinState", "polyteBinArguments", "polyteState"}},
    {"PolyteMaterialClusterListCompute",
     {"PolyteMaterialClusters", "polyteScene", "polytePages", "polyteSections", "polyteStateRead",
      "polyteVisibleRead", "polyteBinRemap", "polyteBinState"}},
    // 가상 그림자의 view를 고르는 조합이다. 화면의 view를 고르는 조합은 virtualShadow 자원을 읽지
    // 않는다.
    {"PolyteInstanceCullCompute",
     {"PolyteCull", "polyteScene", "polyteCandidates", "polyteViews", "polyteMeshes",
      "polyteInstanceGroups", "virtualShadowMaps", "virtualShadowFlags", "virtualShadowTable",
      "polyteHzb", "polyteState", "polyteNodes", "polytePostInstances", "virtualShadowRecords"}},
    {"PolyteNodeCullCompute",
     {"PolyteCull", "polyteScene", "polyteSkin", "polyteAttachments", "polyteViews",
      "polyteHierarchy", "polyteInstanceCustomData", "virtualShadowMaps", "virtualShadowFlags",
      "virtualShadowTable", "polyteHzb", "polyteState", "polyteNodes", "polyteClusters",
      "virtualShadowRecords", "polytePageRequests"}},
    {"PolyteClusterCullCompute",
     {"PolyteCull", "polyteScene", "polyteSkin", "polyteAttachments", "polyteViews", "polytePages",
      "polyteLeaves", "polyteSections", "polyteInstanceCustomData", "virtualShadowMaps",
      "virtualShadowFlags", "virtualShadowTable", "polyteHzb", "polyteState", "polyteClusters",
      "polyteVisible", "virtualShadowRecords"}},
    {"VirtualShadowMarkPagesCompute",
     {"VirtualShadowPages", "virtualShadowMaps", "virtualShadowMarks", "virtualShadowRequests",
      "virtualShadowFlags"}},
    {"VirtualShadowInvalidateCompute",
     {"VirtualShadowPages", "virtualShadowMaps", "virtualShadowInvalidations",
      "virtualShadowFlags"}},
    {"VirtualShadowNoteOverflowCompute",
     {"VirtualShadowRedraw", "virtualShadowOverflowCounters", "virtualShadowRedraw"}},
    {"VirtualShadowPlanRedrawCompute", {"VirtualShadowRedraw", "virtualShadowRedraw"}},
    {"VirtualShadowUpdatePagesCompute",
     {"VirtualShadowPages", "virtualShadowMaps", "virtualShadowRemaps", "virtualShadowRedraw",
      "virtualShadowPreviousOrder", "virtualShadowRecords", "virtualShadowTable",
      "virtualShadowRequests", "virtualShadowFlags", "virtualShadowState", "virtualShadowCounts"}},
    {"VirtualShadowSortPagesCompute",
     {"VirtualShadowPages", "virtualShadowPreviousOrder", "virtualShadowOffsets",
      "virtualShadowRecords", "virtualShadowOrder", "virtualShadowState"}},
    {"VirtualShadowCountRequestsCompute",
     {"VirtualShadowPages", "virtualShadowMaps", "virtualShadowBlocks", "virtualShadowTable",
      "virtualShadowRequests", "virtualShadowCounts"}},
    {"VirtualShadowAllocatePagesCompute",
     {"VirtualShadowPages", "virtualShadowMaps", "virtualShadowBlocks", "virtualShadowOffsets",
      "virtualShadowRecords", "virtualShadowOrder", "virtualShadowTable", "virtualShadowRequests",
      "virtualShadowState"}},
    {"VirtualShadowLinkPagesCompute",
     {"VirtualShadowPages", "virtualShadowMaps", "virtualShadowBlocks", "virtualShadowTable"}},
    {"VirtualShadowPreparePagesCompute",
     {"VirtualShadowPages", "virtualShadowMaps", "virtualShadowRecords", "virtualShadowTable",
      "virtualShadowFlags", "virtualShadowState", "virtualShadowInitPages"}},
    {"VirtualShadowInitPagesCompute",
     {"VirtualShadowPages", "virtualShadowInitPages", "virtualShadowDepths"}},
    {"VirtualShadowMergePagesCompute",
     {"VirtualShadowPages", "virtualShadowRecords", "virtualShadowInitPages",
      "virtualShadowDepths"}},
    {"VirtualShadowStatsCompute",
     {"VirtualShadowPages", "virtualShadowState", "virtualShadowStats"}},
    {"VirtualShadowSelectHzbCompute",
     {"VirtualShadowHzb", "virtualShadowMaps", "virtualShadowRecords", "virtualShadowHzbPages",
      "virtualShadowHzbState"}},
    {"VirtualShadowBuildHzbCompute",
     {"VirtualShadowHzb", "virtualShadowPool", "virtualShadowRecords", "virtualShadowHzbPages",
      "virtualShadowHzbMip0", "virtualShadowHzbMip1", "virtualShadowHzbMip2",
      "virtualShadowHzbMip3", "virtualShadowHzbMip4"}},
    {"VirtualShadowMeshCullCompute",
     {"VirtualShadowMeshes", "virtualShadowScene", "virtualShadowInstanceGroups",
      "virtualShadowMeshInputs", "virtualShadowMaps", "virtualShadowFlags", "virtualShadowTable",
      "virtualShadowHzb", "virtualShadowRecords", "virtualShadowMeshState",
      "virtualShadowMeshItems", "virtualShadowMeshCounts"}},
    {"VirtualShadowMeshArgsCompute",
     {"VirtualShadowMeshes", "virtualShadowMeshInputs", "virtualShadowOffsets",
      "virtualShadowMeshState", "virtualShadowMeshCounts", "virtualShadowMeshArguments",
      "virtualShadowMeshInstances", "virtualShadowMeshStats"}},
    {"VirtualShadowMeshSortCompute",
     {"VirtualShadowMeshes", "virtualShadowOffsets", "virtualShadowMeshState",
      "virtualShadowMeshItems", "virtualShadowMeshCounts", "virtualShadowMeshInstances"}},
    {"VirtualShadowRequestCompute",
     {"View", "VirtualShadowRequestRoot", "virtualShadowMaps", "virtualShadowLightData",
      "virtualShadowLightGrid", "sceneDepth", "gbufferA", "gbufferB", "waterDepth",
      "virtualShadowRequests", "virtualShadowFlags"}},
    {"VirtualShadowDirectionalMaskCompute",
     {"View", "VirtualShadowMaskRoot", "virtualShadowMaps", "virtualShadowPool",
      "virtualShadowLightData", "sceneDepth", "gbufferA", "gbufferB", "gbufferD",
      "virtualShadowBlueNoise", "virtualShadowDirectionalMask"}},
    {"VirtualShadowLocalMaskCompute",
     {"View", "VirtualShadowMaskRoot", "virtualShadowMaps", "virtualShadowPool",
      "virtualShadowLightData", "virtualShadowLightGrid", "sceneDepth", "gbufferA", "gbufferB",
      "gbufferD", "virtualShadowBlueNoise", "virtualShadowLocalMask"}},
    {"VirtualShadowVisualizeCompute",
     {"View", "VirtualShadowVisualizeRoot", "virtualShadowMaps", "virtualShadowPool",
      "virtualShadowLightData", "virtualShadowLightGrid", "virtualShadowRecords", "sceneDepth",
      "gbufferA", "gbufferB", "virtualShadowVisualized"}},
    {"DepthPositionOnlyVertex",
     {"View", "MeshDraw", "sceneResources_instanceData", "sceneResources_instanceIndices",
      "sceneResources_instanceGroups"}},
    {"ShadowDepthPositionOnlyVertex",
     {"View", "MeshDraw", "ShadowDepth", "sceneResources_instanceData",
      "sceneResources_instanceIndices", "sceneResources_instanceGroups"}},
    {"VirtualShadowDepthVertex",
     {"View", "MeshDraw", "sceneResources_instanceData", "sceneResources_instanceIndices",
      "virtualShadowMaps"}},
    {"ShadowDepthLinearPixel", {"ShadowDepth"}},
    {"VirtualShadowDepthPixel", {"virtualShadowTable", "virtualShadowDepths"}},
    {"DepthOnlyPixel", {}},
};

// 메시 pass의 파라미터 묶음에는 다른 단계(광선, 경로 추적, 볼륨)만 읽는 버퍼도 있다.
inline constexpr StringView UnreadByMeshes[] = {"cloudLocalFogVolume", "heterogeneousVolumeLights",
                                                "rayDeform", "rayHit", "pathTracing"};

// 파라미터 묶음 없이 원문에 바로 선언한 자원이다. 묶는 쪽이 이름으로 slot을 찾는다.
struct DeclaredResources {
    StringView type;
    shader::ShaderResourceKind kind = shader::ShaderResourceKind::SampledTexture;
    shader::ShaderResourceShape shape = shader::ShaderResourceShape::Texture2D;
    shader::ShaderComponentType component = shader::ShaderComponentType::Float;
    StringView names[4];
};

inline constexpr auto ReadView = shader::ShaderResourceKind::SampledTexture;
inline constexpr auto WriteView = shader::ShaderResourceKind::StorageImage;
inline constexpr auto FlatTexture = shader::ShaderResourceShape::Texture2D;
inline constexpr auto TypedBuffer = shader::ShaderResourceShape::TypedBuffer;
inline constexpr auto FloatValues = shader::ShaderComponentType::Float;
inline constexpr auto UintValues = shader::ShaderComponentType::Uint;

inline constexpr DeclaredResources Declared[] = {
    {"MotionVectorOffsetPixel",
     ReadView,
     FlatTexture,
     FloatValues,
     {MotionOffsetDepthName, MotionOffsetVelocityName, MotionOffsetName}},
    {"HzbBuildCompute",
     ReadView,
     FlatTexture,
     FloatValues,
     {HzbFurthestSourceName, HzbClosestSourceName}},
    {"HzbBuildCompute",
     WriteView,
     FlatTexture,
     FloatValues,
     {HzbFurthestTargetName, HzbClosestTargetName}},
    {"InstanceOcclusionCullCompute", ReadView, FlatTexture, FloatValues, {InstanceCullHzbName}},
    {"InstanceOcclusionCullCompute",
     ReadView,
     TypedBuffer,
     FloatValues,
     {InstanceCullSceneDataName, InstanceCullViewName, InstanceCullGroupsName}},
    {"InstanceOcclusionCullCompute",
     ReadView,
     TypedBuffer,
     UintValues,
     {InstanceCullCandidatesName}},
    {"InstanceOcclusionCullCompute", WriteView, TypedBuffer, UintValues, {InstanceCullFlagsName}},
    {"InstanceListSelectCompute",
     ReadView,
     TypedBuffer,
     UintValues,
     {InstanceListCandidatesName, InstanceListFlagsName}},
    {"InstanceListSelectCompute", WriteView, TypedBuffer, UintValues, {InstanceListSelectedName}},
    {"InstanceListWriteCompute",
     ReadView,
     TypedBuffer,
     UintValues,
     {InstanceListIndicesName, InstanceListBatchStartsName, InstanceListSelectionName,
      InstanceListPrefixName}},
    {"InstanceListWriteCompute", WriteView, TypedBuffer, UintValues, {InstanceListOutputName}},
    {"IndirectArgsBuildCompute",
     ReadView,
     TypedBuffer,
     UintValues,
     {IndirectArgsTemplatesName, IndirectArgsSelectionName, IndirectArgsPrefixName}},
    {"IndirectArgsBuildCompute", WriteView, TypedBuffer, UintValues, {IndirectArgsOutputName}},
    {"LightGridCountCompute", ReadView, TypedBuffer, FloatValues, {LightGridCullingName}},
    {"LightGridCountCompute", WriteView, TypedBuffer, UintValues, {LightGridCountsOutName}},
    {"LightGridScanGroupCompute", ReadView, TypedBuffer, UintValues, {LightGridScanInputName}},
    {"LightGridScanGroupCompute",
     WriteView,
     TypedBuffer,
     UintValues,
     {LightGridScanOutputName, LightGridScanGroupSumsName}},
    {"LightGridScanAddCompute", ReadView, TypedBuffer, UintValues, {LightGridScanGroupOffsetsName}},
    {"LightGridScanAddCompute", WriteView, TypedBuffer, UintValues, {LightGridScanOutputName}},
    {"LightGridWriteCompute", ReadView, TypedBuffer, FloatValues, {LightGridCullingName}},
    {"LightGridWriteCompute",
     ReadView,
     TypedBuffer,
     UintValues,
     {LightGridCountsName, LightGridOffsetsName}},
    {"LightGridWriteCompute", WriteView, TypedBuffer, UintValues, {LightGridOutName}},
    {"LightGridFeedbackCompute", ReadView, TypedBuffer, UintValues, {LightGridFeedbackSourceName}},
    {"LightGridFeedbackCompute",
     WriteView,
     FlatTexture,
     FloatValues,
     {LightGridFeedbackTargetName}},
};

inline bool IsCompiledOut(const shader::ShaderTypeDesc& type,
                          const shader::ShaderBindingResource& resource) noexcept {
    for (const ShaderResourceNames& row : CompiledResources) {
        if (row.type == type.name) {
            bool used = false;
            for (const StringView name : row.names) {
                used = used || name == resource.name;
            }

            return !used;
        }
    }

    bool unread = false;
    for (const StringView prefix : UnreadByMeshes) {
        unread = unread ||
                 (type.stage != shader::ShaderStageCompute && StartsWith(resource.name, prefix));
    }

    return unread;
}

// CompiledResources에 있는 셰이더가 root 상수를 읽지 않으면 layout에서도 뺀다.
inline void RemoveUnreadRootConstants(const shader::ShaderTypeDesc& type,
                                      shader::ShaderBindingLayout& layout) noexcept {
    for (const shader::ShaderParameterLayout& table : type.parameterLayouts) {
        shader::ShaderBindingResource constants;
        constants.name = table.name;
        if (table.rootConstants && IsCompiledOut(type, constants)) {
            layout.rootConstantBytes = 0;
            layout.rootConstantStructId = 0;
        }
    }
}

// 자원 표는 (종류, 자리) 차례여야 하므로 같은 종류의 마지막 자원 뒤에 끼운다.
inline bool AddDeclared(shader::ShaderBindingLayout& layout, const DeclaredResources& row,
                        StringView name) noexcept {
    usize place = 0;
    shader::ShaderBindingResource added;
    added.kind = row.kind;
    added.name = name;
    added.shape = row.shape;
    added.component = row.component;
    for (const shader::ShaderBindingResource& resource : layout.resources) {
        if (resource.kind > added.kind) {
            break;
        }

        added.slot = resource.kind == added.kind ? static_cast<uint16>(resource.slot + 1) : 0;
        ++place;
    }

    return static_cast<bool>(layout.resources.TryInsert(added, place));
}

// RegistryShaderSet의 LayoutFill이다.
inline bool FillFrameLayout(const shader::ShaderTypeDesc& type,
                            shader::ShaderBindingLayout& layout) noexcept {
    if (!testing::FillParameterLayout(type, layout)) {
        return false;
    }

    for (const DeclaredResources& row : Declared) {
        for (const StringView name : row.names) {
            if (row.type == type.name && !name.IsEmpty() && !AddDeclared(layout, row, name)) {
                return false;
            }
        }
    }

    for (usize index = layout.resources.Size(); index-- > 0;) {
        if (IsCompiledOut(type, layout.resources[index])) {
            (void)layout.resources.TryRemoveAt(index);
        }
    }

    RemoveUnreadRootConstants(type, layout);
    return true;
}

} // namespace rocks::render::frame_shader_layouts
