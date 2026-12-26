#include <Renderer/RendererGpu.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RayVertexDeformer.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RendererRayScenes.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/SkinRecords.h>
#include <Renderer/TerrainFrame.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RaySceneLayout.h>
#include <TraceCapture/TraceCpuScope.h>

#include "RayMaterialDispatch.h"
#include "RendererGpuRayOpacity.h"
#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"

// 광선 추적 장면의 움직이는 정점(Docs/Design/RayScene 4.7절)을 머티리얼 셰이더로 쓴다.
namespace rocks::render {

namespace {

TraceScopeName RayVertexDeformPassName("Renderer.RayVertexDeform");

// 임시 버퍼 하나에 이어 담는 byte의 상한이다. 한 표면이 이보다 크면 버퍼 하나를 혼자 쓴다.
constexpr uint64 RayDeformBufferBytes = 64ull * 1024 * 1024;

// 메시 pass의 이름 테이블이고, Forward+ 광원 자리 둘을 정점 버퍼와 레코드가 쓴다.
graphics::PipelineBindingNames RayDeformBindingNames() noexcept {
    graphics::PipelineBindingNames names = MeshPassBindingNames();
    names.bufferViews[ForwardLightDataSlot] = RayDeformVerticesName;
    names.bufferViews[ForwardLightGridSlot] = RayDeformRecordsName;
    names.writableBuffers[0] = RayDeformedVerticesName;
    return names;
}

const RenderMeshClothSection* ClothSectionOf(const RenderMesh& mesh, uint32 section) noexcept {
    for (const RenderMeshClothSection& cloth : mesh.clothSections) {
        if (cloth.section == section) {
            return &cloth;
        }
    }

    return nullptr;
}

// dispatch 하나를 실행할 값이다(그래프 arena).
struct RayDeformRecord {
    RayMaterialDispatch material;
    GraphBufferView output;
    ComputeGroupCount groups;
    // 지형의 heightmap과 묶는 자리다(지형이 아니면 null).
    const TerrainBindingSlots* terrainSlots = nullptr;
    GraphTexture heightmap;
};

void ExecuteRayDeforms(GraphPassContext& pass, Span<const RayDeformRecord> records,
                       const SharedConstantBindings& bindings, uint32* failures) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    for (const RayDeformRecord& record : records) {
        const char* failed = BindRayMaterial(pass, bindings, record.material);
        if (failed == nullptr && record.terrainSlots != nullptr &&
            !BindTerrainHeightmap(pass, *record.terrainSlots, record.heightmap, true)) {
            failed = "terrain heightmap";
        }

        if (failed != nullptr) {
            // 이 정점으로 빌드한 BLAS는 RaySceneGpu가 버린다.
            if (platform::AtomicFetchAdd(failures, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Moving vertices for ray tracing could not bind their {What}; the ray "
                           "scene is empty this frame",
                           failed);
            }
        } else {
            commands.SetWritableBufferView(0, pass.View(record.output));
            commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
        }

        // 다음 머티리얼의 같은 자리 샘플러가 지형의 것을 이어받지 않게 푼다.
        if (record.terrainSlots != nullptr) {
            UnbindTerrainHeightmap(commands, *record.terrainSlots, true);
        }
    }
}

} // namespace

// 구획마다 평가할 머티리얼을 고르고 dispatch를 모은다.
class RendererGpu::RayDeformPasses final : public RayVertexDeformer {
public:
    RayDeformPasses(RendererGpu& gpu, const RenderScene& scene, SceneBuffers& buffers,
                    const MeshPassParameters& parameters,
                    Array<ImportedTexture>& importedTextures) noexcept
        : gpu_(gpu), scene_(scene), buffers_(buffers), parameters_(parameters),
          importedTextures_(importedTextures), evaluators_(*gpu.allocator_),
          dispatches_(*gpu.allocator_), jobs_(*gpu.allocator_), sources_(*gpu.allocator_) {
    }

    Result<bool> PlanDeform(const SceneGpuFrame& frame, RayVertexDeformJob& job,
                            Array<ImportedBuffer>& imported) noexcept override;
    Result<void> AddDeformPass(const SceneGpuFrame& frame, Span<RayVertexDeformJob> jobs,
                               uint32& failures) noexcept override;

private:
    // 메시가 읽는 정점 입력이다.
    enum class MeshInput : uint8 {
        Static,
        Skinned,
        Morph,
        Cloth,
        Terrain
    };

    static constexpr uint32 NoEvaluator = 0xFFFF'FFFFu;

    // 정점을 평가하는 머티리얼 셰이더 하나다. 상수와 텍스처는 owner의 것이다.
    struct Evaluator {
        const MaterialGpu* owner = nullptr;
        const MaterialGpu* passes = nullptr;
        graphics::PipelineHandle pipeline;
        const MaterialDraw* draw = nullptr;
    };

    // 메시 하나의 정점을 읽는 파라미터와 레코드의 stream 칸이다. 지형의 격자는 정점 버퍼가 없다.
    struct MeshSource {
        const RenderMesh* mesh = nullptr;
        const MeshPassParameters* parameters = nullptr;
        GraphBuffer vertices;
        shader::ShaderUint4 streams[RayDeformStreamUint4Count] = {};
    };

    struct Dispatch {
        uint32 job = 0;
        uint32 evaluator = 0;
        uint32 source = 0;
        // MeshDraw의 정점 입력 레코드와 (지형이면) LOD 블록의 시작이다.
        uint32 inputRecord = 0;
        uint32 lodBlock = 0;
        GraphTexture heightmap;
        uint32 firstVertex = 0;
        uint32 vertexCount = 0;
        // 정점 0의 자리다(일의 첫 byte에서).
        uint64 offset = 0;
    };

    struct Job {
        uint64 bytes = 0;
        uint32 buffer = 0;
        uint64 offset = 0;
    };

    static uint64 InputHashOf(MeshInput input) noexcept;
    static MaterialGpu* PassesOf(MaterialGpu* owner, MeshInput input) noexcept;
    MaterialGpu* OwnEvaluator(const SceneGpuFrame& frame, RenderMaterialId id,
                              MeshInput input) noexcept;
    Result<uint32> EvaluatorOf(const SceneGpuFrame& frame, RenderMaterialId id,
                               MeshInput input) noexcept;
    Result<GraphTexture> HeightmapOf(const SceneGpuFrame& frame, uint32 row) noexcept;
    Result<bool> PlanTerrain(const SceneGpuFrame& frame, RayVertexDeformJob& job) noexcept;
    Result<uint32> SourceOf(const SceneGpuFrame& frame, const RayVertexDeformJob& job,
                            Array<ImportedBuffer>& imported) noexcept;
    Result<bool> PlanSections(const SceneGpuFrame& frame, RayVertexDeformJob& job, uint32 source,
                              uint64& bytes) noexcept;
    Result<void> CreateBuffers(const SceneGpuFrame& frame, Array<GraphBuffer>& buffers) noexcept;
    Result<GraphBufferView> UploadRecords(const SceneGpuFrame& frame,
                                          Span<const RayVertexDeformJob> jobs) noexcept;
    Result<void> FillParameters(const SceneGpuFrame& frame, GraphBufferView records) noexcept;

    RendererGpu& gpu_;
    const RenderScene& scene_;
    SceneBuffers& buffers_;
    const MeshPassParameters& parameters_;
    Array<ImportedTexture>& importedTextures_;
    Array<Evaluator> evaluators_;
    Array<Dispatch> dispatches_;
    Array<Job> jobs_;
    Array<MeshSource> sources_;
    TerrainDrawFrame terrainFrame_;
};

uint64 RendererGpu::RayDeformPasses::InputHashOf(MeshInput input) noexcept {
    switch (input) {
    case MeshInput::Skinned:
        return SkinnedMeshVertexInputName.hash;
    case MeshInput::Morph:
        return SkinnedMeshMorphVertexInputName.hash;
    case MeshInput::Cloth:
        return SkinnedMeshClothVertexInputName.hash;
    case MeshInput::Terrain:
        return TerrainVertexInputName.hash;
    case MeshInput::Static:
        break;
    }

    return StaticMeshVertexInputName.hash;
}

RendererGpu::MaterialGpu* RendererGpu::RayDeformPasses::PassesOf(MaterialGpu* owner,
                                                                 MeshInput input) noexcept {
    if (owner == nullptr) {
        return nullptr;
    }

    switch (input) {
    case MeshInput::Skinned:
        return owner->skinned.Get();
    case MeshInput::Morph:
        return owner->morph.Get();
    case MeshInput::Cloth:
        return owner->cloth.Get();
    case MeshInput::Terrain:
        return owner->terrain.Get();
    case MeshInput::Static:
        break;
    }

    return owner;
}

// 구획의 머티리얼이 정점을 옮기면 그 머티리얼이다. 셰이더가 없으면 null이고 한 번 알린다. 정점
// 입력의 pass가 아예 없는 머티리얼은 래스터도 엔진 기본으로 그리고 알린다.
RendererGpu::MaterialGpu* RendererGpu::RayDeformPasses::OwnEvaluator(const SceneGpuFrame& frame,
                                                                     RenderMaterialId id,
                                                                     MeshInput input) noexcept {
    const RenderMaterial* const material = gpu_.renderer_->Materials().Find(id);
    if (material == nullptr || !RayVertexDeformNeeded(MaterialTraitsForVertexInput(
                                   material->traits, InputHashOf(input)))) {
        return nullptr;
    }

    MaterialGpu* const owner = gpu_.PrepareMaterial(frame.device, id);
    const MaterialGpu* const passes = PassesOf(owner, input);
    if (passes == nullptr || passes->hasRayDeform) {
        return passes != nullptr ? owner : nullptr;
    }

    if (!owner->rayDeformMissingReported) {
        owner->rayDeformMissingReported = true;
        Log::Warning(LogRenderer,
                     "Render material {Index}:{Generation} has no usable ray tracing vertex "
                     "shader; rays see its surfaces without the world position offset",
                     id.slot.index, id.slot.generation);
    }

    return nullptr;
}

// 머티리얼(null이면 엔진 기본)의 정점을 평가할 셰이더의 번호다. 아직 쓸 수 없으면 NoEvaluator다.
Result<uint32> RendererGpu::RayDeformPasses::EvaluatorOf(const SceneGpuFrame& frame,
                                                         RenderMaterialId material,
                                                         MeshInput input) noexcept {
    using Out = Result<uint32>;
    MaterialGpu* owner = OwnEvaluator(frame, material, input);

    if (owner == nullptr) {
        const RenderMaterialId id = gpu_.renderer_->Materials().EngineDefault();
        owner = gpu_.PrepareMaterial(frame.device, id);
        const MaterialGpu* const passes = PassesOf(owner, input);
        if (passes == nullptr || !passes->hasRayDeform) {
            if (owner != nullptr && !owner->rayDeformMissingReported) {
                owner->rayDeformMissingReported = true;
                Log::Error(LogRenderer,
                           "The engine default material {Index}:{Generation} has no ray tracing "
                           "vertex shader; rays do not see moving meshes or terrain",
                           id.slot.index, id.slot.generation);
            }

            return Out::Success(NoEvaluator);
        }
    }

    const MaterialGpu* const passes = PassesOf(owner, input);
    for (uint32 index = 0; index < evaluators_.Size(); ++index) {
        if (evaluators_[index].passes == passes) {
            return Out::Success(index);
        }
    }

    ComputePipelineRequest request;
    request.set = passes->rayDeform.computeSet;
    request.computeEntry = passes->rayDeform.computeEntry;
    request.state.drawConstantBytes = sizeof(MeshDrawConstants);
    request.state.bindings = RayDeformBindingNames();
    auto pipeline = frame.cache.FindOrCreate(request);
    if (!pipeline) {
        // 캐시가 까닭을 알린다.
        return Out::Success(NoEvaluator);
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

// 메시의 정점 버퍼 번호다. 쓸 수 없으면 NoEvaluator다.
Result<uint32> RendererGpu::RayDeformPasses::SourceOf(const SceneGpuFrame& frame,
                                                      const RayVertexDeformJob& job,
                                                      Array<ImportedBuffer>& imported) noexcept {
    using Out = Result<uint32>;
    for (uint32 index = 0; index < sources_.Size(); ++index) {
        if (sources_[index].mesh == job.mesh) {
            return Out::Success(index);
        }
    }

    const RenderMesh& mesh = *job.mesh;
    MeshSource source;
    source.mesh = job.mesh;
    const uint64 limit = frame.device.Caps().limits.storageBufferBytes;
    const uint64 copyBytes = uint64{mesh.vertexCount} * RayDeformPositionBytes;
    if (mesh.vertexCount == 0 || copyBytes > limit ||
        !EncodeRayDeformStreams(mesh, source.streams)) {
        MeshState* const state = gpu_.MeshStateOf(job.meshId);
        if (state != nullptr && !state->rayDeformReported) {
            state->rayDeformReported = true;
            Log::Warning(LogRenderer,
                         "Mesh {Mesh} has vertex streams that ray tracing cannot move; rays do "
                         "not see its moving instances",
                         job.meshId.slot.index);
        }

        return Out::Success(NoEvaluator);
    }

    const RenderHandle handle{mesh.streams[0].buffer.slot};
    auto state = frame.handles.State(handle);
    if (!state || state.Value() != RenderResourceState::Ready) {
        return Out::Success(NoEvaluator);
    }

    auto vertices = ImportBufferOnce(frame.graph, imported, handle, "RayMeshVertices");
    if (!vertices) {
        return Out::Failure(vertices.Error());
    }

    source.vertices = vertices.Value();
    if (auto pushed = sources_.TryPushBack(source); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(static_cast<uint32>(sources_.Size() - 1));
}

// 구획마다 dispatch를 더하고 정점 0의 자리를 적는다. 같은 셰이더와 skin 레코드로 평가하는 구획들은
// 한 벌을 나눠 쓴다. 천 구획은 자기 정점만 쓰지만, 색인이 메시의 정점 번호이므로 자리는 한 벌이다.
Result<bool> RendererGpu::RayDeformPasses::PlanSections(const SceneGpuFrame& frame,
                                                        RayVertexDeformJob& job, uint32 source,
                                                        uint64& bytes) noexcept {
    using Out = Result<bool>;
    const RenderMesh& mesh = *job.mesh;
    const uint32 number = static_cast<uint32>(jobs_.Size());
    const usize first = dispatches_.Size();
    const bool skinned = scene_.Kind(job.row) == RenderInstanceKind::SkinnedMesh;
    usize written = 0;
    for (uint32 section = 0; section < mesh.sections.Size(); ++section) {
        if (mesh.sections[section].indexCount == 0) {
            continue;
        }

        const RenderMeshClothSection* const cloth =
            skinned ? ClothSectionOf(mesh, section) : nullptr;
        const uint32 skinRecord = skinned ? gpu_.SkinRecordOf(job.row, &mesh, section) : 0u;
        const MeshInput input = !skinned                     ? MeshInput::Static
                                : cloth != nullptr           ? MeshInput::Cloth
                                : mesh.morphTargetCount != 0 ? MeshInput::Morph
                                                             : MeshInput::Skinned;
        const bool own =
            scene_.SectionStates(job.row)[section].choice == SectionMaterialChoice::Own;
        const RenderMaterialId material =
            own ? scene_.SectionMaterials(job.row)[section] : RenderMaterialId{};
        auto evaluator = skinRecord != NoSkinRecord ? EvaluatorOf(frame, material, input)
                                                    : Result<uint32>::Success(NoEvaluator);
        if (!evaluator) {
            return Out::Failure(evaluator.Error());
        }

        if (evaluator.Value() == NoEvaluator) {
            return Out::Success(false);
        }

        const Dispatch* shared = nullptr;
        for (usize index = first; cloth == nullptr && index < dispatches_.Size(); ++index) {
            const Dispatch& planned = dispatches_[index];
            if (planned.evaluator == evaluator.Value() && planned.inputRecord == skinRecord) {
                shared = &planned;
                break;
            }
        }

        if (shared != nullptr) {
            job.sectionOffsets[written++] = static_cast<uint32>(shared->offset);
            continue;
        }

        Dispatch dispatch;
        dispatch.job = number;
        dispatch.evaluator = evaluator.Value();
        dispatch.source = source;
        dispatch.inputRecord = skinRecord;
        dispatch.firstVertex = cloth != nullptr ? cloth->firstVertex : 0u;
        dispatch.vertexCount = cloth != nullptr ? cloth->vertexCount : mesh.vertexCount;
        dispatch.offset = bytes;
        bytes += uint64{mesh.vertexCount} * RayDeformPositionBytes;
        if (bytes > frame.device.Caps().limits.storageBufferBytes) {
            MeshState* const state = gpu_.MeshStateOf(job.meshId);
            if (state != nullptr && !state->rayDeformReported) {
                state->rayDeformReported = true;
                Log::Warning(LogRenderer,
                             "Mesh {Mesh} needs more moving vertices than one device buffer "
                             "holds; rays do not see its moving instances",
                             job.meshId.slot.index);
            }

            return Out::Success(false);
        }

        if (auto pushed = dispatches_.TryPushBack(dispatch); !pushed) {
            return Out::Failure(pushed.Error());
        }

        job.sectionOffsets[written++] = static_cast<uint32>(dispatch.offset);
    }

    return Out::Success(written != 0);
}

// 지형 행의 heightmap이다. 아직 올라오지 않았으면 빈 값이고, 쓸 수 없으면 래스터와 같은 검정이다.
Result<GraphTexture> RendererGpu::RayDeformPasses::HeightmapOf(const SceneGpuFrame& frame,
                                                               uint32 row) noexcept {
    const RenderHandle handle{scene_.Terrains().Desc(row).heightmap.slot};
    auto state = frame.handles.State(handle);
    if (state && state.Value() == RenderResourceState::Pending) {
        return Result<GraphTexture>::Success(GraphTexture{});
    }

    if (state && state.Value() == RenderResourceState::Ready) {
        return ImportTextureOnce(frame.device, frame.handles, frame.graph, importedTextures_,
                                 handle);
    }

    terrainFrame_.graph = &frame.graph;
    return gpu_.TerrainFallbackHeightmap(terrainFrame_);
}

// 지형 component 하나다(4.8절). 정점 버퍼 대신 격자의 크기를 stream 칸으로 준다.
Result<bool> RendererGpu::RayDeformPasses::PlanTerrain(const SceneGpuFrame& frame,
                                                       RayVertexDeformJob& job) noexcept {
    using Out = Result<bool>;
    const TerrainFrame& terrain = gpu_.renderer_->Terrain();
    if (terrain.overLimit || job.row >= terrain.recordOfRow.Size() ||
        terrain.recordOfRow[job.row] == NoTerrainRecord) {
        return Out::Success(false);
    }

    auto heightmap = HeightmapOf(frame, job.row);
    if (!heightmap || heightmap.Value().IsNull()) {
        return heightmap ? Out::Success(false) : Out::Failure(heightmap.Error());
    }

    auto grid = gpu_.terrainRayGrids_.Find(frame.device, frame.handles, job.terrain.sideVertices,
                                           job.terrain.subsections);
    if (!grid) {
        // 캐시가 까닭을 알린다.
        return Out::Success(false);
    }

    auto evaluator = EvaluatorOf(frame, job.terrain.material, MeshInput::Terrain);
    if (!evaluator || evaluator.Value() == NoEvaluator) {
        return evaluator ? Out::Success(false) : Out::Failure(evaluator.Error());
    }

    uint32 source = 0;
    while (source < sources_.Size() && sources_[source].mesh != grid.Value()) {
        ++source;
    }

    if (source == sources_.Size()) {
        MeshSource made;
        made.mesh = grid.Value();
        made.streams[RayDeformTerrainUint4 - RayDeformStreamsUint4] = shader::ShaderUint4{
            job.terrain.sideVertices, job.terrain.subsections, job.terrain.lodBias, 0u};
        if (auto pushed = sources_.TryPushBack(made); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    Dispatch dispatch;
    dispatch.job = static_cast<uint32>(jobs_.Size());
    dispatch.evaluator = evaluator.Value();
    dispatch.source = source;
    dispatch.inputRecord = terrain.recordOfRow[job.row];
    dispatch.lodBlock = job.terrain.lodBlock * terrain.lodCellCount;
    dispatch.heightmap = heightmap.Value();
    dispatch.vertexCount = grid.Value()->vertexCount;
    Job entry;
    entry.bytes = uint64{dispatch.vertexCount} * RayDeformPositionBytes;
    if (!dispatches_.TryPushBack(dispatch) || !jobs_.TryPushBack(entry)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    job.mesh = grid.Value();
    job.sectionOffsets[0] = 0;
    return Out::Success(true);
}

Result<bool> RendererGpu::RayDeformPasses::PlanDeform(const SceneGpuFrame& frame,
                                                      RayVertexDeformJob& job,
                                                      Array<ImportedBuffer>& imported) noexcept {
    using Out = Result<bool>;
    if (job.terrain.IsTerrain()) {
        return PlanTerrain(frame, job);
    }

    auto source = SourceOf(frame, job, imported);
    if (!source) {
        return Out::Failure(source.Error());
    }

    if (source.Value() == NoEvaluator) {
        return Out::Success(false);
    }

    const usize first = dispatches_.Size();
    Job entry;
    auto planned = PlanSections(frame, job, source.Value(), entry.bytes);
    if (!planned) {
        return planned;
    }

    if (!planned.Value()) {
        // 앞 구획들이 더한 dispatch를 뺀다.
        if (auto removed = dispatches_.TryResize(first); !removed) {
            return Out::Failure(removed.Error());
        }

        return planned;
    }

    if (auto pushed = jobs_.TryPushBack(entry); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return planned;
}

// 일들을 차례로 버퍼에 담는다.
Result<void> RendererGpu::RayDeformPasses::CreateBuffers(const SceneGpuFrame& frame,
                                                         Array<GraphBuffer>& buffers) noexcept {
    const uint64 capacity =
        math::Min(RayDeformBufferBytes, uint64{frame.device.Caps().limits.storageBufferBytes});
    for (usize first = 0; first < jobs_.Size();) {
        uint64 bytes = 0;
        usize end = first;
        while (end < jobs_.Size() && (end == first || bytes + jobs_[end].bytes <= capacity)) {
            jobs_[end].buffer = static_cast<uint32>(buffers.Size());
            jobs_[end].offset = bytes;
            bytes += jobs_[end].bytes;
            ++end;
        }

        graphics::BufferDesc desc;
        desc.size = bytes;
        desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                     graphics::BufferUsage::Raw;
        auto buffer = frame.graph.CreateBuffer(desc, "RayDeformedVertices");
        if (!buffer) {
            return Result<void>::Failure(buffer.Error());
        }

        if (auto pushed = buffers.TryPushBack(buffer.Value()); !pushed) {
            return pushed;
        }

        first = end;
    }

    return Result<void>::Success();
}

Result<GraphBufferView>
RendererGpu::RayDeformPasses::UploadRecords(const SceneGpuFrame& frame,
                                            Span<const RayVertexDeformJob> jobs) noexcept {
    using Out = Result<GraphBufferView>;
    Array<shader::ShaderUint4> records(*gpu_.allocator_);
    if (auto sized = records.TryResize(dispatches_.Size() * RayDeformRecordUint4Count); !sized) {
        return Out::Failure(sized.Error());
    }

    for (usize index = 0; index < dispatches_.Size(); ++index) {
        const Dispatch& dispatch = dispatches_[index];
        shader::ShaderUint4* const record = &records[index * RayDeformRecordUint4Count];
        const uint64 output = jobs_[dispatch.job].offset + dispatch.offset +
                              uint64{dispatch.firstVertex} * RayDeformPositionBytes;
        record[0] = shader::ShaderUint4{jobs[dispatch.job].gpuRow, dispatch.firstVertex,
                                        dispatch.vertexCount, static_cast<uint32>(output)};
        for (uint32 pair = 0; pair < RayDeformStreamUint4Count; ++pair) {
            record[RayDeformStreamsUint4 + pair] = sources_[dispatch.source].streams[pair];
        }
    }

    graphics::BufferDesc desc;
    desc.size = records.Size() * sizeof(shader::ShaderUint4);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = frame.graph.CreateBuffer(desc, "RayDeformRecords");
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

// 메시마다 장면 파라미터를 복사하고 정점 버퍼와 레코드를 더한다.
Result<void> RendererGpu::RayDeformPasses::FillParameters(const SceneGpuFrame& frame,
                                                          GraphBufferView records) noexcept {
    for (MeshSource& source : sources_) {
        graphics::BufferViewDesc raw;
        raw.kind = graphics::BufferViewKind::Raw;
        auto vertices = source.vertices.IsNull()
                            ? Result<GraphBufferView>::Success(GraphBufferView{})
                            : frame.graph.CreateBufferView(source.vertices, raw);
        auto* const parameters = frame.graph.AllocateParameters<MeshPassParameters>();
        if (!vertices || parameters == nullptr) {
            return Result<void>::Failure(!vertices ? vertices.Error() : ErrorCode::OutOfMemory);
        }

        *parameters = parameters_;
        parameters->rayDeformVertices.view = vertices.Value();
        parameters->rayDeformRecords.view = records;
        source.parameters = parameters;
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::RayDeformPasses::AddDeformPass(const SceneGpuFrame& frame,
                                                         Span<RayVertexDeformJob> jobs,
                                                         uint32& failures) noexcept {
    RenderGraph& graph = frame.graph;
    Array<GraphBuffer> buffers(*gpu_.allocator_);
    if (auto created = CreateBuffers(frame, buffers); !created) {
        return created;
    }

    auto records = UploadRecords(frame, jobs);
    auto bindings = gpu_.RayMaterialConstants(buffers_);
    if (!records || !bindings) {
        return Result<void>::Failure(!records ? records.Error() : bindings.Error());
    }

    if (auto filled = FillParameters(frame, records.Value()); !filled) {
        return filled;
    }

    GraphPassAccesses accesses(graph);
    DeclareRayMaterialResources(parameters_, accesses);
    accesses.BufferView(records.Value(), graphics::ResourceAccess::SrvCompute);
    for (const MeshSource& source : sources_) {
        if (!source.vertices.IsNull()) {
            accesses.BufferView(source.parameters->rayDeformVertices.view,
                                graphics::ResourceAccess::SrvCompute);
        }
    }

    for (const Dispatch& dispatch : dispatches_) {
        if (!dispatch.heightmap.IsNull()) {
            accesses.Texture(dispatch.heightmap, graphics::ResourceAccess::SrvCompute);
        }
    }

    Array<GraphBufferView> outputs(*gpu_.allocator_);
    for (const GraphBuffer buffer : buffers) {
        graphics::BufferViewDesc raw;
        raw.kind = graphics::BufferViewKind::Raw;
        raw.access = graphics::ViewAccess::ReadWrite;
        auto output = graph.CreateBufferView(buffer, raw);
        if (!output || !outputs.TryPushBack(output.Value())) {
            return Result<void>::Failure(!output ? output.Error() : ErrorCode::OutOfMemory);
        }

        accesses.BufferView(output.Value(), graphics::ResourceAccess::UavCompute);
    }

    Array<GraphTexture> declared(*gpu_.allocator_);
    for (Evaluator& evaluator : evaluators_) {
        auto draw = gpu_.RecordMaterialDraw(frame.device, frame.handles, graph, *evaluator.owner,
                                            evaluator.passes->rayDeform, accesses,
                                            importedTextures_, declared);
        if (!draw) {
            return Result<void>::Failure(draw.Error());
        }

        evaluator.draw = draw.Value();
    }

    auto list = graph.Arena().TryNewArray<RayDeformRecord>(dispatches_.Size());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize index = 0; index < dispatches_.Size(); ++index) {
        const Dispatch& dispatch = dispatches_[index];
        const Evaluator& evaluator = evaluators_[dispatch.evaluator];
        RayDeformRecord& record = list.Value()[index];
        record.material.pipeline = evaluator.pipeline;
        record.material.material = evaluator.draw;
        record.material.parameters = sources_[dispatch.source].parameters;
        record.material.draw.instanceListOffset = dispatch.lodBlock;
        record.material.draw.texCoordCount = jobs[dispatch.job].mesh->texCoordCount;
        record.material.draw.drawFlags = static_cast<uint32>(index);
        record.material.draw.vertexInputRecord = dispatch.inputRecord;
        if (!dispatch.heightmap.IsNull()) {
            record.terrainSlots = &evaluator.passes->rayDeform.terrainSlots;
            record.heightmap = dispatch.heightmap;
        }

        record.output = outputs[jobs_[dispatch.job].buffer];
        record.groups = WrapGroupCount(GroupsFor(dispatch.vertexCount, RayDeformGroupSize));
    }

    for (usize index = 0; index < jobs.Size(); ++index) {
        jobs[index].vertices = buffers[jobs_[index].buffer];
        for (uint32& offset : jobs[index].sectionOffsets) {
            offset += static_cast<uint32>(jobs_[index].offset);
        }
    }

    const Span<const RayDeformRecord> written(list.Value().Data(), list.Value().Size());
    auto added = graph.AddPass(
        RayVertexDeformPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [written, shared = bindings.Value(), failed = &failures](GraphPassContext& pass) noexcept {
            ExecuteRayDeforms(pass, written, shared, failed);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

const char* RendererGpu::PrepareRayDeformPass(const RenderMaterial& material, uint64 meshInput,
                                              uint32 textureCount, MaterialGpu& target) noexcept {
    return PrepareRayMaterialPass(material, RayVertexDeformComputeType.hash, meshInput,
                                  RayDeformBindingNames(), textureCount, target.rayDeform,
                                  target.hasRayDeform);
}

const char* RendererGpu::PrepareRayMaterialPass(const RenderMaterial& material, uint64 shaderType,
                                                uint64 meshInput,
                                                const graphics::PipelineBindingNames& names,
                                                uint32 textureCount, MaterialPassShaders& shaders,
                                                bool& ready) noexcept {
    auto entry = project_->FindMaterialEntry(material.bundleId, shaderType, meshInput);
    if (!entry || !project_->EntryFeaturesSupported(entry.Value())) {
        return nullptr;
    }

    if (!OpenMaterialComputePass(*project_, entry.Value(), names, textureCount, shaders)) {
        return "ray tracing material binding maps could not be built";
    }

    for (const SharedConstantSlotUse& use : shaders.slotMap.Uses()) {
        bool known = false;
        for (const char* name : {"View", "Scene", "SkyLight"}) {
            auto slot = slots_->FindByName(name);
            known = known || (slot && slot.Value() == use.slot);
        }

        if (!known) {
            return nullptr;
        }
    }

    ready = true;
    return nullptr;
}

Result<SharedConstantBindings> RendererGpu::RayMaterialConstants(SceneBuffers& buffers) noexcept {
    using Out = Result<SharedConstantBindings>;
    auto view = ViewConstantBlock(buffers, 0);
    auto skyLight = SkyLightConstantBlock(buffers);
    if (!view || !skyLight) {
        return Out::Failure(!view ? view.Error() : skyLight.Error());
    }

    SharedConstantBindings bindings(*slots_);
    if (!bindings.Bind("View", view.Value()) ||
        !bindings.Bind("Scene", buffers.sceneConstants.Get()) ||
        !bindings.Bind("SkyLight", skyLight.Value())) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    return Out::Success(bindings);
}

void RendererGpu::DeclareRayMaterialResources(const MeshPassParameters& parameters,
                                              GraphPassAccesses& accesses) noexcept {
    constexpr graphics::ResourceAccess Read = graphics::ResourceAccess::SrvCompute;
    const SceneResources& scene = parameters.sceneResources;
    accesses.BufferView(scene.instanceData.view, Read)
        .BufferView(scene.instanceIndices.view, Read)
        .BufferView(scene.skinData.view, Read)
        .BufferView(scene.morphDeltas.view, Read)
        .BufferView(scene.clothVertices.view, Read)
        .BufferView(scene.terrainData.view, Read)
        .BufferView(scene.particleData.view, Read);
    const SystemTextureResources& system = parameters.systemTextures;
    if (!system.perlinNoiseGradient.texture.IsNull()) {
        accesses.Texture(system.perlinNoiseGradient.texture, Read)
            .Texture(system.perlinNoise3D.texture, Read);
    }
}

Result<void> RendererGpu::PrepareRayScene(const SceneGpuFrame& frame, RenderSceneId scene,
                                          const RenderScene& renderScene, SceneBuffers& buffers,
                                          const MeshPassParameters& parameters,
                                          Array<ImportedBuffer>& imported,
                                          Array<ImportedTexture>& importedTextures) noexcept {
    RayDeformPasses deformer(*this, renderScene, buffers, parameters, importedTextures);
    RayOpacityPasses evaluator(*this, buffers, parameters, importedTextures);
    return rayScenes_.Prepare(frame, renderer_->RayScenes(), scene, renderer_->Meshes(),
                              parameters.sceneResources.instanceData.view, &deformer, &evaluator,
                              imported);
}

} // namespace rocks::render
