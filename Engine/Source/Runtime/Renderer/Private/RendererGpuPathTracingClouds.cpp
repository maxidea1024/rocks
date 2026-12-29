#include "RendererGpuPathTracingClouds.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PathTracingShaderParameters.shaderparams.h>
#include <RendererShaders/PathTracingShaderTypes.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <TraceCapture/TraceCpuScope.h>

#include "RayMaterialDispatch.h"
#include "RendererMaterialDraw.h"
#include "TextureContents.h"

namespace rocks::render {

namespace {

TraceScopeName PathTracingCloudMapPassName("Renderer.PathTracingCloudMap");
TraceScopeName PathTracingCloudWalkPassName("Renderer.PathTracingCloudWalk");
TraceScopeName PathTracingCloudShadowPassName("Renderer.PathTracingCloudShadow");

// 쓰는 버퍼의 자리다. 앞의 넷은 광선마다의 것이고, 구름 맵은 만드는 pass만 쓴다.
constexpr uint32 PathCloudHitsOutputSlot = 0;
constexpr uint32 PathCloudPlacesOutputSlot = 1;
constexpr uint32 PathCloudPathsOutputSlot = 2;
constexpr uint32 PathCloudLightsOutputSlot = 3;
constexpr uint32 PathCloudMapOutputSlot = 4;
constexpr uint32 PathCloudOutputCount = 5;
// 메시 pass의 이름 테이블이 쓰지 않는 자리다.
constexpr uint32 PathCloudGridScatteringSlot = 13;
constexpr uint32 PathCloudGridEmissionSlot = 14;

// 메시 pass의 이름 테이블에서 Forward+ 광원, 이질 볼륨의 그림자, 간접광 볼륨의 자리를 경로 추적의
// 자료가 쓴다.
graphics::PipelineBindingNames PathTracingCloudBindingNames() noexcept {
    graphics::PipelineBindingNames names = MeshPassBindingNames();
    names.bufferViews[ForwardLightDataSlot] = PathTracingVolumesName;
    names.bufferViews[ForwardLightGridSlot] = PathTracingCloudMapName;
    names.bufferViews[HeterogeneousVolumeShadowAvsmSlot] = PathTracingGridTopName;
    names.bufferViews[RadiaTranslucencySlot] = PathTracingGridIndirectionName;
    names.bufferViews[RadiaTranslucencyProbeTableSlot] = PathTracingGridDensestName;
    names.bufferViews[RadiaTranslucencyProbeCellsSlot] = PathTracingGridExtinctionName;
    names.bufferViews[PathCloudGridScatteringSlot] = PathTracingGridScatteringName;
    names.bufferViews[PathCloudGridEmissionSlot] = PathTracingGridEmissionName;
    names.writableBuffers[PathCloudHitsOutputSlot] = RayHitsOutputName;
    names.writableBuffers[PathCloudPlacesOutputSlot] = RayHitPlacesOutputName;
    names.writableBuffers[PathCloudPathsOutputSlot] = RayPathsOutputName;
    names.writableBuffers[PathCloudLightsOutputSlot] = PathTracingLightsOutputName;
    names.writableBuffers[PathCloudMapOutputSlot] = PathTracingCloudMapOutputName;
    return names;
}

// dispatch 하나를 실행할 값이다(그래프 arena). 쓰지 않는 outputs는 null이다.
struct PathTracingCloudRecord {
    RayMaterialDispatch material;
    SharedConstantBindings bindings;
    const ShaderBindingMap* constantMap = nullptr;
    PathTracingCloudConstants constants;
    GraphBufferView outputs[PathCloudOutputCount];
    ComputeGroupCount groups;
    uint32* failures = nullptr;
};

void ExecutePathTracingCloud(GraphPassContext& pass,
                             const PathTracingCloudRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    const char* failed = BindRayMaterial(pass, record.bindings, record.material);
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(&record.constants),
                                  sizeof(record.constants));
    for (const ShaderConstantPlacement& placement : record.constantMap->Placements()) {
        if (failed == nullptr &&
            !commands.SetConstantData(ShaderStageOfBit(placement.stage), placement.slot, bytes)) {
            failed = "path tracing constants";
        }
    }

    if (failed != nullptr) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Path tracing through clouds could not bind its {What}; the image is wrong "
                       "where rays cross clouds",
                       failed);
        }

        return;
    }

    for (uint32 slot = 0; slot < PathCloudOutputCount; ++slot) {
        if (!record.outputs[slot].IsNull()) {
            commands.SetWritableBufferView(slot, pass.View(record.outputs[slot]));
        }
    }

    commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
}

} // namespace

Result<bool> RendererGpu::PathTracingClouds::Prepare(const SceneGpuFrame& frame) noexcept {
    using Out = Result<bool>;
    material_ = nullptr;
    if (!view_.pathTracingVolumes.clouds) {
        return Out::Success(false);
    }

    const RenderMaterialId id = view_.volumetricCloudMaterial;
    MaterialGpu* const material = gpu_.PrepareMaterial(frame.device, id);
    if (material == nullptr) {
        // 준비 실패는 PrepareMaterial이 revision마다 한 번 알린다.
        return Out::Success(false);
    }

    if (!material->hasPathTracingClouds) {
        if (!material->pathTracingCloudFailureReported) {
            material->pathTracingCloudFailureReported = true;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no path tracing cloud shaders "
                         "(not a Volume material or a stale cook); path tracing does not show the "
                         "clouds",
                         id.slot.index, id.slot.generation);
        }

        return Out::Success(false);
    }

    for (uint32 pass = 0; pass < PathTracingCloudPassCount; ++pass) {
        ComputePipelineRequest request;
        request.set = material->pathTracingClouds[pass].computeSet;
        request.computeEntry = material->pathTracingClouds[pass].computeEntry;
        request.state.drawConstantBytes = sizeof(MeshDrawConstants);
        request.state.bindings = PathTracingCloudBindingNames();
        auto pipeline = frame.cache.FindOrCreate(request);
        if (!pipeline) {
            // 캐시가 까닭을 알린다.
            return Out::Success(false);
        }

        pipelines_[pass] = pipeline.Value();
    }

    // Raster의 구름 pass가 없는 view이므로 그 상수 블록을 쓴다.
    auto block = gpu_.VolumetricCloudConstantBlock(context_.buffers, context_.viewIndex);
    if (!block) {
        return Out::Failure(block.Error());
    }

    if (auto set = block.Value()->SetStruct(view_.volumetricCloudConstants); !set) {
        return Out::Failure(set.Error());
    }

    if (auto committed = block.Value()->Commit(frame.device); !committed) {
        return Out::Failure(committed.Error());
    }

    material_ = material;
    return Out::Success(true);
}

uint64 RendererGpu::PathTracingClouds::Contents(const SceneGpuFrame& frame) const noexcept {
    uint64 contents = 0;
    if (material_ != nullptr) {
        for (const graphics::PipelineHandle pipeline : pipelines_) {
            const SlotHandle slot = pipeline.slot;
            contents = HashCombine(contents, uint64{slot.index} << 32 | slot.generation);
        }

        contents = HashCombine(
            contents, TextureContents(frame.device, frame.handles, material_->textures.View()));
    }

    return contents;
}

Result<void>
RendererGpu::PathTracingClouds::AddPass(const SceneGpuFrame& frame,
                                        const PathTracingCloudRequest& request) noexcept {
    const uint32 number = static_cast<uint32>(request.pass);
    if (material_ == nullptr || request.parameters == nullptr || request.cloudMap.IsNull() ||
        number >= PathTracingCloudPassCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    auto bindings = gpu_.RayMaterialConstants(context_.buffers, context_.viewIndex);
    auto block = gpu_.VolumetricCloudConstantBlock(context_.buffers, context_.viewIndex);
    if (!bindings || !block) {
        return Result<void>::Failure(!bindings ? bindings.Error() : block.Error());
    }

    if (auto bound = bindings.Value().Bind("VolumetricCloud", block.Value()); !bound) {
        return bound;
    }

    auto* const parameters = graph.AllocateParameters<MeshPassParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const bool maps = request.pass == PathTracingCloudPass::Map;
    const PathTracingParameters& paths = *request.parameters;
    *parameters = context_.parameters;
    parameters->pathTracingVolumes.view = paths.pathTracingVolumes.view;
    constexpr graphics::ResourceAccess Read = graphics::ResourceAccess::SrvCompute;
    constexpr graphics::ResourceAccess Write = graphics::ResourceAccess::UavCompute;
    GraphPassAccesses accesses(graph);
    DeclareRayMaterialResources(*parameters, accesses);
    accesses.BufferView(paths.pathTracingVolumes.view, Read);
    GraphBufferView outputs[PathCloudOutputCount] = {};
    if (maps) {
        outputs[PathCloudMapOutputSlot] = request.cloudMap;
    } else {
        parameters->pathTracingCloudMap.view = request.cloudMap;
        parameters->pathTracingGridTop.view = paths.pathTracingGridTop.view;
        parameters->pathTracingGridIndirection.view = paths.pathTracingGridIndirection.view;
        parameters->pathTracingGridDensest.view = paths.pathTracingGridDensest.view;
        parameters->pathTracingGridExtinction.view = paths.pathTracingGridExtinction.view;
        parameters->pathTracingGridScattering.view = paths.pathTracingGridScattering.view;
        parameters->pathTracingGridEmission.view = paths.pathTracingGridEmission.view;
        parameters->pathTracingHistoryStats.texture = paths.pathTracingHistoryStats.texture;
        accesses.BufferView(request.cloudMap, Read)
            .BufferView(paths.pathTracingGridTop.view, Read)
            .BufferView(paths.pathTracingGridIndirection.view, Read)
            .BufferView(paths.pathTracingGridDensest.view, Read)
            .BufferView(paths.pathTracingGridExtinction.view, Read)
            .BufferView(paths.pathTracingGridScattering.view, Read)
            .BufferView(paths.pathTracingGridEmission.view, Read)
            .Texture(paths.pathTracingHistoryStats.texture, Read);
        outputs[PathCloudHitsOutputSlot] = paths.rayHitsOutput.view;
        outputs[PathCloudPlacesOutputSlot] = paths.rayHitPlacesOutput.view;
        outputs[PathCloudPathsOutputSlot] = paths.rayPathsOutput.view;
        outputs[PathCloudLightsOutputSlot] = paths.pathTracingLightsOutput.view;
    }

    for (const GraphBufferView& output : outputs) {
        if (!output.IsNull()) {
            accesses.BufferView(output, Write);
        }
    }

    Array<GraphTexture> declared(*gpu_.allocator_);
    auto draw = gpu_.RecordMaterialDraw(frame.device, frame.handles, graph, *material_,
                                        material_->pathTracingClouds[number], accesses,
                                        context_.importedTextures, declared);
    if (!draw) {
        return Result<void>::Failure(draw.Error());
    }

    PathTracingCloudRecord value{RayMaterialDispatch{},
                                 bindings.Value(),
                                 &material_->pathTracingCloudConstants[number],
                                 request.constants,
                                 {},
                                 request.groups,
                                 failures.Value()};
    value.material.pipeline = pipelines_[number];
    value.material.material = draw.Value();
    value.material.parameters = parameters;
    for (uint32 slot = 0; slot < PathCloudOutputCount; ++slot) {
        value.outputs[slot] = outputs[slot];
    }

    auto record = graph.Arena().TryNew<PathTracingCloudRecord>(value);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    TraceScopeName* const names[PathTracingCloudPassCount] = {&PathTracingCloudMapPassName,
                                                              &PathTracingCloudWalkPassName,
                                                              &PathTracingCloudShadowPassName};
    auto added =
        graph.AddPass(*names[number], GraphPassKind::Compute, GraphPassFlags::None, accesses,
                      [stored = record.Value()](GraphPassContext& pass) noexcept {
                          ExecutePathTracingCloud(pass, *stored);
                      });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

const char* RendererGpu::PreparePathTracingCloudPasses(const RenderMaterial& material,
                                                       uint32 textureCount,
                                                       MaterialGpu& entry) noexcept {
    const shader::ShaderTypeName* const types[PathTracingCloudPassCount] = {
        &PathTracingCloudMapComputeType, &PathTracingCloudWalkComputeType,
        &PathTracingCloudShadowComputeType};
    for (uint32 pass = 0; pass < PathTracingCloudPassCount; ++pass) {
        MaterialPassShaders& shaders = entry.pathTracingClouds[pass];
        bool ready = false;
        const char* const failed = PrepareRayMaterialPass(
            material, types[pass]->hash, shader::NoVertexInputType, PathTracingCloudBindingNames(),
            textureCount, shaders, ready, "VolumetricCloud");
        if (failed != nullptr || !ready) {
            return failed;
        }

        const shader::ShaderBindingLayout* const stages[] = {
            project_->BindingLayout(shaders.computeEntry)};
        const char* reason = nullptr;
        auto map = ShaderBindingMap::Build(
            shader::ShaderParameterLayoutOf<PathTracingCloudConstants>(), stages, &reason);
        if (!map) {
            Log::Error(LogRenderer, "Renderer path tracing cloud constant map failed: {Reason}",
                       reason != nullptr ? reason : "no reason");
            return "the path tracing cloud constant map could not be built";
        }

        entry.pathTracingCloudConstants[pass] = map.Value();
    }

    entry.hasPathTracingClouds = true;
    return nullptr;
}

} // namespace rocks::render
