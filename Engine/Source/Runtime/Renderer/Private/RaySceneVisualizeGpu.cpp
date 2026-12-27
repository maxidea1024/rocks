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
static_assert(static_cast<uint32>(RaySceneVisualization::SurfaceDiffuse) ==
              RaySceneVisualizeSurfaceDiffuse);
static_assert(static_cast<uint32>(RaySceneVisualization::SurfaceSpecular) ==
              RaySceneVisualizeSurfaceSpecular);
static_assert(static_cast<uint32>(RaySceneVisualization::SurfaceRoughness) ==
              RaySceneVisualizeSurfaceRoughness);
static_assert(static_cast<uint32>(RaySceneVisualization::SurfaceNormal) ==
              RaySceneVisualizeSurfaceNormal);
static_assert(static_cast<uint32>(RaySceneVisualization::SurfaceEmissive) ==
              RaySceneVisualizeSurfaceEmissive);

namespace {

TraceScopeName RaySceneVisualizePassName("Renderer.RaySceneVisualize");
TraceScopeName RayHitTraceViewPassName("Renderer.RayHitTraceView");
TraceScopeName RaySurfaceVisualizePassName("Renderer.RaySurfaceVisualize");

graphics::PipelineBindingNames RaySceneVisualizeNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RaySceneName;
    names.bufferViews[1] = RayGeometriesName;
    names.bufferViews[2] = RayTrianglesName;
    names.writableTextures[0] = RaySceneVisualizeOutputName;
    return names;
}

graphics::PipelineBindingNames RaySurfaceVisualizeNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RaySceneName;
    names.bufferViews[1] = RayGeometriesName;
    names.bufferViews[2] = RayTrianglesName;
    names.bufferViews[3] = RayHitsName;
    names.bufferViews[4] = RaySurfacesName;
    names.writableTextures[0] = RaySceneVisualizeOutputName;
    names.writableBuffers[1] = RayHitsOutputName;
    return names;
}

bool HasRaySceneVisualizeInputs(const RaySceneVisualizeInputs& inputs, bool surface) noexcept {
    const uint32 mode = static_cast<uint32>(inputs.mode);
    return mode >= RaySceneVisualizeNormals && mode <= RaySceneVisualizeSurfaceEmissive &&
           ShowsRaySurface(inputs.mode) == surface && !inputs.scene.scene.IsNull() &&
           !inputs.scene.geometries.IsNull() && !inputs.scene.triangles.IsNull() &&
           inputs.bindings != nullptr && !inputs.sceneColor.IsNull() && inputs.renderSize.x > 0 &&
           inputs.renderSize.y > 0;
}

RaySceneVisualizeConstants VisualizeConstantsOf(const RaySceneVisualizeInputs& inputs) noexcept {
    RaySceneVisualizeConstants constants{};
    constants.visualizeControl = shader::ShaderUint4{static_cast<uint32>(inputs.renderSize.x),
                                                     static_cast<uint32>(inputs.renderSize.y),
                                                     static_cast<uint32>(inputs.mode), 0u};
    return constants;
}

// 그림으로 장면 색을 덮는다.
Result<void> ApplyImage(RenderGraph& graph, PipelineCache& cache,
                        const DistanceFieldVisualizeShaders& applyShaders,
                        const RaySceneVisualizeInputs& inputs, GraphTexture image) noexcept {
    DistanceFieldVisualizeImage apply;
    apply.image = image;
    apply.imageSize = inputs.renderSize;
    apply.sceneColor = inputs.sceneColor;
    apply.viewRectMin = inputs.viewRectMin;
    apply.renderSize = inputs.renderSize;
    return AddDistanceFieldVisualizeApplyPass(graph, cache, applyShaders, apply);
}

Result<PostShaderPass> OpenVisualizePass(Allocator& allocator, ShaderSet& shaders,
                                         const SharedConstantSlotTable& slots,
                                         const shader::ShaderTypeName& type,
                                         const shader::ShaderParameterLayout& layout,
                                         const graphics::PipelineBindingNames& names,
                                         SharedConstantSlotMap& slotMap) noexcept {
    using Out = Result<PostShaderPass>;
    auto pass = post_pass::OpenPass(allocator, shaders, type, 0, layout, names);
    if (!pass) {
        return pass;
    }

    if (!shaders.EntryFeaturesSupported(pass.Value().entry)) {
        return Out::Failure(ErrorCode::Unsupported);
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(pass.Value().entry)};
    auto built = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!built) {
        Log::Error(LogRenderer,
                   "Renderer ray scene visualization shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Out::Failure(built.Error());
    }

    slotMap = built.Value();
    return pass;
}

} // namespace

Result<void> OpenRaySceneVisualize(Allocator& allocator, ShaderSet& shaders,
                                   const SharedConstantSlotTable& slots,
                                   RaySceneVisualizeShaders& out) noexcept {
    const shader::ShaderParameterLayout& surfaceLayout =
        shader::ShaderParameterLayoutOf<RaySurfaceVisualizeParameters>();
    RaySceneVisualizeShaders opened;
    auto trace = OpenVisualizePass(allocator, shaders, slots, RaySceneVisualizeComputeType,
                                   shader::ShaderParameterLayoutOf<RaySceneVisualizeParameters>(),
                                   RaySceneVisualizeNames(), opened.traceSlots);
    if (!trace) {
        return Result<void>::Failure(trace.Error());
    }

    auto hitTrace =
        OpenVisualizePass(allocator, shaders, slots, RayHitTraceViewComputeType, surfaceLayout,
                          RaySurfaceVisualizeNames(), opened.hitTraceSlots);
    auto surface =
        OpenVisualizePass(allocator, shaders, slots, RaySurfaceVisualizeComputeType, surfaceLayout,
                          RaySurfaceVisualizeNames(), opened.surfaceSlots);
    if (!hitTrace || !surface) {
        return Result<void>::Failure(!hitTrace ? hitTrace.Error() : surface.Error());
    }

    opened.trace = Move(trace.Value());
    opened.hitTrace = Move(hitTrace.Value());
    opened.surface = Move(surface.Value());
    out = Move(opened);
    return Result<void>::Success();
}

Result<void> AddRaySceneVisualizePasses(RenderGraph& graph, PipelineCache& cache,
                                        ShaderSet& shaders, const RaySceneVisualizeShaders& opened,
                                        const DistanceFieldVisualizeShaders& applyShaders,
                                        const RaySceneVisualizeInputs& inputs) noexcept {
    if (!opened.IsOpen() || !applyShaders.IsOpen() || !HasRaySceneVisualizeInputs(inputs, false)) {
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
    if (auto traced = engine_compute::AddSharedDispatch(
            graph, cache, shaders, opened.trace.entry, *opened.trace.map, RaySceneVisualizeNames(),
            parameters, VisualizeConstantsOf(inputs), *inputs.bindings, opened.traceSlots,
            post_pass::GroupsOf(inputs.renderSize), RaySceneVisualizePassName);
        !traced) {
        return traced;
    }

    return ApplyImage(graph, cache, applyShaders, inputs, image.Value().texture);
}

Result<GraphBufferView> AddRayHitTraceViewPass(RenderGraph& graph, PipelineCache& cache,
                                               ShaderSet& shaders,
                                               const RaySceneVisualizeShaders& opened,
                                               const RaySceneVisualizeInputs& inputs) noexcept {
    using Out = Result<GraphBufferView>;
    if (!opened.IsOpen() || !HasRaySceneVisualizeInputs(inputs, true)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    graphics::BufferDesc desc;
    desc.size = static_cast<uint64>(inputs.renderSize.x) *
                static_cast<uint64>(inputs.renderSize.y) * RayHitRecordBytes;
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Raw;
    auto buffer = graph.CreateBuffer(desc, "RayHits");
    if (!buffer) {
        return Out::Failure(buffer.Error());
    }

    graphics::BufferViewDesc raw;
    raw.kind = graphics::BufferViewKind::Raw;
    auto read = graph.CreateBufferView(buffer.Value(), raw);
    raw.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateBufferView(buffer.Value(), raw);
    auto* parameters = graph.AllocateParameters<RaySurfaceVisualizeParameters>();
    if (!read || !write || parameters == nullptr) {
        return Out::Failure(!read ? read.Error() : !write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->rayScene.view = inputs.scene.scene;
    parameters->rayGeometries.view = inputs.scene.geometries;
    parameters->rayTriangles.view = inputs.scene.triangles;
    parameters->rayHitsOutput.view = write.Value();
    auto traced = engine_compute::AddSharedDispatch(
        graph, cache, shaders, opened.hitTrace.entry, *opened.hitTrace.map,
        RaySurfaceVisualizeNames(), parameters, VisualizeConstantsOf(inputs), *inputs.bindings,
        opened.hitTraceSlots, post_pass::GroupsOf(inputs.renderSize), RayHitTraceViewPassName);
    return traced ? Out::Success(read.Value()) : Out::Failure(traced.Error());
}

Result<void> AddRaySurfaceVisualizePasses(RenderGraph& graph, PipelineCache& cache,
                                          ShaderSet& shaders,
                                          const RaySceneVisualizeShaders& opened,
                                          const DistanceFieldVisualizeShaders& applyShaders,
                                          const RaySceneVisualizeInputs& inputs,
                                          GraphBufferView hits, GraphBufferView surfaces) noexcept {
    if (!opened.IsOpen() || !applyShaders.IsOpen() || !HasRaySceneVisualizeInputs(inputs, true) ||
        hits.IsNull() || surfaces.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto image = post_pass::CreateTarget(graph, true, inputs.renderSize,
                                         graphics::PixelFormat::RGBA16Float, "RaySurfaceVisualize");
    auto* parameters = graph.AllocateParameters<RaySurfaceVisualizeParameters>();
    if (!image || parameters == nullptr) {
        return Result<void>::Failure(!image ? image.Error() : ErrorCode::OutOfMemory);
    }

    parameters->rayHits.view = hits;
    parameters->raySurfaces.view = surfaces;
    parameters->raySceneVisualizeOutput.view = image.Value().write;
    if (auto drawn = engine_compute::AddSharedDispatch(
            graph, cache, shaders, opened.surface.entry, *opened.surface.map,
            RaySurfaceVisualizeNames(), parameters, VisualizeConstantsOf(inputs), *inputs.bindings,
            opened.surfaceSlots, post_pass::GroupsOf(inputs.renderSize),
            RaySurfaceVisualizePassName);
        !drawn) {
        return drawn;
    }

    return ApplyImage(graph, cache, applyShaders, inputs, image.Value().texture);
}

} // namespace rocks::render
