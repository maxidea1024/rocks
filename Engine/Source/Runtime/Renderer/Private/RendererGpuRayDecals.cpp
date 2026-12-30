#include "RendererGpuRayDecals.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RayDecalGpu.h>
#include <Renderer/RenderDecalTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererDecalConstants.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <Shared/RaySceneLayout.h>
#include <TraceCapture/TraceCpuScope.h>

#include "RayMaterialDispatch.h"
#include "TextureContents.h"

namespace rocks::render {

namespace {

TraceScopeName RayDecalSurfacePassName("Renderer.RayDecalSurface");

// 메시 pass의 이름 테이블에 표면 버퍼를 더한다.
graphics::PipelineBindingNames RayDecalSurfaceBindingNames() noexcept {
    graphics::PipelineBindingNames names = MeshPassBindingNames();
    names.writableBuffers[0] = RaySurfacesOutputName;
    return names;
}

// 데칼 하나를 쌓을 값이다(그래프 arena).
struct RayDecalRecord {
    RayMaterialDispatch material;
    SharedConstantBindings bindings;
    const ShaderBindingMap* constantMap = nullptr;
    DecalConstants constants;
    GraphBufferView output;
    GraphBuffer arguments;
    uint64 argumentsOffset = 0;
    uint32* failures = nullptr;
};

void ExecuteRayDecal(GraphPassContext& pass, const RayDecalRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    const char* failed = BindRayMaterial(pass, record.bindings, record.material);
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(&record.constants),
                                  sizeof(record.constants));
    for (const ShaderConstantPlacement& placement : record.constantMap->Placements()) {
        if (failed == nullptr &&
            !commands.SetConstantData(ShaderStageOfBit(placement.stage), placement.slot, bytes)) {
            failed = "decal constants";
        }
    }

    if (failed == nullptr) {
        commands.SetWritableBufferView(0, pass.View(record.output));
        commands.DispatchIndirect(pass.Buffer(record.arguments), record.argumentsOffset);
    } else if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
        Log::Error(
            LogRenderer,
            "Decals at ray hits could not bind their {What}; path tracing does not show them",
            failed);
    }
}

} // namespace

// 데칼 하나의 셰이더와 상수를 정한다. 아직 쓸 수 없으면 더하지 않는다.
Result<void> RendererGpu::RayDecalPasses::PlanDecal(const SceneGpuFrame& frame,
                                                    const ViewDecal& decal) noexcept {
    MaterialGpu* const material = gpu_.PrepareMaterial(frame.device, decal.material);
    if (material == nullptr) {
        // 준비 실패는 PrepareMaterial이 revision마다 한 번 알린다.
        return Result<void>::Success();
    }

    if (!material->hasRayDecalSurface) {
        if ((material->decalFailuresReported & DecalDrawFailureNoRayShader) == 0) {
            material->decalFailuresReported |= DecalDrawFailureNoRayShader;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no usable ray decal shader; "
                         "path tracing does not show its decals",
                         decal.material.slot.index, decal.material.slot.generation);
        }

        return Result<void>::Success();
    }

    ComputePipelineRequest request;
    request.set = material->rayDecalSurface.computeSet;
    request.computeEntry = material->rayDecalSurface.computeEntry;
    request.state.drawConstantBytes = sizeof(MeshDrawConstants);
    request.state.bindings = RayDecalSurfaceBindingNames();
    auto pipeline = frame.cache.FindOrCreate(request);
    if (!pipeline) {
        // 캐시가 까닭을 알린다.
        return Result<void>::Success();
    }

    Decal planned;
    planned.id = decal.id;
    planned.material = material;
    planned.pipeline = pipeline.Value();
    planned.constants = MakeDecalConstants(decal, view_);
    // 광선은 화면 자리가 없다. 셰이더는 이 행렬로 카메라에 상대적인 world를 바꾼다.
    planned.constants.svPositionToDecal = ToShaderMatrix(decal.transforms.translatedWorldToDecal);
    if (auto pushed = worldToDecal_.TryPushBack(decal.transforms.translatedWorldToDecal); !pushed) {
        return pushed;
    }

    return decals_.TryPushBack(planned);
}

Result<void> RendererGpu::RayDecalPasses::Plan(const SceneGpuFrame& frame,
                                               const RayHitContext& context) noexcept {
    decals_.Clear();
    worldToDecal_.Clear();
    const RenderDecalTable& table = context.renderScene.Decals();
    Array<ViewDecal> found(*gpu_.allocator_);
    Array<DecalSkip> skipped(*gpu_.allocator_);
    if (auto built = BuildViewDecals(table, gpu_.renderer_->Materials(), view_, DecalPath::DBuffer,
                                     ViewReverseCulling(view_), found, skipped, DecalCulling::None);
        !built) {
        return built;
    }

    gpu_.ReportDecalSkips(sceneId_, table, skipped.View(), found.View());
    constexpr uint8 Stages = static_cast<uint8>(DecalStageBit(DecalRenderStage::BeforeBasePass) |
                                                DecalStageBit(DecalRenderStage::Emissive));
    Array<uint32> order(*gpu_.allocator_);
    if (auto sorted = SortDecals(found.View(), Stages, order); !sorted) {
        return sorted;
    }

    for (const uint32 index : order) {
        if (auto planned = PlanDecal(frame, found[index]); !planned) {
            return planned;
        }
    }

    return Result<void>::Success();
}

uint64 RendererGpu::RayDecalPasses::Contents(const SceneGpuFrame& frame) const noexcept {
    uint64 contents = 0;
    for (const Decal& decal : decals_) {
        const SlotHandle id = decal.id.slot;
        const SlotHandle pipeline = decal.pipeline.slot;
        contents = HashCombine(contents, uint64{id.index} << 32 | id.generation);
        contents = HashCombine(contents, uint64{pipeline.index} << 32 | pipeline.generation);
        // 수명에 따라 옅어지는 데칼은 장면이 그대로여도 바뀐다.
        contents = HashCombine(contents, platform::BitCast<uint32>(decal.constants.decalParams.y));
        contents = HashCombine(contents, TextureContents(frame.device, frame.handles,
                                                         decal.material->textures.View()));
    }

    return contents;
}

Result<void> RendererGpu::RayDecalPasses::AddPasses(const SceneGpuFrame& frame,
                                                    const RayHitContext& context,
                                                    const RaySceneBinding& binding,
                                                    const RayHitSurfaceRequest& request,
                                                    const RayHitGatherResult& gathered) noexcept {
    RenderGraph& graph = frame.graph;
    RayDecalPrepareInputs inputs;
    inputs.hits = request.hits;
    inputs.places = request.places;
    inputs.paths = request.paths;
    inputs.geometries = binding.geometries;
    inputs.rayCount = request.rayCount;
    inputs.records = gathered.surfacesOutput;
    inputs.firstByte = gathered.decalFirstByte;
    inputs.worldToDecal = worldToDecal_.View();
    inputs.roughnessCutoff = request.decalRoughnessCutoff;
    auto arguments =
        AddRayDecalPreparePasses(graph, frame.cache, frame.shaders, gpu_.rayDecals_, inputs);
    if (!arguments) {
        return Result<void>::Failure(arguments.Error());
    }

    auto bindings = gpu_.RayMaterialConstants(context.buffers, context.viewIndex);
    if (!bindings) {
        return Result<void>::Failure(bindings.Error());
    }

    auto* const parameters = graph.AllocateParameters<MeshPassParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    *parameters = context.parameters;
    for (usize index = 0; index < decals_.Size(); ++index) {
        const Decal& decal = decals_[index];
        // 뒤의 데칼이 앞의 것을 읽으므로 pass를 가른다. 그래프가 그 사이에 장벽을 둔다.
        GraphPassAccesses accesses(graph);
        DeclareRayMaterialResources(*parameters, accesses);
        accesses.BufferView(gathered.surfacesOutput, graphics::ResourceAccess::UavCompute)
            .Buffer(arguments.Value(), graphics::ResourceAccess::IndirectArgs);
        Array<GraphTexture> declared(*gpu_.allocator_);
        auto draw = gpu_.RecordMaterialDraw(frame.device, frame.handles, graph, *decal.material,
                                            decal.material->rayDecalSurface, accesses,
                                            context.importedTextures, declared);
        if (!draw) {
            return Result<void>::Failure(draw.Error());
        }

        RayDecalRecord value{RayMaterialDispatch{},
                             bindings.Value(),
                             &decal.material->rayDecalConstants,
                             decal.constants,
                             gathered.surfacesOutput,
                             arguments.Value(),
                             uint64{index} * RayHitArgumentBytes,
                             failures.Value()};
        value.material.pipeline = decal.pipeline;
        value.material.material = draw.Value();
        value.material.parameters = parameters;
        value.material.draw.instanceListOffset = gathered.decalFirstByte;
        value.material.draw.drawFlags = request.rayCount;
        auto record = graph.Arena().TryNew<RayDecalRecord>(value);
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        auto added =
            graph.AddPass(RayDecalSurfacePassName, GraphPassKind::Compute, GraphPassFlags::None,
                          accesses, [stored = record.Value()](GraphPassContext& pass) noexcept {
                              ExecuteRayDecal(pass, *stored);
                          });
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

const char* RendererGpu::PrepareRayDecalPass(const RenderMaterial& material, uint32 textureCount,
                                             MaterialGpu& target) noexcept {
    const char* const failed =
        PrepareRayMaterialPass(material, RayDecalSurfaceComputeType.hash, shader::NoVertexInputType,
                               RayDecalSurfaceBindingNames(), textureCount, target.rayDecalSurface,
                               target.hasRayDecalSurface);
    if (failed != nullptr || !target.hasRayDecalSurface) {
        return failed;
    }

    const shader::ShaderBindingLayout* const stages[] = {
        project_->BindingLayout(target.rayDecalSurface.computeEntry)};
    const char* reason = nullptr;
    auto map =
        ShaderBindingMap::Build(shader::ShaderParameterLayoutOf<DecalConstants>(), stages, &reason);
    if (!map) {
        target.hasRayDecalSurface = false;
        Log::Error(LogRenderer, "Renderer ray decal constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return "the ray decal constant map could not be built";
    }

    target.rayDecalConstants = map.Value();
    return nullptr;
}

} // namespace rocks::render
