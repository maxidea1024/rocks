#include "RadiaLightingPasses.h"

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/LightProfileAtlasGpu.h>
#include <Renderer/RectLightAtlasGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <RendererShaders/RadiaLightingShaderParameters.h>
#include <RendererShaders/RadiaLightingShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RadiaLightingLayout.h>
#include <Shared/RadiaShadowLayout.h>

#include "DistanceFieldBindings.h"
#include "EngineComputeDispatch.h"
#include "RadiaRadiosityPasses.h"
#include "RadiaRayBindings.h"
#include "RadiaShadowPasses.h"

namespace rocks::render::radia_lighting {

namespace {

TraceScopeName RadiaLightingStateClearPassName("Renderer.RadiaLightingStateClear");
TraceScopeName RadiaLightingHistogramPassName("Renderer.RadiaLightingHistogram");
TraceScopeName RadiaLightingBucketPassName("Renderer.RadiaLightingBucket");
TraceScopeName RadiaLightingTilesPassName("Renderer.RadiaLightingTiles");
TraceScopeName RadiaLightingArgumentsPassName("Renderer.RadiaLightingArguments");
TraceScopeName RadiaTileLightsPassName("Renderer.RadiaTileLights");
TraceScopeName RadiaLightShadowPassName("Renderer.RadiaLightShadow");
TraceScopeName RadiaLightRayShadowPassName("Renderer.RadiaLightRayShadow");
TraceScopeName RadiaDirectLightingPassName("Renderer.RadiaDirectLighting");
TraceScopeName RadiaLightingCombinePassName("Renderer.RadiaLightingCombine");

// 페이지마다 thread 하나인 CS의 묶음 크기다.
constexpr uint32 RadiaSelectGroupSize = 64;

// 한 프레임의 버퍼다. 그래프가 끝나면 없어진다.
struct LightingBuffers {
    GraphBuffer state;
    GraphBuffer tiles;
    GraphBuffer tileLights;
    GraphBuffer lightTiles;
    GraphBuffer visibility;
    GraphBuffer tileArguments;
    GraphBuffer lightTileArguments;
    // view 행과, 그 뒤의 그림자 격자 행이다.
    GraphBufferView views;
    GraphBufferView lights;
    // 격자가 있을 때만 있다.
    ShadowLists shadows;
};

// 비추는 CS 하나다.
struct LightingPass {
    const PostShaderPass& shader;
    const SharedConstantSlotMap& slotMap;
    TraceScopeName& name;
    engine_compute::IndirectGroups groups;
    // 메시마다의 거리장과 지형 카드를 추적하는 퍼뮤테이션이다(MeshShadowNames).
    bool tracesMeshes = false;
};

Result<void> CreateBuffers(RenderGraph& graph, const RadiaLightingInputs& inputs, uint32 maxTiles,
                           LightingBuffers& out) noexcept {
    struct Request {
        GraphBuffer* target;
        uint64 uints;
        const char* name;
        bool indirect;
    };

    const uint64 viewCount = inputs.views.Size();
    const uint64 pairs = uint64{maxTiles} * RadiaTileMaxLights;
    constexpr uint64 ArgumentsUints = RadiaLightingArgumentsBytes / sizeof(uint32);
    const Request requests[] = {
        {&out.state, RadiaLightingStateUints, "RadiaLightingState", false},
        {&out.tiles, maxTiles, "RadiaLightingTiles", false},
        {&out.tileLights, uint64{maxTiles} * RadiaTileLightsUints, "RadiaTileLights", false},
        {&out.lightTiles, viewCount * pairs, "RadiaLightTiles", false},
        {&out.visibility, pairs * RadiaLightVisibilityUints, "RadiaLightVisibility", false},
        {&out.tileArguments, ArgumentsUints, "RadiaTileArguments", true},
        {&out.lightTileArguments, viewCount * ArgumentsUints, "RadiaLightTileArguments", true}};
    for (const Request& request : requests) {
        auto made = CreateRawBuffer(graph, request.uints, request.name, request.indirect);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    return Result<void>::Success();
}

Result<void> UploadTables(RenderGraph& graph, const RadiaLightingInputs& inputs,
                          LightingBuffers& out) noexcept {
    shader::ShaderFloat4 rows[RadiaLightingMaxViews * RadiaLightingViewFloat4Count +
                              RadiaShadowMaxGrids * RadiaShadowGridFloat4Count] = {};
    const usize viewRows = inputs.views.Size() * RadiaLightingViewFloat4Count;
    const usize rowCount = viewRows + inputs.shadowGrids.Size() * RadiaShadowGridFloat4Count;
    for (usize index = 0; index < inputs.views.Size(); ++index) {
        PackRadiaLightingView(
            *inputs.views[index].view, inputs.settings.lighting.frustumDistance,
            Span<shader::ShaderFloat4>(&rows[index * RadiaLightingViewFloat4Count],
                                       RadiaLightingViewFloat4Count));
    }

    for (usize index = 0; index < inputs.shadowGrids.Size(); ++index) {
        PackRadiaShadowGrid(
            inputs.shadowGrids[index],
            Span<shader::ShaderFloat4>(&rows[viewRows + index * RadiaShadowGridFloat4Count],
                                       RadiaShadowGridFloat4Count));
    }

    auto views = UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(rows, rowCount),
                                    "RadiaLightingViews");
    // 광원이 없어도 버퍼는 비지 않는다.
    const shader::ShaderFloat4 none[1] = {};
    const Span<const shader::ShaderFloat4> data = inputs.lights->data.IsEmpty()
                                                      ? Span<const shader::ShaderFloat4>(none)
                                                      : inputs.lights->data.View();
    auto lights = UploadFloat4Buffer(graph, data, "RadiaLights");
    if (!views || !lights) {
        return Result<void>::Failure(!views ? views.Error() : lights.Error());
    }

    out.views = views.Value();
    out.lights = lights.Value();
    return Result<void>::Success();
}

// 비추는 CS들이 함께 쓰는 자원이다. CS마다 자원 지도가 자기가 읽는 것만 고른다.
Result<RadiaLightingParameters*> FillLightingParameters(const SceneGpuFrame& frame,
                                                        const RadiaLightingInputs& inputs,
                                                        const Targets& targets,
                                                        const LightingBuffers& buffers,
                                                        uint32 viewIndex) noexcept {
    using Out = Result<RadiaLightingParameters*>;
    auto* parameters = frame.graph.AllocateParameters<RadiaLightingParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    GraphViews views(frame.graph);
    parameters->forwardLight.lightData.view = buffers.lights;
    parameters->forwardLight.lightProfileAtlas.texture = inputs.lightProfileAtlas;
    parameters->forwardLight.lightProfileAtlas.sampler =
        SamplerOverride::Of(LightProfileAtlasSampler());
    parameters->forwardLight.rectLightAtlas.texture = inputs.rectLightAtlas;
    parameters->forwardLight.rectLightAtlas.sampler = SamplerOverride::Of(RectLightAtlasSampler());
    parameters->cloudShadowMaps.map0.texture = inputs.cloudShadowMaps[0];
    parameters->cloudShadowMaps.map0.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    parameters->cloudShadowMaps.map1.texture = inputs.cloudShadowMaps[1];
    parameters->cloudShadowMaps.map1.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    parameters->radiaCards.view = inputs.scene.cards;
    parameters->radiaPages.view = inputs.scene.pages;
    parameters->radiaCardPages.view = inputs.scene.cardPages;
    parameters->radiaLightingViews.view = buffers.views;
    parameters->radiaTileList.view = views.Read(buffers.tiles);
    parameters->radiaPageUpdateList.view = views.Read(targets.pageUpdates);
    parameters->radiaSurfaceDepth.view = views.Read(inputs.surface.depth);
    parameters->radiaSurfaceNormal.view = views.Read(inputs.surface.normal);
    FillGlobalDistanceFieldBinding(inputs.views[viewIndex].field, *parameters);
    radia_trace::FillRaySceneBinding(inputs.views[viewIndex].rays, *parameters);
    if (!inputs.shadowGrids.IsEmpty()) {
        FillDistanceFieldBinding(inputs.meshFields, *parameters);
        parameters->radiaShadowTileList.view = views.Read(buffers.shadows.tiles);
        parameters->radiaShadowObjectList.view = views.Read(buffers.shadows.objects);
    }

    parameters->radiaLightingState.view = views.Write(buffers.state);
    parameters->radiaTileLights.view = views.Write(buffers.tileLights);
    parameters->radiaLightTiles.view = views.Write(buffers.lightTiles);
    parameters->radiaLightVisibility.view = views.Write(buffers.visibility);
    parameters->radiaDirectTarget.view = views.Write(targets.direct);
    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

Result<void> AddLightingPass(const SceneGpuFrame& frame, const LightingPass& lighting,
                             const RadiaLightingParameters* parameters,
                             const RadiaLightingConstants& constants,
                             const SharedConstantBindings& bindings) noexcept {
    return engine_compute::AddSharedDispatch(
        frame.graph, frame.cache, frame.shaders, lighting.shader.entry, *lighting.shader.map,
        lighting.tracesMeshes ? MeshShadowNames() : LightingNames(), parameters, constants,
        bindings, lighting.slotMap, ComputeGroupCount{}, lighting.name, lighting.groups);
}

RadiaLightingConstants LightingConstants(const SceneGpuFrame& frame,
                                         const RadiaLightingInputs& inputs,
                                         const Targets& targets) noexcept {
    RadiaLightingConstants constants{};
    constants.lightingControl =
        shader::ShaderUint4{inputs.lights->count, static_cast<uint32>(inputs.views.Size()),
                            static_cast<uint32>(frame.number + 1), 0u};
    constants.lightingLimits =
        shader::ShaderUint4{targets.maxTiles, static_cast<uint32>(inputs.shadowGrids.Size()),
                            static_cast<uint32>(inputs.views.Size() * RadiaLightingViewFloat4Count),
                            inputs.settings.terrainTraceSteps};
    constants.lightingMesh = shader::ShaderFloat4{
        inputs.settings.lighting.meshShadowBias, inputs.settings.rayTracing.shadowBias,
        inputs.settings.rayTracing.shadowEndBias, inputs.settings.lighting.terrainShadowBias};
    constants.lightingScale = shader::ShaderFloat4{
        RadiaCachedPreExposureOf(inputs.settings), inputs.settings.lighting.shadowBias,
        inputs.quality.maxTraceDistance, static_cast<float>(targets.atlasSize)};
    return constants;
}

// 이 view가 맡은 그림자를 광선으로 추적하는가다.
bool ShadowsTraceRays(const RadiaLightingShaders& shaders, const RadiaLightingInputs& inputs,
                      usize viewIndex) noexcept {
    const RadiaRayTracingSettings& settings = inputs.settings.rayTracing;
    return radia_trace::TracesRays(settings, inputs.views[viewIndex].rays, shaders.rayShadow,
                                   settings.directShadows);
}

bool AllShadowsTraceRays(const RadiaLightingShaders& shaders,
                         const RadiaLightingInputs& inputs) noexcept {
    for (usize index = 0; index < inputs.views.Size(); ++index) {
        if (!ShadowsTraceRays(shaders, inputs, index)) {
            return false;
        }
    }

    return true;
}

// view 하나의 그림자를 추적하는 CS다.
LightingPass ShadowPassOf(const RadiaLightingShaders& shaders, const RadiaLightingInputs& inputs,
                          usize viewIndex, const engine_compute::IndirectGroups& groups) noexcept {
    if (ShadowsTraceRays(shaders, inputs, viewIndex)) {
        return LightingPass{shaders.rayShadow, shaders.rayShadowSlots, RadiaLightRayShadowPassName,
                            groups};
    }

    return inputs.shadowGrids.IsEmpty()
               ? LightingPass{shaders.shadow, shaders.shadowSlots, RadiaLightShadowPassName, groups}
               : LightingPass{shaders.meshShadow, shaders.meshShadowSlots, RadiaLightShadowPassName,
                              groups, true};
}

// 고른 타일을 비춘다(4.4–4.6절).
Result<void> AddLightingPasses(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                               const RadiaLightingInputs& inputs, const Targets& targets,
                               const LightingBuffers& buffers) noexcept {
    const uint32 viewCount = static_cast<uint32>(inputs.views.Size());
    RadiaLightingConstants constants = LightingConstants(frame, inputs, targets);
    auto parameters = FillLightingParameters(frame, inputs, targets, buffers, 0);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    const LightingPass tileLights{shaders.tileLights, shaders.tileLightsSlots,
                                  RadiaTileLightsPassName,
                                  engine_compute::IndirectGroups{buffers.tileArguments, 0}};
    if (auto added =
            AddLightingPass(frame, tileLights, parameters.Value(), constants, *inputs.bindings);
        !added) {
        return added;
    }

    if (auto added = AddArgumentsPass(frame, shaders,
                                      ArgumentsRequest{buffers.state, buffers.lightTileArguments,
                                                       RadiaLightingStateLightTiles, viewCount});
        !added) {
        return added;
    }

    for (uint32 index = 0; index < viewCount; ++index) {
        auto traced = FillLightingParameters(frame, inputs, targets, buffers, index);
        if (!traced) {
            return Result<void>::Failure(traced.Error());
        }

        constants.lightingControl.w = index;
        const uint64 offset =
            uint64{index} * RadiaLightingArgumentsBytes + RadiaLightingArgumentsPerElement;
        const LightingPass shadow =
            ShadowPassOf(shaders, inputs, index,
                         engine_compute::IndirectGroups{buffers.lightTileArguments, offset});
        if (auto added =
                AddLightingPass(frame, shadow, traced.Value(), constants, *inputs.bindings);
            !added) {
            return added;
        }
    }

    constants.lightingControl.w = 0;
    const LightingPass direct{
        shaders.direct, shaders.directSlots, RadiaDirectLightingPassName,
        engine_compute::IndirectGroups{buffers.tileArguments, RadiaLightingArgumentsPerElement}};
    return AddLightingPass(frame, direct, parameters.Value(), constants, *inputs.bindings);
}

// 직접광을 다시 비추고 최종 조명을 합친다.
Result<void> AddDirectPasses(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                             const RadiaLightingInputs& inputs, const Targets& targets,
                             LightingBuffers& buffers) noexcept {
    if (auto created = CreateBuffers(frame.graph, inputs, targets.maxTiles, buffers); !created) {
        return created;
    }

    SelectRequest select;
    select.state = buffers.state;
    select.tiles = buffers.tiles;
    select.viewTable = buffers.views;
    select.budget = targets.maxTiles;
    select.updateColumn = RadiaPageDirectFrame;
    if (auto added = AddSelectPasses(frame, shaders, inputs, targets, select); !added) {
        return added;
    }

    if (auto added = AddArgumentsPass(
            frame, shaders,
            ArgumentsRequest{buffers.state, buffers.tileArguments, RadiaLightingStateTiles, 1});
        !added) {
        return added;
    }

    if (!inputs.shadowGrids.IsEmpty()) {
        auto shadows = AddShadowGridPasses(frame, shaders, inputs, buffers.views);
        if (!shadows) {
            return Result<void>::Failure(shadows.Error());
        }

        buffers.shadows = shadows.Value();
    }

    if (auto added = AddLightingPasses(frame, shaders, inputs, targets, buffers); !added) {
        return added;
    }

    CombineRequest combine;
    combine.state = buffers.state;
    combine.tiles = buffers.tiles;
    combine.tileArguments = buffers.tileArguments;
    return AddCombinePass(frame, shaders, inputs, targets, combine);
}

} // namespace

Result<GraphBuffer> CreateRawBuffer(RenderGraph& graph, uint64 uints, const char* name,
                                    bool indirect) noexcept {
    graphics::BufferDesc desc;
    desc.size = uints * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Raw;
    if (indirect) {
        desc.usage = desc.usage | graphics::BufferUsage::Indirect;
    }

    return graph.CreateBuffer(desc, name);
}

Result<void> AddArgumentsPass(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                              const ArgumentsRequest& request) noexcept {
    GraphViews views(frame.graph);
    auto* parameters = frame.graph.AllocateParameters<RadiaLightingArgumentsParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->radiaLightingCounts.view = views.Read(request.counts);
    parameters->radiaLightingArguments.view = views.Write(request.target);
    if (auto made = views.Status(); !made) {
        return made;
    }

    RadiaLightingArgumentsConstants constants{};
    constants.argumentsControl =
        shader::ShaderUint4{request.firstState, request.count, request.limit, request.multiplier};
    return engine_compute::AddDispatch(
        frame.graph, frame.cache, frame.shaders, shaders.arguments.entry, *shaders.arguments.map,
        ArgumentsNames(), parameters, constants, GraphTextureView{},
        ComputeGroupCount{request.count, 1, 1}, RadiaLightingArgumentsPassName);
}

Result<void> AddSelectPasses(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                             const RadiaLightingInputs& inputs, const Targets& targets,
                             const SelectRequest& request) noexcept {
    GraphViews views(frame.graph);
    auto* parameters = frame.graph.AllocateParameters<RadiaLightingSelectParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const GraphBufferView state = views.Write(request.state);
    parameters->radiaCards.view = inputs.scene.cards;
    parameters->radiaCardPages.view = inputs.scene.cardPages;
    parameters->radiaLightingViews.view = request.viewTable;
    parameters->radiaLightingState.view = state;
    parameters->radiaPageUpdates.view = views.Write(targets.pageUpdates);
    parameters->radiaLightingTiles.view = views.Write(request.tiles);
    if (auto made = views.Status(); !made) {
        return made;
    }

    const GraphBufferView cleared[] = {state};
    if (auto added = engine_compute::AddRawClear(
            frame.graph, cleared, 0, RadiaLightingStateClearPassName, "Radia lighting state");
        !added) {
        return added;
    }

    RadiaLightingSelectConstants constants{};
    constants.selectControl = shader::ShaderUint4{inputs.scene.pageCount, request.budget,
                                                  static_cast<uint32>(frame.number + 1),
                                                  static_cast<uint32>(inputs.views.Size())};
    constants.selectOptions =
        shader::ShaderUint4{request.updateColumn, request.historyLimit, 0u, 0u};
    constants.selectSpeed.x = static_cast<float>(1.0 / inputs.firstClipmapExtent);
    const ComputeGroupCount pages =
        WrapGroupCount(GroupsFor(inputs.scene.pageCount, RadiaSelectGroupSize));
    struct SelectPass {
        const PostShaderPass& shader;
        ComputeGroupCount groups;
        TraceScopeName& name;
    };

    const SelectPass passes[] = {
        {shaders.histogram, pages, RadiaLightingHistogramPassName},
        {shaders.bucket, ComputeGroupCount{1, 1, 1}, RadiaLightingBucketPassName},
        {shaders.tiles, pages, RadiaLightingTilesPassName}};
    for (const SelectPass& pass : passes) {
        if (auto added = engine_compute::AddDispatch(
                frame.graph, frame.cache, frame.shaders, pass.shader.entry, *pass.shader.map,
                SelectNames(), parameters, constants, GraphTextureView{}, pass.groups, pass.name);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddCombinePass(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                            const RadiaLightingInputs& inputs, const Targets& targets,
                            const CombineRequest& request) noexcept {
    auto* parameters = frame.graph.AllocateParameters<RadiaLightingCombineParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphViews views(frame.graph);
    parameters->radiaCardPages.view = inputs.scene.cardPages;
    parameters->radiaTileList.view = views.Read(request.tiles);
    parameters->radiaLightingCounts.view = views.Read(request.state);
    parameters->radiaDirectLighting.view = views.Read(targets.direct);
    const bool storesIndirect = !request.indirectUpdate.IsNull();
    if (storesIndirect) {
        parameters->radiaIndirectUpdate.view = views.Read(request.indirectUpdate);
        parameters->radiaIndirectTarget.view = views.Write(targets.indirect);
    } else {
        parameters->radiaIndirectLighting.view = views.Read(targets.indirect);
    }

    parameters->radiaSurfaceAlbedo.view = views.Read(inputs.surface.albedo);
    parameters->radiaSurfaceEmissive.view = views.Read(inputs.surface.emissive);
    parameters->radiaFinalTarget.view = views.Write(targets.final);
    if (auto made = views.Status(); !made) {
        return made;
    }

    RadiaLightingCombineConstants constants{};
    constants.combineAtlas.x = static_cast<float>(targets.atlasSize);
    constants.combineAtlas.y = static_cast<float>(request.updateSide);
    constants.combineAtlas.z = 1.0f / inputs.quality.diffuseColorBoost;
    const PostShaderPass& pass = storesIndirect ? shaders.storeIndirect : shaders.combine;
    return engine_compute::AddDispatch(
        frame.graph, frame.cache, frame.shaders, pass.entry, *pass.map, CombineNames(), parameters,
        constants, GraphTextureView{}, ComputeGroupCount{}, RadiaLightingCombinePassName,
        engine_compute::IndirectGroups{request.tileArguments, RadiaLightingArgumentsPerElement});
}

SamplerOverride TexelSampler() noexcept {
    graphics::SamplerDesc desc;
    desc.filter = graphics::Filter::Point;
    desc.addressU = graphics::AddressMode::Clamp;
    desc.addressV = graphics::AddressMode::Clamp;
    desc.addressW = graphics::AddressMode::Clamp;
    return SamplerOverride::Of(desc);
}

graphics::PipelineBindingNames SelectNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaCardsName;
    names.bufferViews[1] = RadiaCardPagesName;
    names.bufferViews[2] = RadiaLightingViewsName;
    names.writableBuffers[0] = RadiaLightingStateName;
    names.writableBuffers[1] = RadiaPageUpdatesName;
    names.writableBuffers[2] = RadiaLightingTilesName;
    return names;
}

graphics::PipelineBindingNames ArgumentsNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaLightingCountsName;
    names.writableBuffers[0] = RadiaLightingArgumentsName;
    return names;
}

graphics::PipelineBindingNames LightingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "forwardLight_lightData";
    names.bufferViews[1] = RadiaCardsName;
    names.bufferViews[2] = RadiaCardPagesName;
    names.bufferViews[3] = RadiaLightingViewsName;
    names.bufferViews[4] = RadiaTileListName;
    names.bufferViews[5] = RadiaPageUpdateListName;
    names.bufferViews[6] = GlobalDistanceFieldClipmapsName;
    names.bufferViews[7] = GlobalDistanceFieldPageTableName;
    names.bufferViews[8] = DistanceFieldObjectsName;
    names.bufferViews[9] = DistanceFieldAssetsName;
    names.bufferViews[10] = DistanceFieldIndirectionName;
    names.bufferViews[11] = RadiaShadowTileListName;
    names.bufferViews[12] = RadiaShadowObjectListName;
    names.bufferViews[13] = RaySceneName;
    names.bufferViews[14] = RayGeometriesName;
    names.bufferViews[15] = RayTrianglesName;
    names.writableBuffers[0] = RadiaLightingStateName;
    names.writableBuffers[1] = RadiaTileLightsName;
    names.writableBuffers[2] = RadiaLightTilesName;
    names.writableBuffers[3] = RadiaLightVisibilityName;
    names.writableTextures[4] = RadiaDirectTargetName;
    return names;
}

graphics::PipelineBindingNames MeshShadowNames() noexcept {
    graphics::PipelineBindingNames names = LightingNames();
    // 하드웨어 광선의 장면 대신 지형 카드의 페이지 표를 읽는다.
    names.bufferViews[13] = RadiaPagesName;
    names.bufferViews[14] = nullptr;
    names.bufferViews[15] = nullptr;
    return names;
}

graphics::PipelineBindingNames CombineNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaCardPagesName;
    names.bufferViews[1] = RadiaTileListName;
    names.bufferViews[2] = RadiaLightingCountsName;
    names.writableTextures[0] = RadiaFinalTargetName;
    names.writableTextures[1] = RadiaIndirectTargetName;
    return names;
}

Result<void> BuildSlotMaps(ShaderSet& shaders, const SharedConstantSlotTable& slots,
                           RadiaLightingShaders& opened) noexcept {
    struct Request {
        const PostShaderPass& pass;
        SharedConstantSlotMap* target;
        StringView name;
    };

    const Request requests[] = {
        {opened.tileLights, &opened.tileLightsSlots, RadiaTileLightsComputeType.name},
        {opened.shadow, &opened.shadowSlots, RadiaLightShadowComputeType.name},
        {opened.meshShadow, &opened.meshShadowSlots, RadiaLightShadowComputeType.name},
        {opened.rayShadow, &opened.rayShadowSlots, RadiaLightRayShadowComputeType.name},
        {opened.direct, &opened.directSlots, RadiaDirectLightingComputeType.name},
        {opened.radiosityTrace, &opened.radiosityTraceSlots, RadiaRadiosityTraceComputeType.name},
        {opened.radiosityRayTrace, &opened.radiosityRayTraceSlots,
         RadiaRadiosityRayTraceComputeType.name}};
    for (const Request& request : requests) {
        // 광선을 추적하는 CS는 닫혀 있을 수 있다.
        if (request.pass.map == nullptr) {
            continue;
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(request.pass.entry)};
        const char* reason = nullptr;
        auto built = SharedConstantSlotMap::Build(slots, stages, &reason);
        if (!built) {
            Log::Error(LogRenderer, "Renderer {Type} shared constant map failed: {Reason}",
                       request.name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(built.Error());
        }

        *request.target = built.Value();
    }

    return Result<void>::Success();
}

Result<GraphBufferView> RawView(RenderGraph& graph, GraphBuffer buffer,
                                graphics::ViewAccess access) noexcept {
    graphics::BufferViewDesc view;
    view.kind = graphics::BufferViewKind::Raw;
    view.access = access;
    return graph.CreateBufferView(buffer, view);
}

Result<GraphTextureView> StorageView(RenderGraph& graph, GraphTexture texture) noexcept {
    graphics::TextureViewDesc view;
    view.access = graphics::ViewAccess::ReadWrite;
    return graph.CreateTextureView(texture, view);
}

template <typename View>
View GraphViews::Take(const Result<View>& made) noexcept {
    if (made) {
        return made.Value();
    }

    if (error_ == ErrorCode::None) {
        error_ = made.Error();
    }

    return View{};
}

GraphTextureView GraphViews::Read(GraphTexture texture) noexcept {
    return Take(graph_->CreateTextureView(texture, graphics::TextureViewDesc{}));
}

GraphTextureView GraphViews::ReadArray(GraphTexture texture) noexcept {
    graphics::TextureViewDesc desc;
    desc.dimension = graphics::TextureViewDimension::Texture2DArray;
    return Take(graph_->CreateTextureView(texture, desc));
}

GraphTextureView GraphViews::Write(GraphTexture texture) noexcept {
    return Take(StorageView(*graph_, texture));
}

GraphBufferView GraphViews::Read(GraphBuffer buffer) noexcept {
    return Take(RawView(*graph_, buffer, graphics::ViewAccess::Read));
}

GraphBufferView GraphViews::Write(GraphBuffer buffer) noexcept {
    return Take(RawView(*graph_, buffer, graphics::ViewAccess::ReadWrite));
}

Result<void> GraphViews::Status() const noexcept {
    return error_ != ErrorCode::None ? Result<void>::Failure(error_) : Result<void>::Success();
}

Result<void> AddPasses(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                       const RadiaLightingInputs& source, const Targets& targets) noexcept {
    // 모든 view가 그림자를 광선으로 추적하면 그림자 격자를 쓰지 않는다.
    RadiaLightingInputs inputs = source;
    if (AllShadowsTraceRays(shaders, source)) {
        inputs.shadowGrids = Span<const RadiaShadowGrid>{};
    }

    LightingBuffers buffers;
    if (auto uploaded = UploadTables(frame.graph, inputs, buffers); !uploaded) {
        return uploaded;
    }

    if (targets.maxTiles != 0) {
        if (auto added = AddDirectPasses(frame, shaders, inputs, targets, buffers); !added) {
            return added;
        }
    }

    return targets.radiosity.IsEnabled() && targets.indirectSide != 0
               ? AddRadiosityPasses(frame, shaders, inputs, targets, buffers.views)
               : Result<void>::Success();
}

} // namespace rocks::render::radia_lighting
