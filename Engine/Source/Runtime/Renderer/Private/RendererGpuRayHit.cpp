#include "RendererGpuRayHit.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/IndexFormat.h>
#include <Platform/Atomics.h>
#include <RenderBase/PipelineCache.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RendererRayScenes.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/SkinRecords.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>
#include <TraceCapture/TraceCpuScope.h>

#include "RayMaterialDispatch.h"
#include "RendererGpuRayDecals.h"
#include "TextureContents.h"

namespace rocks::render {

namespace {

TraceScopeName RayHitSurfacePassName("Renderer.RayHitSurface");

// 메시 pass의 이름 테이블이고, Forward+ 광원 자리 둘과 간접광 볼륨 자리 셋을 정점과 index, 레코드,
// 히트가 쓴다.
graphics::PipelineBindingNames RayHitSurfaceBindingNames() noexcept {
    graphics::PipelineBindingNames names = MeshPassBindingNames();
    names.bufferViews[ForwardLightDataSlot] = RayDeformVerticesName;
    names.bufferViews[ForwardLightGridSlot] = RayDeformRecordsName;
    names.bufferViews[RadiaTranslucencySlot] = RayDeformIndicesName;
    names.bufferViews[RadiaTranslucencyProbeTableSlot] = RayHitsName;
    names.bufferViews[RadiaTranslucencyProbeCellsSlot] = RayHitListsName;
    names.writableBuffers[0] = RaySurfacesOutputName;
    return names;
}

// dispatch 하나를 실행할 값이다(그래프 arena).
struct RayHitSurfaceRecord {
    RayMaterialDispatch material;
    // 간접 인자의 자리(byte)다.
    uint64 arguments = 0;
    // 지형의 heightmap과 묶는 자리다(지형이 아니면 null).
    const TerrainBindingSlots* terrainSlots = nullptr;
    GraphTexture heightmap;
};

struct RayHitSurfacePass {
    Span<const RayHitSurfaceRecord> records;
    GraphBufferView output;
    GraphBuffer arguments;
    uint32* failures = nullptr;
};

void ExecuteRayHitSurfaces(GraphPassContext& pass, const RayHitSurfacePass& inputs,
                           const SharedConstantBindings& bindings) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    for (const RayHitSurfaceRecord& record : inputs.records) {
        const char* failed = BindRayMaterial(pass, bindings, record.material);
        if (failed == nullptr && record.terrainSlots != nullptr &&
            !BindTerrainHeightmap(pass, *record.terrainSlots, record.heightmap,
                                  TerrainHeightmapUse::SurfaceCompute)) {
            failed = "terrain heightmap";
        }

        if (failed == nullptr) {
            commands.SetWritableBufferView(0, pass.View(inputs.output));
            commands.DispatchIndirect(pass.Buffer(inputs.arguments), record.arguments);
        } else if (platform::AtomicFetchAdd(inputs.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Materials at ray hits could not bind their {What}; rays see no surface "
                       "there",
                       failed);
        }

        // 다음 머티리얼의 같은 자리 샘플러가 지형의 것을 이어받지 않게 푼다.
        if (record.terrainSlots != nullptr) {
            UnbindTerrainHeightmap(commands, *record.terrainSlots, true);
        }
    }
}

} // namespace

// 머티리얼의 표면을 구할 셰이더의 번호다. 아직 쓸 수 없으면 NotReady다. 정점 입력의 pass가 아예
// 없는 머티리얼은 래스터처럼 엔진 기본 머티리얼로 구한다.
Result<uint32> RendererGpu::RayHitPasses::EvaluatorOf(const SceneGpuFrame& frame,
                                                      RenderMaterialId id,
                                                      RayMeshInput input) noexcept {
    using Out = Result<uint32>;
    MaterialGpu* owner = gpu_.PrepareMaterial(frame.device, id);
    if (owner == nullptr) {
        return Out::Success(NotReady);
    }

    const MaterialGpu* passes = RayMeshPassesOf(owner, input);
    if (passes == nullptr) {
        owner = gpu_.PrepareMaterial(frame.device, gpu_.renderer_->Materials().EngineDefault());
        passes = RayMeshPassesOf(owner, input);
        if (passes == nullptr) {
            return Out::Success(NotReady);
        }
    }

    if (!passes->hasRayHitSurface) {
        if (!owner->rayHitMissingReported) {
            owner->rayHitMissingReported = true;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no usable ray hit shader; rays "
                         "see no surface where they hit it",
                         owner->id.slot.index, owner->id.slot.generation);
        }

        return Out::Success(NotReady);
    }

    for (uint32 index = 0; index < evaluators_.Size(); ++index) {
        if (evaluators_[index].passes == passes) {
            return Out::Success(index);
        }
    }

    ComputePipelineRequest request;
    request.set = passes->rayHitSurface.computeSet;
    request.computeEntry = passes->rayHitSurface.computeEntry;
    request.state.drawConstantBytes = sizeof(MeshDrawConstants);
    request.state.bindings = RayHitSurfaceBindingNames();
    auto pipeline = frame.cache.FindOrCreate(request);
    if (!pipeline) {
        // 캐시가 까닭을 알린다.
        return Out::Success(NotReady);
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

Result<bool> RendererGpu::RayHitPasses::PlanMesh(const SceneGpuFrame& frame, const RayHitBin& bin,
                                                 Dispatch& out) noexcept {
    using Out = Result<bool>;
    const RenderMesh* const mesh = gpu_.renderer_->Meshes().Find(bin.key.mesh);
    if (mesh == nullptr || bin.key.section >= mesh->sections.Size()) {
        return Out::Success(false);
    }

    const bool skinned = bin.key.row != NoRayHitRow;
    out.section = bin.key.section;
    out.inputRecord = skinned ? gpu_.SkinRecordOf(bin.key.row, mesh, bin.key.section) : 0u;
    if (out.inputRecord == NoSkinRecord) {
        return Out::Success(false);
    }

    const RayMeshInput unskinnedInput =
        bin.key.splineMesh ? RayMeshInput::Spline : RayMeshInput::Static;
    auto evaluator =
        EvaluatorOf(frame, bin.key.material,
                    skinned ? RaySkinnedInputOf(*mesh, bin.key.section) : unskinnedInput);
    if (!evaluator || evaluator.Value() == NotReady) {
        return evaluator ? Out::Success(false) : Out::Failure(evaluator.Error());
    }

    auto source = sources_.Find(frame, *mesh, context_.imported);
    if (!source) {
        return Out::Failure(source.Error());
    }

    if (source.Value() == RayMeshSources::Unreadable) {
        MeshState* const state = gpu_.MeshStateOf(bin.key.mesh);
        if (state != nullptr && !state->rayHitReported) {
            state->rayHitReported = true;
            Log::Warning(LogRenderer,
                         "Mesh {Mesh} has vertex streams that ray tracing cannot read; rays see no "
                         "surface where they hit it",
                         bin.key.mesh.slot.index);
        }

        return Out::Success(false);
    }

    out.evaluator = evaluator.Value();
    out.source = source.Value();
    return Out::Success(source.Value() != RayMeshSources::NotReady);
}

Result<bool> RendererGpu::RayHitPasses::PlanTerrain(const SceneGpuFrame& frame,
                                                    const RayHitBin& bin, Dispatch& out) noexcept {
    using Out = Result<bool>;
    auto evaluator = EvaluatorOf(frame, bin.key.material, RayMeshInput::Terrain);
    if (!evaluator || evaluator.Value() == NotReady) {
        return evaluator ? Out::Success(false) : Out::Failure(evaluator.Error());
    }

    const RayTerrainInputs inputs{context_.renderScene.Terrains(), sources_, context_.imported,
                                  context_.importedTextures, terrainFrame_};
    RayTerrainDraw draw;
    auto planned = gpu_.PlanRayTerrain(frame, inputs, bin.key.row, bin.terrain, draw);
    if (planned && planned.Value()) {
        out.evaluator = evaluator.Value();
        out.source = draw.source;
        out.inputRecord = draw.inputRecord;
        out.lodBlock = draw.lodBlock;
        out.heightmap = draw.heightmap;
    }

    return planned;
}

// 묶음의 셰이더와 버퍼가 준비되었으면 목록에 더한다.
Result<void> RendererGpu::RayHitPasses::PlanBin(const SceneGpuFrame& frame, uint32 number,
                                                const RayHitBin& bin) noexcept {
    Dispatch dispatch;
    dispatch.bin = number;
    auto planned = bin.terrain.IsTerrain() ? PlanTerrain(frame, bin, dispatch)
                                           : PlanMesh(frame, bin, dispatch);
    if (!planned) {
        return Result<void>::Failure(planned.Error());
    }

    return planned.Value() ? dispatches_.TryPushBack(dispatch) : Result<void>::Success();
}

// 이 view의 광선이 맞을 수 있는 묶음을 모두 살핀다.
Result<void> RendererGpu::RayHitPasses::PlanBins(const SceneGpuFrame& frame, ViewId view) noexcept {
    const RayHitBins& bins = gpu_.renderer_->RayScenes().HitBins();
    for (uint32 number = 0; number < bins.Count(); ++number) {
        const RayHitBin& bin = bins.Bin(number);
        const bool ownScene = bin.key.row == NoRayHitRow || bin.key.scene == sceneId_;
        const bool ownView = bin.key.view.IsNull() || bin.key.view == view;
        if (!bins.IsRequested(number) || !ownScene || !ownView) {
            continue;
        }

        if (auto planned = PlanBin(frame, number, bin); !planned) {
            return planned;
        }
    }

    return Result<void>::Success();
}

Result<uint64> RendererGpu::RayHitPasses::Contents(const SceneGpuFrame& frame,
                                                   ViewId view) noexcept {
    if (auto planned = PlanBins(frame, view); !planned) {
        return Result<uint64>::Failure(planned.Error());
    }

    const RayHitBins& bins = gpu_.renderer_->RayScenes().HitBins();
    uint64 contents = 0;
    for (const Dispatch& dispatch : dispatches_) {
        const Evaluator& evaluator = evaluators_[dispatch.evaluator];
        const SlotHandle pipeline = evaluator.pipeline.slot;
        contents = HashCombine(contents, bins.Bin(dispatch.bin).serial);
        contents = HashCombine(contents, uint64{pipeline.index} << 32 | pipeline.generation);
        contents = HashCombine(contents, TextureContents(frame.device, frame.handles,
                                                         evaluator.owner->textures.View()));
    }

    return Result<uint64>::Success(contents);
}

Result<GraphBufferView> RendererGpu::RayHitPasses::UploadRecords(const SceneGpuFrame& frame,
                                                                 uint32 binCount) noexcept {
    using Out = Result<GraphBufferView>;
    Array<shader::ShaderUint4> records(*gpu_.allocator_);
    if (auto sized = records.TryResize(dispatches_.Size() * RayHitSurfaceRecordUint4Count);
        !sized) {
        return Out::Failure(sized.Error());
    }

    for (usize index = 0; index < dispatches_.Size(); ++index) {
        const Dispatch& dispatch = dispatches_[index];
        const RayMeshSource& source = sources_[dispatch.source];
        const RenderMesh& mesh = *source.mesh;
        const uint32 indexBytes =
            static_cast<uint32>(graphics::IndexFormatSize(mesh.indices.format));
        const uint32 firstByte = static_cast<uint32>(mesh.indices.offset) +
                                 mesh.sections[dispatch.section].firstIndex * indexBytes;
        shader::ShaderUint4* const record = &records[index * RayHitSurfaceRecordUint4Count];
        record[0] = shader::ShaderUint4{firstByte, indexBytes, dispatch.bin, binCount};
        for (uint32 pair = 0; pair < RayDeformStreamUint4Count; ++pair) {
            record[RayHitSurfaceStreamsUint4 + pair] = source.streams[pair];
        }
    }

    graphics::BufferDesc desc;
    desc.size = records.Size() * sizeof(shader::ShaderUint4);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = frame.graph.CreateBuffer(desc, "RayHitSurfaceRecords");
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

Result<void> RendererGpu::RayHitPasses::AddSurfacePass(const SceneGpuFrame& frame,
                                                       GraphBufferView hits,
                                                       const RayHitGatherResult& gathered,
                                                       uint32 binCount) noexcept {
    RenderGraph& graph = frame.graph;
    auto records = UploadRecords(frame, binCount);
    auto bindings = gpu_.RayMaterialConstants(context_.buffers, context_.viewIndex);
    if (!records || !bindings) {
        return Result<void>::Failure(!records ? records.Error() : bindings.Error());
    }

    GraphPassAccesses accesses(graph);
    DeclareRayMaterialResources(context_.parameters, accesses);
    accesses.BufferView(records.Value(), graphics::ResourceAccess::SrvCompute)
        .BufferView(hits, graphics::ResourceAccess::SrvCompute)
        .BufferView(gathered.lists, graphics::ResourceAccess::SrvCompute)
        .BufferView(gathered.surfacesOutput, graphics::ResourceAccess::UavCompute)
        .Buffer(gathered.arguments, graphics::ResourceAccess::IndirectArgs);
    MeshPassParameters base = context_.parameters;
    base.rayDeformRecords.view = records.Value();
    base.rayHits.view = hits;
    base.rayHitLists.view = gathered.lists;
    if (auto created = sources_.CreateParameters(graph, base, accesses); !created) {
        return created;
    }

    Array<GraphTexture> declared(*gpu_.allocator_);
    for (Evaluator& evaluator : evaluators_) {
        auto draw = gpu_.RecordMaterialDraw(frame.device, frame.handles, graph, *evaluator.owner,
                                            evaluator.passes->rayHitSurface, accesses,
                                            context_.importedTextures, declared);
        if (!draw) {
            return Result<void>::Failure(draw.Error());
        }

        evaluator.draw = draw.Value();
    }

    auto list = graph.Arena().TryNewArray<RayHitSurfaceRecord>(dispatches_.Size());
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!list || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < dispatches_.Size(); ++index) {
        const Dispatch& dispatch = dispatches_[index];
        const Evaluator& evaluator = evaluators_[dispatch.evaluator];
        const RayMeshSource& source = sources_[dispatch.source];
        RayHitSurfaceRecord& record = list.Value()[index];
        record.material.pipeline = evaluator.pipeline;
        record.material.material = evaluator.draw;
        record.material.parameters = source.parameters;
        record.material.draw.instanceListOffset = dispatch.lodBlock;
        record.material.draw.texCoordCount = source.mesh->texCoordCount;
        record.material.draw.drawFlags = static_cast<uint32>(index);
        record.material.draw.vertexInputRecord = dispatch.inputRecord;
        record.arguments = uint64{dispatch.bin} * RayHitArgumentBytes;
        if (!dispatch.heightmap.IsNull()) {
            accesses.Texture(dispatch.heightmap, graphics::ResourceAccess::SrvCompute);
            record.terrainSlots = &evaluator.passes->rayHitSurface.terrainSlots;
            record.heightmap = dispatch.heightmap;
        }
    }

    RayHitSurfacePass pass;
    pass.records = Span<const RayHitSurfaceRecord>(list.Value().Data(), list.Value().Size());
    pass.output = gathered.surfacesOutput;
    pass.arguments = gathered.arguments;
    pass.failures = failures.Value();
    auto added =
        graph.AddPass(RayHitSurfacePassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
                      [pass, shared = bindings.Value()](GraphPassContext& context) noexcept {
                          ExecuteRayHitSurfaces(context, pass, shared);
                      });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<GraphBufferView>
RendererGpu::RayHitPasses::AddSurfaces(const SceneGpuFrame& frame, ViewId view,
                                       const RaySceneBinding& binding,
                                       const RayHitSurfaceRequest& request) noexcept {
    using Out = Result<GraphBufferView>;
    const RayHitBins& bins = gpu_.renderer_->RayScenes().HitBins();
    const bool receivesDecals = !request.places.IsNull() && !request.paths.IsNull();
    if (receivesDecals && !request.groups.buffer.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RayHitGatherInputs inputs;
    inputs.hits = request.hits;
    inputs.geometries = binding.geometries;
    inputs.rayCount = request.rayCount;
    inputs.groups = request.groups;
    inputs.binCount = bins.Count();
    inputs.content = request.content;
    inputs.closureSeed = request.closureSeed;
    inputs.decals = receivesDecals && context_.decals != nullptr && !context_.decals->IsEmpty() &&
                    gpu_.rayDecals_.IsOpen();
    auto gathered =
        AddRayHitGatherPasses(frame.graph, frame.cache, frame.shaders, gpu_.rayHitGather_, inputs);
    if (!gathered) {
        return Out::Failure(gathered.Error());
    }

    if (auto planned = PlanBins(frame, view); !planned) {
        return Out::Failure(planned.Error());
    }

    if (dispatches_.IsEmpty()) {
        return Out::Success(gathered.Value().surfaces);
    }

    if (inputs.decals) {
        auto added =
            context_.decals->AddPasses(frame, context_, binding, request, gathered.Value());
        if (!added) {
            return Out::Failure(added.Error());
        }
    }

    if (auto added = AddSurfacePass(frame, request.hits, gathered.Value(), bins.Count()); !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(gathered.Value().surfaces);
}

Result<GraphBufferView>
RendererGpu::RadiaHitSurfaces::AddSurfaces(const SceneGpuFrame& frame,
                                           const RayHitSurfaceRequest& request) noexcept {
    RayHitPasses passes(gpu_, sceneId_, context_);
    return passes.AddSurfaces(frame, view_, *binding_, request);
}

void RendererGpu::RadiaHitSurfaces::ReportTooManyRays(uint64 rayCount) noexcept {
    if (gpu_.radiaHitRaysOverLimitReported_) {
        return;
    }

    gpu_.radiaHitRaysOverLimitReported_ = true;
    Log::Warning(LogRenderer,
                 "Radia cannot shade the materials at {Count} ray hits: they need a larger buffer "
                 "than the device allows; the surface cache lights them instead (reported once)",
                 rayCount);
}

const char* RendererGpu::PrepareRayHitSurfacePass(const RenderMaterial& material, uint64 meshInput,
                                                  uint32 textureCount,
                                                  MaterialGpu& target) noexcept {
    return PrepareRayMaterialPass(material, RayHitSurfaceComputeType.hash, meshInput,
                                  RayHitSurfaceBindingNames(), textureCount, target.rayHitSurface,
                                  target.hasRayHitSurface);
}

} // namespace rocks::render
