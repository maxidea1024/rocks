#include <Renderer/PolyteVirtualShadowGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteShadingGpu.h>
#include <Renderer/PolyteVirtualShadowMaterials.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteMaterialRasterLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#include <Shared/VirtualShadowPageLayout.h>

#include "EngineComputeDispatch.h"
#include "PolyteBinDraws.h"
#include "PolyteComputeDraws.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"
#include "RendererMaterialDraw.h"

namespace rocks::render {

namespace polyte_virtual_shadow_gpu {

TraceScopeName DrawPassName("Renderer.PolyteVirtualShadows");
// 머티리얼 기능마다의 몫이다. 지형의 변위와 식생의 바람 가운데 어느 쪽이 비싼지 가른다.
polyte_bins::DrawKindScopes KindScopes{{TraceScopeName("Renderer.PolyteVirtualShadows.Displaced"),
                                        TraceScopeName("Renderer.PolyteVirtualShadows.WorldOffset"),
                                        TraceScopeName("Renderer.PolyteVirtualShadows.Masked"),
                                        TraceScopeName("Renderer.PolyteVirtualShadows.Other")}};
TraceScopeName SoftwarePassName("Renderer.PolyteVirtualShadowSoftware");
TraceScopeName ClustersPassName("Renderer.PolyteVirtualShadowCompute.Clusters");
TraceScopeName PatchesPassName("Renderer.PolyteVirtualShadowCompute.Patches");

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

// 풀 전체에 쓰는 view다.
Result<GraphTextureView> PoolView(RenderGraph& graph,
                                  const PolyteVirtualShadowDrawInputs& inputs) noexcept {
    graphics::TextureViewDesc desc;
    desc.dimension = graphics::TextureViewDimension::Texture2DArray;
    desc.mipCount = 1;
    desc.access = graphics::ViewAccess::ReadWrite;
    return graph.CreateTextureView(inputs.pages->depths, desc);
}

// 목록에 다 담지 못해 빠진 cluster가 있으면 이 프레임에 그린 페이지를 다시 그리게 한다(9.6절).
// 견주는 수는 PolyteCullGpu가 용량을 늘릴 때와 같다.
Result<void> NoteOverflow(const SceneGpuFrame& frame, const VirtualShadowRedrawGpu& redraw,
                          const PolyteListOutput& lists) noexcept {
    if (lists.IsEmpty()) {
        return Result<void>::Success();
    }

    const PolyteCullCapacity& capacity = lists.culled.capacity;
    const VirtualShadowListCount counts[] = {
        {polyte_layout::PolyteStateNodes, capacity.nodes},
        {polyte_layout::PolyteStateClusters, capacity.clusters},
        {polyte_layout::PolyteStateVisible, capacity.visible},
        {polyte_layout::PolyteStateMaterialClusters, capacity.material},
        {polyte_layout::PolyteStatePatches, capacity.patches},
        {polyte_layout::PolyteStateMicroTriangles, capacity.microTriangles},
        {polyte_layout::PolyteStateQueuedPatches, polyte_layout::PolytePatchQueueCapacity},
        {polyte_layout::PolyteStateFinishedPatches, polyte_layout::PolytePatchQueueCapacity}};
    return redraw.Note(frame, lists.culled.state, counts);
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
    // PolyteVirtualShadowDrawInputs::failures다.
    uint32* failures = nullptr;
    // 머티리얼 칸의 그리기다(그래프 arena). 없으면 null이다.
    const polyte_bins::PassRecord<PolyteClusterListParameters>* materials = nullptr;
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
    uint32 failures = 0;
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
        } else if (failures++ == 0) {
            Log::Error(LogRenderer, "Polyte virtual shadows could not bind their constants or "
                                    "resources; Polyte meshes do not cast virtual shadows");
        }
    }

    if (record.materials != nullptr) {
        failures += polyte_bins::Execute(pass, *record.materials);
    }

    platform::AtomicFetchAdd(record.failures, failures);
}

// 대상이 없는 pass에 그리는 파이프라인의 상태다. 버리는 쪽은 섹션마다 PS가 정한다.
graphics::PipelineDesc PoolPipelineState(uint32 drawConstantBytes,
                                         const graphics::PipelineBindingNames& bindings) noexcept {
    graphics::PipelineDesc state;
    state.topology = graphics::PrimitiveTopology::TriangleList;
    state.raster.cullMode = graphics::CullMode::None;
    state.sampleCount = 1;
    state.drawConstantBytes = drawConstantBytes;
    state.bindings = bindings;
    return state;
}

// 머티리얼 칸을 pass에 더한다. record의 자원은 이미 accesses에 있다. 그릴 것이 없으면 null을 준다.
Result<const polyte_bins::PassRecord<PolyteClusterListParameters>*>
RecordMaterials(const SceneGpuFrame& frame, const PolyteVirtualShadowDrawInputs& inputs,
                const PolyteListOutput& lists, const ConstantBlock& poolConstants,
                const Record& record, GraphPassAccesses& accesses) noexcept {
    using MaterialRecord = polyte_bins::PassRecord<PolyteClusterListParameters>;
    using Out = Result<const MaterialRecord*>;
    const auto draws = inputs.materials->RecordDraws(
        frame, PoolPipelineState(sizeof(MeshDrawConstants), PolyteMeshPassBindingNames()), lists,
        accesses);
    if (!draws) {
        return Out::Failure(draws.Error());
    }

    if (draws.Value().IsEmpty()) {
        return Out::Success(nullptr);
    }

    RenderGraph& graph = frame.graph;
    auto* parameters = graph.AllocateParameters<PolyteClusterListParameters>();
    auto materials =
        graph.Arena().TryNew<MaterialRecord>(MaterialRecord{draws.Value(), *inputs.bindings});
    if (parameters == nullptr || !materials) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    MaterialRecord& out = *materials.Value();
    if (auto bound = out.bindings.Bind("ShadowDepth", &poolConstants); !bound) {
        return Out::Failure(bound.Error());
    }

    const PolyteVirtualShadowParameters& fixed = *record.parameters;
    parameters->polytePages.view = fixed.polytePages.view;
    parameters->polyteAttachments.view = fixed.polyteAttachments.view;
    parameters->polyteVisibleRead.view = fixed.polyteVisibleRead.view;
    parameters->polyteBinStateRead.view = fixed.polyteBinStateRead.view;
    parameters->polyteSections.view = fixed.polyteSections.view;
    parameters->virtualShadowMaps.view = fixed.virtualShadowMaps.view;
    parameters->virtualShadowTable.view = fixed.virtualShadowTable.view;
    parameters->virtualShadowDepths.view = fixed.virtualShadowDepths.view;
    const PolyteTessellationOutput& displaced = lists.clusters.displaced;
    if (!displaced.IsEmpty()) {
        radia_lighting::GraphViews views(graph);
        parameters->polyteTessellationRead.view = views.Read(displaced.tessellation);
        parameters->polyteDisplacement.view = displaced.displacement;
        parameters->polytePatchTable.view = displaced.patchTable;
        if (auto made = views.Status(); !made) {
            return Out::Failure(made.Error());
        }

        accesses
            .BufferView(parameters->polyteTessellationRead.view,
                        graphics::ResourceAccess::SrvGraphics)
            .BufferView(parameters->polyteDisplacement.view, graphics::ResourceAccess::SrvGraphics)
            .BufferView(parameters->polytePatchTable.view, graphics::ResourceAccess::SrvGraphics)
            .Buffer(displaced.arguments, graphics::ResourceAccess::IndirectArgs);
    }

    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster, shader::ShaderParameterLayoutOf<MeshPassParameters>(),
            inputs.materialParameters, nullptr);
        !collected) {
        return Out::Failure(collected.Error());
    }

    out.parameters = inputs.materialParameters;
    out.polyte = parameters;
    out.arguments = record.arguments;
    out.displacedArguments = displaced.arguments;
    out.viewport.width = static_cast<float>(WindowTexels);
    out.viewport.height = static_cast<float>(WindowTexels);
    out.scissor.width = WindowTexels;
    out.scissor.height = WindowTexels;
    out.passName = "virtual shadows";
    out.scopes = &KindScopes;
    return Out::Success(materials.Value());
}

} // namespace polyte_virtual_shadow_gpu

PolyteVirtualShadowGpu::PolyteVirtualShadowGpu(Allocator& allocator) noexcept
    : allocator_(&allocator), lists_(allocator), batch_(allocator),
      poolConstants_(allocator, shader::ShaderParameterLayoutOf<ShadowDepthConstants>(),
                     ConstantBlockLifetime::PerFrame) {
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

    auto software =
        post_pass::OpenPass(*allocator_, shaders, PolyteVirtualShadowRasterComputeType, 0,
                            shader::ShaderParameterLayoutOf<PolyteVirtualShadowRasterParameters>());
    if (!software) {
        return Result<void>::Failure(software.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(software.Value().entry)};
    const char* reason = nullptr;
    const auto softwareSlots = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!softwareSlots) {
        Log::Error(LogRenderer, "Polyte virtual shadow raster shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(softwareSlots.Error());
    }

    software_ = Move(software.Value());
    softwareSlots_ = softwareSlots.Value();
    if (auto ready = poolConstants_.Initialize(); !ready) {
        return ready;
    }

    open_ = true;
    return Result<void>::Success();
}

void PolyteVirtualShadowGpu::BeginFrame(const SceneGpuFrame& frame,
                                        const PolyteSettings& settings) noexcept {
    lists_.BeginFrame(frame, settings);
    if (frame_ != frame.number) {
        frame_ = frame.number;
        poolConstants_.Release(frame.device);
    }
}

Result<const ConstantBlock*> PolyteVirtualShadowGpu::PoolConstants(graphics::Device& device,
                                                                   uint32 windowStart) noexcept {
    using Out = Result<const ConstantBlock*>;
    if (poolConstants_.Buffer().IsNull()) {
        ShadowDepthConstants constants{};
        constants.shadowPool = shader::ShaderUint4{1u, windowStart, 0u, 0u};
        if (auto set = poolConstants_.SetStruct(constants); !set) {
            return Out::Failure(set.Error());
        }

        if (auto committed = poolConstants_.Commit(device); !committed) {
            return Out::Failure(committed.Error());
        }

        poolWindowStart_ = windowStart;
    } else if (poolWindowStart_ != windowStart) {
        // 목록의 용량은 BeginFrame에서만 바뀌므로 창의 자리도 프레임 안에서 같다.
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    return Out::Success(&poolConstants_);
}

Result<void>
PolyteVirtualShadowGpu::AddDraws(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                 const PolyteVirtualShadowDrawInputs& inputs) noexcept {
    if (!open_ || inputs.maps == nullptr || inputs.pages == nullptr ||
        inputs.pages->redraw == nullptr || inputs.poolPages == 0 || inputs.bindings == nullptr ||
        inputs.failures == nullptr || inputs.columns == 0 ||
        (!inputs.pages->hzb.IsNull() && inputs.pageManager == nullptr) ||
        (inputs.columns > 1 && inputs.materials == nullptr) ||
        (inputs.materials != nullptr && inputs.materialParameters == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Polyte 메시가 아직 없다.
    if (inputs.meshes == nullptr) {
        return Result<void>::Success();
    }

    for (usize next = 0; next < inputs.lights.Size();) {
        if (auto built = batch_.Build(*inputs.maps, inputs.lights, next); !built) {
            return built;
        }

        if (batch_.IsEmpty()) {
            continue;
        }

        PolyteVirtualShadowInputs shadows;
        shadows.pages = inputs.pages;
        shadows.rowPages = VirtualShadowPoolRowPages(inputs.poolPages);
        shadows.runs = batch_.Runs();
        shadows.runBatches = batch_.RunBatches();
        PolyteListInputs list;
        list.meshes = inputs.meshes;
        list.scene = inputs.scene;
        list.skin = inputs.skin;
        list.instanceGroups = inputs.instanceGroups;
        list.instanceCustomData = inputs.instanceCustomData;
        list.sections = inputs.sections;
        list.views = batch_.Views();
        list.isShadow = true;
        list.binColumns = inputs.binColumns;
        list.columns = inputs.columns;
        list.displaced = inputs.displaced;
        list.virtualShadows = &shadows;
        // 그린 페이지는 여러 프레임 남는다.
        list.mustCount = true;
        const bool last = next >= inputs.lights.Size();
        if (auto drawn = AddBatch(frame, settings, inputs, list, last); !drawn) {
            return drawn;
        }
    }

    return Result<void>::Success();
}

Result<void> PolyteVirtualShadowGpu::AddBatch(const SceneGpuFrame& frame,
                                              const PolyteSettings& settings,
                                              const PolyteVirtualShadowDrawInputs& inputs,
                                              const PolyteListInputs& list, bool last) noexcept {
    const auto main = lists_.AddLists(frame, settings, list);
    if (!main) {
        return Result<void>::Failure(main.Error());
    }

    // 끄면 모든 cluster가 하드웨어로 가므로 채울 것이 없다.
    const bool software = settings.computeRaster;
    if (auto drawn = AddRaster(frame, inputs, list, main.Value(), software); !drawn) {
        return drawn;
    }

    if (main.Value().culled.needsPost) {
        if (auto built = inputs.pageManager->BuildHzb(frame, false); !built) {
            return built;
        }

        const auto post =
            lists_.AddPostLists(frame, settings, list, main.Value(), inputs.pages->hzb);
        if (!post) {
            return Result<void>::Failure(post.Error());
        }

        if (auto drawn = AddRaster(frame, inputs, list, post.Value(), software); !drawn) {
            return drawn;
        }

        if (auto built = inputs.pageManager->BuildHzb(frame, last); !built) {
            return built;
        }
    }

    // 두 단계가 같은 카운터를 이어서 센다.
    return polyte_virtual_shadow_gpu::NoteOverflow(frame, *inputs.pages->redraw, main.Value());
}

Result<void> PolyteVirtualShadowGpu::AddSoftware(const SceneGpuFrame& frame,
                                                 const PolyteVirtualShadowDrawInputs& inputs,
                                                 const PolyteListOutput& lists) noexcept {
    using namespace polyte_virtual_shadow_gpu;
    RenderGraph& graph = frame.graph;
    auto* parameters = graph.AllocateParameters<PolyteVirtualShadowRasterParameters>();
    const auto depths = PoolView(graph, inputs);
    if (parameters == nullptr || !depths) {
        return Result<void>::Failure(!depths ? depths.Error() : ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    parameters->polyteScene.view = lists.culled.scene;
    parameters->polyteSkin.view = lists.culled.skin;
    parameters->polyteAttachments.view = lists.culled.attachments;
    parameters->polyteInstanceCustomData.view = lists.culled.instanceCustomData;
    parameters->polytePages.view = inputs.meshes->pages;
    parameters->polyteSections.view = inputs.sections;
    parameters->polyteVisibleRead.view = views.Read(lists.culled.visible);
    parameters->polyteBinRemap.view = lists.binRemap;
    parameters->polyteStateRead.view = views.Read(lists.culled.state);
    parameters->virtualShadowMaps.view = inputs.pages->maps;
    parameters->virtualShadowTable.view = views.Read(inputs.pages->table);
    parameters->virtualShadowDepths.view = depths.Value();
    if (auto made = views.Status(); !made) {
        return made;
    }

    PolyteListDrawConstants constants{};
    constants.polyteListDrawControl =
        shader::ShaderUint4{0u, WindowTexels, WindowTexels, lists.culled.windowStart};
    return engine_compute::AddSharedDispatch(
        graph, frame.cache, frame.shaders, software_.entry, *software_.map, parameters, constants,
        *inputs.bindings, softwareSlots_, ComputeGroupCount{}, SoftwarePassName,
        engine_compute::IndirectGroups{lists.rasterArguments,
                                       polyte_layout::PolyteRasterDispatchOffset},
        inputs.failures);
}

Result<void> PolyteVirtualShadowGpu::AddRaster(const SceneGpuFrame& frame,
                                               const PolyteVirtualShadowDrawInputs& inputs,
                                               const PolyteListInputs& list,
                                               const PolyteListOutput& lists,
                                               bool software) noexcept {
    using namespace polyte_virtual_shadow_gpu;
    if (lists.IsEmpty()) {
        return Result<void>::Success();
    }

    if (software) {
        if (auto added = AddSoftware(frame, inputs, lists); !added) {
            return added;
        }
    }

    RenderGraph& graph = frame.graph;
    auto* parameters = graph.AllocateParameters<PolyteVirtualShadowParameters>();
    const auto depths = PoolView(graph, inputs);
    if (parameters == nullptr || !depths) {
        return Result<void>::Failure(!depths ? depths.Error() : ErrorCode::OutOfMemory);
    }

    Record record;
    GraphicsPipelineRequest request;
    request.set = &frame.shaders;
    request.state = PoolPipelineState(sizeof(PolyteListDrawConstants), BindingNames());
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
    record.failures = inputs.failures;
    if (inputs.columns > 1) {
        const auto constants = PoolConstants(frame.device, record.windowStart);
        if (!constants) {
            return Result<void>::Failure(constants.Error());
        }

        const auto materials =
            RecordMaterials(frame, inputs, lists, *constants.Value(), record, accesses);
        if (!materials) {
            return Result<void>::Failure(materials.Error());
        }

        record.materials = materials.Value();
    }

    auto added =
        graph.AddPass(DrawPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                      [record](GraphPassContext& pass) noexcept { Execute(pass, record); });
    return added ? AddDisplaced(frame, inputs, list, lists) : Result<void>::Failure(added.Error());
}

Result<void> PolyteVirtualShadowGpu::AddDisplaced(const SceneGpuFrame& frame,
                                                  const PolyteVirtualShadowDrawInputs& inputs,
                                                  const PolyteListInputs& list,
                                                  const PolyteListOutput& lists) noexcept {
    if (lists.clusters.computeRows == 0 || lists.clusters.patches.IsEmpty()) {
        return Result<void>::Success();
    }

    // cluster 래스터가 작은 삼각형을 그리며 큰 patch를 대기열에 넣는다.
    auto added = AddMaterialCompute(frame, inputs, lists, PolyteMaterialRasterStage::Clusters);
    if (added) {
        added = lists_.AddPatchSplits(frame, list, lists);
    }

    if (added) {
        added = AddMaterialCompute(frame, inputs, lists, PolyteMaterialRasterStage::Patches);
    }

    return added;
}

Result<void> PolyteVirtualShadowGpu::AddMaterialCompute(const SceneGpuFrame& frame,
                                                        const PolyteVirtualShadowDrawInputs& inputs,
                                                        const PolyteListOutput& lists,
                                                        PolyteMaterialRasterStage stage) noexcept {
    using namespace polyte_virtual_shadow_gpu;
    RenderGraph& graph = frame.graph;
    GraphPassAccesses accesses(graph);
    const auto draws = inputs.materials->RecordComputeDraws(frame, stage, lists, accesses);
    if (!draws) {
        return Result<void>::Failure(draws.Error());
    }

    if (draws.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    const bool patches = stage == PolyteMaterialRasterStage::Patches;
    const PolytePatchSplitOutput& split = lists.clusters.patches;
    auto* parameters = graph.AllocateParameters<PolyteShadowMaterialComputeParameters>();
    const auto depths = PoolView(graph, inputs);
    const auto constants = PoolConstants(frame.device, lists.culled.windowStart);
    if (parameters == nullptr || !depths || !constants) {
        return Result<void>::Failure(!depths      ? depths.Error()
                                     : !constants ? constants.Error()
                                                  : ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    parameters->polytePages.view = inputs.meshes->pages;
    parameters->polyteAttachments.view = lists.culled.attachments;
    parameters->polyteVisibleRead.view = views.Read(lists.culled.visible);
    parameters->polyteSections.view = inputs.sections;
    parameters->polyteViews.view = lists.culled.views;
    parameters->polyteDisplacement.view = split.displacement;
    parameters->polytePatchTable.view = split.patchTable;
    parameters->virtualShadowMaps.view = inputs.pages->maps;
    parameters->virtualShadowTable.view = views.Read(inputs.pages->table);
    parameters->virtualShadowDepths.view = depths.Value();
    if (patches) {
        parameters->polytePatchSplitRead.view = views.Read(split.patches);
    } else {
        parameters->polyteBinStateRead.view = views.Read(lists.clusters.bins);
        parameters->polytePatchSplit.view = views.Write(split.patches);
    }

    if (auto made = views.Status(); !made) {
        return made;
    }

    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Compute,
            shader::ShaderParameterLayoutOf<PolyteShadowMaterialComputeParameters>(), parameters,
            nullptr);
        !collected) {
        return collected;
    }

    const GraphBuffer arguments = patches ? split.rowArguments : lists.clusters.arguments;
    accesses.Buffer(arguments, graphics::ResourceAccess::IndirectArgs);
    polyte_bins::ComputePassRecord<PolyteShadowMaterialComputeParameters> record{
        draws.Value(), *inputs.bindings, parameters, arguments, "virtual shadow"};
    if (auto bound = record.bindings.Bind("ShadowDepth", constants.Value()); !bound) {
        return Result<void>::Failure(bound.Error());
    }

    auto added = graph.AddPass(
        patches ? PatchesPassName : ClustersPassName, GraphPassKind::Compute, GraphPassFlags::None,
        accesses, [record, failures = inputs.failures](GraphPassContext& pass) noexcept {
            platform::AtomicFetchAdd(failures, polyte_bins::Execute(pass, record));
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

void PolyteVirtualShadowGpu::Release(graphics::Device& device,
                                     Array<RenderHandle>& retired) noexcept {
    lists_.Release(device, retired);
    poolConstants_.Release(device);
    frame_ = NumericLimits<uint64>::Max();
    open_ = false;
}

} // namespace rocks::render
