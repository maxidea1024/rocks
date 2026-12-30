#include <Renderer/RendererGpu.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteListGpu.h>
#include <Renderer/PolyteShadingGpu.h>
#include <Renderer/RadiaSurfaceGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <Shared/VirtualShadowLayout.h>

#include "EngineComputeDispatch.h"
#include "PolyteBinDraws.h"
#include "RadiaLightingPasses.h"

// 고른 Polyte cluster를 대상에 바로 그리는 pass다(Docs/Design/Polyte 5.8절). 그림자, custom depth,
// 집기, 선택, Radia 카드가 함께 쓴다. 보통 메시의 같은 pass 뒤에 같은 대상에 이어 그린다.
namespace rocks::render {

namespace polyte_list_pass {

// 머티리얼 셰이더를 쓰지 않는 칸의 셰이더다. 차례는 고정 기능, voxel이다
// (RendererGpu::PolyteListVoxelColumn).
constexpr usize ColumnCount = 2;

struct ColumnShaders {
    const shader::ShaderTypeName* vertexType;
    const shader::ShaderTypeName* pixelType;
};

// pass마다의 이름, 그 셰이더, 색 대상의 형식이다. 차례는 PolyteListPass와 같다.
struct PassInfo {
    const char* name;
    // 비었으면 모든 섹션을 머티리얼 셰이더로 그린다(5.8.4절).
    Span<const ColumnShaders> columns;
    Span<const graphics::PixelFormat> colorFormats;
};

// 집기는 인스턴스와 섹션의 대상 둘에 쓴다(Docs/Design/Renderer 49.10절).
const graphics::PixelFormat HitProxyFormats[] = {RendererHitProxyFormat, RendererHitProxyFormat};

const ColumnShaders ShadowColumns[] = {{&PolyteShadowDepthVertexType, &PolyteShadowDepthPixelType},
                                       {&PolyteVoxelShadowVertexType, &PolyteVoxelShadowPixelType}};
const ColumnShaders CustomDepthColumns[] = {
    {&PolyteViewDepthVertexType, &PolyteViewDepthPixelType},
    {&PolyteVoxelViewDepthVertexType, &PolyteVoxelViewDepthPixelType}};
const ColumnShaders HitProxyColumns[] = {
    {&PolyteViewDepthVertexType, &PolyteHitProxyPixelType},
    {&PolyteVoxelViewDepthVertexType, &PolyteVoxelHitProxyPixelType}};
const ColumnShaders EditorSelectionColumns[] = {
    {&PolyteViewDepthVertexType, &PolyteEditorSelectionPixelType},
    {&PolyteVoxelViewDepthVertexType, &PolyteVoxelEditorSelectionPixelType}};

const PassInfo Infos[] = {
    {"shadow depth", ShadowColumns, {}},
    {"custom depth", CustomDepthColumns, {}},
    {"hit proxy", HitProxyColumns, Span<const graphics::PixelFormat>(HitProxyFormats, 2)},
    {"editor selection", EditorSelectionColumns,
     Span<const graphics::PixelFormat>(&RendererEditorSelectionFormat, 1)},
    {"Radia card capture", Span<const ColumnShaders>(),
     Span<const graphics::PixelFormat>(RadiaCaptureColorFormats, RadiaCaptureColorCount)}};

TraceScopeName PassNames[] = {
    TraceScopeName("Renderer.PolyteShadowDepth"), TraceScopeName("Renderer.PolyteCustomDepth"),
    TraceScopeName("Renderer.PolyteHitProxy"), TraceScopeName("Renderer.PolyteEditorSelection"),
    TraceScopeName("Renderer.PolyteRadiaCards")};

graphics::PipelineBindingNames FixedBindingNames() noexcept {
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

// 머티리얼 셰이더를 쓰지 않는 칸 하나의 그리기다. shader가 null이면 그 칸이 없다.
struct ColumnRecord {
    const FullscreenPixelShader* shader = nullptr;
    graphics::PipelineHandle pipeline;
    uint32 row = 0;
};

// 목록의 view 하나의 그리기다(그래프 arena).
struct TileRecord {
    const SharedConstantBindings* bindings = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    uint32 stencilReference = 0;
    ColumnRecord columns[ColumnCount];
    // 머티리얼 칸의 그리기다.
    Span<const polyte_bins::Draw> materials;
};

struct PassRecord {
    Span<const TileRecord> tiles;
    const char* name = "";
    const PolyteListDrawParameters* fixed = nullptr;
    const PolyteClusterListParameters* lists = nullptr;
    const MeshPassParameters* parameters = nullptr;
    GraphBuffer arguments;
    // 변위 머티리얼 칸의 것이다(없으면 null).
    GraphBuffer displacedArguments;
    uint32* failures = nullptr;
};

void DrawColumn(GraphPassContext& pass, const PassRecord& record, const TileRecord& tile,
                const ColumnRecord& column) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(column.pipeline);
    PolyteListDrawConstants constants{};
    constants.polyteListDrawControl =
        shader::ShaderUint4{column.row, static_cast<uint32>(tile.viewport.width),
                            static_cast<uint32>(tile.viewport.height), 0u};
    if (tile.bindings->Apply(commands, column.shader->slotMap) &&
        pass.SetParameters(*column.shader->resourceMap, record.fixed) &&
        commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
        commands.DrawIndirect(pass.Buffer(record.arguments),
                              PolyteShadingGpu::ArgumentOffset(column.row));
    } else if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
        Log::Error(LogRenderer,
                   "Polyte {Pass} could not bind its constants or resources; Polyte meshes are "
                   "missing from it",
                   StringView(record.name));
    }
}

void Execute(GraphPassContext& pass, const PassRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    for (const TileRecord& tile : record.tiles) {
        commands.SetViewport(tile.viewport);
        commands.SetScissor(tile.scissor);
        commands.SetStencilReference(tile.stencilReference);
        for (const ColumnRecord& column : tile.columns) {
            if (column.shader != nullptr) {
                DrawColumn(pass, record, tile, column);
            }
        }

        if (tile.materials.IsEmpty()) {
            continue;
        }

        polyte_bins::PassRecord<PolyteClusterListParameters> materials{tile.materials,
                                                                       *tile.bindings};
        materials.parameters = record.parameters;
        materials.polyte = record.lists;
        materials.arguments = record.arguments;
        materials.displacedArguments = record.displacedArguments;
        materials.viewport = tile.viewport;
        materials.scissor = tile.scissor;
        materials.passName = StringView(record.name);
        polyte_bins::Execute(pass, materials);
    }
}

// 그림자의 머티리얼 셰이더는 가상 그림자의 풀에도 그린다(Docs/Design/VirtualShadows 5.6절). atlas에
// 그릴 때는 풀을 읽고 쓰지 않지만 자리를 비워 둘 수 없으므로 작은 것을 묶는다.
Result<void> BindEmptyShadowPool(RenderGraph& graph, PolyteClusterListParameters& parameters,
                                 GraphPassAccesses& accesses) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = 1;
    desc.height = 1;
    desc.arraySize = virtual_shadow_layout::VirtualShadowPoolLayers;
    desc.format = graphics::PixelFormat::R32Uint;
    desc.usage = graphics::TextureUsage::Storage;
    graphics::TextureViewDesc viewDesc;
    viewDesc.dimension = graphics::TextureViewDimension::Texture2DArray;
    viewDesc.mipCount = 1;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    const auto words =
        engine_compute::UploadRawBuffer(graph, Span<const uint8>(), "NoVirtualShadowMaps");
    const auto texture = graph.CreateTexture(desc, "NoVirtualShadowDepths");
    const auto depths = texture ? graph.CreateTextureView(texture.Value(), viewDesc)
                                : Result<GraphTextureView>::Failure(texture.Error());
    if (!words || !depths) {
        return Result<void>::Failure(!words ? words.Error() : depths.Error());
    }

    parameters.virtualShadowMaps.view = words.Value();
    parameters.virtualShadowTable.view = words.Value();
    parameters.virtualShadowDepths.view = depths.Value();
    accesses.BufferView(words.Value(), graphics::ResourceAccess::SrvGraphics)
        .TextureView(depths.Value(), graphics::ResourceAccess::UavGraphics);
    return Result<void>::Success();
}

} // namespace polyte_list_pass

graphics::PipelineDesc RendererGpu::PolyteListPipelineState(
    PolyteListPass pass, const PolyteListTile& tile, uint32 drawConstantBytes,
    const graphics::PipelineBindingNames& bindings) const noexcept {
    const Span<const graphics::PixelFormat> colors =
        polyte_list_pass::Infos[static_cast<usize>(pass)].colorFormats;
    graphics::PipelineDesc state;
    state.topology = graphics::PrimitiveTopology::TriangleList;
    state.colorTargetCount = static_cast<uint32>(colors.Size());
    for (usize index = 0; index < colors.Size(); ++index) {
        state.colorFormats[index] = colors[index];
    }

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
    static_assert(polyte_list_pass::ColumnCount == PolyteListColumnCount);
    for (auto& columns : polyteListPixels_) {
        for (FullscreenPixelShader& pixel : columns) {
            pixel = FullscreenPixelShader{};
        }
    }

    for (PolyteListGpu* const lists : {&polyteShadowLists_, &polyteViewLists_, &polyteCardLists_}) {
        if (auto opened = lists->Open(shaders); !opened) {
            return opened;
        }
    }

    for (usize pass = 0; pass < PolyteListPassCount; ++pass) {
        const polyte_list_pass::PassInfo& info = polyte_list_pass::Infos[pass];
        for (usize column = 0; column < info.columns.Size(); ++column) {
            const polyte_list_pass::ColumnShaders& types = info.columns[column];
            auto vertex = shaders.FindEntry(types.vertexType->hash, shader::NoVertexInputType);
            auto pixel = shaders.FindEntry(types.pixelType->hash, shader::NoVertexInputType);
            if (!vertex || !pixel) {
                return Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error());
            }

            polyteListVertices_[pass][column] = vertex.Value();
            if (auto opened = OpenFullscreenPixelShader(
                    *allocator_, shaders, slots, vertex.Value(), pixel.Value(),
                    shader::ShaderParameterLayoutOf<PolyteListDrawParameters>(),
                    polyte_list_pass::FixedBindingNames(), info.name,
                    polyteListPixels_[pass][column]);
                !opened) {
                return opened;
            }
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
    case PolyteListPass::RadiaCard:
        return material.radia;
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
            // Radia 카드는 표면을 밀지 않는다(9.5절).
            if (pass != PolyteListPass::RadiaCard) {
                if (auto pushed =
                        AppendPolyteDisplacedColumn(bin.key.material, plan.columns, plan.displaced);
                    !pushed) {
                    return pushed;
                }
            }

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
            draw.displaced =
                inputs.pass != PolyteListPass::RadiaCard && IsPolyteDisplaced(bin.key.material);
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
    // voxel 칸은 voxel을 가진 메시가 있을 때만 있다.
    const usize columnCount = math::Min(
        info.columns.Size(), lists.hasVoxelColumn ? PolyteListColumnCount : PolyteListVoxelColumn);
    for (usize column = 0; column < columnCount; ++column) {
        if (!polyteListPixels_[pass][column].IsOpen()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    if (inputs.colors.Size() != info.colorFormats.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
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
    Array<GraphTexture> declared(*allocator_);
    bool drawsMaterials = false;
    for (usize index = 0; index < inputs.tiles.Size(); ++index) {
        const PolyteListTile& tile = inputs.tiles[index];
        polyte_list_pass::TileRecord& record = tiles.Value()[index];
        for (usize column = 0; column < columnCount; ++column) {
            const FullscreenPixelShader& shader = polyteListPixels_[pass][column];
            request.vertexEntry = polyteListVertices_[pass][column];
            request.pixelEntry = shader.entry;
            request.state =
                PolyteListPipelineState(inputs.pass, tile, sizeof(PolyteListDrawConstants),
                                        polyte_list_pass::FixedBindingNames());
            auto pipeline = frame.cache.FindOrCreate(request);
            if (!pipeline) {
                Log::Error(LogRenderer, "Polyte {Pass} pipeline could not be created: {Error}",
                           StringView(info.name), ErrorCodeName(pipeline.Error()));
                return Result<void>::Failure(pipeline.Error());
            }

            record.columns[column] = {&shader, pipeline.Value(),
                                      column == PolyteListVoxelColumn
                                          ? lists.VoxelRowOf(tile.listView)
                                          : lists.RowOf(tile.listView, 0)};
        }

        record.bindings = tile.bindings;
        record.viewport = tile.viewport;
        record.scissor = tile.scissor;
        record.stencilReference = tile.stencilReference;
        if (auto recorded = RecordPolyteListBins(frame, inputs, tile, accesses, importedTextures,
                                                 declared, record.materials);
            !recorded) {
            return recorded;
        }

        drawsMaterials = drawsMaterials || !record.materials.IsEmpty();
    }

    radia_lighting::GraphViews views(graph);
    fixed->polyteScene.view = lists.culled.scene;
    fixed->polyteSkin.view = lists.culled.skin;
    fixed->polyteAttachments.view = lists.culled.attachments;
    fixed->polyteInstanceCustomData.view = lists.culled.instanceCustomData;
    fixed->polytePages.view = polyte_.Binding()->pages;
    fixed->polyteSections.view = inputs.sections;
    fixed->polyteVisibleRead.view = views.Read(lists.culled.visible);
    fixed->polyteBinStateRead.view = views.Read(lists.clusters.bins);
    fixed->polyteBinRemap.view = lists.binRemap;
    const PolyteTessellationOutput& displaced = lists.clusters.displaced;
    if (!displaced.IsEmpty()) {
        materials->polyteTessellationRead.view = views.Read(displaced.tessellation);
        materials->polyteDisplacement.view = displaced.displacement;
    }

    if (auto status = views.Status(); !status) {
        return status;
    }

    materials->polytePages.view = fixed->polytePages.view;
    materials->polyteAttachments.view = fixed->polyteAttachments.view;
    materials->polyteVisibleRead.view = fixed->polyteVisibleRead.view;
    materials->polyteBinStateRead.view = fixed->polyteBinStateRead.view;
    materials->polyteSections.view = fixed->polyteSections.view;
    // 고정 기능 칸과 voxel 칸의 자원이 변위 말고는 머티리얼 칸의 자원을 모두 담는다.
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<PolyteListDrawParameters>(), fixed, nullptr);
        !collected) {
        return collected;
    }

    if (!displaced.IsEmpty()) {
        accesses
            .BufferView(materials->polyteTessellationRead.view,
                        graphics::ResourceAccess::SrvGraphics)
            .BufferView(materials->polyteDisplacement.view, graphics::ResourceAccess::SrvGraphics)
            .Buffer(displaced.arguments, graphics::ResourceAccess::IndirectArgs);
    }

    if (drawsMaterials && inputs.pass == PolyteListPass::Shadow &&
        frame.device.Caps().features.pixelStores) {
        if (auto bound = polyte_list_pass::BindEmptyShadowPool(graph, *materials, accesses);
            !bound) {
            return bound;
        }
    }

    for (const GraphTexture target : inputs.colors) {
        GraphColorTarget color;
        color.texture = target;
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
    record.fixed = fixed;
    record.lists = materials;
    record.parameters = inputs.parameters;
    record.arguments = lists.clusters.arguments;
    record.displacedArguments = displaced.arguments;
    record.failures = failures.Value();
    auto added =
        graph.AddPass(polyte_list_pass::PassNames[pass], GraphPassKind::Raster,
                      GraphPassFlags::None, accesses, [record](GraphPassContext& context) noexcept {
                          polyte_list_pass::Execute(context, record);
                      });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
