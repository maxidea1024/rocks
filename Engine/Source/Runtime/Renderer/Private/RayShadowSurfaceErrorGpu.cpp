#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteRasterGpu.h>
#include <Renderer/PolyteViewGpu.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/RaySceneShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>

#include "EngineComputeDispatch.h"
#include "RadiaLightingPasses.h"
#include "RayShadowPasses.h"

// Polyte로 그린 표면과 광선이 닿는 대체 메시가 어긋난 크기를 구한다(Docs/Design/RayScene 7.3.1절).
namespace rocks::render {

namespace {

TraceScopeName RayShadowSurfaceErrorName("Renderer.RayShadowSurfaceError");

// 뒷면이 막지 않거나 고정 거리가 0인 설정에서는 어긋남을 구해도 결과가 같다.
bool WantsSurfaceError(const RayShadowShaders& opened, const RayShadowInputs& inputs) noexcept {
    const RayShadowSettings& settings = inputs.settings;
    return opened.surfaceError.pass.map != nullptr && settings.polyteErrorScale > 0.0f &&
           settings.selfIntersectionDistance > 0.0f && settings.twoSided &&
           inputs.polyte != nullptr && inputs.polyte->meshes != nullptr &&
           inputs.polyteDrawn != nullptr && !inputs.polyteDrawn->IsEmpty() &&
           !inputs.polyteDrawn->visibility.texture.IsNull();
}

} // namespace

graphics::PipelineBindingNames RayShadowSurfaceErrorNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteSceneName;
    names.bufferViews[1] = PolyteInstanceCustomDataName;
    names.bufferViews[2] = PolytePagesName;
    names.bufferViews[3] = PolyteMeshesName;
    names.bufferViews[4] = PolyteVisibleReadName;
    names.writableTextures[0] = RayShadowSurfaceErrorOutputName;
    return names;
}

Result<GraphTexture> AddRayShadowSurfaceErrorPass(RenderGraph& graph, PipelineCache& cache,
                                                  ShaderSet& shaders,
                                                  const RayShadowShaders& opened,
                                                  const RayShadowInputs& inputs) noexcept {
    using Out = Result<GraphTexture>;
    if (!WantsSurfaceError(opened, inputs)) {
        return Out::Success(GraphTexture{});
    }

    auto target = post_pass::CreateTarget(graph, true, inputs.renderSize,
                                          RayShadowSurfaceErrorFormat, "RayShadowSurfaceError");
    auto* parameters = graph.AllocateParameters<RayShadowSurfaceErrorParameters>();
    if (!target || parameters == nullptr) {
        return Out::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    const PolyteBinding& meshes = *inputs.polyte->meshes;
    const PolyteCullOutput& culled = inputs.polyteDrawn->culled;
    radia_lighting::GraphViews views(graph);
    parameters->polyteScene.view = culled.scene;
    parameters->polyteInstanceCustomData.view = culled.instanceCustomData;
    parameters->polytePages.view = meshes.pages;
    parameters->polyteMeshes.view = meshes.meshes;
    parameters->polyteVisibleRead.view = views.Read(culled.visible);
    parameters->polyteVisibilityRead.view = views.Read(inputs.polyteDrawn->visibility.texture);
    parameters->sceneDepth.texture = inputs.depth;
    parameters->rayShadowSurfaceErrorOutput.view = target.Value().write;
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    const RayShadowStage& stage = opened.surfaceError;
    if (auto added = engine_compute::AddSharedDispatch(
            graph, cache, shaders, stage.pass.entry, *stage.pass.map, RayShadowSurfaceErrorNames(),
            parameters, engine_compute::NoConstants{}, *inputs.bindings, stage.slots,
            post_pass::GroupsOf(inputs.renderSize), RayShadowSurfaceErrorName);
        !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(target.Value().texture);
}

} // namespace rocks::render
