#include <Renderer/PolyteExportGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Graphics/PipelineState.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteRasterGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Shared/PolyteVisibilityLayout.h>

#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace polyte_export {

namespace layout = polyte_layout;

TraceScopeName DepthPassName("Renderer.PolyteDepthExport");
TraceScopeName VelocityPassName("Renderer.PolyteVelocityExport");

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteSceneName;
    names.bufferViews[1] = PolytePagesName;
    names.bufferViews[2] = PolyteSectionsName;
    names.bufferViews[3] = PolyteVisibleReadName;
    names.bufferViews[4] = PolyteExportCameraName;
    names.bufferViews[5] = PolyteInstanceCustomDataName;
    names.bufferViews[6] = PolyteSkinName;
    names.bufferViews[7] = PolyteAttachmentsName;
    return names;
}

struct ExportRecord {
    const ShaderResourceMap* map = nullptr;
    const PolyteExportParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    PolyteExportConstants constants{};
    IntVec2 origin;
    IntVec2 size;
    uint32* failures = nullptr;
    const char* label = "";
};

void Execute(GraphPassContext& pass, const ExportRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(post_pass::RectViewport(record.origin, record.size));
    commands.SetScissor(post_pass::RectScissor(record.origin, record.size));
    if (!pass.SetParameters(*record.map, record.parameters).IsOk() ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk()) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "The Polyte {Pass} export could not bind its resources; Polyte meshes are "
                       "missing from it",
                       record.label);
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

// 두 pass가 다른 것이다.
struct ExportPass {
    const PostShaderPass* shader = nullptr;
    TraceScopeName* name = nullptr;
    const char* label = "";
    PolyteExportDepth depth;
    // null이면 깊이를 쓰고, 아니면 색을 쓰고 깊이는 읽는다.
    GraphTexture color;
    graphics::PixelFormat colorFormat = graphics::PixelFormat::Unknown;
};

Result<void> AddExport(const SceneGpuFrame& frame, const ExportPass& pass, IntVec2 size,
                       const PolyteExportParameters* parameters) noexcept {
    const bool writesColor = !pass.color.IsNull();
    auto request = FullscreenPipelineRequest(frame.shaders, pass.shader->entry, pass.colorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    graphics::PipelineDesc& state = pipeline.state;
    state.colorTargetCount = writesColor ? 1 : 0;
    state.depthFormat = pass.depth.format;
    state.depthStencil.depthTest = true;
    state.depthStencil.depthWrite = !writesColor;
    state.depthStencil.depthCompare = graphics::CompareFunction::GreaterEqual;
    state.drawConstantBytes = sizeof(PolyteExportConstants);
    state.bindings = BindingNames();
    auto handle = frame.cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "The Polyte {Pass} export pipeline could not be created: {Error}",
                   pass.label, ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    RenderGraph& graph = frame.graph;
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    ExportRecord record;
    record.map = pass.shader->map.Get();
    record.parameters = parameters;
    record.pipeline = handle.Value();
    record.constants.polyteExportRect = shader::ShaderUint4{
        static_cast<uint32>(pass.depth.origin.x), static_cast<uint32>(pass.depth.origin.y),
        static_cast<uint32>(size.x), static_cast<uint32>(size.y)};
    record.origin = pass.depth.origin;
    record.size = size;
    record.failures = failures.Value();
    record.label = pass.label;

    GraphPassAccesses accesses(graph);
    if (writesColor) {
        GraphColorTarget color;
        color.texture = pass.color;
        color.load = GraphLoadAction::Load;
        accesses.ColorTarget(color);
    }

    GraphDepthTarget depth;
    depth.texture = pass.depth.texture;
    depth.depthLoad = GraphLoadAction::Load;
    depth.stencilLoad = GraphLoadAction::Load;
    depth.readOnly = writesColor;
    accesses.DepthTarget(depth);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<PolyteExportParameters>(), parameters, record.map);
        !collected) {
        return collected;
    }

    auto added =
        graph.AddPass(*pass.name, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                      [record](GraphPassContext& context) noexcept { Execute(context, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<GraphBufferView> UploadCamera(RenderGraph& graph, const ViewConstants& view) noexcept {
    shader::ShaderFloat4 rows[layout::PolyteExportCameraFloat4Count] = {};
    const auto matrix = [&rows](uint32 first, const shader::ShaderFloat4x4& value) noexcept {
        for (uint32 row = 0; row < 4; ++row) {
            rows[first + row] =
                shader::ShaderFloat4{value[row][0], value[row][1], value[row][2], value[row][3]};
        }
    };
    const auto position = [&rows](uint32 row, const shader::ShaderFloat3& value) noexcept {
        rows[row] = shader::ShaderFloat4{value.x, value.y, value.z, 0.0f};
    };
    matrix(layout::PolyteExportClip, view.translatedWorldToClip);
    matrix(layout::PolyteExportClipNoJitter, view.translatedWorldToClipNoJitter);
    matrix(layout::PolyteExportPreviousClip, view.prevTranslatedWorldToClipNoJitter);
    position(layout::PolyteExportCameraHigh, view.cameraPositionHigh);
    position(layout::PolyteExportCameraLow, view.cameraPositionLow);
    position(layout::PolyteExportPreviousCameraHigh, view.prevCameraPositionHigh);
    position(layout::PolyteExportPreviousCameraLow, view.prevCameraPositionLow);
    return UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(rows), "PolyteExportCamera");
}

bool IsDrawable(const PolyteVisibilityTarget& target, const PolyteExportDepth& depth) noexcept {
    return !target.texture.IsNull() && !depth.texture.IsNull() && depth.origin.x >= 0 &&
           depth.origin.y >= 0;
}

Result<GraphTextureView> ReadVisibility(RenderGraph& graph,
                                        const PolyteVisibilityTarget& target) noexcept {
    return graph.CreateTextureView(target.texture, graphics::TextureViewDesc{});
}

} // namespace polyte_export

PolyteExportGpu::PolyteExportGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> PolyteExportGpu::Open(ShaderSet& shaders) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    Shaders opened;
    struct Request {
        const shader::ShaderTypeName* type;
        PostShaderPass* pass;
    };

    const Request requests[] = {{&PolyteDepthExportPixelType, &opened.depth},
                                {&PolyteVelocityExportPixelType, &opened.velocity}};
    for (const Request& request : requests) {
        auto pass = post_pass::OpenPass(*allocator_, shaders, *request.type, 0,
                                        shader::ShaderParameterLayoutOf<PolyteExportParameters>(),
                                        polyte_export::BindingNames(), vertex.Value());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        *request.pass = Move(pass.Value());
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

Result<void> PolyteExportGpu::AddDepth(const SceneGpuFrame& frame,
                                       const PolyteVisibilityTarget& target,
                                       const PolyteExportDepth& depth) noexcept {
    if (!IsOpen() || !polyte_export::IsDrawable(target, depth)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto visibility = polyte_export::ReadVisibility(frame.graph, target);
    auto* parameters = frame.graph.AllocateParameters<PolyteExportParameters>();
    if (!visibility || parameters == nullptr) {
        return Result<void>::Failure(!visibility ? visibility.Error() : ErrorCode::OutOfMemory);
    }

    parameters->polyteVisibilityRead.view = visibility.Value();
    polyte_export::ExportPass pass;
    pass.shader = &shaders_.depth;
    pass.name = &polyte_export::DepthPassName;
    pass.label = "depth";
    pass.depth = depth;
    return polyte_export::AddExport(frame, pass, target.size, parameters);
}

Result<void> PolyteExportGpu::AddVelocity(const SceneGpuFrame& frame,
                                          const PolyteVisibilityTarget& target,
                                          const PolyteVelocityInputs& inputs) noexcept {
    if (!IsOpen() || !polyte_export::IsDrawable(target, inputs.depth) || inputs.culled == nullptr ||
        inputs.culled->IsEmpty() || inputs.meshes == nullptr || inputs.sections.IsNull() ||
        inputs.view == nullptr || inputs.velocity.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    auto visibility = polyte_export::ReadVisibility(graph, target);
    auto camera = polyte_export::UploadCamera(graph, *inputs.view);
    auto* parameters = graph.AllocateParameters<PolyteExportParameters>();
    if (!visibility || !camera || parameters == nullptr) {
        return Result<void>::Failure(!visibility ? visibility.Error()
                                     : !camera   ? camera.Error()
                                                 : ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    parameters->polyteScene.view = inputs.culled->scene;
    parameters->polyteSkin.view = inputs.culled->skin;
    parameters->polyteAttachments.view = inputs.culled->attachments;
    parameters->polyteInstanceCustomData.view = inputs.culled->instanceCustomData;
    parameters->polytePages.view = inputs.meshes->pages;
    parameters->polyteSections.view = inputs.sections;
    parameters->polyteVisibleRead.view = views.Read(inputs.culled->visible);
    parameters->polyteExportCamera.view = camera.Value();
    parameters->polyteVisibilityRead.view = visibility.Value();
    if (auto made = views.Status(); !made) {
        return made;
    }

    polyte_export::ExportPass pass;
    pass.shader = &shaders_.velocity;
    pass.name = &polyte_export::VelocityPassName;
    pass.label = "velocity";
    pass.depth = inputs.depth;
    pass.color = inputs.velocity;
    pass.colorFormat = inputs.velocityFormat;
    return polyte_export::AddExport(frame, pass, target.size, parameters);
}

} // namespace rocks::render
