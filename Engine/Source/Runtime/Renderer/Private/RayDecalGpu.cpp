#include <Renderer/RayDecalGpu.h>

#include <Core/Move.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/InstanceCullingGpu.h>
#include <RendererShaders/RaySceneShaderParameters.h>
#include <RendererShaders/RaySceneShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace {

TraceScopeName RayDecalClearPassName("Renderer.RayDecalClear");
TraceScopeName RayDecalPreparePassName("Renderer.RayDecalPrepare");

graphics::PipelineBindingNames RayDecalPrepareNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RayGeometriesName;
    names.bufferViews[1] = RayHitsName;
    names.bufferViews[2] = RayHitPlacesName;
    names.bufferViews[3] = RayPathsName;
    names.bufferViews[4] = RayDecalBoxesName;
    names.writableBuffers[0] = RaySurfacesOutputName;
    names.writableBuffers[1] = RayDecalArgumentsOutputName;
    return names;
}

// 행렬의 세 열이다. 셰이더는 (자리, 1)과의 내적으로 데칼의 좌표를 구한다.
Result<GraphBufferView> UploadRayDecalBoxes(RenderGraph& graph,
                                            Span<const Mat4d> worldToDecal) noexcept {
    using Out = Result<GraphBufferView>;
    auto rows = graph.Arena().TryNewArray<shader::ShaderFloat4>(worldToDecal.Size() *
                                                                RayDecalBoxFloat4Count);
    if (!rows) {
        return Out::Failure(rows.Error());
    }

    for (usize decal = 0; decal < worldToDecal.Size(); ++decal) {
        const Mat4d& matrix = worldToDecal[decal];
        for (uint32 axis = 0; axis < RayDecalBoxFloat4Count; ++axis) {
            const int column = static_cast<int>(axis);
            rows.Value()[decal * RayDecalBoxFloat4Count + axis] = shader::ShaderFloat4{
                static_cast<float>(matrix.At(0, column)), static_cast<float>(matrix.At(1, column)),
                static_cast<float>(matrix.At(2, column)), static_cast<float>(matrix.At(3, column))};
        }
    }

    const Span<const shader::ShaderFloat4> values(rows.Value().Data(), rows.Value().Size());
    return UploadFloat4Buffer(graph, values, "RayDecalBoxes");
}

} // namespace

Result<void> OpenRayDecals(Allocator& allocator, ShaderSet& shaders,
                           RayDecalShaders& out) noexcept {
    auto pass = post_pass::OpenPass(allocator, shaders, RayDecalPrepareComputeType, 0,
                                    shader::ShaderParameterLayoutOf<RayDecalPrepareParameters>(),
                                    RayDecalPrepareNames());
    if (!pass) {
        return Result<void>::Failure(pass.Error());
    }

    if (!shaders.EntryFeaturesSupported(pass.Value().entry)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    out.prepare = Move(pass.Value());
    return Result<void>::Success();
}

Result<GraphBuffer> AddRayDecalPreparePasses(RenderGraph& graph, PipelineCache& cache,
                                             ShaderSet& shaders, const RayDecalShaders& opened,
                                             const RayDecalPrepareInputs& inputs) noexcept {
    using Out = Result<GraphBuffer>;
    if (!opened.IsOpen() || inputs.hits.IsNull() || inputs.places.IsNull() ||
        inputs.paths.IsNull() || inputs.geometries.IsNull() || inputs.records.IsNull() ||
        inputs.rayCount == 0 || inputs.firstByte == 0 || inputs.worldToDecal.IsEmpty()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 decals = static_cast<uint32>(inputs.worldToDecal.Size());
    auto boxes = UploadRayDecalBoxes(graph, inputs.worldToDecal);
    auto arguments = radia_lighting::CreateRawBuffer(
        graph, uint64{decals} * (RayHitArgumentBytes / sizeof(uint32)), "RayDecalArguments", true);
    auto* const parameters = graph.AllocateParameters<RayDecalPrepareParameters>();
    if (!boxes || !arguments || parameters == nullptr) {
        return Out::Failure(!boxes       ? boxes.Error()
                            : !arguments ? arguments.Error()
                                         : ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    const GraphBufferView output = views.Write(arguments.Value());
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    const GraphBufferView cleared[] = {output};
    if (auto added = engine_compute::AddRawClear(graph, cleared, 0, RayDecalClearPassName,
                                                 "Ray decal arguments");
        !added) {
        return Out::Failure(added.Error());
    }

    parameters->rayGeometries.view = inputs.geometries;
    parameters->rayHits.view = inputs.hits;
    parameters->rayHitPlaces.view = inputs.places;
    parameters->rayPaths.view = inputs.paths;
    parameters->rayDecalBoxes.view = boxes.Value();
    parameters->raySurfacesOutput.view = inputs.records;
    parameters->rayDecalArgumentsOutput.view = output;
    const ComputeGroupCount groups = WrapGroupCount(GroupsFor(inputs.rayCount, RayHitGroupSize));
    RayDecalPrepareConstants constants{};
    constants.decalControl = shader::ShaderUint4{inputs.rayCount, decals, inputs.firstByte, 0u};
    constants.decalGroups = shader::ShaderUint4{groups.x, groups.y, groups.z, 0u};
    constants.decalLimits = shader::ShaderFloat4{inputs.roughnessCutoff, 0.0f, 0.0f, 0.0f};
    auto added = engine_compute::AddDispatch(
        graph, cache, shaders, opened.prepare.entry, *opened.prepare.map, RayDecalPrepareNames(),
        parameters, constants, GraphTextureView{}, groups, RayDecalPreparePassName);
    return added ? Out::Success(arguments.Value()) : Out::Failure(added.Error());
}

} // namespace rocks::render
