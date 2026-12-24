#include <Renderer/RendererGpu.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteListGpu.h>
#include <Renderer/PolyteShadingGpu.h>
#include <Renderer/PolyteShadowView.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>

#include "PolyteBinDraws.h"
#include "RadiaLightingPasses.h"

// Polyte 그림자다(Docs/Design/Polyte 5.8.2절). 그림자 묶음마다 그림자 view들의 cluster를 한 번에
// 고르고, 보통 메시의 그림자 pass 뒤에 같은 대상에 이어 그린다.
namespace rocks::render {

namespace polyte_shadow_pass {

TraceScopeName PassName("Renderer.PolyteShadowDepth");

graphics::PipelineBindingNames FixedBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteSceneName;
    names.bufferViews[1] = PolytePagesName;
    names.bufferViews[2] = PolyteSectionsName;
    names.bufferViews[3] = PolyteVisibleReadName;
    names.bufferViews[4] = PolyteBinStateReadName;
    names.bufferViews[5] = PolyteBinRemapName;
    return names;
}

// 보통 메시의 그림자 깊이와 같은 상태다. 버리는 쪽은 섹션마다 PS가 정한다.
graphics::PipelineDesc StateOf(uint32 drawConstantBytes,
                               const graphics::PipelineBindingNames& bindings) noexcept {
    graphics::PipelineDesc state;
    state.topology = graphics::PrimitiveTopology::TriangleList;
    state.colorTargetCount = 0;
    state.colorFormats[0] = graphics::PixelFormat::Unknown;
    state.depthFormat = RendererShadowAtlasFormat;
    state.depthStencil.depthTest = true;
    state.depthStencil.depthWrite = true;
    state.depthStencil.depthCompare = graphics::CompareFunction::LessEqual;
    state.raster.cullMode = graphics::CullMode::None;
    state.sampleCount = 1;
    state.drawConstantBytes = drawConstantBytes;
    state.bindings = bindings;
    return state;
}

// 그림자 view 하나의 그리기다(그래프 arena).
struct TileRecord {
    const SharedConstantBindings* bindings = nullptr;
    const graphics::Viewport* viewport = nullptr;
    const graphics::ScissorRect* scissor = nullptr;
    // 고정 기능 칸의 줄과, 머티리얼 칸의 그리기다.
    uint32 fixedRow = 0;
    Span<const polyte_bins::Draw> materials;
};

struct PassRecord {
    Span<const TileRecord> tiles;
    graphics::PipelineHandle pipeline;
    const SharedConstantSlotMap* slotMap = nullptr;
    const ShaderResourceMap* resourceMap = nullptr;
    const PolyteListDrawParameters* fixed = nullptr;
    const PolyteClusterListParameters* lists = nullptr;
    const MeshPassParameters* parameters = nullptr;
    GraphBuffer arguments;
    uint32* failures = nullptr;
};

void Execute(GraphPassContext& pass, const PassRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    for (const TileRecord& tile : record.tiles) {
        commands.SetViewport(*tile.viewport);
        commands.SetScissor(*tile.scissor);
        commands.SetPipeline(record.pipeline);
        PolyteListDrawConstants constants{};
        constants.polyteListDrawControl = shader::ShaderUint4{tile.fixedRow, 0u, 0u, 0u};
        if (tile.bindings->Apply(commands, *record.slotMap) &&
            pass.SetParameters(*record.resourceMap, record.fixed) &&
            commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
            commands.DrawIndirect(pass.Buffer(record.arguments),
                                  PolyteShadingGpu::ArgumentOffset(tile.fixedRow));
        } else if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Polyte shadow depth could not bind its constants or "
                                    "resources; Polyte shadows are missing");
        }

        if (tile.materials.IsEmpty()) {
            continue;
        }

        polyte_bins::PassRecord<PolyteClusterListParameters> materials{tile.materials,
                                                                       *tile.bindings};
        materials.parameters = record.parameters;
        materials.polyte = record.lists;
        materials.arguments = record.arguments;
        materials.viewport = *tile.viewport;
        materials.scissor = *tile.scissor;
        materials.passName = "shadow depth";
        polyte_bins::Execute(pass, materials);
    }
}

} // namespace polyte_shadow_pass

Result<void> RendererGpu::OpenPolyteShadows(ShaderSet& shaders,
                                            const SharedConstantSlotTable& slots) noexcept {
    polyteShadowDepth_ = FullscreenPixelShader{};
    if (auto opened = polyteShadowLists_.Open(shaders); !opened) {
        return opened;
    }

    auto vertex = shaders.FindEntry(PolyteShadowDepthVertexType.hash, shader::NoVertexInputType);
    auto pixel = shaders.FindEntry(PolyteShadowDepthPixelType.hash, shader::NoVertexInputType);
    if (!vertex || !pixel) {
        return Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error());
    }

    polyteShadowVertex_ = vertex.Value();
    return OpenFullscreenPixelShader(*allocator_, shaders, slots, vertex.Value(), pixel.Value(),
                                     shader::ShaderParameterLayoutOf<PolyteListDrawParameters>(),
                                     polyte_shadow_pass::FixedBindingNames(), "Polyte shadow depth",
                                     polyteShadowDepth_);
}

Result<void> RendererGpu::AssignPolyteShadowColumns(graphics::Device& device,
                                                    Span<const PolyteShadingBin> bins,
                                                    PolyteShadowPlan& plan) noexcept {
    for (const PolyteShadingBin& bin : bins) {
        if (plan.binColumns.Size() <= bin.number) {
            if (auto resized = plan.binColumns.TryResize(usize{bin.number} + 1); !resized) {
                return resized;
            }
        }

        // 준비 실패는 PrepareMaterial이 revision마다 한 번 알린다.
        const MaterialGpu* const material =
            plan.binColumns[bin.number] == 0 ? PrepareMaterial(device, bin.key.material) : nullptr;
        if (material != nullptr && material->polyte.Get() != nullptr &&
            material->polyte->hasShadow) {
            plan.binColumns[bin.number] = plan.columns++;
        }
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::PreparePolyteShadows(const SceneGpuFrame& frame,
                                               const ShadowFrame& shadows, uint32 groupIndex,
                                               Span<const ShadowCacheMode> modes,
                                               GraphBufferView scene, GraphBufferView sections,
                                               PolyteShadowPlan& plan) noexcept {
    const ShadowViewGroup& group = shadows.groups[groupIndex];
    for (Array<uint32>* const listViews : {&plan.atlasViews, &plan.cacheViews}) {
        if (auto resized = listViews->TryResize(group.shadowCount); !resized) {
            return resized;
        }

        for (uint32& view : *listViews) {
            view = NoPolyteListView;
        }
    }

    Array<PolyteCullView> views(*allocator_);
    Array<PolyteCullCandidate> candidates(*allocator_);
    // 물체가 있으면 view 하나를 만들고 그 번호를 out에 적는다.
    const auto addView = [&](const ShadowViewSetup& setup, Span<const uint32> casters,
                             uint32& out) noexcept -> Result<void> {
        if (casters.IsEmpty()) {
            return Result<void>::Success();
        }

        const uint32 view = static_cast<uint32>(views.Size());
        if (auto pushed = views.TryPushBack(PolyteShadowViewOf(setup)); !pushed) {
            return pushed;
        }

        for (const uint32 caster : casters) {
            if (auto pushed = candidates.TryPushBack(PolyteCullCandidate{caster, view}); !pushed) {
                return pushed;
            }
        }

        out = view;
        return Result<void>::Success();
    };
    for (uint32 index = 0; index < group.shadowCount; ++index) {
        const uint32 shadow = group.firstShadow + index;
        const ShadowViewSetup& setup = shadows.views[shadow];
        const ShadowViewBatches& range = shadows.ranges[shadow];
        if (!setup.placed || range.polyteCount == 0) {
            continue;
        }

        const Span<const uint32> casters =
            shadows.polyteCasters.View().Slice(range.polyteOffset, range.polyteCount);
        const ShadowCacheMode mode = modes.IsEmpty() ? ShadowCacheMode::Uncached : modes[shadow];
        // 캐시를 쓰는 view의 정적 몫은 캐시를 다시 그릴 때만 그린다.
        const uint32 skipped = mode == ShadowCacheMode::Uncached ? 0u : range.polyteStaticCount;
        if (mode == ShadowCacheMode::Refresh) {
            if (auto added = addView(setup, casters.Left(skipped), plan.cacheViews[index]);
                !added) {
                return added;
            }
        }

        if (auto added = addView(setup, casters.Slice(skipped, casters.Size() - skipped),
                                 plan.atlasViews[index]);
            !added) {
            return added;
        }

        if (plan.cacheViews[index] == NoPolyteListView &&
            plan.atlasViews[index] == NoPolyteListView) {
            continue;
        }

        if (auto assigned = AssignPolyteShadowColumns(
                frame.device,
                shadows.polyteBins.View().Slice(range.polyteBinOffset, range.polyteBinCount), plan);
            !assigned) {
            return assigned;
        }
    }

    if (views.IsEmpty()) {
        return Result<void>::Success();
    }

    PolyteListInputs inputs;
    inputs.meshes = polyte_.Binding();
    inputs.scene = scene;
    inputs.sections = sections;
    inputs.candidates = candidates.View();
    inputs.views = views.View();
    inputs.binColumns = plan.binColumns.View();
    inputs.columns = plan.columns;
    // 묶음 0만 캐시를 쓴다. 넘친 결과가 캐시에 남지 않게 그 카운터를 꼭 읽는다.
    inputs.mustCount = !modes.IsEmpty();
    auto lists = polyteShadowLists_.AddLists(
        frame, PolyteShadowSettingsOf(renderer_->Polyte().Settings(), renderer_->ShadowConfig()),
        inputs);
    if (!lists) {
        return Result<void>::Failure(lists.Error());
    }

    plan.lists = lists.Value();
    return Result<void>::Success();
}

Result<void> RendererGpu::RecordPolyteShadowBins(
    const SceneGpuFrame& frame, const PolyteShadowPassInputs& inputs, const PolyteShadowTile& tile,
    GraphPassAccesses& accesses, Array<ImportedTexture>& importedTextures,
    Array<GraphTexture>& declared, Span<const polyte_bins::Draw>& out) noexcept {
    const ShadowViewBatches& range = inputs.shadows->ranges[tile.shadow];
    const PolyteShadowPlan& plan = *inputs.plan;
    auto draws = frame.graph.Arena().TryNewArray<polyte_bins::Draw>(range.polyteBinCount);
    if (!draws) {
        return Result<void>::Failure(draws.Error());
    }

    const graphics::PipelineDesc state =
        polyte_shadow_pass::StateOf(sizeof(MeshDrawConstants), PolyteMeshPassBindingNames());
    usize count = 0;
    for (const PolyteShadingBin& bin :
         inputs.shadows->polyteBins.View().Slice(range.polyteBinOffset, range.polyteBinCount)) {
        const uint32 column = plan.binColumns[bin.number];
        MaterialGpu* const material =
            column != 0 ? PrepareMaterial(frame.device, bin.key.material) : nullptr;
        if (material == nullptr) {
            continue;
        }

        polyte_bins::Draw& draw = draws.Value()[count];
        if (RecordPolyteBinDraw(frame, bin, *material, material->polyte->shadow, state, accesses,
                                importedTextures, declared, draw)) {
            polyte_bins::UseListRow(draw, plan.lists.RowOf(tile.listView, column));
            ++count;
        }
    }

    out = Span<const polyte_bins::Draw>(draws.Value().Data(), count);
    return Result<void>::Success();
}

Result<void> RendererGpu::AddPolyteShadowDepth(const SceneGpuFrame& frame,
                                               const PolyteShadowPassInputs& inputs,
                                               GraphPassAccesses& accesses,
                                               Array<ImportedTexture>& importedTextures) noexcept {
    const PolyteListOutput& lists = inputs.plan->lists;
    if (lists.IsEmpty() || inputs.tiles.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!polyteShadowDepth_.IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    RenderGraph& graph = frame.graph;
    GraphicsPipelineRequest request;
    request.set = &frame.shaders;
    request.vertexEntry = polyteShadowVertex_;
    request.pixelEntry = polyteShadowDepth_.entry;
    request.state = polyte_shadow_pass::StateOf(sizeof(PolyteListDrawConstants),
                                                polyte_shadow_pass::FixedBindingNames());
    auto pipeline = frame.cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Polyte shadow depth pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto tiles = graph.Arena().TryNewArray<polyte_shadow_pass::TileRecord>(inputs.tiles.Size());
    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* fixed = graph.AllocateParameters<PolyteListDrawParameters>();
    auto* materials = graph.AllocateParameters<PolyteClusterListParameters>();
    if (!tiles || !failures || fixed == nullptr || materials == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<GraphTexture> declared(*allocator_);
    for (usize index = 0; index < inputs.tiles.Size(); ++index) {
        const PolyteShadowTile& tile = inputs.tiles[index];
        polyte_shadow_pass::TileRecord& record = tiles.Value()[index];
        record.bindings = tile.bindings;
        record.viewport = tile.viewport;
        record.scissor = tile.scissor;
        record.fixedRow = lists.RowOf(tile.listView, 0);
        if (auto recorded = RecordPolyteShadowBins(frame, inputs, tile, accesses, importedTextures,
                                                   declared, record.materials);
            !recorded) {
            return recorded;
        }
    }

    radia_lighting::GraphViews views(graph);
    fixed->polyteScene.view = lists.culled.scene;
    fixed->polytePages.view = polyte_.Binding()->pages;
    fixed->polyteSections.view = inputs.sections;
    fixed->polyteVisibleRead.view = views.Read(lists.culled.visible);
    fixed->polyteBinStateRead.view = views.Read(lists.clusters.bins);
    fixed->polyteBinRemap.view = lists.binRemap;
    if (auto status = views.Status(); !status) {
        return status;
    }

    materials->polytePages.view = fixed->polytePages.view;
    materials->polyteVisibleRead.view = fixed->polyteVisibleRead.view;
    materials->polyteBinStateRead.view = fixed->polyteBinStateRead.view;
    materials->polyteSections.view = fixed->polyteSections.view;
    // 고정 기능 칸의 자원이 머티리얼 칸의 자원을 모두 담는다.
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<PolyteListDrawParameters>(), fixed, nullptr);
        !collected) {
        return collected;
    }

    GraphDepthTarget target;
    target.texture = inputs.target;
    target.depthLoad = GraphLoadAction::Load;
    accesses.DepthTarget(target).Buffer(lists.clusters.arguments,
                                        graphics::ResourceAccess::IndirectArgs);
    polyte_shadow_pass::PassRecord record;
    record.tiles =
        Span<const polyte_shadow_pass::TileRecord>(tiles.Value().Data(), inputs.tiles.Size());
    record.pipeline = pipeline.Value();
    record.slotMap = &polyteShadowDepth_.slotMap;
    record.resourceMap = polyteShadowDepth_.resourceMap.Get();
    record.fixed = fixed;
    record.lists = materials;
    record.parameters = inputs.parameters;
    record.arguments = lists.clusters.arguments;
    record.failures = failures.Value();
    auto added =
        graph.AddPass(polyte_shadow_pass::PassName, GraphPassKind::Raster, GraphPassFlags::None,
                      accesses, [record](GraphPassContext& context) noexcept {
                          polyte_shadow_pass::Execute(context, record);
                      });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
