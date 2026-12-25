#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteListGpu.h>
#include <Renderer/PolyteShadingGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>

#include "PolyteBinDraws.h"
#include "RadiaLightingPasses.h"

// 고른 Polyte cluster를 대상에 바로 그리는 pass다(Docs/Design/Polyte 5.8절). 그림자, custom depth,
// 집기, 선택이 함께 쓴다. 보통 메시의 같은 pass 뒤에 같은 대상에 이어 그린다.
namespace rocks::render {

namespace polyte_list_pass {

// pass마다의 이름과 고정 기능 칸의 셰이더다. 차례는 PolyteListPass와 같다.
struct PassInfo {
    const char* name;
    const shader::ShaderTypeName& vertexType;
    const shader::ShaderTypeName& pixelType;
    graphics::PixelFormat colorFormat;
};

const PassInfo Infos[] = {
    {"shadow depth", PolyteShadowDepthVertexType, PolyteShadowDepthPixelType,
     graphics::PixelFormat::Unknown},
    {"custom depth", PolyteViewDepthVertexType, PolyteViewDepthPixelType,
     graphics::PixelFormat::Unknown},
    {"hit proxy", PolyteViewDepthVertexType, PolyteHitProxyPixelType, RendererHitProxyFormat},
    {"editor selection", PolyteViewDepthVertexType, PolyteEditorSelectionPixelType,
     RendererEditorSelectionFormat}};

TraceScopeName PassNames[] = {
    TraceScopeName("Renderer.PolyteShadowDepth"), TraceScopeName("Renderer.PolyteCustomDepth"),
    TraceScopeName("Renderer.PolyteHitProxy"), TraceScopeName("Renderer.PolyteEditorSelection")};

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

// 그림자는 가까운 쪽이 0이다.
graphics::DepthStencilState ShadowDepthState() noexcept {
    graphics::DepthStencilState state;
    state.depthTest = true;
    state.depthWrite = true;
    state.depthCompare = graphics::CompareFunction::LessEqual;
    return state;
}

// 목록의 view 하나의 그리기다(그래프 arena).
struct TileRecord {
    const SharedConstantBindings* bindings = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32 stencilReference = 0;
    // 고정 기능 칸의 줄과, 머티리얼 칸의 그리기다.
    uint32 fixedRow = 0;
    Span<const polyte_bins::Draw> materials;
};

struct PassRecord {
    Span<const TileRecord> tiles;
    const char* name = "";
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
        commands.SetViewport(tile.viewport);
        commands.SetScissor(tile.scissor);
        commands.SetPipeline(tile.pipeline);
        commands.SetStencilReference(tile.stencilReference);
        PolyteListDrawConstants constants{};
        constants.polyteListDrawControl = shader::ShaderUint4{tile.fixedRow, 0u, 0u, 0u};
        if (tile.bindings->Apply(commands, *record.slotMap) &&
            pass.SetParameters(*record.resourceMap, record.fixed) &&
            commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
            commands.DrawIndirect(pass.Buffer(record.arguments),
                                  PolyteShadingGpu::ArgumentOffset(tile.fixedRow));
        } else if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Polyte {Pass} could not bind its constants or resources; Polyte meshes "
                       "are missing from it",
                       StringView(record.name));
        }

        if (tile.materials.IsEmpty()) {
            continue;
        }

        polyte_bins::PassRecord<PolyteClusterListParameters> materials{tile.materials,
                                                                       *tile.bindings};
        materials.parameters = record.parameters;
        materials.polyte = record.lists;
        materials.arguments = record.arguments;
        materials.viewport = tile.viewport;
        materials.scissor = tile.scissor;
        materials.passName = StringView(record.name);
        polyte_bins::Execute(pass, materials);
    }
}

} // namespace polyte_list_pass

graphics::PipelineDesc RendererGpu::PolyteListPipelineState(
    PolyteListPass pass, const PolyteListTile& tile, uint32 drawConstantBytes,
    const graphics::PipelineBindingNames& bindings) const noexcept {
    const graphics::PixelFormat color =
        polyte_list_pass::Infos[static_cast<usize>(pass)].colorFormat;
    graphics::PipelineDesc state;
    state.topology = graphics::PrimitiveTopology::TriangleList;
    state.colorTargetCount = color == graphics::PixelFormat::Unknown ? 0u : 1u;
    state.colorFormats[0] = color;
    state.depthFormat =
        pass == PolyteListPass::Shadow ? RendererShadowAtlasFormat : sceneDepthFormat_;
    state.depthStencil = pass == PolyteListPass::Shadow ? polyte_list_pass::ShadowDepthState()
                         : pass == PolyteListPass::CustomDepth
                             ? CustomDepthStencilState(tile.customStencil)
                             : DepthReadWrite();
    // 버리는 쪽은 섹션마다 PS가 정한다.
    state.raster.cullMode = graphics::CullMode::None;
    state.sampleCount = 1;
    state.drawConstantBytes = drawConstantBytes;
    state.bindings = bindings;
    return state;
}

Result<void> RendererGpu::OpenPolyteLists(ShaderSet& shaders,
                                          const SharedConstantSlotTable& slots) noexcept {
    static_assert(sizeof(polyte_list_pass::Infos) / sizeof(polyte_list_pass::Infos[0]) ==
                  PolyteListPassCount);
    for (FullscreenPixelShader& pixel : polyteListPixels_) {
        pixel = FullscreenPixelShader{};
    }

    if (auto opened = polyteShadowLists_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = polyteViewLists_.Open(shaders); !opened) {
        return opened;
    }

    for (usize pass = 0; pass < PolyteListPassCount; ++pass) {
        const polyte_list_pass::PassInfo& info = polyte_list_pass::Infos[pass];
        auto vertex = shaders.FindEntry(info.vertexType.hash, shader::NoVertexInputType);
        auto pixel = shaders.FindEntry(info.pixelType.hash, shader::NoVertexInputType);
        if (!vertex || !pixel) {
            return Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error());
        }

        polyteListVertices_[pass] = vertex.Value();
        if (auto opened = OpenFullscreenPixelShader(
                *allocator_, shaders, slots, vertex.Value(), pixel.Value(),
                shader::ShaderParameterLayoutOf<PolyteListDrawParameters>(),
                polyte_list_pass::FixedBindingNames(), info.name, polyteListPixels_[pass]);
            !opened) {
            return opened;
        }
    }

    return Result<void>::Success();
}

const RendererGpu::MaterialPassShaders&
RendererGpu::PolyteListShadersOf(PolyteListPass pass, const MaterialGpu& material) noexcept {
    switch (pass) {
    case PolyteListPass::CustomDepth:
        return material.polyteCustomDepth;
    case PolyteListPass::HitProxy:
        return material.hitProxy;
    case PolyteListPass::EditorSelection:
        return material.editorSelection;
    case PolyteListPass::Shadow:
        break;
    }

    return material.shadow;
}

Result<void> RendererGpu::AssignPolyteListColumns(graphics::Device& device, PolyteListPass pass,
                                                  Span<const PolyteShadingBin> bins,
                                                  PolyteListPlan& plan) noexcept {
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
            PolyteListShadersOf(pass, *material->polyte).ready) {
            plan.binColumns[bin.number] = plan.columns++;
        }
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::RecordPolyteListBins(
    const SceneGpuFrame& frame, const PolyteListPassInputs& inputs, const PolyteListTile& tile,
    GraphPassAccesses& accesses, Array<ImportedTexture>& importedTextures,
    Array<GraphTexture>& declared, Span<const polyte_bins::Draw>& out) noexcept {
    const PolyteListPlan& plan = *inputs.plan;
    auto draws = frame.graph.Arena().TryNewArray<polyte_bins::Draw>(tile.bins.Size());
    if (!draws) {
        return Result<void>::Failure(draws.Error());
    }

    const graphics::PipelineDesc state = PolyteListPipelineState(
        inputs.pass, tile, sizeof(MeshDrawConstants), PolyteMeshPassBindingNames());
    usize count = 0;
    for (const PolyteShadingBin& bin : tile.bins) {
        const uint32 column = plan.binColumns[bin.number];
        MaterialGpu* const material =
            column != 0 ? PrepareMaterial(frame.device, bin.key.material) : nullptr;
        if (material == nullptr) {
            continue;
        }

        polyte_bins::Draw& draw = draws.Value()[count];
        if (RecordPolyteBinDraw(frame, bin, *material,
                                PolyteListShadersOf(inputs.pass, *material->polyte), state,
                                accesses, importedTextures, declared, draw)) {
            polyte_bins::UseListRow(draw, plan.lists.RowOf(tile.listView, column));
            ++count;
        }
    }

    out = Span<const polyte_bins::Draw>(draws.Value().Data(), count);
    return Result<void>::Success();
}

Result<void> RendererGpu::AddPolyteListPass(const SceneGpuFrame& frame,
                                            const PolyteListPassInputs& inputs,
                                            GraphPassAccesses& accesses,
                                            Array<ImportedTexture>& importedTextures) noexcept {
    const PolyteListOutput& lists = inputs.plan->lists;
    if (lists.IsEmpty() || inputs.tiles.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize pass = static_cast<usize>(inputs.pass);
    const polyte_list_pass::PassInfo& info = polyte_list_pass::Infos[pass];
    const FullscreenPixelShader& pixel = polyteListPixels_[pass];
    if (!pixel.IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    RenderGraph& graph = frame.graph;
    auto tiles = graph.Arena().TryNewArray<polyte_list_pass::TileRecord>(inputs.tiles.Size());
    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* fixed = graph.AllocateParameters<PolyteListDrawParameters>();
    auto* materials = graph.AllocateParameters<PolyteClusterListParameters>();
    if (!tiles || !failures || fixed == nullptr || materials == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphicsPipelineRequest request;
    request.set = &frame.shaders;
    request.vertexEntry = polyteListVertices_[pass];
    request.pixelEntry = pixel.entry;
    Array<GraphTexture> declared(*allocator_);
    for (usize index = 0; index < inputs.tiles.Size(); ++index) {
        const PolyteListTile& tile = inputs.tiles[index];
        request.state = PolyteListPipelineState(inputs.pass, tile, sizeof(PolyteListDrawConstants),
                                                polyte_list_pass::FixedBindingNames());
        auto pipeline = frame.cache.FindOrCreate(request);
        if (!pipeline) {
            Log::Error(LogRenderer, "Polyte {Pass} pipeline could not be created: {Error}",
                       StringView(info.name), ErrorCodeName(pipeline.Error()));
            return Result<void>::Failure(pipeline.Error());
        }

        polyte_list_pass::TileRecord& record = tiles.Value()[index];
        record.bindings = tile.bindings;
        record.viewport = tile.viewport;
        record.scissor = tile.scissor;
        record.pipeline = pipeline.Value();
        record.stencilReference = tile.stencilReference;
        record.fixedRow = lists.RowOf(tile.listView, 0);
        if (auto recorded = RecordPolyteListBins(frame, inputs, tile, accesses, importedTextures,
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

    if (info.colorFormat != graphics::PixelFormat::Unknown) {
        GraphColorTarget color;
        color.texture = inputs.color;
        color.load = GraphLoadAction::Load;
        accesses.ColorTarget(color);
    }

    GraphDepthTarget depth;
    depth.texture = inputs.depth;
    depth.depthLoad = GraphLoadAction::Load;
    depth.stencilLoad = GraphLoadAction::Load;
    accesses.DepthTarget(depth).Buffer(lists.clusters.arguments,
                                       graphics::ResourceAccess::IndirectArgs);
    polyte_list_pass::PassRecord record;
    record.tiles =
        Span<const polyte_list_pass::TileRecord>(tiles.Value().Data(), inputs.tiles.Size());
    record.name = info.name;
    record.slotMap = &pixel.slotMap;
    record.resourceMap = pixel.resourceMap.Get();
    record.fixed = fixed;
    record.lists = materials;
    record.parameters = inputs.parameters;
    record.arguments = lists.clusters.arguments;
    record.failures = failures.Value();
    auto added =
        graph.AddPass(polyte_list_pass::PassNames[pass], GraphPassKind::Raster,
                      GraphPassFlags::None, accesses, [record](GraphPassContext& context) noexcept {
                          polyte_list_pass::Execute(context, record);
                      });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
