#include "RendererGpuRayOpacity.h"

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/IndexFormat.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>
#include <TraceCapture/TraceCpuScope.h>

#include "RayMaterialDispatch.h"
#include "RayOpacityTable.h"
#include "TextureContents.h"

namespace rocks::render {

namespace {

TraceScopeName RayOpacityPassName("Renderer.RayOpacity");

// 메시 pass의 이름 테이블이고, Forward+ 광원 자리 둘과 간접광 볼륨 자리 하나를 정점과 index,
// 레코드가 쓴다.
graphics::PipelineBindingNames RayOpacityBindingNames() noexcept {
    graphics::PipelineBindingNames names = MeshPassBindingNames();
    names.bufferViews[ForwardLightDataSlot] = RayDeformVerticesName;
    names.bufferViews[ForwardLightGridSlot] = RayDeformRecordsName;
    names.bufferViews[RadiaTranslucencySlot] = RayDeformIndicesName;
    names.writableBuffers[0] = RayOpacityOutputName;
    return names;
}

// dispatch 하나를 실행할 값이다(그래프 arena).
struct RayOpacityRecord {
    RayMaterialDispatch material;
    ComputeGroupCount groups;
    // 지형의 heightmap과 묶는 자리다(지형이 아니면 null).
    const TerrainBindingSlots* terrainSlots = nullptr;
    GraphTexture heightmap;
};

// 묶지 못한 것의 이름이거나 nullptr이다.
const char* ExecuteRayOpacity(GraphPassContext& pass, const RayOpacityRecord& record,
                              GraphBufferView output,
                              const SharedConstantBindings& bindings) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    const char* failed = BindRayMaterial(pass, bindings, record.material);
    if (failed == nullptr && record.terrainSlots != nullptr &&
        !BindTerrainHeightmap(pass, *record.terrainSlots, record.heightmap,
                              TerrainHeightmapUse::SurfaceCompute)) {
        failed = "terrain heightmap";
    }

    if (failed == nullptr) {
        commands.SetWritableBufferView(0, pass.View(output));
        commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
    }

    // 다음 머티리얼의 같은 자리 샘플러가 지형의 것을 이어받지 않게 푼다.
    if (record.terrainSlots != nullptr) {
        UnbindTerrainHeightmap(commands, *record.terrainSlots, true);
    }

    return failed;
}

} // namespace

// 머티리얼의 마스크나 투과를 평가할 셰이더의 번호다. 아직 쓸 수 없으면 NotReady, 기다려도 쓸 수
// 없으면 NoEvaluator다. 셰이더가 없는 머티리얼은 한 번 알리고 테이블 없는 면으로 둔다. 정점 입력의
// pass가 아예 없는 머티리얼은 래스터가 구멍 없는 엔진 기본 머티리얼로 그린다.
Result<uint32> RendererGpu::RayOpacityPasses::EvaluatorOf(const SceneGpuFrame& frame,
                                                          RenderMaterialId id,
                                                          RayMeshInput input) noexcept {
    using Out = Result<uint32>;
    MaterialGpu* const owner = gpu_.PrepareMaterial(frame.device, id);
    const MaterialGpu* const passes = RayMeshPassesOf(owner, input);
    if (passes == nullptr) {
        const bool isImpossible = owner != nullptr || gpu_.HasFailedMaterial(id);
        return Out::Success(isImpossible ? NoEvaluator : NotReady);
    }

    if (!passes->hasRayOpacity) {
        if (!owner->rayOpacityMissingReported) {
            owner->rayOpacityMissingReported = true;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no usable ray tracing opacity "
                         "shader; rays see its masked surfaces without holes and its translucent "
                         "surfaces cast no shadows",
                         id.slot.index, id.slot.generation);
        }

        return Out::Success(NoEvaluator);
    }

    for (uint32 index = 0; index < evaluators_.Size(); ++index) {
        if (evaluators_[index].passes == passes) {
            return Out::Success(index);
        }
    }

    ComputePipelineRequest request;
    request.set = passes->rayOpacity.computeSet;
    request.computeEntry = passes->rayOpacity.computeEntry;
    request.state.drawConstantBytes = sizeof(MeshDrawConstants);
    request.state.bindings = RayOpacityBindingNames();
    auto pipeline = frame.cache.FindOrCreate(request);
    if (!pipeline) {
        // 캐시가 까닭을 알린다. NotReady는 만드는 중이라는 뜻이다.
        return Out::Success(pipeline.Error() == ErrorCode::NotReady ? NotReady : NoEvaluator);
    }

    Evaluator evaluator;
    evaluator.owner = owner;
    evaluator.passes = passes;
    evaluator.pipeline = pipeline.Value();
    if (auto pushed = evaluators_.TryPushBack(evaluator); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(static_cast<uint32>(evaluators_.Size() - 1));
}

Result<RayOpacityPlan> RendererGpu::RayOpacityPasses::PlanMesh(const SceneGpuFrame& frame,
                                                               const RenderMesh& mesh,
                                                               Array<ImportedBuffer>& imported,
                                                               Dispatch& out) noexcept {
    using Out = Result<RayOpacityPlan>;
    auto source = sources_.Find(frame, mesh, imported);
    if (!source) {
        return Out::Failure(source.Error());
    }

    if (source.Value() == RayMeshSources::Unreadable) {
        const RenderMeshId id = out.job.key.mesh;
        MeshState* const state = gpu_.MeshStateOf(id);
        if (state != nullptr && !state->rayOpacityReported) {
            state->rayOpacityReported = true;
            Log::Warning(LogRenderer,
                         "Mesh {Mesh} has vertex streams that ray tracing cannot read; rays see "
                         "its masked surfaces without holes and its translucent surfaces cast no "
                         "shadows",
                         id.slot.index);
        }

        return Out::Success(RayOpacityPlan::Impossible);
    }

    if (!RayMeshSources::IsNumber(source.Value())) {
        return Out::Success(source.Value() == RayMeshSources::NotReady
                                ? RayOpacityPlan::Waiting
                                : RayOpacityPlan::Impossible);
    }

    out.source = source.Value();
    return Out::Success(RayOpacityPlan::Planned);
}

Result<RayOpacityPlan> RendererGpu::RayOpacityPasses::PlanTerrain(const SceneGpuFrame& frame,
                                                                  Array<ImportedBuffer>& imported,
                                                                  Dispatch& out) noexcept {
    using Out = Result<RayOpacityPlan>;
    const RayTerrainInputs inputs{renderScene_.Terrains(), sources_, imported, importedTextures_,
                                  terrainFrame_};
    RayTerrainDraw draw;
    auto planned = gpu_.PlanRayTerrain(frame, inputs, out.job.key.row, out.job.terrain, draw);
    if (!planned) {
        return Out::Failure(planned.Error());
    }

    if (!planned.Value()) {
        // 지형이 상한을 넘은 것처럼 풀리지 않는 까닭일 수 있다. 그 테이블을 기다리는 것이 없게 하고
        // 프레임마다 다시 해 본다.
        return Out::Success(RayOpacityPlan::Impossible);
    }

    out.source = draw.source;
    out.inputRecord = draw.inputRecord;
    out.lodBlock = draw.lodBlock;
    out.heightmap = draw.heightmap;
    return Out::Success(RayOpacityPlan::Planned);
}

uint64 RendererGpu::RayOpacityPasses::OpacityTextures(const SceneGpuFrame& frame,
                                                      RenderMaterialId material) noexcept {
    const MaterialGpu* const owner = gpu_.PrepareMaterial(frame.device, material);
    if (owner == nullptr) {
        return 0;
    }

    const uint64 textures = TextureContents(frame.device, frame.handles, owner->textures.View());
    const Renderer& renderer = *gpu_.renderer_;
    const RenderScene* const scene = renderer.FindScene(renderer.LastScene());
    const RenderMaterial* const values = renderer.Materials().Find(material);
    return scene != nullptr && values != nullptr
               ? scene->ParameterCollections().MixRevision(*values, textures)
               : textures;
}

Result<RayOpacityPlan>
RendererGpu::RayOpacityPasses::PlanOpacity(const SceneGpuFrame& frame, const RayOpacityJob& job,
                                           const RenderMesh* mesh,
                                           Array<ImportedBuffer>& imported) noexcept {
    using Out = Result<RayOpacityPlan>;
    auto evaluator = EvaluatorOf(frame, job.key.material,
                                 mesh != nullptr ? RayMeshInput::Static : RayMeshInput::Terrain);
    if (!evaluator) {
        return Out::Failure(evaluator.Error());
    }

    if (evaluator.Value() == NotReady || evaluator.Value() == NoEvaluator) {
        return Out::Success(evaluator.Value() == NotReady ? RayOpacityPlan::Waiting
                                                          : RayOpacityPlan::Impossible);
    }

    Dispatch dispatch;
    dispatch.job = job;
    dispatch.evaluator = evaluator.Value();
    auto planned = mesh != nullptr ? PlanMesh(frame, *mesh, imported, dispatch)
                                   : PlanTerrain(frame, imported, dispatch);
    if (!planned || planned.Value() != RayOpacityPlan::Planned) {
        return planned;
    }

    if (auto pushed = dispatches_.TryPushBack(dispatch); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(RayOpacityPlan::Planned);
}

Result<GraphBufferView>
RendererGpu::RayOpacityPasses::UploadRecords(const SceneGpuFrame& frame) noexcept {
    using Out = Result<GraphBufferView>;
    Array<shader::ShaderUint4> records(*gpu_.allocator_);
    if (auto sized = records.TryResize(dispatches_.Size() * RayOpacityRecordUint4Count); !sized) {
        return Out::Failure(sized.Error());
    }

    for (usize index = 0; index < dispatches_.Size(); ++index) {
        const RayOpacityJob& job = dispatches_[index].job;
        const RayMeshSource& source = sources_[dispatches_[index].source];
        const RenderMesh& mesh = *source.mesh;
        const uint32 indexBytes =
            static_cast<uint32>(graphics::IndexFormatSize(mesh.indices.format));
        const uint32 firstIndex = mesh.sections[job.key.section].firstIndex + job.firstTriangle * 3;
        shader::ShaderUint4* const record = &records[index * RayOpacityRecordUint4Count];
        record[0] = shader::ShaderUint4{
            job.gpuRow, static_cast<uint32>(mesh.indices.offset) + firstIndex * indexBytes,
            indexBytes, job.firstWord * RayTriangleBytes};
        const RayOpacityLayout layout{job.key.transmission};
        record[1] = shader::ShaderUint4{job.triangleCount, layout.Subdivision(job.level), 0u, 0u};
        for (uint32 pair = 0; pair < RayDeformStreamUint4Count; ++pair) {
            record[RayOpacityStreamsUint4 + pair] = source.streams[pair];
        }
    }

    graphics::BufferDesc desc;
    desc.size = records.Size() * sizeof(shader::ShaderUint4);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = frame.graph.CreateBuffer(desc, "RayOpacityRecords");
    if (!buffer) {
        return Out::Failure(buffer.Error());
    }

    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(records.Data()), desc.size);
    if (auto uploaded = frame.graph.UploadBuffer(buffer.Value(), bytes); !uploaded) {
        return Out::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc view;
    view.format = graphics::PixelFormat::RGBA32Uint;
    return frame.graph.CreateBufferView(buffer.Value(), view);
}

Result<void> RendererGpu::RayOpacityPasses::AddOpacityPass(const SceneGpuFrame& frame,
                                                           GraphBufferView output,
                                                           uint32& completed) noexcept {
    RenderGraph& graph = frame.graph;
    auto records = UploadRecords(frame);
    auto bindings = gpu_.RayMaterialConstants(buffers_, 0);
    if (!records || !bindings) {
        return Result<void>::Failure(!records ? records.Error() : bindings.Error());
    }

    GraphPassAccesses accesses(graph);
    DeclareRayMaterialResources(parameters_, accesses);
    accesses.BufferView(output, graphics::ResourceAccess::UavCompute);
    accesses.BufferView(records.Value(), graphics::ResourceAccess::SrvCompute);
    MeshPassParameters base = parameters_;
    base.rayDeformRecords.view = records.Value();
    if (auto created = sources_.CreateParameters(graph, base, accesses); !created) {
        return created;
    }

    Array<GraphTexture> declared(*gpu_.allocator_);
    for (Evaluator& evaluator : evaluators_) {
        auto draw = gpu_.RecordMaterialDraw(frame.device, frame.handles, graph, *evaluator.owner,
                                            evaluator.passes->rayOpacity, accesses,
                                            importedTextures_, declared);
        if (!draw) {
            return Result<void>::Failure(draw.Error());
        }

        evaluator.draw = draw.Value();
    }

    auto list = graph.Arena().TryNewArray<RayOpacityRecord>(dispatches_.Size());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize index = 0; index < dispatches_.Size(); ++index) {
        const Dispatch& dispatch = dispatches_[index];
        const Evaluator& evaluator = evaluators_[dispatch.evaluator];
        const RayMeshSource& source = sources_[dispatch.source];
        RayOpacityRecord& record = list.Value()[index];
        record.material.pipeline = evaluator.pipeline;
        record.material.material = evaluator.draw;
        record.material.parameters = source.parameters;
        record.material.draw.instanceListOffset = dispatch.lodBlock;
        record.material.draw.texCoordCount = source.mesh->texCoordCount;
        record.material.draw.drawFlags = static_cast<uint32>(index);
        record.material.draw.vertexInputRecord = dispatch.inputRecord;
        if (!dispatch.heightmap.IsNull()) {
            accesses.Texture(dispatch.heightmap, graphics::ResourceAccess::SrvCompute);
            record.terrainSlots = &evaluator.passes->rayOpacity.terrainSlots;
            record.heightmap = dispatch.heightmap;
        }

        const RayOpacityJob& job = dispatch.job;
        const uint32 cells =
            RayOpacityLayout{job.key.transmission}.CellsPerTriangle(job.level) * job.triangleCount;
        record.groups = WrapGroupCount(GroupsFor(cells, RayOpacityGroupSize));
    }

    const Span<const RayOpacityRecord> written(list.Value().Data(), list.Value().Size());
    auto added = graph.AddPass(
        RayOpacityPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [written, output, shared = bindings.Value(),
         done = &completed](GraphPassContext& pass) noexcept {
            for (const RayOpacityRecord& record : written) {
                if (const char* failed = ExecuteRayOpacity(pass, record, output, shared);
                    failed != nullptr) {
                    // RaySceneGpu가 다음 프레임에 모두 다시 구한다.
                    Log::Error(LogRenderer,
                               "Masked and translucent surfaces for ray tracing could not bind "
                               "their {What}; they are evaluated again",
                               failed);
                    return;
                }
            }

            platform::AtomicFetchAdd(done, 1u);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

const char* RendererGpu::PrepareRayOpacityPass(const RenderMaterial& material, uint64 meshInput,
                                               uint32 textureCount, MaterialGpu& target) noexcept {
    return PrepareRayMaterialPass(material, RayOpacityComputeType.hash, meshInput,
                                  RayOpacityBindingNames(), textureCount, target.rayOpacity,
                                  target.hasRayOpacity);
}

} // namespace rocks::render
