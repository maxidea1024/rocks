#include "PolyteBinDraws.h"

#include <Core/Memory/Allocator.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteShadingGpu.h>
#include <Renderer/PolyteViewGpu.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>

#include "RadiaLightingPasses.h"

namespace rocks::render::polyte_bins {

void UseListRow(Draw& draw, uint32 row) noexcept {
    draw.constants.instanceListOffset = row;
    draw.argumentOffset = PolyteShadingGpu::ArgumentOffset(row);
}

graphics::PipelineDesc TilePassState() noexcept {
    graphics::PipelineDesc state;
    state.depthFormat = PolyteMaterialDepthFormat;
    state.depthStencil.depthTest = true;
    state.depthStencil.depthWrite = false;
    state.depthStencil.depthCompare = graphics::CompareFunction::Equal;
    state.raster.cullMode = graphics::CullMode::None;
    state.sampleCount = 1;
    state.drawConstantBytes = sizeof(MeshDrawConstants);
    state.bindings = PolyteMeshPassBindingNames();
    return state;
}

Result<void> AddTilePass(RenderGraph& graph, TraceScopeName& scope, const TilePassInputs& inputs,
                         const TilePassTargets& targets, Span<const Draw> draws,
                         GraphPassAccesses& accesses) noexcept {
    auto* polyte = graph.AllocateParameters<PolyteSurfaceParameters>();
    if (polyte == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    polyte->polytePages.view = inputs.view->meshes->pages;
    polyte->polyteAttachments.view = inputs.view->meshes->attachments;
    polyte->polyteVisibleRead.view = views.Read(inputs.drawn->culled.visible);
    polyte->polyteBinStateRead.view = views.Read(inputs.tiles->state);
    polyte->polyteTileListRead.view = views.Read(inputs.tiles->tiles);
    polyte->polyteSections.view = inputs.view->sections;
    polyte->polyteBlueNoise.view = views.Read(inputs.blueNoise);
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

    for (const GraphColorTarget& target : targets.colors) {
        accesses.ColorTarget(target);
    }

    if (!targets.layeredStorage.IsNull()) {
        accesses.TextureView(targets.layeredStorage, graphics::ResourceAccess::UavGraphics);
    }

    GraphDepthTarget depth;
    depth.texture = inputs.tiles->materialDepth;
    depth.depthLoad = GraphLoadAction::Load;
    depth.readOnly = true;
    accesses.DepthTarget(depth).Buffer(inputs.tiles->arguments,
                                       graphics::ResourceAccess::IndirectArgs);
    PassRecord<PolyteSurfaceParameters> record{draws, *inputs.bindings};
    record.parameters = inputs.parameters;
    record.polyte = polyte;
    record.arguments = inputs.tiles->arguments;
    record.layeredStorage = targets.layeredStorage;
    record.viewport = inputs.viewport;
    record.scissor = inputs.scissor;
    record.passName = targets.passName;
    auto added =
        graph.AddPass(scope, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                      [record](GraphPassContext& context) noexcept { Execute(context, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render::polyte_bins
