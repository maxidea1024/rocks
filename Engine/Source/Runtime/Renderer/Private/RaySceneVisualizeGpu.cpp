#include <Renderer/RaySceneVisualizeGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RaySceneShaderParameters.h>
#include <RendererShaders/RaySceneShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"

namespace rocks::render {

static_assert(static_cast<uint32>(RaySceneVisualization::Normals) == RaySceneVisualizeNormals);
static_assert(static_cast<uint32>(RaySceneVisualization::Instances) == RaySceneVisualizeInstances);
static_assert(static_cast<uint32>(RaySceneVisualization::Triangles) == RaySceneVisualizeTriangles);
static_assert(static_cast<uint32>(RaySceneVisualization::Distance) == RaySceneVisualizeDistance);
static_assert(static_cast<uint32>(RaySceneVisualization::Masks) == RaySceneVisualizeMasks);

namespace {

TraceScopeName RaySceneVisualizePassName("Renderer.RaySceneVisualize");

graphics::PipelineBindingNames RaySceneVisualizeNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RaySceneName;
    names.bufferViews[1] = RayGeometriesName;
    names.bufferViews[2] = RayTrianglesName;
    names.writableTextures[0] = RaySceneVisualizeOutputName;
    return names;
}

bool HasRaySceneVisualizeInputs(const RaySceneVisualizeInputs& inputs) noexcept {
    const uint32 mode = static_cast<uint32>(inputs.mode);
    return mode >= RaySceneVisualizeNormals && mode <= RaySceneVisualizeMasks &&
           !inputs.scene.scene.IsNull() && !inputs.scene.geometries.IsNull() &&
           !inputs.scene.triangles.IsNull() && inputs.bindings != nullptr &&
           !inputs.sceneColor.IsNull() && inputs.renderSize.x > 0 && inputs.renderSize.y > 0;
}

} // namespace

Result<void> OpenRaySceneVisualize(Allocator& allocator, ShaderSet& shaders,
                                   const SharedConstantSlotTable& slots,
                                   RaySceneVisualizeShaders& out) noexcept {
    auto trace = post_pass::OpenPass(allocator, shaders, RaySceneVisualizeComputeType, 0,
                                     shader::ShaderParameterLayoutOf<RaySceneVisualizeParameters>(),
                                     RaySceneVisualizeNames());
    if (!trace) {
        return Result<void>::Failure(trace.Error());
    }

    if (!shaders.EntryFeaturesSupported(trace.Value().entry)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(trace.Value().entry)};
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer,
                   "Renderer ray scene visualization shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    out.trace = Move(trace.Value());
    out.traceSlots = slotMap.Value();
    return Result<void>::Success();
}

Result<void> AddRaySceneVisualizePasses(RenderGraph& graph, PipelineCache& cache,
                                        ShaderSet& shaders, const RaySceneVisualizeShaders& opened,
                                        const DistanceFieldVisualizeShaders& applyShaders,
                                        const RaySceneVisualizeInputs& inputs) noexcept {
    if (!opened.IsOpen() || !applyShaders.IsOpen() || !HasRaySceneVisualizeInputs(inputs)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto image = post_pass::CreateTarget(graph, true, inputs.renderSize,
                                         graphics::PixelFormat::RGBA16Float, "RaySceneVisualize");
    auto* parameters = graph.AllocateParameters<RaySceneVisualizeParameters>();
    if (!image || parameters == nullptr) {
        return Result<void>::Failure(!image ? image.Error() : ErrorCode::OutOfMemory);
    }

    parameters->rayScene.view = inputs.scene.scene;
    parameters->rayGeometries.view = inputs.scene.geometries;
    parameters->rayTriangles.view = inputs.scene.triangles;
    parameters->raySceneVisualizeOutput.view = image.Value().write;
    RaySceneVisualizeConstants constants{};
    constants.visualizeControl = shader::ShaderUint4{static_cast<uint32>(inputs.renderSize.x),
                                                     static_cast<uint32>(inputs.renderSize.y),
                                                     static_cast<uint32>(inputs.mode), 0u};
    if (auto traced = engine_compute::AddSharedDispatch(
            graph, cache, shaders, opened.trace.entry, *opened.trace.map, RaySceneVisualizeNames(),
            parameters, constants, *inputs.bindings, opened.traceSlots,
            post_pass::GroupsOf(inputs.renderSize), RaySceneVisualizePassName);
        !traced) {
        return traced;
    }

    DistanceFieldVisualizeImage apply;
    apply.image = image.Value().texture;
    apply.imageSize = inputs.renderSize;
    apply.sceneColor = inputs.sceneColor;
    apply.viewRectMin = inputs.viewRectMin;
    apply.renderSize = inputs.renderSize;
    return AddDistanceFieldVisualizeApplyPass(graph, cache, applyShaders, apply);
}

} // namespace rocks::render
