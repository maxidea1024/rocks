#include <Renderer/PolyteVirtualShadowGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteShadingGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <Shared/VirtualShadowPageLayout.h>

#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace polyte_virtual_shadow_gpu {

TraceScopeName DrawPassName("Renderer.PolyteVirtualShadows");

// 창 하나의 화소 수다.
constexpr uint32 WindowTexels = virtual_shadow_layout::VirtualShadowSmallWindowPages *
                                virtual_shadow_layout::VirtualShadowPageTexels;

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteSceneName;
    names.bufferViews[1] = PolytePagesName;
    names.bufferViews[2] = PolyteSectionsName;
    names.bufferViews[3] = PolyteVisibleReadName;
    names.bufferViews[4] = PolyteBinStateReadName;
    names.bufferViews[5] = PolyteBinRemapName;
    names.bufferViews[6] = PolyteSkinName;
    names.bufferViews[7] = PolyteInstanceCustomDataName;
    names.bufferViews[8] = PolyteAttachmentsName;
    names.bufferViews[9] = VirtualShadowMapsName;
    names.bufferViews[10] = VirtualShadowTableName;
    names.writableTextures[0] = VirtualShadowDepthsName;
    return names;
}

// 칸 하나의 그리기다.
struct Column {
    const FullscreenPixelShader* shader = nullptr;
    graphics::PipelineHandle pipeline;
    uint32 row = 0;
};

struct Record {
    Column columns[2];
    usize columnCount = 0;
    const SharedConstantBindings* bindings = nullptr;
    const PolyteVirtualShadowParameters* parameters = nullptr;
    GraphBuffer arguments;
    uint32 windowStart = 0;
    uint32* failures = nullptr;
};

void Execute(GraphPassContext& pass, const Record& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    graphics::Viewport viewport;
    viewport.width = static_cast<float>(WindowTexels);
    viewport.height = static_cast<float>(WindowTexels);
    commands.SetViewport(viewport);
    graphics::ScissorRect scissor;
    scissor.width = WindowTexels;
    scissor.height = WindowTexels;
    commands.SetScissor(scissor);
    for (usize index = 0; index < record.columnCount; ++index) {
        const Column& column = record.columns[index];
        commands.SetPipeline(column.pipeline);
        PolyteListDrawConstants constants{};
        constants.polyteListDrawControl =
            shader::ShaderUint4{column.row, WindowTexels, WindowTexels, record.windowStart};
        if (record.bindings->Apply(commands, column.shader->slotMap) &&
            pass.SetParameters(*column.shader->resourceMap, record.parameters) &&
            commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
            commands.DrawIndirect(pass.Buffer(record.arguments),
                                  PolyteShadingGpu::ArgumentOffset(column.row));
        } else if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Polyte virtual shadows could not bind their constants or "
                                    "resources; Polyte meshes do not cast virtual shadows");
        }
    }
}

} // namespace polyte_virtual_shadow_gpu

PolyteVirtualShadowGpu::PolyteVirtualShadowGpu(Allocator& allocator) noexcept
    : allocator_(&allocator), lists_(allocator) {
}

Result<void> PolyteVirtualShadowGpu::Open(ShaderSet& shaders,
                                          const SharedConstantSlotTable& slots) noexcept {
    open_ = false;
    if (auto opened = lists_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = lists_.OpenVirtualShadows(shaders); !opened) {
        return opened;
    }

    struct ColumnTypes {
        const shader::ShaderTypeName* vertex;
        const shader::ShaderTypeName* pixel;
        const char* name;
    };

    const ColumnTypes types[ColumnCount] = {
        {&PolyteVirtualShadowVertexType, &PolyteVirtualShadowPixelType, "Polyte virtual shadow"},
        {&PolyteVirtualShadowVoxelVertexType, &PolyteVirtualShadowVoxelPixelType,
         "Polyte voxel virtual shadow"}};
    for (usize column = 0; column < ColumnCount; ++column) {
        auto vertex = shaders.FindEntry(types[column].vertex->hash, shader::NoVertexInputType);
        auto pixel = shaders.FindEntry(types[column].pixel->hash, shader::NoVertexInputType);
        if (!vertex || !pixel) {
            return Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error());
        }

        vertices_[column] = vertex.Value();
        if (auto opened = OpenFullscreenPixelShader(
                *allocator_, shaders, slots, vertex.Value(), pixel.Value(),
                shader::ShaderParameterLayoutOf<PolyteVirtualShadowParameters>(),
                polyte_virtual_shadow_gpu::BindingNames(), types[column].name, pixels_[column]);
            !opened) {
            return opened;
        }
    }

    open_ = true;
    return Result<void>::Success();
}

void PolyteVirtualShadowGpu::BeginFrame(const SceneGpuFrame& frame,
                                        const PolyteSettings& settings) noexcept {
    lists_.BeginFrame(frame, settings);
}

Result<void>
PolyteVirtualShadowGpu::AddDraws(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                 const PolyteVirtualShadowDrawInputs& inputs) noexcept {
    if (!open_ || inputs.maps == nullptr || inputs.pages == nullptr || inputs.poolPages == 0 ||
        inputs.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Polyte 메시가 아직 없다.
    if (inputs.meshes == nullptr) {
        return Result<void>::Success();
    }

    PolyteVirtualShadowBatch batch(*allocator_);
    for (usize next = 0; next < inputs.lights.Size();) {
        if (auto built = batch.Build(*inputs.maps, inputs.lights, next); !built) {
            return built;
        }

        if (batch.Candidates().IsEmpty()) {
            continue;
        }

        PolyteVirtualShadowInputs shadows;
        shadows.pages = inputs.pages;
        shadows.rowPages = VirtualShadowPoolRowPages(inputs.poolPages);
        shadows.candidates = batch.Candidates();
        PolyteListInputs list;
        list.meshes = inputs.meshes;
        list.scene = inputs.scene;
        list.skin = inputs.skin;
        list.instanceGroups = inputs.instanceGroups;
        list.instanceCustomData = inputs.instanceCustomData;
        list.sections = inputs.sections;
        list.views = batch.Views();
        list.isShadow = true;
        list.virtualShadows = &shadows;
        // 그린 페이지는 여러 프레임 남는다.
        list.mustCount = true;
        auto lists = lists_.AddLists(frame, settings, list);
        if (!lists) {
            return Result<void>::Failure(lists.Error());
        }

        if (auto drawn = AddRaster(frame, inputs, lists.Value()); !drawn) {
            return drawn;
        }
    }

    return Result<void>::Success();
}

Result<void> PolyteVirtualShadowGpu::AddRaster(const SceneGpuFrame& frame,
                                               const PolyteVirtualShadowDrawInputs& inputs,
                                               const PolyteListOutput& lists) noexcept {
    using namespace polyte_virtual_shadow_gpu;
    if (lists.IsEmpty()) {
        return Result<void>::Success();
    }

    RenderGraph& graph = frame.graph;
    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* parameters = graph.AllocateParameters<PolyteVirtualShadowParameters>();
    graphics::TextureViewDesc depthsDesc;
    depthsDesc.dimension = graphics::TextureViewDimension::Texture2DArray;
    depthsDesc.mipCount = 1;
    depthsDesc.access = graphics::ViewAccess::ReadWrite;
    auto depths = graph.CreateTextureView(inputs.pages->depths, depthsDesc);
    if (!failures || parameters == nullptr || !depths) {
        return Result<void>::Failure(!depths ? depths.Error() : ErrorCode::OutOfMemory);
    }

    Record record;
    GraphicsPipelineRequest request;
    request.set = &frame.shaders;
    request.state.topology = graphics::PrimitiveTopology::TriangleList;
    // 버리는 쪽은 섹션마다 PS가 정한다.
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.sampleCount = 1;
    request.state.drawConstantBytes = sizeof(PolyteListDrawConstants);
    request.state.bindings = BindingNames();
    record.columnCount = lists.hasVoxelColumn ? ColumnCount : 1;
    for (usize column = 0; column < record.columnCount; ++column) {
        request.vertexEntry = vertices_[column];
        request.pixelEntry = pixels_[column].entry;
        auto pipeline = frame.cache.FindOrCreate(request);
        if (!pipeline) {
            Log::Error(LogRenderer, "Polyte virtual shadow pipeline could not be created: {Error}",
                       ErrorCodeName(pipeline.Error()));
            return Result<void>::Failure(pipeline.Error());
        }

        record.columns[column] = Column{&pixels_[column], pipeline.Value(),
                                        column == 0 ? lists.RowOf(0, 0) : lists.VoxelRowOf(0)};
    }

    radia_lighting::GraphViews views(graph);
    parameters->polyteScene.view = lists.culled.scene;
    parameters->polyteSkin.view = lists.culled.skin;
    parameters->polyteAttachments.view = lists.culled.attachments;
    parameters->polyteInstanceCustomData.view = lists.culled.instanceCustomData;
    parameters->polytePages.view = inputs.meshes->pages;
    parameters->polyteSections.view = inputs.sections;
    parameters->polyteVisibleRead.view = views.Read(lists.culled.visible);
    parameters->polyteBinStateRead.view = views.Read(lists.clusters.bins);
    parameters->polyteBinRemap.view = lists.binRemap;
    parameters->virtualShadowMaps.view = inputs.pages->maps;
    parameters->virtualShadowTable.view = views.Read(inputs.pages->table);
    parameters->virtualShadowDepths.view = depths.Value();
    if (auto made = views.Status(); !made) {
        return made;
    }

    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<PolyteVirtualShadowParameters>(), parameters, nullptr);
        !collected) {
        return collected;
    }

    accesses.EmptyTarget({WindowTexels, WindowTexels})
        .Buffer(lists.clusters.arguments, graphics::ResourceAccess::IndirectArgs);
    record.bindings = inputs.bindings;
    record.parameters = parameters;
    record.arguments = lists.clusters.arguments;
    record.windowStart = lists.culled.windowStart;
    record.failures = failures.Value();
    auto added =
        graph.AddPass(DrawPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                      [record](GraphPassContext& pass) noexcept { Execute(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

void PolyteVirtualShadowGpu::Release(graphics::Device& device,
                                     Array<RenderHandle>& retired) noexcept {
    lists_.Release(device, retired);
    open_ = false;
}

} // namespace rocks::render
