#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/GpuSceneLayout.h>

namespace rocks::render {

namespace {

TraceScopeName DepthPrepassName("Renderer.DepthPrepass");
// 장면 자원의 버퍼 view 이름(생성 HLSL — 포함 멤버 sceneResources)과 그 자리다.
constexpr uint32 InstanceDataSlot = 0;
constexpr uint32 InstanceIndicesSlot = 1;
constexpr uint64 GpuSceneEntryBytes = GpuSceneInstanceFloat4Count * sizeof(shader::ShaderFloat4);

graphics::PipelineBindingNames MeshPassBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[InstanceDataSlot] = "sceneResources_instanceData";
    names.bufferViews[InstanceIndicesSlot] = "sceneResources_instanceIndices";
    return names;
}

// 한 그래프 안 메시 버퍼 import는 handle마다 한 번이다(view·묶음이 같은 메시를 다시 쓴다).
struct ImportedBuffer {
    RenderHandle handle;
    GraphBuffer buffer;
};

Result<GraphBuffer> ImportOnce(RenderGraph& graph, Array<ImportedBuffer>& imported,
                               RenderHandle handle, const char* name) noexcept {
    for (const ImportedBuffer& entry : imported) {
        if (entry.handle == handle) {
            return Result<GraphBuffer>::Success(entry.buffer);
        }
    }

    auto buffer = graph.ImportBuffer(handle, name);
    if (!buffer) {
        return buffer;
    }

    if (auto pushed = imported.TryPushBack(ImportedBuffer{handle, buffer.Value()}); !pushed) {
        return Result<GraphBuffer>::Failure(pushed.Error());
    }

    return buffer;
}

graphics::RasterState RasterFor(graphics::CullMode cull) noexcept {
    graphics::RasterState raster;
    raster.cullMode = cull;
    return raster;
}

// pass 실행 때 그리기 하나다. 메시 값은 그래프 arena에 복사한다(실행은 기록 뒤 — 메시 표가 그 사이
// 다른 장면 적용으로 바뀌어도 된다).
struct DrawBatch {
    graphics::PipelineHandle pipeline;
    GraphBuffer vertices;
    GraphBuffer indexBuffer;
    uint64 vertexOffset = 0;
    uint64 indexOffset = 0;
    graphics::IndexFormat indexFormat = graphics::IndexFormat::UInt16;
    uint32 texCoordCount = 0;
    const RenderMeshSection* sections = nullptr;
    uint32 sectionCount = 0;
    uint32 instanceOffset = 0;
    uint32 instanceCount = 0;
};

// pass 실행 상태다(그래프 arena — 묶기 실패를 pass마다 한 번 로그).
struct PassFailures {
    uint32 bindFailures = 0;
};

} // namespace

RendererGpu::RendererGpu(Allocator& allocator, Renderer& renderer) noexcept
    : allocator_(&allocator), renderer_(&renderer), scenes_(allocator), pipelines_(allocator),
      meshStates_(allocator) {
}

RendererGpu::~RendererGpu() = default;

Result<void> RendererGpu::Open(ShaderSet& shaders, const SharedConstantSlotTable& slots) noexcept {
    auto vertex =
        shaders.FindEntry(DepthPositionOnlyVertexType.hash, StaticMeshVertexInputName.hash);
    auto pixel = shaders.FindEntry(DepthOnlyPixelType.hash);
    if (!vertex || !pixel) {
        Log::Error(LogRenderer,
                   "Renderer depth prepass shaders are missing from the engine shader set: {Error}",
                   ErrorCodeName(!vertex ? vertex.Error() : pixel.Error()));
        return Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer depth prepass shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    auto resourceMap =
        ShaderResourceMap::Build(*allocator_, shader::ShaderParameterLayoutOf<MeshPassParameters>(),
                                 stages, MeshPassBindingNames(), &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer depth prepass resource map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    auto map = UniquePtr<ShaderResourceMap>::TryMake(*allocator_, Move(resourceMap.Value()));
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    shaders_ = &shaders;
    vertexEntry_ = vertex.Value();
    pixelEntry_ = pixel.Value();
    slots_ = &slots;
    slotMap_ = slotMap.Value();
    resourceMap_ = Move(map.Value());
    pipelines_.Clear();
    return Result<void>::Success();
}

void RendererGpu::ReleaseScene(graphics::Device& device, SceneBuffers& scene,
                               Array<RenderHandle>& retired) noexcept {
    scene.sceneConstants->Release(device);
    for (UniquePtr<ConstantBlock>& block : scene.viewConstants) {
        block->Release(device);
    }

    if (auto pushed = retired.TryPushBack(scene.instanceData); !pushed) {
        Log::Error(LogRenderer,
                   "GPU Scene buffer handle {Index} could not be handed back for retire: {Error}",
                   scene.instanceData.slot.index, ErrorCodeName(pushed.Error()));
    }
}

void RendererGpu::Close(graphics::Device& device, Array<RenderHandle>& retired) noexcept {
    for (UniquePtr<SceneBuffers>& scene : scenes_) {
        ReleaseScene(device, *scene, retired);
    }

    scenes_.Clear();
    pipelines_.Clear();
    meshStates_.Clear();
    shaders_ = nullptr;
}

void RendererGpu::RemoveScene(graphics::Device& device, RenderSceneId scene,
                              Array<RenderHandle>& retired) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->scene == scene) {
            ReleaseScene(device, *scenes_[index], retired);
            (void)scenes_.TryRemoveAt(index);
            return;
        }
    }
}

RendererGpu::SceneBuffers* RendererGpu::FindScene(RenderSceneId scene) noexcept {
    for (UniquePtr<SceneBuffers>& existing : scenes_) {
        if (existing->scene == scene) {
            return existing.Get();
        }
    }

    return nullptr;
}

Result<RendererGpu::SceneBuffers*> RendererGpu::CreateScene(graphics::Device& device,
                                                            RenderHandleTable& handles,
                                                            RenderSceneId scene,
                                                            uint32 capacity) noexcept {
    // 빈 행은 0이다(아직 배정된 적 없는 행은 InstanceIndices에 나오지 않는다). 장치에 0 초기화
    // 생성이 없어 초기 자료로 넘긴다.
    graphics::BufferDesc desc;
    desc.size = capacity * GpuSceneEntryBytes;
    desc.usage = graphics::BufferUsage::ShaderRead;
    Array<uint8> zeros(*allocator_);
    if (auto sized = zeros.TryResize(desc.size); !sized) {
        return Result<SceneBuffers*>::Failure(sized.Error());
    }

    auto created = UniquePtr<SceneBuffers>::TryMake(*allocator_, *allocator_);
    auto constants = UniquePtr<ConstantBlock>::TryMake(
        *allocator_, *allocator_, shader::ShaderParameterLayoutOf<SceneConstants>(),
        ConstantBlockLifetime::PerFrame);
    if (!created || !constants || !constants.Value()->Initialize() ||
        !scenes_.TryEnsureCapacity(scenes_.Size() + 1)) {
        return Result<SceneBuffers*>::Failure(ErrorCode::OutOfMemory);
    }

    auto handle = handles.Reserve(RenderResourceKind::Buffer);
    if (!handle) {
        return Result<SceneBuffers*>::Failure(handle.Error());
    }

    // 실패하면 Pending handle을 Failed로 두고 회수한다(장치 자원이 없어 GPU 완료를 기다릴 것이
    // 없다).
    const auto abandon = [&handles, &handle](ErrorCode error) noexcept {
        (void)handles.MarkFailed(handle.Value(), error);
        if (auto begun = handles.BeginRetire(handle.Value());
            !begun || !handles.Remove(handle.Value())) {
            Log::Error(LogRenderer, "GPU Scene buffer handle {Index} could not be removed",
                       handle.Value().slot.index);
        }
    };

    auto buffer = device.CreateBuffer(desc, zeros.View());
    if (!buffer) {
        abandon(buffer.Error());
        return Result<SceneBuffers*>::Failure(buffer.Error());
    }

    if (auto bound = handles.BindBuffer(handle.Value(), buffer.Value()); !bound) {
        device.Retire(buffer.Value());
        abandon(bound.Error());
        return Result<SceneBuffers*>::Failure(bound.Error());
    }

    SceneBuffers* scene_ = created.Value().Get();
    scene_->scene = scene;
    scene_->instanceData = handle.Value();
    scene_->capacity = capacity;
    scene_->sceneConstants = Move(constants.Value());
    (void)scenes_.TryPushBack(Move(created.Value()));
    return Result<SceneBuffers*>::Success(scene_);
}

Result<ConstantBlock*> RendererGpu::ViewConstantBlock(SceneBuffers& scene, usize index) noexcept {
    while (scene.viewConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.viewConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.viewConstants[index].Get());
}

Result<graphics::PipelineHandle>
RendererGpu::PipelineFor(PipelineCache& cache, graphics::CullMode cull, uint32 stride) noexcept {
    for (const PipelineKey& key : pipelines_) {
        if (key.cull == cull && key.stride == stride) {
            return Result<graphics::PipelineHandle>::Success(key.pipeline);
        }
    }

    // 위치 전용 pass의 정점 배치: location 0 Float3 stream 하나(22.5절). 파이프라인 캐시가 배치를
    // 키로 복사한다.
    graphics::VertexAttribute attribute;
    attribute.location = RenderMeshPositionLocation;
    attribute.format = graphics::VertexFormat::Float3;
    graphics::VertexStream stream;
    stream.stride = stride;
    GraphicsPipelineRequest request;
    request.set = shaders_;
    request.vertexEntry = vertexEntry_;
    request.pixelEntry = pixelEntry_;
    request.state.layout.attributes = Span<const graphics::VertexAttribute>(&attribute, 1);
    request.state.layout.streams = Span<const graphics::VertexStream>(&stream, 1);
    // 깊이 전용 pass다(색 attachment 없음 — 기본값 RGBA8 하나를 지운다).
    request.state.colorTargetCount = 0;
    request.state.depthFormat = RendererSceneDepthFormat;
    request.state.raster = RasterFor(cull);
    request.state.depthStencil = DepthReadWrite();
    request.state.drawConstantBytes = sizeof(MeshDrawConstants);
    request.state.bindings = MeshPassBindingNames();
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer depth prepass pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return pipeline;
    }

    if (auto pushed = pipelines_.TryPushBack(PipelineKey{cull, stride, pipeline.Value()});
        !pushed) {
        return Result<graphics::PipelineHandle>::Failure(pushed.Error());
    }

    return pipeline;
}

void RendererGpu::ReportMeshState(RenderMeshId mesh, RenderResourceState state) noexcept {
    MeshState* known = nullptr;
    for (MeshState& entry : meshStates_) {
        if (entry.mesh == mesh) {
            known = &entry;
        }
    }

    const RenderResourceState previous =
        known != nullptr ? known->state : RenderResourceState::Ready;
    if (previous == state) {
        return;
    }

    if (known != nullptr) {
        known->state = state;
    } else if (auto pushed = meshStates_.TryPushBack(MeshState{mesh, state}); !pushed) {
        // 기록하지 못하면 다음 프레임에 다시 로그한다(상태 변화를 놓치지 않는다).
        (void)pushed;
    }

    if (state == RenderResourceState::Failed) {
        Log::Error(LogRenderer,
                   "Render mesh {Index}:{Generation} buffers failed; its draws are skipped",
                   mesh.slot.index, mesh.slot.generation);
    } else if (state != RenderResourceState::Ready) {
        Log::Warning(
            LogRenderer,
            "Render mesh {Index}:{Generation} buffers are not ready; its draws are skipped",
            mesh.slot.index, mesh.slot.generation);
    }
}

Result<void> RendererGpu::UploadScene(graphics::Device& device, RenderHandleTable& handles,
                                      RenderSceneId scene) noexcept {
    if (!(renderer_->LastScene() == scene)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    GpuScene* gpuScene = renderer_->FindGpuScene(scene);
    if (gpuScene == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    SceneBuffers* buffers = FindScene(scene);
    if (buffers == nullptr) {
        auto created = CreateScene(device, handles, scene, gpuScene->Capacity());
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        buffers = created.Value();
    }

    auto deviceBuffer = handles.Buffer(buffers->instanceData);
    if (!deviceBuffer) {
        return Result<void>::Failure(deviceBuffer.Error());
    }

    if (auto uploaded = UploadGpuScene(device, deviceBuffer.Value(), *gpuScene); !uploaded) {
        return uploaded;
    }

    if (auto set = buffers->sceneConstants->SetStruct(renderer_->LastSceneConstants()); !set) {
        return set;
    }

    if (auto committed = buffers->sceneConstants->Commit(device); !committed) {
        return committed;
    }

    buffers->uploadedFrame = renderer_->FrameNumber();
    return Result<void>::Success();
}

Result<void> RendererGpu::AddDepthPrepass(graphics::Device& device, RenderHandleTable& handles,
                                          RenderGraph& graph, PipelineCache& cache,
                                          RenderSceneId scene,
                                          Array<RendererDepthOutput>& outputs) noexcept {
    if (shaders_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // view·묶음은 마지막 ApplyFrame 것이다(다른 장면의 버퍼에 쓰지 않게 장면을 맞춘다).
    SceneBuffers* found = FindScene(scene);
    if (!(renderer_->LastScene() == scene) || found == nullptr ||
        found->uploadedFrame != renderer_->FrameNumber()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SceneBuffers& buffers = *found;
    // 장면 자원: GPU Scene(import, RGBA32Float typed SRV)과 InstanceIndices(그래프 버퍼, R32Uint
    // typed SRV).
    auto instanceData = graph.ImportBuffer(buffers.instanceData, "GpuSceneInstanceData");
    if (!instanceData) {
        return Result<void>::Failure(instanceData.Error());
    }

    graphics::BufferViewDesc dataView;
    dataView.format = graphics::PixelFormat::RGBA32Float;
    auto instanceDataView = graph.CreateBufferView(instanceData.Value(), dataView);
    // 가시 인스턴스가 없으면 0 하나를 올린다(view는 0원소일 수 없다 — pass는 깊이 clear만 한다).
    const Span<const uint32> indices = renderer_->InstanceIndices();
    const uint32 zeroIndex = 0;
    const Span<const uint32> uploadIndices =
        indices.IsEmpty() ? Span<const uint32>(&zeroIndex, 1) : indices;
    graphics::BufferDesc indexDesc;
    indexDesc.size = uploadIndices.Size() * sizeof(uint32);
    indexDesc.usage = graphics::BufferUsage::ShaderRead;
    auto instanceIndices = graph.CreateBuffer(indexDesc, "InstanceIndices");
    if (!instanceDataView || !instanceIndices) {
        return Result<void>::Failure(!instanceDataView ? instanceDataView.Error()
                                                       : instanceIndices.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            instanceIndices.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(uploadIndices.Data()),
                              indexDesc.size));
        !uploaded) {
        return uploaded;
    }

    graphics::BufferViewDesc indexView;
    indexView.format = graphics::PixelFormat::R32Uint;
    auto instanceIndicesView = graph.CreateBufferView(instanceIndices.Value(), indexView);
    MeshPassParameters* parameters = graph.AllocateParameters<MeshPassParameters>();
    auto failures = graph.Arena().TryNew<PassFailures>();
    if (!instanceIndicesView || parameters == nullptr || !failures) {
        return Result<void>::Failure(!instanceIndicesView ? instanceIndicesView.Error()
                                                          : ErrorCode::OutOfMemory);
    }

    parameters->sceneResources.instanceData.view = instanceDataView.Value();
    parameters->sceneResources.instanceIndices.view = instanceIndicesView.Value();
    PassFailures* passFailures = failures.Value();
    const RenderMeshTable& meshes = renderer_->Meshes();
    const Span<const RenderViewResult> views = renderer_->Views();
    Array<ImportedBuffer> imported(*allocator_);
    for (usize viewIndex = 0; viewIndex < views.Size(); ++viewIndex) {
        const RenderViewResult& view = views[viewIndex];
        auto viewBlock = ViewConstantBlock(buffers, viewIndex);
        if (!viewBlock) {
            return Result<void>::Failure(viewBlock.Error());
        }

        if (auto set = viewBlock.Value()->SetStruct(view.constants); !set) {
            return set;
        }

        if (auto committed = viewBlock.Value()->Commit(device); !committed) {
            return committed;
        }

        // 묶음마다 메시 버퍼를 import하고(Pending·Failed면 건너뛴다) 파이프라인을 고른다.
        auto draws = graph.Arena().TryNewArray<DrawBatch>(view.batches.Size());
        if (!draws) {
            return Result<void>::Failure(draws.Error());
        }

        usize drawCount = 0;
        GraphPassAccesses accesses(graph);
        for (const InstanceBatch& batch : view.batches) {
            const RenderMesh* mesh = meshes.Find(batch.mesh);
            const RenderVertexStreamDesc* position = nullptr;
            for (const RenderVertexStreamDesc& stream : mesh->streams) {
                if (stream.location == RenderMeshPositionLocation) {
                    position = &stream;
                }
            }

            const RenderHandle vertexHandle{position->buffer.slot};
            const RenderHandle indexHandle{mesh->indices.buffer.slot};
            auto vertexState = handles.State(vertexHandle);
            auto indexState = handles.State(indexHandle);
            const RenderResourceState state =
                !vertexState || !indexState                         ? RenderResourceState::Failed
                : vertexState.Value() != RenderResourceState::Ready ? vertexState.Value()
                                                                    : indexState.Value();
            ReportMeshState(batch.mesh, state);
            if (state != RenderResourceState::Ready) {
                continue;
            }

            auto vertices = ImportOnce(graph, imported, vertexHandle, "MeshVertices");
            auto indexBuffer = ImportOnce(graph, imported, indexHandle, "MeshIndices");
            auto pipeline = PipelineFor(cache, batch.cull, position->stride);
            auto sections = graph.Arena().TryNewArray<RenderMeshSection>(mesh->sections.Size());
            if (!vertices || !indexBuffer || !pipeline || !sections) {
                Log::Error(LogRenderer,
                           "Render mesh {Index}:{Generation} draw could not be recorded; skipped",
                           batch.mesh.slot.index, batch.mesh.slot.generation);
                continue;
            }

            for (usize index = 0; index < mesh->sections.Size(); ++index) {
                sections.Value()[index] = mesh->sections[index];
            }

            accesses.Buffer(vertices.Value(), graphics::ResourceAccess::VertexOrIndex)
                .Buffer(indexBuffer.Value(), graphics::ResourceAccess::VertexOrIndex);
            draws.Value()[drawCount++] = DrawBatch{pipeline.Value(),
                                                   vertices.Value(),
                                                   indexBuffer.Value(),
                                                   position->offset,
                                                   mesh->indices.offset,
                                                   mesh->indices.format,
                                                   mesh->texCoordCount,
                                                   sections.Value().Data(),
                                                   static_cast<uint32>(mesh->sections.Size()),
                                                   batch.offset,
                                                   batch.count};
        }

        graphics::TextureDesc depthDesc;
        depthDesc.width = static_cast<uint32>(view.view.bufferSize.x);
        depthDesc.height = static_cast<uint32>(view.view.bufferSize.y);
        depthDesc.format = RendererSceneDepthFormat;
        depthDesc.usage = graphics::TextureUsage::DepthStencil;
        auto depth = graph.CreateTexture(depthDesc, "SceneDepth");
        if (!depth) {
            return Result<void>::Failure(depth.Error());
        }

        GraphDepthTarget depthTarget;
        depthTarget.texture = depth.Value();
        depthTarget.clearDepth = 0.0f;
        accesses.DepthTarget(depthTarget)
            .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
            .BufferView(instanceIndicesView.Value(), graphics::ResourceAccess::SrvGraphics);

        SharedConstantBindings bindings(*slots_);
        if (!bindings.Bind("View", viewBlock.Value()) ||
            !bindings.Bind("Scene", buffers.sceneConstants.Get())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // view 사각형만 그린다(깊이 텍스처는 bufferSize, 투영은 renderSize — 22.4절).
        const graphics::Viewport viewport{static_cast<float>(view.view.viewRectMin.x),
                                          static_cast<float>(view.view.viewRectMin.y),
                                          static_cast<float>(view.view.renderSize.x),
                                          static_cast<float>(view.view.renderSize.y),
                                          0.0f,
                                          1.0f};
        const graphics::ScissorRect scissor{static_cast<uint32>(view.view.viewRectMin.x),
                                            static_cast<uint32>(view.view.viewRectMin.y),
                                            static_cast<uint32>(view.view.renderSize.x),
                                            static_cast<uint32>(view.view.renderSize.y)};
        const Span<const DrawBatch> recorded(draws.Value().Data(), drawCount);
        const ShaderResourceMap* map = resourceMap_.Get();
        const SharedConstantSlotMap slotMap = slotMap_;
        auto added = graph.AddPass(
            DepthPrepassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
            [recorded, bindings, slotMap, map, parameters, viewport, scissor,
             passFailures](GraphPassContext& pass) noexcept {
                graphics::CommandContext& commands = pass.Commands();
                commands.SetViewport(viewport);
                commands.SetScissor(scissor);
                for (const DrawBatch& draw : recorded) {
                    commands.SetPipeline(draw.pipeline);
                    // 상수·자원 묶기가 실패한 그리기는 건너뛴다(틀린 깊이를 조용히 쓰지 않는다).
                    if (!bindings.Apply(commands, slotMap) ||
                        !pass.SetParameters(*map, parameters)) {
                        if (platform::AtomicFetchAdd(&passFailures->bindFailures, 1u) == 0) {
                            Log::Error(LogRenderer,
                                       "Renderer depth prepass could not bind its constants or "
                                       "scene resources; the draw is skipped");
                        }

                        continue;
                    }

                    const MeshDrawConstants constants{draw.instanceOffset, draw.texCoordCount, 0,
                                                      0};
                    (void)commands.SetDrawConstants(Span<const uint8>(
                        reinterpret_cast<const uint8*>(&constants), sizeof(constants)));
                    const graphics::VertexBufferBinding binding[] = {
                        {pass.Buffer(draw.vertices), draw.vertexOffset}};
                    commands.SetVertexBuffers(0, binding);
                    commands.SetIndexBuffer(pass.Buffer(draw.indexBuffer), draw.indexFormat,
                                            draw.indexOffset);
                    for (uint32 index = 0; index < draw.sectionCount; ++index) {
                        commands.DrawIndexed(draw.sections[index].indexCount, draw.instanceCount,
                                             draw.sections[index].firstIndex);
                    }
                }
            });
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto pushed = outputs.TryPushBack(RendererDepthOutput{view.view.id, depth.Value()});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
