#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Graphics/ShaderBindings.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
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
#include <Shared/VelocityLayout.h>

namespace rocks::render {

static_assert(RendererVelocityNotWrittenMarker == VelocityNotWrittenMarker &&
                  RendererVelocityMaxMagnitude == VelocityMaxMagnitude &&
                  RendererVelocityMinClipW == VelocityMinClipW,
              "Renderer velocity constants must match Shared/VelocityLayout.h");

namespace {

TraceScopeName DepthPrepassName("Renderer.DepthPrepass");
TraceScopeName VelocityPassName("Renderer.Velocity");
TraceScopeName HzbPassName("Renderer.Hzb");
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

// 한 그래프 안 메시 버퍼 import는 handle마다 한 번이다(view·묶음·pass가 같은 메시를 다시 쓴다).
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

// 메시 pass 하나를 실행할 값이다(pass 람다가 값으로 잡는다).
struct MeshPassRecord {
    Span<const DrawBatch> draws;
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const MeshPassParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    PassFailures* failures = nullptr;
    // 묶기 실패 Log Error의 pass 이름이다.
    const char* passLabel = nullptr;
};

void ExecuteMeshPass(GraphPassContext& pass, const MeshPassRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    for (const DrawBatch& draw : record.draws) {
        commands.SetPipeline(draw.pipeline);
        // 상수·자원 묶기가 실패한 그리기는 건너뛴다(틀린 값을 조용히 쓰지 않는다).
        if (!record.bindings.Apply(commands, record.slotMap) ||
            !pass.SetParameters(*record.resourceMap, record.parameters)) {
            if (platform::AtomicFetchAdd(&record.failures->bindFailures, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer {Pass} could not bind its constants or scene resources; "
                           "the draw is skipped",
                           record.passLabel);
            }

            continue;
        }

        const MeshDrawConstants constants{draw.instanceOffset, draw.texCoordCount, 0, 0};
        (void)commands.SetDrawConstants(
            Span<const uint8>(reinterpret_cast<const uint8*>(&constants), sizeof(constants)));
        const graphics::VertexBufferBinding binding[] = {
            {pass.Buffer(draw.vertices), draw.vertexOffset}};
        commands.SetVertexBuffers(0, binding);
        commands.SetIndexBuffer(pass.Buffer(draw.indexBuffer), draw.indexFormat, draw.indexOffset);
        for (uint32 index = 0; index < draw.sectionCount; ++index) {
            commands.DrawIndexed(draw.sections[index].indexCount, draw.instanceCount,
                                 draw.sections[index].firstIndex);
        }
    }
}

// HZB mip 하나의 dispatch다(pass 람다가 값으로 잡는다).
struct HzbDispatch {
    graphics::PipelineHandle pipeline;
    uint32 furthestSourceSlot = 0;
    uint32 closestSourceSlot = 0;
    GraphTextureView furthestSource;
    GraphTextureView closestSource;
    GraphTextureView furthestTarget;
    GraphTextureView closestTarget;
    HzbBuildConstants constants;
    ComputeGroupCount groups;
};

void ExecuteHzb(GraphPassContext& pass, const HzbDispatch& dispatch) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(dispatch.pipeline);
    commands.SetTexture(graphics::ShaderStage::Compute, dispatch.furthestSourceSlot,
                        pass.View(dispatch.furthestSource));
    commands.SetTexture(graphics::ShaderStage::Compute, dispatch.closestSourceSlot,
                        pass.View(dispatch.closestSource));
    commands.SetWritableTexture(0, pass.View(dispatch.furthestTarget));
    commands.SetWritableTexture(1, pass.View(dispatch.closestTarget));
    if (!commands.SetDrawConstants(graphics::DrawConstantBytes(dispatch.constants))) {
        Log::Error(LogRenderer, "Renderer HZB constants could not be set; the mip is skipped");
        return;
    }

    commands.Dispatch(dispatch.groups.x, dispatch.groups.y, dispatch.groups.z);
}

// 2의 거듭제곱으로 올린 값이다(1 이상).
uint32 RoundUpToPowerOfTwo(uint32 value) noexcept {
    uint32 result = 1;
    while (result < value) {
        result <<= 1;
    }

    return result;
}

} // namespace

IntVec2 HzbSizeFor(IntVec2 renderSize) noexcept {
    const uint32 width = renderSize.x > 0 ? static_cast<uint32>(renderSize.x) : 1u;
    const uint32 height = renderSize.y > 0 ? static_cast<uint32>(renderSize.y) : 1u;
    const uint32 x = RoundUpToPowerOfTwo(width) >> 1;
    const uint32 y = RoundUpToPowerOfTwo(height) >> 1;
    return IntVec2(static_cast<int32>(x > 0 ? x : 1u), static_cast<int32>(y > 0 ? y : 1u));
}

uint32 HzbMipCountFor(IntVec2 hzbSize) noexcept {
    const uint32 largest = static_cast<uint32>(hzbSize.x > hzbSize.y ? hzbSize.x : hzbSize.y);
    uint32 log2 = 0;
    while ((largest >> (log2 + 1)) != 0) {
        ++log2;
    }

    return log2 > 1 ? log2 : 1u;
}

RendererGpu::RendererGpu(Allocator& allocator, Renderer& renderer) noexcept
    : allocator_(&allocator), renderer_(&renderer), scenes_(allocator), pipelines_(allocator),
      meshStates_(allocator) {
}

RendererGpu::~RendererGpu() = default;

Result<void> RendererGpu::OpenPass(ShaderSet& shaders, const SharedConstantSlotTable& slots,
                                   const shader::ShaderTypeName& vertexType,
                                   const shader::ShaderTypeName& pixelType,
                                   shader::VertexInputTypeId pixelVertexInput,
                                   PassShaders& out) noexcept {
    auto vertex = shaders.FindEntry(vertexType.hash, StaticMeshVertexInputName.hash);
    auto pixel = shaders.FindEntry(pixelType.hash, pixelVertexInput);
    if (!vertex || !pixel) {
        const ErrorCode error = !vertex ? vertex.Error() : pixel.Error();
        Log::Error(LogRenderer,
                   "Renderer shader {Type} is missing from the engine shader set: {Error}",
                   !vertex ? vertexType.name : pixelType.name, ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer {Type} shared constant map failed: {Reason}",
                   vertexType.name, reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    auto resourceMap =
        ShaderResourceMap::Build(*allocator_, shader::ShaderParameterLayoutOf<MeshPassParameters>(),
                                 stages, MeshPassBindingNames(), &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer {Type} resource map failed: {Reason}", vertexType.name,
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    auto map = UniquePtr<ShaderResourceMap>::TryMake(*allocator_, Move(resourceMap.Value()));
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    out.vertexEntry = vertex.Value();
    out.pixelEntry = pixel.Value();
    out.slotMap = slotMap.Value();
    out.resourceMap = Move(map.Value());
    return Result<void>::Success();
}

Result<void> RendererGpu::Open(ShaderSet& shaders, const SharedConstantSlotTable& slots) noexcept {
    // 깊이 픽셀 셰이더는 정점 입력 축이 없는 유틸리티 타입이고 velocity 픽셀은 메시 pass 타입이다.
    PassShaders depth;
    PassShaders velocity;
    if (auto opened = OpenPass(shaders, slots, DepthPositionOnlyVertexType, DepthOnlyPixelType,
                               shader::NoVertexInputType, depth);
        !opened) {
        return opened;
    }

    if (auto opened =
            OpenPass(shaders, slots, VelocityPositionOnlyVertexType, VelocityPositionOnlyPixelType,
                     StaticMeshVertexInputName.hash, velocity);
        !opened) {
        return opened;
    }

    shaders_ = &shaders;
    slots_ = &slots;
    depthShaders_ = Move(depth);
    velocityShaders_ = Move(velocity);
    pipelines_.Clear();
    hzb_ = HzbPipeline{};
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

    for (const HzbEntry& entry : scene.latestHzb) {
        const RenderHandle pair[] = {entry.handles.furthest, entry.handles.closest};
        for (const RenderHandle handle : pair) {
            if (auto pushed = retired.TryPushBack(handle); !pushed) {
                Log::Error(LogRenderer,
                           "HZB handle {Index} could not be handed back for retire: {Error}",
                           handle.slot.index, ErrorCodeName(pushed.Error()));
            }
        }
    }

    scene.latestHzb.Clear();
    scene.previousHzb.Clear();
}

void RendererGpu::Close(graphics::Device& device, Array<RenderHandle>& retired) noexcept {
    for (UniquePtr<SceneBuffers>& scene : scenes_) {
        ReleaseScene(device, *scene, retired);
    }

    scenes_.Clear();
    pipelines_.Clear();
    meshStates_.Clear();
    hzb_ = HzbPipeline{};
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

const RendererGpu::SceneBuffers* RendererGpu::FindScene(RenderSceneId scene) const noexcept {
    for (const UniquePtr<SceneBuffers>& existing : scenes_) {
        if (existing->scene == scene) {
            return existing.Get();
        }
    }

    return nullptr;
}

RendererHzbHandles RendererGpu::PreviousHzb(RenderSceneId scene, ViewId view) const noexcept {
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const HzbEntry& entry : buffers->previousHzb) {
            if (entry.view == view) {
                return entry.handles;
            }
        }
    }

    return RendererHzbHandles{};
}

RendererHzbHandles RendererGpu::LatestHzb(RenderSceneId scene, ViewId view) const noexcept {
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const HzbEntry& entry : buffers->latestHzb) {
            if (entry.view == view) {
                return entry.handles;
            }
        }
    }

    return RendererHzbHandles{};
}

Result<void> RendererGpu::PrepareHzb(graphics::Device& device, PipelineCache& cache) noexcept {
    if (hzb_.ready) {
        return Result<void>::Success();
    }

    // R16Float(UE)은 형식 능력에 storage 쓰기가 있고 그 backend가 r16f image를 선언할 수 있을 때다
    // (GLES 3.2 core image 형식에 r16f가 없다 — 22.9.1절 결정 RA6).
    const graphics::PixelFormatCaps halfCaps =
        device.GetPixelFormatCaps(graphics::PixelFormat::R16Float);
    const bool half =
        device.Info().backend != graphics::Backend::OpenGL &&
        graphics::HasPixelFormatCaps(halfCaps, graphics::PixelFormatCaps::Sampled |
                                                   graphics::PixelFormatCaps::StorageWrite);
    const HzbFormat format = half ? HzbFormat::R16f : HzbFormat::R32f;
    const graphics::PixelFormat pixelFormat =
        half ? graphics::PixelFormat::R16Float : graphics::PixelFormat::R32Float;
    if (!half) {
        Log::Info(LogRenderer, "Renderer HZB uses R32Float: R16Float storage writes are not "
                               "available on this device");
    }

    auto entry = shaders_->FindEntry(HzbBuildComputeType.hash, shader::NoVertexInputType,
                                     static_cast<uint32>(format));
    const shader::ShaderBindingLayout* layout =
        entry ? shaders_->BindingLayout(entry.Value()) : nullptr;
    auto furthestSlot = layout != nullptr
                            ? graphics::FindTextureSlot(*layout, HzbFurthestSourceName)
                            : Result<uint32>::Failure(ErrorCode::NotFound);
    auto closestSlot = layout != nullptr ? graphics::FindTextureSlot(*layout, HzbClosestSourceName)
                                         : Result<uint32>::Failure(ErrorCode::NotFound);
    if (!entry || !furthestSlot || !closestSlot) {
        const ErrorCode error = !entry          ? entry.Error()
                                : !furthestSlot ? furthestSlot.Error()
                                                : closestSlot.Error();
        Log::Error(LogRenderer,
                   "Renderer HZB shader is missing from the engine shader set: {Error}",
                   ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    ComputePipelineRequest request;
    request.set = shaders_;
    request.computeEntry = entry.Value();
    request.state.drawConstantBytes = sizeof(HzbBuildConstants);
    request.state.bindings.writableTextures[0] = HzbFurthestTargetName;
    request.state.bindings.writableTextures[1] = HzbClosestTargetName;
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer HZB pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    hzb_.ready = true;
    hzb_.format = pixelFormat;
    hzb_.pipeline = pipeline.Value();
    hzb_.furthestSourceSlot = furthestSlot.Value();
    hzb_.closestSourceSlot = closestSlot.Value();
    return Result<void>::Success();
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

Result<graphics::PipelineHandle> RendererGpu::PipelineFor(PipelineCache& cache, MeshPass pass,
                                                          graphics::CullMode cull,
                                                          uint32 stride) noexcept {
    for (const PipelineKey& key : pipelines_) {
        if (key.pass == pass && key.cull == cull && key.stride == stride) {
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
    const bool velocity = pass == MeshPass::Velocity;
    const PassShaders& shaders = velocity ? velocityShaders_ : depthShaders_;
    GraphicsPipelineRequest request;
    request.set = shaders_;
    request.vertexEntry = shaders.vertexEntry;
    request.pixelEntry = shaders.pixelEntry;
    request.state.layout.attributes = Span<const graphics::VertexAttribute>(&attribute, 1);
    request.state.layout.streams = Span<const graphics::VertexStream>(&stream, 1);
    // depth prepass는 깊이 전용이다(색 attachment 없음 — 기본값 RGBA8 하나를 지운다). velocity는
    // RG16Float 하나에 쓰고 깊이를 GreaterEqual로 읽기만 한다(22.9절 RA8).
    if (velocity) {
        request.state.colorTargetCount = 1;
        request.state.colorFormats[0] = RendererSceneVelocityFormat;
        request.state.depthStencil = DepthRead();
    } else {
        request.state.colorTargetCount = 0;
        request.state.depthStencil = DepthReadWrite();
    }

    request.state.depthFormat = RendererSceneDepthFormat;
    request.state.raster = RasterFor(cull);
    request.state.drawConstantBytes = sizeof(MeshDrawConstants);
    request.state.bindings = MeshPassBindingNames();
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer {Pass} pipeline could not be created: {Error}",
                   velocity ? "velocity pass" : "depth prepass", ErrorCodeName(pipeline.Error()));
        return pipeline;
    }

    if (auto pushed = pipelines_.TryPushBack(PipelineKey{pass, cull, stride, pipeline.Value()});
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

Result<void> RendererGpu::AddScenePasses(graphics::Device& device, RenderHandleTable& handles,
                                         RenderGraph& graph, PipelineCache& cache,
                                         RenderSceneId scene, Array<RendererSceneOutput>& outputs,
                                         Array<RenderHandle>& retired) noexcept {
    if (shaders_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // view·묶음은 마지막 ApplyFrame 것이다(다른 장면의 버퍼에 쓰지 않게 장면을 맞춘다).
    SceneBuffers* found = FindScene(scene);
    if (!(renderer_->LastScene() == scene) || found == nullptr ||
        found->uploadedFrame != renderer_->FrameNumber()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto prepared = PrepareHzb(device, cache); !prepared) {
        return prepared;
    }

    SceneBuffers& buffers = *found;
    const Span<const RenderViewResult> frameViews = renderer_->Views();
    // 직전 HZB: 이번 프레임에도 있고 이어지며(historyReset 아님) 크기가 같고 handle이 Ready인(직전
    // 그래프가 성공한) view만 PreviousHzb로 둔다. 담겨 있던 handle은 모두 retired로 넘긴다(주인은
    // 이 그래프를 실행한 뒤 회수한다).
    buffers.previousHzb.Clear();
    for (const HzbEntry& entry : buffers.latestHzb) {
        auto furthestState = handles.State(entry.handles.furthest);
        auto closestState = handles.State(entry.handles.closest);
        const bool ready = furthestState && closestState &&
                           furthestState.Value() == RenderResourceState::Ready &&
                           closestState.Value() == RenderResourceState::Ready;
        for (const RenderViewResult& view : frameViews) {
            if (ready && view.view.id == entry.view && !view.historyReset &&
                HzbSizeFor(view.view.renderSize) == entry.handles.size) {
                (void)buffers.previousHzb.TryPushBack(entry);
            }
        }

        const RenderHandle pair[] = {entry.handles.furthest, entry.handles.closest};
        for (const RenderHandle handle : pair) {
            if (auto pushed = retired.TryPushBack(handle); !pushed) {
                return pushed;
            }
        }
    }

    buffers.latestHzb.Clear();
    // 장면 자원: GPU Scene(import, RGBA32Float typed SRV)과 InstanceIndices(그래프 버퍼, R32Uint
    // typed SRV). 모든 pass가 같은 값을 읽는다.
    auto instanceData = graph.ImportBuffer(buffers.instanceData, "GpuSceneInstanceData");
    if (!instanceData) {
        return Result<void>::Failure(instanceData.Error());
    }

    graphics::BufferViewDesc dataView;
    dataView.format = graphics::PixelFormat::RGBA32Float;
    auto instanceDataView = graph.CreateBufferView(instanceData.Value(), dataView);
    // 가시 인스턴스가 없으면 0 하나를 올린다(view는 0원소일 수 없다 — pass는 clear만 한다).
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
    auto depthFailures = graph.Arena().TryNew<PassFailures>();
    auto velocityFailures = graph.Arena().TryNew<PassFailures>();
    if (!instanceIndicesView || parameters == nullptr || !depthFailures || !velocityFailures) {
        return Result<void>::Failure(!instanceIndicesView ? instanceIndicesView.Error()
                                                          : ErrorCode::OutOfMemory);
    }

    parameters->sceneResources.instanceData.view = instanceDataView.Value();
    parameters->sceneResources.instanceIndices.view = instanceIndicesView.Value();
    const Span<const RenderViewResult> views = frameViews;
    Array<ImportedBuffer> imported(*allocator_);
    // 묶음마다 메시 버퍼를 import하고(Pending·Failed면 건너뛴다) 파이프라인을 고른다. 메시 값은
    // 그래프 arena에 복사한다.
    const auto recordDraws =
        [&](MeshPass pass, Span<const InstanceBatch> batches,
            GraphPassAccesses& accesses) noexcept -> Result<Span<const DrawBatch>> {
        auto draws = graph.Arena().TryNewArray<DrawBatch>(batches.Size());
        if (!draws) {
            return Result<Span<const DrawBatch>>::Failure(draws.Error());
        }

        const RenderMeshTable& meshes = renderer_->Meshes();
        usize drawCount = 0;
        for (const InstanceBatch& batch : batches) {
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
            auto pipeline = PipelineFor(cache, pass, batch.cull, position->stride);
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

        return Result<Span<const DrawBatch>>::Success(
            Span<const DrawBatch>(draws.Value().Data(), drawCount));
    };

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

        SharedConstantBindings bindings(*slots_);
        if (!bindings.Bind("View", viewBlock.Value()) ||
            !bindings.Bind("Scene", buffers.sceneConstants.Get())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // view 사각형만 그린다(텍스처는 bufferSize, 투영은 renderSize — 22.4절).
        MeshPassRecord record{{},
                              bindings,
                              depthShaders_.slotMap,
                              depthShaders_.resourceMap.Get(),
                              parameters,
                              graphics::Viewport{static_cast<float>(view.view.viewRectMin.x),
                                                 static_cast<float>(view.view.viewRectMin.y),
                                                 static_cast<float>(view.view.renderSize.x),
                                                 static_cast<float>(view.view.renderSize.y), 0.0f,
                                                 1.0f},
                              graphics::ScissorRect{static_cast<uint32>(view.view.viewRectMin.x),
                                                    static_cast<uint32>(view.view.viewRectMin.y),
                                                    static_cast<uint32>(view.view.renderSize.x),
                                                    static_cast<uint32>(view.view.renderSize.y)},
                              depthFailures.Value(),
                              "depth prepass"};

        // depth prepass: 깊이를 0(reversed-Z 먼 평면)으로 지우고 불투명 묶음을 쓴다.
        GraphPassAccesses depthAccesses(graph);
        auto depthDraws = recordDraws(MeshPass::DepthPrepass, view.batches.View(), depthAccesses);
        if (!depthDraws) {
            return Result<void>::Failure(depthDraws.Error());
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
        depthAccesses.DepthTarget(depthTarget)
            .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
            .BufferView(instanceIndicesView.Value(), graphics::ResourceAccess::SrvGraphics);
        record.draws = depthDraws.Value();
        if (auto added = graph.AddPass(
                DepthPrepassName, GraphPassKind::Raster, GraphPassFlags::None, depthAccesses,
                [record](GraphPassContext& pass) noexcept { ExecuteMeshPass(pass, record); });
            !added) {
            return Result<void>::Failure(added.Error());
        }

        RendererSceneOutput output{view.view.id, depth.Value(), GraphTexture{}, GraphTexture{},
                                   GraphTexture{}};
        // velocity: 이전 프레임이 이어지는 view만이다(historyReset이면 pass도 출력도 없다 — 22.9절
        // RA8). 표지로 지우고 움직인 인스턴스만 depth prepass 깊이와 같은 표본에 쓴다.
        if (!view.historyReset) {
            GraphPassAccesses velocityAccesses(graph);
            auto velocityDraws =
                recordDraws(MeshPass::Velocity, view.velocityBatches.View(), velocityAccesses);
            if (!velocityDraws) {
                return Result<void>::Failure(velocityDraws.Error());
            }

            graphics::TextureDesc velocityDesc;
            velocityDesc.width = depthDesc.width;
            velocityDesc.height = depthDesc.height;
            velocityDesc.format = RendererSceneVelocityFormat;
            velocityDesc.usage = graphics::TextureUsage::RenderTarget;
            auto velocity = graph.CreateTexture(velocityDesc, "SceneVelocity");
            if (!velocity) {
                return Result<void>::Failure(velocity.Error());
            }

            GraphColorTarget colorTarget;
            colorTarget.texture = velocity.Value();
            colorTarget.clear =
                graphics::ClearColor{RendererVelocityNotWrittenMarker, 0.0f, 0.0f, 0.0f};
            GraphDepthTarget readDepth;
            readDepth.texture = depth.Value();
            readDepth.depthLoad = GraphLoadAction::Load;
            readDepth.readOnly = true;
            velocityAccesses.ColorTarget(colorTarget)
                .DepthTarget(readDepth)
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(instanceIndicesView.Value(), graphics::ResourceAccess::SrvGraphics);
            record.draws = velocityDraws.Value();
            record.slotMap = velocityShaders_.slotMap;
            record.resourceMap = velocityShaders_.resourceMap.Get();
            record.failures = velocityFailures.Value();
            record.passLabel = "velocity pass";
            if (auto added = graph.AddPass(
                    VelocityPassName, GraphPassKind::Raster, GraphPassFlags::None, velocityAccesses,
                    [record](GraphPassContext& pass) noexcept { ExecuteMeshPass(pass, record); });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            output.velocity = velocity.Value();
        }

        // HZB: depth prepass 깊이(view 사각형)에서 두 피라미드의 mip을 차례로 만든다(22.9.1절).
        const IntVec2 hzbSize = HzbSizeFor(view.view.renderSize);
        graphics::TextureDesc hzbDesc;
        hzbDesc.width = static_cast<uint32>(hzbSize.x);
        hzbDesc.height = static_cast<uint32>(hzbSize.y);
        hzbDesc.mipLevels = HzbMipCountFor(hzbSize);
        hzbDesc.format = hzb_.format;
        hzbDesc.usage = graphics::TextureUsage::Storage;
        auto furthest = graph.CreateTexture(hzbDesc, "HzbFurthest");
        auto closest = graph.CreateTexture(hzbDesc, "HzbClosest");
        auto depthRead = graph.CreateTextureView(depth.Value(), graphics::TextureViewDesc{});
        if (!furthest || !closest || !depthRead) {
            return Result<void>::Failure(!furthest  ? furthest.Error()
                                         : !closest ? closest.Error()
                                                    : depthRead.Error());
        }

        for (uint32 mip = 0; mip < hzbDesc.mipLevels; ++mip) {
            HzbDispatch dispatch;
            dispatch.pipeline = hzb_.pipeline;
            dispatch.furthestSourceSlot = hzb_.furthestSourceSlot;
            dispatch.closestSourceSlot = hzb_.closestSourceSlot;
            dispatch.furthestSource = depthRead.Value();
            dispatch.closestSource = depthRead.Value();
            graphics::TextureViewDesc sourceDesc;
            if (mip > 0) {
                sourceDesc.firstMip = mip - 1;
                sourceDesc.mipCount = 1;
                auto furthestSource = graph.CreateTextureView(furthest.Value(), sourceDesc);
                auto closestSource = graph.CreateTextureView(closest.Value(), sourceDesc);
                if (!furthestSource || !closestSource) {
                    return Result<void>::Failure(!furthestSource ? furthestSource.Error()
                                                                 : closestSource.Error());
                }

                dispatch.furthestSource = furthestSource.Value();
                dispatch.closestSource = closestSource.Value();
            }

            graphics::TextureViewDesc targetDesc;
            targetDesc.firstMip = mip;
            targetDesc.mipCount = 1;
            targetDesc.access = graphics::ViewAccess::ReadWrite;
            auto furthestTarget = graph.CreateTextureView(furthest.Value(), targetDesc);
            auto closestTarget = graph.CreateTextureView(closest.Value(), targetDesc);
            if (!furthestTarget || !closestTarget) {
                return Result<void>::Failure(!furthestTarget ? furthestTarget.Error()
                                                             : closestTarget.Error());
            }

            dispatch.furthestTarget = furthestTarget.Value();
            dispatch.closestTarget = closestTarget.Value();
            // 원본 사각형: mip 0은 view 사각형, mip k는 앞 mip 전체(끝은 제외).
            if (mip == 0) {
                dispatch.constants.sourceRect = {view.view.viewRectMin.x, view.view.viewRectMin.y,
                                                 view.view.viewRectMin.x + view.view.renderSize.x,
                                                 view.view.viewRectMin.y + view.view.renderSize.y};
            } else {
                dispatch.constants.sourceRect = {
                    0, 0, static_cast<int32>(graphics::MipExtent(hzbDesc.width, mip - 1)),
                    static_cast<int32>(graphics::MipExtent(hzbDesc.height, mip - 1))};
            }

            const uint32 width = graphics::MipExtent(hzbDesc.width, mip);
            const uint32 height = graphics::MipExtent(hzbDesc.height, mip);
            dispatch.constants.destination = {
                width, height, graphics::TextureViewBaseMip(device.Caps().features, sourceDesc),
                mip == 0 ? 1u : 0u};
            dispatch.groups = GroupCountFor(width, height, HzbBuildGroupSide, HzbBuildGroupSide);
            GraphPassAccesses hzbAccesses(graph);
            hzbAccesses.TextureView(dispatch.furthestSource, graphics::ResourceAccess::SrvCompute);
            if (mip > 0) {
                hzbAccesses.TextureView(dispatch.closestSource,
                                        graphics::ResourceAccess::SrvCompute);
            }

            hzbAccesses.TextureView(dispatch.furthestTarget, graphics::ResourceAccess::UavCompute)
                .TextureView(dispatch.closestTarget, graphics::ResourceAccess::UavCompute);
            if (auto added = graph.AddPass(
                    HzbPassName, GraphPassKind::Compute, GraphPassFlags::None, hzbAccesses,
                    [dispatch](GraphPassContext& pass) noexcept { ExecuteHzb(pass, dispatch); });
                !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        auto furthestHandle = graph.ExportTexture(furthest.Value());
        auto closestHandle = graph.ExportTexture(closest.Value());
        if (!furthestHandle || !closestHandle) {
            return Result<void>::Failure(!furthestHandle ? furthestHandle.Error()
                                                         : closestHandle.Error());
        }

        if (auto pushed = buffers.latestHzb.TryPushBack(
                HzbEntry{view.view.id, RendererHzbHandles{furthestHandle.Value(),
                                                          closestHandle.Value(), hzbSize}});
            !pushed) {
            // 담지 못한 export handle은 주인이 회수하게 넘긴다(새지 않게).
            (void)retired.TryPushBack(furthestHandle.Value());
            (void)retired.TryPushBack(closestHandle.Value());
            return pushed;
        }

        output.hzbFurthest = furthest.Value();
        output.hzbClosest = closest.Value();
        if (auto pushed = outputs.TryPushBack(output); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
