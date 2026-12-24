#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LayeredSurfaceTargets.h>
#include <Renderer/PolyteShadingGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "RadiaLightingPasses.h"
#include "RendererMaterialDraw.h"

namespace rocks::render {

namespace polyte_base_pass {

TraceScopeName PassName("Renderer.BasePass.Polyte");

// bin 하나의 그리기다(그래프 arena).
struct BinDraw {
    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    const ShaderResourceMap* polyteMap = nullptr;
    MeshDrawConstants constants;
    uint64 argumentOffset = 0;
};

struct PassRecord {
    Span<const BinDraw> draws;
    SharedConstantBindings bindings;
    const MeshPassParameters* parameters = nullptr;
    const PolyteSurfaceParameters* polyte = nullptr;
    GraphBuffer arguments;
    GraphTextureView layeredStorage;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
};

void Execute(GraphPassContext& pass, const PassRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    bool reported = false;
    for (const BinDraw& draw : record.draws) {
        commands.SetPipeline(draw.pipeline);
        const MaterialDraw& material = *draw.material;
        if (!record.bindings.Apply(commands, material.slotMap) ||
            !pass.SetParameters(*material.resourceMap, record.parameters) ||
            !pass.SetParameters(*draw.polyteMap, record.polyte) || !BindMaterial(pass, material)) {
            if (!reported) {
                Log::Error(LogRenderer, "Renderer Polyte base pass could not bind its constants or "
                                        "scene resources; the draw is skipped");
                reported = true;
            }

            continue;
        }

        if (!record.layeredStorage.IsNull()) {
            commands.SetWritableTexture(0, pass.View(record.layeredStorage));
        }

        (void)commands.SetDrawConstants(graphics::DrawConstantBytes(draw.constants));
        commands.DrawIndirect(pass.Buffer(record.arguments), draw.argumentOffset);
    }
}

// 보통 메시의 묶음이 받는 값과 같다(ExecuteMeshPass). 셰이더는 메시의 UV 수를 page에서 읽는다.
MeshDrawConstants DrawConstantsOf(const PolyteShadingBin& bin) noexcept {
    const BasePassDrawState& state = bin.key.state;
    MeshDrawConstants constants{};
    constants.texCoordCount = RenderMeshMaxTexCoords;
    constants.drawFlags = (state.receivesDecals ? MeshDrawFlagReceivesDecals : 0u) |
                          (state.castContactShadow ? MeshDrawFlagCastContactShadow : 0u) |
                          (state.alphaHoldout ? MeshDrawFlagAlphaHoldout : 0u) |
                          (state.selfShadowOnly ? MeshDrawFlagSelfShadowOnly : 0u);
    constants.vertexInputRecord = bin.number;
    return constants;
}

// 머티리얼 깊이가 bin의 값과 같은 픽셀만 칠한다. 쓰는 대상은 보통 메시의 base pass와 같다.
void SetFixedState(graphics::PipelineDesc& state) noexcept {
    state.depthFormat = PolyteMaterialDepthFormat;
    state.depthStencil.depthTest = true;
    state.depthStencil.depthWrite = false;
    state.depthStencil.depthCompare = graphics::CompareFunction::Equal;
    state.raster.cullMode = graphics::CullMode::None;
    state.sampleCount = 1;
    state.drawConstantBytes = sizeof(MeshDrawConstants);
    state.bindings = PolyteMeshPassBindingNames();
}

} // namespace polyte_base_pass

const char* RendererGpu::PreparePolytePasses(graphics::Device& device, const RenderMaterial& found,
                                             uint32 textureCount, uint32 renderPaths,
                                             MaterialGpu& target) noexcept {
    const uint64 input = PolyteVertexInputName.hash;
    const auto open = [&](const shader::ShaderTypeName& vertexType,
                          const shader::ShaderTypeName& pixelType,
                          MaterialPassShaders& out) noexcept -> const char* {
        auto vertex = project_->FindMaterialEntry(found.bundleId, vertexType.hash, input);
        auto pixel = project_->FindMaterialEntry(found.bundleId, pixelType.hash, input);
        if (!vertex || !pixel) {
            return "Polyte base pass shaders are missing from the project shader set";
        }

        const bool opened = OpenMaterialPass(*project_, vertex.Value(), *project_, pixel.Value(),
                                             textureCount, out, true)
                                .IsOk();
        return opened ? nullptr : "Polyte base pass binding maps could not be built";
    };

    // 두 저장의 조건은 보통 메시의 것과 같다(PrepareMaterial).
    if ((renderPaths & shader::ShaderRenderPathDeferredLayered) != 0 &&
        device.Caps().features.pixelStores) {
        if (const char* reason =
                open(LayeredGBufferVertexType, LayeredGBufferPixelType, target.layeredGBuffer)) {
            return reason;
        }
    }

    if ((renderPaths & shader::ShaderRenderPathDeferred) != 0) {
        target.gbufferUnsupported =
            !GBufferPassFitsFormat(found.traits, project_->Library().Facts());
        if (!target.gbufferUnsupported) {
            return open(GBufferVertexType, GBufferPixelType, target.gbuffer);
        }
    }

    return nullptr;
}

Result<void> RendererGpu::AddPolyteBasePass(const SceneGpuFrame& frame,
                                            const PolyteBasePassInputs& inputs,
                                            GraphPassAccesses& accesses,
                                            Array<ImportedTexture>& importedTextures) noexcept {
    namespace pass = polyte_base_pass;
    RenderGraph& graph = frame.graph;
    auto tiles = polyteViews_.AddShadingTiles(frame, *inputs.view, *inputs.drawn, inputs.bins,
                                              inputs.bufferSize);
    if (!tiles) {
        return Result<void>::Failure(tiles.Error());
    }

    if (tiles.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    auto draws = graph.Arena().TryNewArray<pass::BinDraw>(inputs.bins.Size());
    auto* polyte = graph.AllocateParameters<PolyteSurfaceParameters>();
    if (!draws || polyte == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const bool layered = !inputs.layeredStorage.IsNull();
    const graphics::DeviceFeatures& features = frame.device.Caps().features;
    Array<GraphTexture> declared(*allocator_);
    usize drawCount = 0;
    for (const PolyteShadingBin& bin : inputs.bins) {
        // 준비 실패는 PrepareMaterial이 revision마다 한 번 알린다. Polyte 셰이더가 없는 머티리얼의
        // 섹션은 PolyteSectionTable이 Polyte로 그리지 않는다.
        MaterialGpu* const material = PrepareMaterial(frame.device, bin.key.material);
        if (material == nullptr || material->polyte.Get() == nullptr) {
            continue;
        }

        const MaterialPassShaders& shaders =
            layered ? material->polyte->layeredGBuffer : material->polyte->gbuffer;
        const uint8 failure =
            layered ? uint8{0} : GBufferDrawFailure(*material->polyte, inputs.gbufferD, features);
        if (failure != 0) {
            ReportGBufferDrawFailure(*material, failure);
            continue;
        }

        if (!shaders.ready) {
            continue;
        }

        GraphicsPipelineRequest request;
        request.set = shaders.vertexSet;
        request.vertexEntry = shaders.vertexEntry;
        request.pixelSet = shaders.pixelSet;
        request.pixelEntry = shaders.pixelEntry;
        pass::SetFixedState(request.state);
        if (layered) {
            SetLayeredBasePassColorTargets(request.state);
            request.state.bindings.writableTextures[0] = LayeredStorageName;
        } else {
            SetBasePassColorTargets(request.state, true, inputs.gbufferD, WritesGBufferD(shaders));
        }

        auto pipeline = frame.cache.FindOrCreate(request);
        auto bound = pipeline ? RecordMaterialDraw(frame.device, frame.handles, graph, *material,
                                                   shaders, accesses, importedTextures, declared)
                              : Result<const MaterialDraw*>::Failure(pipeline.Error());
        if (!bound) {
            if (!material->recordFailureReported) {
                Log::Error(LogRenderer,
                           "Render material {Index}:{Generation} Polyte draw could not be recorded "
                           "({Error}{Link}); its pixels are not shaded",
                           bin.key.material.slot.index, bin.key.material.slot.generation,
                           ErrorCodeName(bound.Error()), frame.cache.LastLinkFailure());
                material->recordFailureReported = true;
            }

            continue;
        }

        pass::BinDraw& draw = draws.Value()[drawCount++];
        draw.pipeline = pipeline.Value();
        draw.material = bound.Value();
        draw.polyteMap = shaders.polyteMap.Get();
        draw.constants = pass::DrawConstantsOf(bin);
        draw.argumentOffset = PolyteShadingGpu::ArgumentOffset(bin.number);
    }

    if (drawCount == 0) {
        return Result<void>::Success();
    }

    radia_lighting::GraphViews views(graph);
    polyte->polytePages.view = inputs.view->meshes->pages;
    polyte->polyteVisibleRead.view = views.Read(inputs.drawn->culled.visible);
    polyte->polyteBinStateRead.view = views.Read(tiles.Value().state);
    polyte->polyteTileListRead.view = views.Read(tiles.Value().tiles);
    polyte->polyteVisibilityRead.view = views.Read(inputs.drawn->visibility.texture);
    if (auto status = views.Status(); !status) {
        return status;
    }

    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<PolyteSurfaceParameters>(), polyte, nullptr);
        !collected) {
        return collected;
    }

    for (const GraphColorTarget& target : inputs.targets) {
        accesses.ColorTarget(target);
    }

    if (layered) {
        accesses.TextureView(inputs.layeredStorage, graphics::ResourceAccess::UavGraphics);
    }

    GraphDepthTarget depth;
    depth.texture = tiles.Value().materialDepth;
    depth.depthLoad = GraphLoadAction::Load;
    depth.readOnly = true;
    accesses.DepthTarget(depth).Buffer(tiles.Value().arguments,
                                       graphics::ResourceAccess::IndirectArgs);
    const pass::PassRecord record{Span<const pass::BinDraw>(draws.Value().Data(), drawCount),
                                  *inputs.bindings,
                                  inputs.parameters,
                                  polyte,
                                  tiles.Value().arguments,
                                  inputs.layeredStorage,
                                  inputs.viewport,
                                  inputs.scissor};
    auto added = graph.AddPass(pass::PassName, GraphPassKind::Raster, GraphPassFlags::None,
                               accesses, [record](GraphPassContext& context) noexcept {
                                   polyte_base_pass::Execute(context, record);
                               });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
