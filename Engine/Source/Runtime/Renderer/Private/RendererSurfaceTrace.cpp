// 광선이 맞은 표면의 물리 재질 그리기다(Docs/Design/MaterialSystem 21.6절 — UE RenderTrace
// 플러그인의 UPhysicalMaterialMaskHelper): 요청한 섹션을 광선 방향의 1 × 1 픽셀 view로 그리고 그
// 픽셀을 readback으로 내보낸다.
#include <Renderer/RendererGpu.h>

#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"
#include "RowInstances.h"

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderSurfaceMaterialTrace.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/MaterialVertexLayout.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SkinRecords.h>
#include <Renderer/SurfaceTraceView.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <Shared/EditorPickLayout.h>

namespace rocks::render {

namespace {

TraceScopeName SurfaceTracePassName("Renderer.SurfaceMaterialTrace");

constexpr graphics::PixelFormat SurfaceTraceFormat = graphics::PixelFormat::RGBA8Unorm;
// 색과 깊이 대상의 한 변이다.
constexpr uint32 SurfaceTraceTargetSize = 1;

// 자원을 기다리면 NotReady, 준비될 수 없으면 DependencyFailed다.
ErrorCode ResourceErrorOf(const RenderHandleTable& handles, RenderHandle handle) noexcept {
    auto state = handles.State(handle);
    if (state && state.Value() == RenderResourceState::Ready) {
        return ErrorCode::None;
    }

    return state && state.Value() == RenderResourceState::Pending ? ErrorCode::NotReady
                                                                  : ErrorCode::DependencyFailed;
}

// pass 람다가 값으로 잡는 기록이다. draws의 hitProxySection은 요청의 draws 안 자리다.
struct SurfaceTraceRecord {
    Span<const DrawBatch> draws;
    const SharedConstantBindings* bindings = nullptr;
    const MeshPassParameters* parameters = nullptr;
};

// 모두 그렸으면 참이다. 하나라도 빠지면 뒤의 표면이 답이 될 수 있으므로 멈춘다.
bool ExecuteSurfaceTrace(GraphPassContext& pass, const SurfaceTraceRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    constexpr float Extent = static_cast<float>(SurfaceTraceTargetSize);
    commands.SetViewport(graphics::Viewport{0.0f, 0.0f, Extent, Extent, 0.0f, 1.0f});
    commands.SetScissor(
        graphics::ScissorRect{0, 0, SurfaceTraceTargetSize, SurfaceTraceTargetSize});
    for (const DrawBatch& draw : record.draws) {
        const MaterialDraw& material = *draw.material;
        commands.SetPipeline(draw.pipeline);
        const MeshDrawConstants constants{draw.instanceOffset, draw.texCoordCount,
                                          draw.hitProxySection << EditorPickDrawSectionShift,
                                          draw.vertexInputRecord};
        const bool isBound = record.bindings->Apply(commands, material.slotMap) &&
                             pass.SetParameters(*material.resourceMap, record.parameters) &&
                             BindMaterial(pass, material) &&
                             commands.SetDrawConstants(graphics::DrawConstantBytes(constants));
        if (!isBound) {
            // 등록과 쿠킹이 맞으면 일어나지 않는다.
            Log::Error(LogRenderer, "A surface material trace draw could not bind its constants, "
                                    "scene resources or samplers; the request fails");
            return false;
        }

        graphics::VertexBufferBinding streams[graphics::MaxVertexStreams];
        for (uint32 index = 0; index < draw.streamCount; ++index) {
            streams[index] = {pass.Buffer(draw.streams[index]), draw.streamOffsets[index]};
        }

        commands.SetVertexBuffers(
            0, Span<const graphics::VertexBufferBinding>(streams, draw.streamCount));
        commands.SetIndexBuffer(pass.Buffer(draw.indexBuffer), draw.indexFormat, draw.indexOffset);
        commands.DrawIndexed(draw.sections->indexCount, draw.instanceCount,
                             draw.sections->firstIndex);
    }

    return true;
}

} // namespace

// --- 머티리얼과 view ---

Result<ConstantBlock*> RendererGpu::SurfaceTraceViewConstantBlock(SceneBuffers& scene,
                                                                  usize index) noexcept {
    while (scene.surfaceTraceViewConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.surfaceTraceViewConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.surfaceTraceViewConstants[index].Get());
}

Result<const SharedConstantBindings*>
RendererGpu::BindSurfaceTraceView(SurfaceTraceFrame& frame,
                                  const RenderSurfaceMaterialTraceRequest& request, usize index,
                                  const SurfaceTraceRange& range) noexcept {
    using Bound = Result<const SharedConstantBindings*>;
    auto block = SurfaceTraceViewConstantBlock(*frame.buffers, index);
    auto bindings = frame.graph->Arena().TryNew<SharedConstantBindings>(*slots_);
    if (!block || !bindings) {
        return Bound::Failure(ErrorCode::OutOfMemory);
    }

    ViewConstants time;
    time.time = request.time;
    time.realTime = request.realTime;
    time.deltaTime = request.deltaTime;
    time.prevTime = request.time - request.deltaTime;
    time.prevRealTime = request.realTime - request.realDeltaTime;
    ViewConstants constants;
    MakeRadiaCardViewConstants(MakeSurfaceTraceView(request.start, request.direction, range),
                               SurfaceTraceTargetSize, 1.0f, time, constants);
    if (auto set = block.Value()->SetStruct(constants); !set) {
        return Bound::Failure(set.Error());
    }

    if (auto committed = block.Value()->Commit(*frame.device); !committed) {
        return Bound::Failure(committed.Error());
    }

    if (!bindings.Value()->Bind("View", block.Value()) ||
        !bindings.Value()->Bind("Scene", frame.buffers->sceneConstants.Get())) {
        return Bound::Failure(ErrorCode::InvalidArgument);
    }

    return Bound::Success(bindings.Value());
}

Result<RendererGpu::MaterialGpu*>
RendererGpu::SurfaceTraceMaterialOf(SurfaceTraceFrame& frame, RenderMaterialId id) noexcept {
    using Found = Result<MaterialGpu*>;
    if (id.IsNull()) {
        return Found::Failure(ErrorCode::Unsupported);
    }

    const RenderMaterial* material = renderer_->Materials().Find(id);
    const bool isWaiting = material == nullptr || project_ == nullptr ||
                           material->verdict == RenderMaterialVerdict::Wait ||
                           material->reason == RenderMaterialReason::Compiling ||
                           material->reason == RenderMaterialReason::PendingTexture ||
                           material->reason == RenderMaterialReason::NoContext;
    if (isWaiting) {
        return Found::Failure(ErrorCode::NotReady);
    }

    if (material->verdict != RenderMaterialVerdict::Draw || !material->meshReady) {
        return Found::Failure(ErrorCode::DependencyFailed);
    }

    // 출력이 없는 머티리얼에는 셰이더를 만들지 않았다. 셰이더가 있어야 하는데 없는 것(그리기 하나를
    // 기록할 때 본다)과 다르다.
    if (!SurfaceMaterialTraceNeeded(material->traits)) {
        return Found::Failure(ErrorCode::Unsupported);
    }

    MaterialGpu* owner = PrepareMaterial(*frame.device, id);
    if (owner == nullptr) {
        return Found::Failure(ErrorCode::DependencyFailed);
    }

    for (const RenderHandle texture : owner->textures) {
        const ErrorCode error =
            texture.IsNull() ? ErrorCode::None : ResourceErrorOf(*frame.handles, texture);
        if (error != ErrorCode::None) {
            return Found::Failure(error);
        }
    }

    return Found::Success(owner);
}

// --- 그리기 하나 ---

Result<void> RendererGpu::BindSurfaceTraceMesh(SurfaceTraceFrame& frame, const RenderMesh& mesh,
                                               const MaterialVertexLayout& layout,
                                               GraphPassAccesses& accesses,
                                               DrawBatch& out) noexcept {
    for (uint32 index = 0; index < layout.streamCount; ++index) {
        const bool isDefault = layout.sources[index] == DefaultStreamSource;
        RenderHandle handle;
        if (isDefault) {
            auto stream =
                DefaultStream(*frame.device, *frame.handles, mesh.vertexCount, *frame.retired);
            if (!stream) {
                return Result<void>::Failure(stream.Error());
            }

            handle = stream.Value();
        } else {
            handle = RenderHandle{mesh.streams[layout.sources[index]].buffer.slot};
        }

        if (const ErrorCode error = ResourceErrorOf(*frame.handles, handle);
            error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }

        auto buffer = ImportBufferOnce(*frame.graph, *frame.imported, handle, "MeshVertices");
        if (!buffer) {
            return Result<void>::Failure(buffer.Error());
        }

        accesses.Buffer(buffer.Value(), graphics::ResourceAccess::VertexOrIndex);
        out.streams[index] = buffer.Value();
        out.streamOffsets[index] = isDefault ? 0 : mesh.streams[layout.sources[index]].offset;
    }

    const RenderHandle indexHandle{mesh.indices.buffer.slot};
    if (const ErrorCode error = ResourceErrorOf(*frame.handles, indexHandle);
        error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    auto indices = ImportBufferOnce(*frame.graph, *frame.imported, indexHandle, "MeshIndices");
    if (!indices) {
        return Result<void>::Failure(indices.Error());
    }

    accesses.Buffer(indices.Value(), graphics::ResourceAccess::VertexOrIndex);
    out.streamCount = layout.streamCount;
    out.indexBuffer = indices.Value();
    out.indexOffset = mesh.indices.offset;
    out.indexFormat = mesh.indices.format;
    out.texCoordCount = mesh.texCoordCount;
    return Result<void>::Success();
}

Result<void> RendererGpu::RecordSurfaceTraceDraw(SurfaceTraceFrame& frame,
                                                 const RenderSurfaceTraceDraw& draw,
                                                 GraphPassAccesses& accesses,
                                                 Array<GraphTexture>& declared,
                                                 DrawBatch& out) noexcept {
    using Recorded = Result<void>;
    const RenderScene& scene = *frame.scene;
    const uint32 row = draw.instance.slot.index;
    const RenderMeshId meshId = scene.Mesh(row);
    const RenderMesh* mesh = renderer_->Meshes().Find(meshId);
    if (mesh == nullptr || !frame.gpuScene->HasAllRows(scene, row)) {
        return Recorded::Failure(ErrorCode::NotReady);
    }

    if (draw.section >= mesh->sections.Size()) {
        return Recorded::Failure(ErrorCode::NotFound);
    }

    const RenderMaterialId material = scene.SectionMaterials(row)[draw.section];
    auto owner = SurfaceTraceMaterialOf(frame, material);
    if (!owner) {
        return Recorded::Failure(owner.Error());
    }

    InstanceBatch batch;
    batch.mesh = meshId;
    batch.section = draw.section;
    batch.material = material;
    batch.cull = graphics::CullMode::None;
    batch.skinRow = scene.Kind(row) == RenderInstanceKind::SkinnedMesh ? row : NoSkinRow;
    batch.splineMesh = scene.SplineMesh(row) != nullptr;
    const uint32 skinRecord = SkinRecordOf(batch.skinRow, mesh, batch.section);
    if (batch.skinRow != NoSkinRow && skinRecord == NoSkinRecord) {
        return Recorded::Failure(ErrorCode::NotReady);
    }

    MaterialGpu* passes = owner.Value();
    if (const auto input = DeformedInputOf(batch, mesh); input.HasValue()) {
        passes = passes->deformed[static_cast<uint32>(input.Value())].Get();
    }

    MaterialVertexLayout layout;
    if (passes == nullptr || !passes->hasSurfaceTrace ||
        BuildMaterialVertexLayout(*mesh, passes->surfaceTrace.attributeMask, layout) !=
            MaterialLayoutResult::Ready) {
        return Recorded::Failure(ErrorCode::DependencyFailed);
    }

    if (auto bound = BindSurfaceTraceMesh(frame, *mesh, layout, accesses, out); !bound) {
        return bound;
    }

    const MaterialPassShaders& shaders = passes->surfaceTrace;
    GraphicsPipelineRequest request;
    request.set = shaders.vertexSet;
    request.vertexEntry = shaders.vertexEntry;
    request.pixelSet = shaders.pixelSet;
    request.pixelEntry = shaders.pixelEntry;
    request.state.layout.attributes =
        Span<const graphics::VertexAttribute>(layout.attributes, layout.attributeCount);
    request.state.layout.streams =
        Span<const graphics::VertexStream>(layout.streams, layout.streamCount);
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = SurfaceTraceFormat;
    request.state.depthStencil = DepthReadWrite();
    request.state.depthFormat = sceneDepthFormat_;
    request.state.sampleCount = 1;
    request.state.raster = RasterFor(batch.cull);
    request.state.drawConstantBytes = sizeof(MeshDrawConstants);
    request.state.bindings = MeshPassBindingNames();
    auto pipeline = frame.cache->FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "The surface material trace pipeline could not be created: {Error} (device: "
                   "{Device})",
                   ErrorCodeName(pipeline.Error()),
                   pipeline.Error() == ErrorCode::DependencyFailed ? frame.device->LastError()
                                                                   : StringView());
        return Recorded::Failure(pipeline.Error());
    }

    const char* step = "frame arena";
    auto bound =
        BuildMaterialDraw(*frame.device, *frame.handles, *frame.graph, *frame.importedTextures,
                          declared, accesses, *owner.Value(), shaders, step);
    auto sections = frame.graph->Arena().TryNewArray<RenderMeshSection>(1);
    if (!bound || !sections) {
        const ErrorCode error = !bound ? bound.Error() : sections.Error();
        Log::Error(LogRenderer,
                   "A surface material trace draw could not be recorded ({Step}: {Error})",
                   StringView(step), ErrorCodeName(error));
        return Recorded::Failure(error);
    }

    sections.Value()[0] = mesh->sections[draw.section];
    out.pipeline = pipeline.Value();
    out.material = bound.Value();
    out.sections = sections.Value().Data();
    out.sectionCount = 1;
    out.vertexInputRecord = skinRecord;
    return Recorded::Success();
}

// --- 요청 하나 ---

Result<Optional<SurfaceTraceRange>>
RendererGpu::SurfaceTraceRangeOf(const SurfaceTraceFrame& frame,
                                 const RenderSurfaceMaterialTraceRequest& request) noexcept {
    using Range = Result<Optional<SurfaceTraceRange>>;
    if (request.draws.IsEmpty() || request.draws.Size() > SurfaceMaterialTraceMaxDraws) {
        return Range::Failure(ErrorCode::InvalidArgument);
    }

    const RenderScene& scene = *frame.scene;
    Optional<SurfaceTraceRange> surfaces;
    bool isUnbounded = false;
    for (const RenderSurfaceTraceDraw& draw : request.draws) {
        const uint32 row = draw.instance.slot.index;
        if (!scene.IsAlive(draw.instance) || scene.Kind(row) == RenderInstanceKind::Particles ||
            draw.section >= scene.SectionStates(row).Size()) {
            return Range::Failure(ErrorCode::NotFound);
        }

        if (scene.SectionStates(row)[draw.section].IsDrawn()) {
            isUnbounded = isUnbounded || scene.HasUnboundedWorldOffset(row);
            AddSurfaceTraceBounds(request.start, request.direction, scene.WorldBounds(row),
                                  surfaces);
        }
    }

    if (isUnbounded) {
        surfaces = SurfaceTraceRange{0.0, request.maxDistance};
    }

    return Range::Success(ClipSurfaceTraceRange(surfaces, request.maxDistance));
}

Result<Span<const DrawBatch>>
RendererGpu::RecordSurfaceTraceDraws(SurfaceTraceFrame& frame,
                                     const RenderSurfaceMaterialTraceRequest& request,
                                     GraphPassAccesses& accesses, Array<uint32>& indices) noexcept {
    using Recorded = Result<Span<const DrawBatch>>;
    auto draws = frame.graph->Arena().TryNewArray<DrawBatch>(request.draws.Size());
    if (!draws) {
        return Recorded::Failure(draws.Error());
    }

    const RenderScene& scene = *frame.scene;
    Array<GraphTexture> declared(*allocator_);
    usize count = 0;
    // 같은 행의 섹션이 이어지면 인스턴스 목록을 함께 쓴다.
    Optional<uint32> listedRow;
    uint32 offset = 0;
    uint32 instances = 0;
    for (usize number = 0; number < request.draws.Size(); ++number) {
        const RenderSurfaceTraceDraw& wanted = request.draws[number];
        const uint32 row = wanted.instance.slot.index;
        if (!scene.SectionStates(row)[wanted.section].IsDrawn()) {
            continue;
        }

        DrawBatch& draw = draws.Value()[count];
        if (auto recorded = RecordSurfaceTraceDraw(frame, wanted, accesses, declared, draw);
            !recorded) {
            return Recorded::Failure(recorded.Error());
        }

        if (!listedRow || *listedRow != row) {
            const RowInstances drawn(scene, *frame.gpuScene, nullptr, row, 0, false);
            offset = static_cast<uint32>(indices.Size());
            instances = drawn.Count(InstanceFacing::Any);
            if (indices.Size() + instances > frame.device->Caps().limits.texelBufferElements) {
                return Recorded::Failure(ErrorCode::CapacityExceeded);
            }

            if (auto added = drawn.Append(InstanceFacing::Any, instances, 0, indices, nullptr);
                !added) {
                return Recorded::Failure(added.Error());
            }

            listedRow = row;
        }

        // 인스턴스를 모두 뺀 묶음은 그릴 것이 없다.
        if (instances != 0) {
            draw.instanceOffset = offset;
            draw.instanceCount = instances;
            draw.hitProxySection = static_cast<uint32>(number);
            ++count;
        }
    }

    return Recorded::Success(Span<const DrawBatch>(draws.Value().Data(), count));
}

Result<RenderHandle> RendererGpu::AddSurfaceTracePass(
    SurfaceTraceFrame& frame, const RenderSurfaceMaterialTraceRequest& request, usize index,
    const MeshPassParameters& parameters, Span<const GraphBufferView> bufferReads) noexcept {
    using Exported = Result<RenderHandle>;
    auto range = SurfaceTraceRangeOf(frame, request);
    if (!range) {
        return Exported::Failure(range.Error());
    }

    RenderGraph& graph = *frame.graph;
    GraphPassAccesses accesses(graph);
    auto recorded = graph.Arena().TryNew<SurfaceTraceRecord>();
    if (!recorded) {
        return Exported::Failure(recorded.Error());
    }

    // 광선이 닿는 표면이 없으면 지운 값(맞지 않음)이 답이다.
    SurfaceTraceRecord& record = *recorded.Value();
    if (range.Value().HasValue()) {
        Array<uint32> indices(*allocator_);
        auto draws = RecordSurfaceTraceDraws(frame, request, accesses, indices);
        if (!draws) {
            return Exported::Failure(draws.Error());
        }

        auto bindings = BindSurfaceTraceView(frame, request, index, range.Value().Value());
        if (!bindings) {
            return Exported::Failure(bindings.Error());
        }

        auto instances = UploadUintBuffer(graph, indices.View(), "SurfaceTraceInstances");
        auto* const own = graph.AllocateParameters<MeshPassParameters>();
        if (!instances || own == nullptr) {
            return Exported::Failure(!instances ? instances.Error() : ErrorCode::OutOfMemory);
        }

        *own = parameters;
        own->sceneResources.instanceIndices.view = instances.Value();
        for (const GraphBufferView view : bufferReads) {
            accesses.BufferView(view, graphics::ResourceAccess::SrvGraphics);
        }

        accesses.BufferView(instances.Value(), graphics::ResourceAccess::SrvGraphics);
        if (!parameters.systemTextures.perlinNoiseGradient.texture.IsNull()) {
            accesses
                .Texture(parameters.systemTextures.perlinNoiseGradient.texture,
                         graphics::ResourceAccess::SrvGraphics)
                .Texture(parameters.systemTextures.perlinNoise3D.texture,
                         graphics::ResourceAccess::SrvGraphics);
        }

        record.draws = draws.Value();
        record.bindings = bindings.Value();
        record.parameters = own;
    }

    graphics::TextureDesc targetDesc;
    targetDesc.width = SurfaceTraceTargetSize;
    targetDesc.height = SurfaceTraceTargetSize;
    targetDesc.format = SurfaceTraceFormat;
    targetDesc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(targetDesc, "SurfaceMaterialTrace");
    graphics::TextureDesc depthDesc = targetDesc;
    depthDesc.format = sceneDepthFormat_;
    depthDesc.usage = graphics::TextureUsage::DepthStencil;
    auto depth = graph.CreateTexture(depthDesc, "SurfaceMaterialTraceDepth");
    if (!target || !depth) {
        return Exported::Failure(!target ? target.Error() : depth.Error());
    }

    GraphDepthTarget depthTarget;
    depthTarget.texture = depth.Value();
    accesses
        .RenderTarget(target.Value(), GraphLoadAction::Clear,
                      graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f})
        .DepthTarget(depthTarget);
    const SurfaceTraceRecord* kept = &record;
    if (auto added = graph.AddPass(
            SurfaceTracePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
            [this, kept, number = request.request](GraphPassContext& pass) noexcept {
                if (!ExecuteSurfaceTrace(pass, *kept)) {
                    FailSurfaceTrace(number, ErrorCode::DependencyFailed);
                }
            });
        !added) {
        return Exported::Failure(added.Error());
    }

    return graph.ExportTexture(target.Value());
}

Result<void> RendererGpu::AddSurfaceTracePasses(SurfaceTraceFrame& frame,
                                                const MeshPassParameters& parameters,
                                                Span<const GraphBufferView> bufferReads) noexcept {
    const Span<const RenderSurfaceMaterialTraceRequest> requests =
        renderer_->SurfaceMaterialTraces();
    // 내보낸 handle을 잃지 않게 자리를 먼저 확보한다.
    if (auto reserved =
            surfaceTraceResults_.TryReserve(surfaceTraceResults_.Size() + requests.Size());
        !reserved) {
        return reserved;
    }

    for (usize index = 0; index < requests.Size(); ++index) {
        SurfaceTraceExport result;
        result.request = requests[index].request;
        auto drawn = AddSurfaceTracePass(frame, requests[index], index, parameters, bufferReads);
        if (drawn) {
            result.handle = drawn.Value();
        } else {
            result.error = drawn.Error();
        }

        (void)surfaceTraceResults_.TryPushBack(result);
    }

    return Result<void>::Success();
}

// --- 결과 ---

void RendererGpu::FailSurfaceTrace(uint32 request, ErrorCode error) noexcept {
    for (SurfaceTraceExport& result : surfaceTraceResults_) {
        if (result.request == request) {
            result.error = error;
        }
    }
}

void RendererGpu::RetireSurfaceTraceResults(Array<RenderHandle>& retired) noexcept {
    for (const SurfaceTraceExport& result : surfaceTraceResults_) {
        if (!result.handle.IsNull() && !retired.TryPushBack(result.handle)) {
            Log::Error(LogRenderer,
                       "The surface material trace of request {Request} could not be handed back "
                       "for retire",
                       result.request);
        }
    }

    surfaceTraceResults_.Clear();
}

void RendererGpu::DropSurfaceTraceResults(Array<RenderHandle>& retired) noexcept {
    if (surfaceTraceResults_.IsEmpty()) {
        return;
    }

    Log::Error(LogRenderer,
               "{Count} surface material traces were not posted for readback (FinishFrame was not "
               "called after the graph); they are dropped",
               static_cast<uint64>(surfaceTraceResults_.Size()));
    RetireSurfaceTraceResults(retired);
}

void RendererGpu::PostSurfaceTraceReadbacks(RenderLane& lane, bool executed,
                                            Span<const RendererFramePacket> packets,
                                            Array<RenderHandle>& retired) noexcept {
    for (const RendererFramePacket& packet : packets) {
        for (const RenderSurfaceMaterialTraceRequest& request : packet.surfaceMaterialTraces) {
            // 장면을 기록하지 못한 프레임이면 결과가 없다.
            SurfaceTraceExport result;
            result.request = request.request;
            result.error = ErrorCode::NotReady;
            for (const SurfaceTraceExport& entry : surfaceTraceResults_) {
                if (entry.request == request.request) {
                    result = entry;
                    break;
                }
            }

            if (result.error == ErrorCode::None && !executed) {
                result.error = ErrorCode::DependencyFailed;
            }

            if (result.error == ErrorCode::None) {
                auto posted = lane.RequestReadback(
                    result.handle, EncodeSurfaceMaterialTraceTag(
                                       SurfaceMaterialTraceTag{request.request, ErrorCode::None}));
                if (posted) {
                    continue;
                }

                result.error = posted.Error();
            }

            auto posted = lane.PostReadbackResult(
                RenderBlob{}, EncodeSurfaceMaterialTraceTag(
                                  SurfaceMaterialTraceTag{request.request, result.error}));
            if (!posted) {
                // 기다리는 쪽에는 이 오류가 통지로 간다.
                Log::Error(LogRenderer,
                           "The result of surface material trace request {Request} could not be "
                           "kept: {Error}",
                           request.request, ErrorCodeName(posted.Error()));
            }
        }
    }

    RetireSurfaceTraceResults(retired);
}

} // namespace rocks::render
