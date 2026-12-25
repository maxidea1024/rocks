#include <Renderer/DistanceFieldVisualizeGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/DistanceFieldTraceShaderParameters.h>
#include <RendererShaders/DistanceFieldTraceShaderParameters.shaderparams.h>
#include <RendererShaders/DistanceFieldTraceShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "DistanceFieldBindings.h"
#include "PostPassHelpers.h"

// 거리장 시각화 pass다(Docs/Design/Renderer 37.5d절 RD2c).
namespace rocks::render {

namespace {

TraceScopeName DistanceFieldVisualizeTracePassName("Renderer.DistanceFieldVisualizeTrace");
TraceScopeName DistanceFieldVisualizeApplyPassName("Renderer.DistanceFieldVisualizeApply");

graphics::PipelineBindingNames DistanceFieldVisualizeMeshNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = DistanceFieldObjectsName;
    names.bufferViews[1] = DistanceFieldAssetsName;
    names.bufferViews[2] = DistanceFieldIndirectionName;
    names.writableTextures[0] = DistanceFieldVisualizeOutputName;
    return names;
}

graphics::PipelineBindingNames DistanceFieldVisualizeGlobalNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = GlobalDistanceFieldClipmapsName;
    names.bufferViews[1] = GlobalDistanceFieldPageTableName;
    names.writableTextures[0] = DistanceFieldVisualizeOutputName;
    return names;
}

// 추적 pass 람다가 값으로 잡는 기록이다.
struct DistanceFieldVisualizeRecord {
    explicit DistanceFieldVisualizeRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const void* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    ComputeGroupCount groups;
    DistanceFieldVisualizeConstants constants{};
    uint32* failures = nullptr;
};

// 묶기 실패를 그래프마다 Error 한 번 남긴다.
void ReportDistanceFieldVisualizeFailure(uint32* failures) noexcept {
    if (platform::AtomicFetchAdd(failures, 1u) == 0) {
        Log::Error(LogRenderer, "Renderer distance field visualization could not bind its "
                                "constants or resources; its image is undefined");
    }
}

void ExecuteDistanceFieldVisualizeTrace(GraphPassContext& pass,
                                        const DistanceFieldVisualizeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    if (!commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)) ||
        !record.bindings.Apply(commands, record.slotMap) ||
        !pass.SetParameters(*record.resourceMap, record.parameters)) {
        ReportDistanceFieldVisualizeFailure(record.failures);
        return;
    }

    commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
}

Result<SharedConstantSlotMap> BuildDistanceFieldVisualizeSlots(ShaderSet& shaders,
                                                               const SharedConstantSlotTable& slots,
                                                               const PostShaderPass& pass,
                                                               const char* what) noexcept {
    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(pass.entry)};
    auto built = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!built) {
        Log::Error(LogRenderer, "Renderer {Pass} shared constant map failed: {Reason}", what,
                   reason != nullptr ? reason : "no reason");
    }

    return built;
}

// 추적 CS 하나를 넣는다. parameters에는 거리장 자원이 채워져 있다.
template <typename Parameters>
Result<void> AddDistanceFieldVisualizeTrace(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, const PostShaderPass& opened,
    const SharedConstantSlotMap& slotMap, const graphics::PipelineBindingNames& names,
    const DistanceFieldVisualizeInputs& inputs, const post_pass::PassTarget& image, IntVec2 size,
    uint32 objectCount, uint32* failures, Parameters* parameters) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entry;
    request.state.bindings = names;
    request.state.drawConstantBytes = sizeof(DistanceFieldVisualizeConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer distance field visualization pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    parameters->visualizeSkyCube.texture = inputs.skyCube;
    parameters->visualizeSkyCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    parameters->visualizeSkyIrradiance.texture = inputs.skyIrradiance;
    parameters->distanceFieldVisualizeOutput.view = image.write;

    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(accesses, GraphPassKind::Compute,
                                                  shader::ShaderParameterLayoutOf<Parameters>(),
                                                  parameters, opened.map.Get());
        !collected) {
        return collected;
    }

    DistanceFieldVisualizeRecord record(*inputs.bindings);
    record.slotMap = slotMap;
    record.resourceMap = opened.map.Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.groups = post_pass::GroupsOf(size);
    record.constants.visualizeControl =
        shader::ShaderUint4{static_cast<uint32>(size.x), static_cast<uint32>(size.y),
                            static_cast<uint32>(DistanceFieldVisualizeDownsample), objectCount};
    record.constants.visualizeOptions =
        shader::ShaderUint4{inputs.monochrome ? 1u : 0u, 0u, 0u, 0u};
    record.failures = failures;
    auto added =
        graph.AddPass(DistanceFieldVisualizeTracePassName, GraphPassKind::Compute,
                      GraphPassFlags::None, accesses, [record](GraphPassContext& pass) noexcept {
                          ExecuteDistanceFieldVisualizeTrace(pass, record);
                      });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> AddDistanceFieldVisualizeApply(RenderGraph& graph, PipelineCache& cache,
                                            const DistanceFieldVisualizeShaders& opened,
                                            const DistanceFieldVisualizeImage& apply,
                                            uint32* failures) noexcept {
    auto* parameters = graph.AllocateParameters<DistanceFieldVisualizeApplyParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->distanceFieldVisualizeImage.texture = apply.image;
    parameters->distanceFieldVisualizeImage.sampler =
        post_pass::BilinearSampler(graphics::AddressMode::Clamp);

    GraphColorTarget color;
    color.texture = apply.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<DistanceFieldVisualizeApplyParameters>(), parameters,
            opened.apply.map.Get());
        !collected) {
        return collected;
    }

    DistanceFieldVisualizeApplyConstants constants{};
    constants.applyRect = shader::ShaderFloat4{static_cast<float>(apply.viewRectMin.x),
                                               static_cast<float>(apply.viewRectMin.y),
                                               static_cast<float>(apply.downsample), 0.0f};
    constants.applyTexture =
        shader::ShaderFloat4{1.0f / static_cast<float>(apply.imageSize.x),
                             1.0f / static_cast<float>(apply.imageSize.y), 0.0f, 0.0f};
    const ShaderResourceMap* map = opened.apply.map.Get();
    const IntVec2 rectMin = apply.viewRectMin;
    const IntVec2 rectSize = apply.renderSize;
    auto added = graph.AddFullscreenPass(
        DistanceFieldVisualizeApplyPassName, GraphPassFlags::None, accesses, cache,
        opened.applyRequest,
        [map, parameters, constants, rectMin, rectSize, failures](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(graphics::Viewport{
                static_cast<float>(rectMin.x), static_cast<float>(rectMin.y),
                static_cast<float>(rectSize.x), static_cast<float>(rectSize.y), 0.0f, 1.0f});
            commands.SetScissor(graphics::ScissorRect{
                static_cast<uint32>(rectMin.x), static_cast<uint32>(rectMin.y),
                static_cast<uint32>(rectSize.x), static_cast<uint32>(rectSize.y)});
            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants)) ||
                !pass.SetParameters(*map, parameters)) {
                ReportDistanceFieldVisualizeFailure(failures);
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

Result<void> OpenDistanceFieldVisualize(Allocator& allocator, ShaderSet& shaders,
                                        const SharedConstantSlotTable& slots,
                                        DistanceFieldVisualizeShaders& out) noexcept {
    DistanceFieldVisualizeShaders opened;
    auto global = post_pass::OpenPass(
        allocator, shaders, DistanceFieldVisualizeGlobalComputeType, 0,
        shader::ShaderParameterLayoutOf<DistanceFieldVisualizeGlobalParameters>(),
        DistanceFieldVisualizeGlobalNames());
    if (!global) {
        return Result<void>::Failure(global.Error());
    }

    auto mesh =
        post_pass::OpenPass(allocator, shaders, DistanceFieldVisualizeMeshComputeType, 0,
                            shader::ShaderParameterLayoutOf<DistanceFieldVisualizeMeshParameters>(),
                            DistanceFieldVisualizeMeshNames());
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    opened.global = Move(global.Value());
    opened.mesh = Move(mesh.Value());
    auto globalSlots = BuildDistanceFieldVisualizeSlots(shaders, slots, opened.global,
                                                        "global distance field visualization");
    if (!globalSlots) {
        return Result<void>::Failure(globalSlots.Error());
    }

    auto meshSlots = BuildDistanceFieldVisualizeSlots(shaders, slots, opened.mesh,
                                                      "mesh distance field visualization");
    if (!meshSlots) {
        return Result<void>::Failure(meshSlots.Error());
    }

    opened.globalSlots = globalSlots.Value();
    opened.meshSlots = meshSlots.Value();
    auto entry =
        shaders.FindEntry(DistanceFieldVisualizeApplyPixelType.hash, shader::NoVertexInputType);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    auto request = FullscreenPipelineRequest(shaders, entry.Value(), RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    opened.applyRequest = request.Value();
    opened.applyRequest.state.drawConstantBytes = sizeof(DistanceFieldVisualizeApplyConstants);
    opened.applyRequest.state.blend[0].writeMask = graphics::ColorWriteMask::Red |
                                                   graphics::ColorWriteMask::Green |
                                                   graphics::ColorWriteMask::Blue;
    auto apply = post_pass::OpenPass(
        allocator, shaders, DistanceFieldVisualizeApplyPixelType, 0,
        shader::ShaderParameterLayoutOf<DistanceFieldVisualizeApplyParameters>(),
        graphics::PipelineBindingNames{}, opened.applyRequest.vertexEntry);
    if (!apply) {
        return Result<void>::Failure(apply.Error());
    }

    opened.apply = Move(apply.Value());
    out = Move(opened);
    return Result<void>::Success();
}

Result<void> AddDistanceFieldVisualizePasses(RenderGraph& graph, PipelineCache& cache,
                                             ShaderSet& shaders,
                                             const DistanceFieldVisualizeShaders& opened,
                                             const DistanceFieldVisualizeInputs& inputs) noexcept {
    if (!opened.IsOpen() || (inputs.mesh == nullptr) == (inputs.global == nullptr) ||
        inputs.bindings == nullptr || inputs.skyCube.IsNull() || inputs.skyIrradiance.IsNull() ||
        inputs.sceneColor.IsNull() || inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    constexpr int32 Downsample = DistanceFieldVisualizeDownsample;
    const IntVec2 size{(inputs.renderSize.x + Downsample - 1) / Downsample,
                       (inputs.renderSize.y + Downsample - 1) / Downsample};
    auto image = post_pass::CreateTarget(graph, true, size, graphics::PixelFormat::RGBA16Float,
                                         "DistanceFieldVisualize");
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!image || !failures) {
        return Result<void>::Failure(!image ? image.Error() : failures.Error());
    }

    if (inputs.global != nullptr) {
        auto* parameters = graph.AllocateParameters<DistanceFieldVisualizeGlobalParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        FillGlobalDistanceFieldBinding(*inputs.global, *parameters);
        if (auto added = AddDistanceFieldVisualizeTrace(
                graph, cache, shaders, opened.global, opened.globalSlots,
                DistanceFieldVisualizeGlobalNames(), inputs, image.Value(), size, 0u,
                failures.Value(), parameters);
            !added) {
            return added;
        }
    } else {
        auto* parameters = graph.AllocateParameters<DistanceFieldVisualizeMeshParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        FillDistanceFieldBinding(*inputs.mesh, *parameters);
        if (auto added = AddDistanceFieldVisualizeTrace(
                graph, cache, shaders, opened.mesh, opened.meshSlots,
                DistanceFieldVisualizeMeshNames(), inputs, image.Value(), size,
                inputs.mesh->objectCount, failures.Value(), parameters);
            !added) {
            return added;
        }
    }

    DistanceFieldVisualizeImage apply;
    apply.image = image.Value().texture;
    apply.imageSize = size;
    apply.downsample = Downsample;
    apply.sceneColor = inputs.sceneColor;
    apply.viewRectMin = inputs.viewRectMin;
    apply.renderSize = inputs.renderSize;
    return AddDistanceFieldVisualizeApply(graph, cache, opened, apply, failures.Value());
}

Result<void> AddDistanceFieldVisualizeApplyPass(RenderGraph& graph, PipelineCache& cache,
                                                const DistanceFieldVisualizeShaders& opened,
                                                const DistanceFieldVisualizeImage& apply) noexcept {
    if (!opened.IsOpen() || apply.image.IsNull() || apply.sceneColor.IsNull() ||
        apply.imageSize.x <= 0 || apply.imageSize.y <= 0 || apply.downsample <= 0 ||
        apply.renderSize.x <= 0 || apply.renderSize.y <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    return AddDistanceFieldVisualizeApply(graph, cache, opened, apply, failures.Value());
}

} // namespace rocks::render
