#include <Renderer/VirtualTextureGpu.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/ClearResources.h>
#include <RenderBase/PipelineCache.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualTextureCells.h>
#include <RendererShaders/VirtualTextureShaderParameters.h>
#include <RendererShaders/VirtualTextureShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>

#include "OwnedBuffer.h"
#include "PersistentError.h"
#include "PowerOfTwo.h"

namespace rocks::render {

namespace {

TraceScopeName VirtualTexturePageTableName("Renderer.VirtualTexturePageTable");
TraceScopeName VirtualTextureFeedbackClearName("Renderer.VirtualTextureFeedbackClear");

constexpr char PoolLabel[] = "VirtualTexturePool";
constexpr char PageTableLabel[] = "VirtualTexturePageTable";
constexpr char FeedbackLabel[] = "VirtualTextureFeedback";
constexpr char EditsLabel[] = "VirtualTexturePageTableEdits";
constexpr char EditsName[] = "pageTableEdits";
constexpr graphics::PixelFormat PageTableFormat = graphics::PixelFormat::R32Uint;

// 쓰는 가상 텍스처가 없는 풀을 지우기까지의 프레임 수다. 에셋을 바꾸는 동안 지웠다 다시 만들지
// 않는다.
constexpr uint64 IdlePoolFrames = 60;
constexpr uint32 MinFeedbackTileSize = 4;
// 하드웨어 비등방 필터의 상한이다.
constexpr uint32 MaxAnisotropy = 16;
constexpr uint32 WordsPerEdit = 2;
constexpr uint32 VerticesPerEdit = 6;
constexpr uint64 NoFrame = NumericLimits<uint64>::Max();
// 피드백을 적지 않는 view의 첫 줄이다.
constexpr uint32 NoFeedbackRow = NumericLimits<uint32>::Max();

graphics::PipelineBindingNames PageTableBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = EditsName;
    return names;
}

// pass 람다가 값으로 잡는 기록이다.
struct PageTableRecord {
    graphics::PipelineHandle pipeline;
    const ShaderResourceMap* resourceMap = nullptr;
    const VirtualTexturePageTableParameters* parameters = nullptr;
    VirtualTexturePageTableConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    uint32 edits = 0;
    uint32* failures = nullptr;
};

void ExecutePageTable(GraphPassContext& pass, const PageTableRecord& record) noexcept {
    if (record.edits == 0) {
        // 지우기만 하는 mip이다.
        return;
    }

    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Virtual texture page table could not bind its resources; "
                                    "surfaces may show wrong pages until it is written again");
        }

        return;
    }

    commands.Draw(VerticesPerEdit, record.edits);
}

bool IsHandleReady(const RenderHandleTable& handles, RenderHandle handle) noexcept {
    const auto state = handles.State(handle);
    return state && state.Value() == RenderResourceState::Ready;
}

VirtualTextureTableExtent TableExtentOf(const VirtualTextureDesc& desc) noexcept {
    return MakeVirtualTextureTableExtent(desc.columns, desc.rows, desc.maxLevel, desc.isAdaptive);
}

graphics::TextureDesc PageTableDesc(const VirtualTextureDesc& desc) noexcept {
    const VirtualTextureTableExtent extent = TableExtentOf(desc);
    graphics::TextureDesc texture;
    texture.width = extent.width;
    texture.height = extent.height;
    texture.mipLevels = extent.mips;
    texture.format = PageTableFormat;
    texture.usage = graphics::TextureUsage::RenderTarget;
    return texture;
}

} // namespace

VirtualTextureGpu::VirtualTextureGpu(Allocator& allocator) noexcept
    : allocator_(&allocator), system_(allocator), pools_(allocator), textures_(allocator),
      feedback_(allocator), updatedScenes_(allocator), targets_(allocator),
      sceneTargets_(allocator), textureTargets_(allocator), edits_(allocator),
      editWords_(allocator) {
}

Result<void> VirtualTextureGpu::Open(ShaderSet& shaders) noexcept {
    auto vertex =
        shaders.FindEntry(VirtualTexturePageTableVertexType.hash, shader::NoVertexInputType);
    auto pixel =
        shaders.FindEntry(VirtualTexturePageTablePixelType.hash, shader::NoVertexInputType);
    if (!vertex || !pixel) {
        return Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto map = ShaderResourceMap::Build(
        *allocator_, shader::ShaderParameterLayoutOf<VirtualTexturePageTableParameters>(), stages,
        PageTableBindingNames(), &reason);
    if (!map) {
        Log::Error(LogRenderer, "Virtual texture page table resource map failed: {Reason}",
                   reason != nullptr ? reason : ErrorCodeName(map.Error()));
        return Result<void>::Failure(map.Error());
    }

    auto owned = UniquePtr<ShaderResourceMap>::TryMake(*allocator_, Move(map.Value()));
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    vertexEntry_ = vertex.Value();
    pixelEntry_ = pixel.Value();
    pageTableMap_ = Move(owned.Value());
    hasPipeline_ = false;
    pipelineError_ = ErrorCode::None;
    return Result<void>::Success();
}

GraphicsPipelineRequest VirtualTextureGpu::PageTableRequest(ShaderSet& shaders) const noexcept {
    GraphicsPipelineRequest request;
    request.set = &shaders;
    request.vertexEntry = vertexEntry_;
    request.pixelEntry = pixelEntry_;
    request.state.topology = graphics::PrimitiveTopology::TriangleList;
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = PageTableFormat;
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.drawConstantBytes = sizeof(VirtualTexturePageTableConstants);
    request.state.bindings = PageTableBindingNames();
    return request;
}

Result<void> VirtualTextureGpu::OpenPipeline(const SceneGpuFrame& frame) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (hasPipeline_) {
        return Result<void>::Success();
    }

    if (pipelineError_ != ErrorCode::None) {
        return Result<void>::Failure(pipelineError_);
    }

    const auto pipeline = frame.cache.FindOrCreate(PageTableRequest(frame.shaders));
    if (!pipeline) {
        if (IsPersistentError(pipeline.Error())) {
            pipelineError_ = pipeline.Error();
            Log::Error(LogRenderer,
                       "Virtual texture page table pipeline could not be created: {Error}",
                       ErrorCodeName(pipeline.Error()));
        }

        return Result<void>::Failure(pipeline.Error());
    }

    hasPipeline_ = true;
    return Result<void>::Success();
}

void VirtualTextureGpu::SetSettings(const VirtualTextureSettings& settings) noexcept {
    const uint32 oldPoolSize = settings_.poolSizeMegabytes;
    settings_ = settings;
    settings_.feedbackTileSize = RoundUpToPowerOfTwo(math::Clamp(
        settings.feedbackTileSize, MinFeedbackTileSize, VirtualTextureMaxFeedbackTileSize));
    settings_.poolSizeMegabytes = math::Max(settings.poolSizeMegabytes, 1u);
    if (settings_.poolSizeMegabytes != oldPoolSize) {
        poolShortageReported_ = false;
        resizeFailureReported_ = false;
    }

    settings_.maxAnisotropy = math::Clamp(settings.maxAnisotropy, 1u, MaxAnisotropy);
}

IntVec2 VirtualTextureGpu::PoolTiles(const graphics::DeviceLimits& limits,
                                     const VirtualTexturePoolLayout& layout,
                                     uint32 megabytes) noexcept {
    const uint32 padded = layout.PaddedTileSize();
    if (layout.tileSize == 0 || layout.layerCount == 0 ||
        layout.layerCount > VirtualTextureMaxLayers) {
        return IntVec2(0, 0);
    }

    uint64 bytesPerTile = 0;
    for (uint32 layer = 0; layer < layout.layerCount; ++layer) {
        const graphics::PixelFormatInfo& info = graphics::GetPixelFormatInfo(layout.layers[layer]);
        const uint64 bytes = graphics::PixelFormatImageBytes(layout.layers[layer], padded, padded);
        if (bytes == 0 || padded % info.blockWidth != 0 || padded % info.blockHeight != 0) {
            return IntVec2(0, 0);
        }

        bytesPerTile += bytes;
    }

    // 페이지 테이블 고치기 목록은 많아야 있는 타일과 이 프레임에 바뀐 페이지의 합이다. 여유를 두고
    // 타일마다 넷까지 typed 버퍼 하나에 들어가게 한다.
    constexpr uint64 BytesPerMegabyte = 1024 * 1024;
    constexpr uint32 EditsPerTile = 4;
    const uint64 tiles =
        math::Min(uint64{megabytes} * BytesPerMegabyte / bytesPerTile,
                  uint64{limits.texelBufferElements / (EditsPerTile * WordsPerEdit)});
    const uint64 axisLimit =
        math::Min(limits.textureSize2D / padded, VirtualTexturePool::MaxTilesPerAxis);
    if (tiles < 2 || axisLimit == 0) {
        return IntVec2(0, 0);
    }

    const uint64 columns =
        math::Clamp(static_cast<uint64>(platform::PlatformMath::Sqrt(static_cast<double>(tiles))),
                    uint64{1}, axisLimit);
    const uint64 rows = math::Min(tiles / columns, axisLimit);
    return columns * rows < 2 ? IntVec2(0, 0)
                              : IntVec2(static_cast<int32>(columns), static_cast<int32>(rows));
}

VirtualTextureGpu::TextureState* VirtualTextureGpu::FindTexture(VirtualTextureId texture) noexcept {
    for (TextureState& state : textures_) {
        if (state.id == texture) {
            return &state;
        }
    }

    return nullptr;
}

VirtualTextureGpu::PoolState* VirtualTextureGpu::FindPool(VirtualTexturePoolId pool) noexcept {
    for (PoolState& state : pools_) {
        if (state.id == pool) {
            return &state;
        }
    }

    return nullptr;
}

const VirtualTextureGpu::SceneFeedback*
VirtualTextureGpu::FindFeedback(const RenderSceneId& scene) const noexcept {
    for (const SceneFeedback& state : feedback_) {
        if (state.scene == scene) {
            return &state;
        }
    }

    return nullptr;
}

VirtualTextureGpu::SceneFeedback*
VirtualTextureGpu::FindFeedback(const RenderSceneId& scene) noexcept {
    for (SceneFeedback& state : feedback_) {
        if (state.scene == scene) {
            return &state;
        }
    }

    return nullptr;
}

Result<VirtualTextureGpu::PoolState*>
VirtualTextureGpu::PoolFor(const graphics::Device& device, const VirtualTexturePoolLayout& layout,
                           uint64 frame) noexcept {
    using Out = Result<PoolState*>;
    for (PoolState& pool : pools_) {
        if (pool.layout == layout) {
            return Out::Success(&pool);
        }
    }

    const IntVec2 tiles = PoolTiles(device.Caps().limits, layout, settings_.poolSizeMegabytes);
    if (tiles.x == 0) {
        Log::Error(
            LogRenderer,
            "Virtual texture pool of {Megabytes} MB cannot hold tiles of {TileSize} + {Border} "
            "texels with {LayerCount} layers on this device",
            settings_.poolSizeMegabytes, layout.tileSize, layout.border * 2, layout.layerCount);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = pools_.TryReserve(pools_.Size() + 1); !reserved) {
        return Out::Failure(reserved.Error());
    }

    auto added = system_.AddPool(static_cast<uint32>(tiles.x), static_cast<uint32>(tiles.y));
    if (!added) {
        return Out::Failure(added.Error());
    }

    PoolState pool;
    pool.layout = layout;
    pool.id = added.Value();
    pool.tiles = tiles;
    pool.megabytes = settings_.poolSizeMegabytes;
    pool.graphFrame = NoFrame;
    pool.usedFrame = frame;
    (void)pools_.TryPushBack(pool);
    return Out::Success(&pools_[pools_.Size() - 1]);
}

Result<VirtualTextureId> VirtualTextureGpu::Add(const graphics::Device& device,
                                                const VirtualTexturePoolLayout& layout,
                                                const VirtualTextureDesc& desc,
                                                uint64 frame) noexcept {
    using Out = Result<VirtualTextureId>;
    if (desc.producer == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = textures_.TryReserve(textures_.Size() + 1); !reserved) {
        return Out::Failure(reserved.Error());
    }

    if (FindFeedback(desc.scene) == nullptr) {
        // 뒤에서 실패해 남아도 BeginFrame이 지운다.
        if (auto added = feedback_.TryPushBack(SceneFeedback(*allocator_, desc.scene)); !added) {
            return Out::Failure(added.Error());
        }

        feedback_[feedback_.Size() - 1].boardFrame = NoFrame;
    }

    auto pool = PoolFor(device, layout, frame);
    if (!pool) {
        return Out::Failure(pool.Error());
    }

    TextureState state;
    state.desc = desc;
    state.desc.pool = pool.Value()->id;
    state.desc.border = static_cast<float>(layout.border) / static_cast<float>(layout.tileSize);
    state.graphFrame = NoFrame;
    auto added = system_.Add(state.desc, frame);
    if (!added) {
        if (!system_.LockedPagesFit(state.desc)) {
            Log::Error(
                LogRenderer,
                "Virtual texture is not created: it keeps {Needed} coarse pages in memory, "
                "but its pool has {Capacity} tiles, at most {Percent}% of which can be kept. "
                "Raise the pool size or keep more low mips",
                VirtualTextureSystem::LockedPageCount(state.desc),
                system_.Pool(state.desc.pool)->Capacity(),
                static_cast<uint32>(VirtualTexturePool::LockedUpperBound * 100.0f));
        }

        return added;
    }

    state.id = added.Value();
    (void)textures_.TryPushBack(state);
    return added;
}

Result<void> VirtualTextureGpu::CheckRoom(const graphics::Device& device,
                                          const VirtualTexturePoolLayout& layout,
                                          const VirtualTextureDesc& desc) const noexcept {
    using Out = Result<void>;
    if (!system_.HasFreeSpace(desc.scene)) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    for (const PoolState& pool : pools_) {
        if (pool.layout == layout) {
            VirtualTextureDesc placed = desc;
            placed.pool = pool.id;
            return system_.LockedPagesFit(placed) ? Out::Success()
                                                  : Out::Failure(ErrorCode::CapacityExceeded);
        }
    }

    // Add가 만들 풀이다. 타일 0번은 쓰지 않는다.
    const IntVec2 tiles = PoolTiles(device.Caps().limits, layout, settings_.poolSizeMegabytes);
    const bool fits =
        tiles.x != 0 && VirtualTextureSystem::LocksFit(VirtualTextureSystem::LockedPageCount(desc),
                                                       static_cast<uint32>(tiles.x * tiles.y - 1));
    return fits ? Out::Success() : Out::Failure(ErrorCode::CapacityExceeded);
}

void VirtualTextureGpu::Remove(VirtualTextureId texture, Array<RenderHandle>& retired) noexcept {
    for (usize index = 0; index < textures_.Size(); ++index) {
        TextureState& state = textures_[index];
        if (state.id == texture) {
            HandBackResource(state.pageTable, retired, PageTableLabel);
            system_.Remove(texture);
            (void)textures_.TryRemoveAt(index);
            return;
        }
    }
}

void VirtualTextureGpu::ReleaseLayers(PoolState& pool, Array<RenderHandle>& retired) noexcept {
    for (RenderHandle& layer : pool.layers) {
        HandBackResource(layer, retired, PoolLabel);
    }

    pool.graphFrame = NoFrame;
}

void VirtualTextureGpu::ReleaseFeedback(graphics::Device& device, SceneFeedback& feedback,
                                        Array<RenderHandle>& retired) noexcept {
    ReadbackRing& ring = feedback.readbacks.ring;
    while (ring.pending > 0) {
        device.ReleaseReadback(ring.Oldest());
        ring.PopOldest();
    }

    HandBackResource(feedback.latest, retired, FeedbackLabel);
}

void VirtualTextureGpu::RemoveScene(graphics::Device& device, const RenderSceneId& scene,
                                    Array<RenderHandle>& retired) noexcept {
    for (usize index = textures_.Size(); index > 0; --index) {
        if (textures_[index - 1].desc.scene == scene) {
            Remove(textures_[index - 1].id, retired);
        }
    }

    for (usize index = 0; index < feedback_.Size(); ++index) {
        if (feedback_[index].scene == scene) {
            ReleaseFeedback(device, feedback_[index], retired);
            (void)feedback_.TryRemoveAt(index);
            break;
        }
    }
}

void VirtualTextureGpu::Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept {
    Complete(false);
    while (!textures_.IsEmpty()) {
        Remove(textures_[textures_.Size() - 1].id, retired);
    }

    for (SceneFeedback& feedback : feedback_) {
        ReleaseFeedback(device, feedback, retired);
    }

    feedback_.Clear();
    for (PoolState& pool : pools_) {
        ReleaseLayers(pool, retired);
        (void)system_.RemovePool(pool.id);
    }

    pools_.Clear();
}

bool VirtualTextureGpu::ResizePool(const SceneGpuFrame& frame, PoolState& pool) noexcept {
    const uint32 megabytes = settings_.poolSizeMegabytes;
    const IntVec2 tiles = PoolTiles(frame.device.Caps().limits, pool.layout, megabytes);
    if (tiles.x == pool.tiles.x && tiles.y == pool.tiles.y) {
        pool.megabytes = megabytes;
        return false;
    }

    const auto reset =
        system_.ResetPool(pool.id, static_cast<uint32>(tiles.x), static_cast<uint32>(tiles.y));
    if (reset) {
        pool.megabytes = megabytes;
        pool.tiles = tiles;
        ReleaseLayers(pool, frame.retired);
        return true;
    }

    if (reset.Error() == ErrorCode::InvalidArgument) {
        // 크기가 모자란 것이므로 설정이 바뀔 때까지 다시 시도하지 않는다.
        pool.megabytes = megabytes;
        Log::Error(LogRenderer,
                   "Virtual texture pool keeps {Columns} x {Rows} tiles: {Megabytes} MB cannot "
                   "hold the coarse pages of its virtual textures",
                   pool.tiles.x, pool.tiles.y, megabytes);
    } else if (!resizeFailureReported_) {
        resizeFailureReported_ = true;
        Log::Error(LogRenderer,
                   "Virtual texture pool could not change to {Megabytes} MB: {Error}. It tries "
                   "again each frame",
                   megabytes, ErrorCodeName(reset.Error()));
    }

    return false;
}

void VirtualTextureGpu::RefreshPools(const SceneGpuFrame& frame) noexcept {
    for (const TextureState& texture : textures_) {
        FindPool(texture.desc.pool)->usedFrame = frame.number;
    }

    for (usize index = pools_.Size(); index > 0; --index) {
        PoolState& pool = pools_[index - 1];
        if (frame.number - pool.usedFrame >= IdlePoolFrames) {
            ReleaseLayers(pool, frame.retired);
            (void)system_.RemovePool(pool.id);
            (void)pools_.TryRemoveAt(index - 1);
            continue;
        }

        bool lost = false;
        for (const RenderHandle& layer : pool.layers) {
            lost = lost || (!layer.IsNull() && !IsHandleReady(frame.handles, layer));
        }

        if (pool.megabytes != settings_.poolSizeMegabytes && ResizePool(frame, pool)) {
            continue;
        }

        if (!lost) {
            continue;
        }

        const auto reset = system_.ResetPool(pool.id, static_cast<uint32>(pool.tiles.x),
                                             static_cast<uint32>(pool.tiles.y));
        if (reset) {
            ReleaseLayers(pool, frame.retired);
        } else {
            // 잃은 텍스처를 가진 채 둔다. 이 프레임에는 OpenLayers가 거절하고, 다음 프레임에 다시
            // 비운다.
            Log::Error(LogRenderer, "Virtual texture pool could not be emptied: {Error}",
                       ErrorCodeName(reset.Error()));
        }
    }
}

void VirtualTextureGpu::CollectFeedback(const SceneGpuFrame& frame,
                                        SceneFeedback& feedback) noexcept {
    SizedReadbackRing& readbacks = feedback.readbacks;
    ReadbackRing& ring = readbacks.ring;
    while (ring.pending > 0) {
        const graphics::ReadbackHandle handle = ring.Oldest();
        const uint32 slot = (ring.writeIndex + ReadbackRingSize - ring.pending) % ReadbackRingSize;
        Array<uint32>& cells = feedback.cells;
        const Result<void> sized = cells.TryResize(readbacks.OldestBytes() / sizeof(uint32));
        const Result<bool> read =
            sized ? frame.device.TryReadback(handle,
                                             Span<uint8>(reinterpret_cast<uint8*>(cells.Data()),
                                                         cells.Size() * sizeof(uint32)))
                  : Result<bool>::Failure(sized.Error());
        if (read && !read.Value()) {
            return;
        }

        frame.device.ReleaseReadback(handle);
        ring.PopOldest();
        const Result<void> accepted =
            read ? system_.AddFeedback(feedback.scene, cells.View(), feedback.frames[slot])
                 : Result<void>::Failure(read.Error());
        if (!accepted && !readbacks.failureReported) {
            readbacks.failureReported = true;
            Log::Error(LogRenderer,
                       "Virtual texture feedback could not be read: {Error}; the pages that frame "
                       "wanted arrive later",
                       ErrorCodeName(accepted.Error()));
        }
    }
}

void VirtualTextureGpu::RequestFeedback(const SceneGpuFrame& frame,
                                        SceneFeedback& feedback) noexcept {
    // 그래프가 실패한 판은 읽을 것이 없다.
    if (feedback.latest.IsNull() || !IsHandleReady(frame.handles, feedback.latest)) {
        HandBackResource(feedback.latest, frame.retired, FeedbackLabel);
        return;
    }

    // 고리가 차면 이 판은 버린다. 다음 판이 다른 픽셀로 다시 적는다.
    SizedReadbackRing& readbacks = feedback.readbacks;
    if (!readbacks.ring.Full()) {
        const auto texture = frame.handles.Texture(feedback.latest);
        const auto requested = texture
                                   ? frame.device.RequestReadback(texture.Value())
                                   : Result<graphics::ReadbackRequest>::Failure(texture.Error());
        if (requested) {
            feedback.frames[readbacks.ring.writeIndex] = feedback.latestFrame;
            readbacks.Push(requested.Value().handle, feedback.latestBytes);
        } else if (!readbacks.failureReported) {
            readbacks.failureReported = true;
            Log::Error(LogRenderer,
                       "Virtual texture feedback could not be requested: {Error}; surfaces stay "
                       "at the resolution they have",
                       ErrorCodeName(requested.Error()));
        }
    }

    HandBackResource(feedback.latest, frame.retired, FeedbackLabel);
}

void VirtualTextureGpu::BeginFrame(const SceneGpuFrame& frame) noexcept {
    Complete(false);
    frame_ = frame.number;
    RefreshPools(frame);
    for (TextureState& texture : textures_) {
        if (!texture.pageTable.IsNull() && !IsHandleReady(frame.handles, texture.pageTable)) {
            // 다음 AddPasses가 새 텍스처에 전체를 다시 그린다.
            HandBackResource(texture.pageTable, frame.retired, PageTableLabel);
        }
    }

    for (usize index = feedback_.Size(); index > 0; --index) {
        SceneFeedback& feedback = feedback_[index - 1];
        CollectFeedback(frame, feedback);
        RequestFeedback(frame, feedback);
        bool used = feedback.readbacks.ring.pending > 0;
        for (const TextureState& texture : textures_) {
            used = used || texture.desc.scene == feedback.scene;
        }

        if (!used) {
            (void)feedback_.TryRemoveAt(index - 1);
        }
    }
}

void VirtualTextureGpu::Update(const RenderSceneId& scene, uint64 frame) noexcept {
    bool used = false;
    for (const TextureState& texture : textures_) {
        used = used || texture.desc.scene == scene;
    }

    if (!used) {
        return;
    }

    // 장면을 먼저 적는다. 새 타일을 고르지 못한 프레임에도 다른 장면에 빼앗긴 타일은 테이블에서
    // 지워야 한다.
    Result<void> updated = updatedScenes_.TryPushBack(UpdatedScene{scene});
    // 고른 뒤에 담을 자리가 없으면 그리지 않은 타일이 이어진 채 남으므로 먼저 잡는다.
    const VirtualTextureBudget& budget = settings_.budget;
    if (updated) {
        const usize most = usize{budget.pages} + budget.lockedPages;
        updated = targets_.TryEnsureCapacity(targets_.Size() + most);
    }

    if (updated) {
        updated = system_.Update(scene, budget, frame, sceneTargets_);
    }

    if (updated) {
        updated = targets_.TryAppend(sceneTargets_.View());
    }

    if (!updated) {
        if (!updateFailureReported_) {
            updateFailureReported_ = true;
            Log::Error(LogRenderer,
                       "Virtual texture pages could not be chosen: {Error}; no page is drawn "
                       "for that frame",
                       ErrorCodeName(updated.Error()));
        }

        return;
    }

    if (const uint32 rejected = system_.Statistics().rejected;
        rejected > 0 && !poolShortageReported_) {
        poolShortageReported_ = true;
        Log::Warning(LogRenderer,
                     "Virtual texture pool of {Megabytes} MB is too small: {Pages} pages on "
                     "screen found no room and show a coarser level. Raise the pool size",
                     settings_.poolSizeMegabytes, rejected);
    }
}

Result<void> VirtualTextureGpu::OpenLayers(const SceneGpuFrame& frame, PoolState& pool) noexcept {
    if (pool.graphFrame == frame.number) {
        return Result<void>::Success();
    }

    const uint32 padded = pool.layout.PaddedTileSize();
    for (uint32 layer = 0; layer < pool.layout.layerCount; ++layer) {
        if (!pool.layers[layer].IsNull()) {
            // 그래프의 오류는 남아 그래프 전체를 실패시키므로 들이기 전에 본다.
            if (!IsHandleReady(frame.handles, pool.layers[layer])) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            auto imported = frame.graph.ImportTexture(pool.layers[layer], PoolLabel);
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            pool.graphLayers[layer] = imported.Value();
            continue;
        }

        graphics::TextureDesc desc;
        desc.width = static_cast<uint32>(pool.tiles.x) * padded;
        desc.height = static_cast<uint32>(pool.tiles.y) * padded;
        desc.format = pool.layout.layers[layer];
        desc.usage = graphics::TextureUsage::CopyDestination;
        auto created = frame.graph.CreateTexture(desc, PoolLabel);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        pool.graphLayers[layer] = created.Value();
    }

    pool.graphFrame = frame.number;
    return Result<void>::Success();
}

Result<void> VirtualTextureGpu::KeepLayers(const SceneGpuFrame& frame,
                                           VirtualTexturePoolId id) noexcept {
    PoolState* const pool = FindPool(id);
    if (pool == nullptr || pool->graphFrame != frame.number) {
        return Result<void>::Success();
    }

    for (uint32 layer = 0; layer < pool->layout.layerCount; ++layer) {
        if (!pool->layers[layer].IsNull() || !frame.graph.IsProduced(pool->graphLayers[layer])) {
            continue;
        }

        auto exported = frame.graph.ExportTexture(pool->graphLayers[layer]);
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        pool->layers[layer] = exported.Value();
    }

    return Result<void>::Success();
}

Result<void> VirtualTextureGpu::OpenPageTable(const SceneGpuFrame& frame,
                                              TextureState& texture) noexcept {
    if (texture.graphFrame == frame.number) {
        return Result<void>::Success();
    }

    if (!texture.pageTable.IsNull()) {
        GraphImportOptions options;
        options.mipLevels = TableExtentOf(texture.desc).mips;
        auto imported = frame.graph.ImportTexture(texture.pageTable, PageTableLabel, options);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        texture.graphTable = imported.Value();
        texture.graphFrame = frame.number;
        return Result<void>::Success();
    }

    auto created = frame.graph.CreateTexture(PageTableDesc(texture.desc), PageTableLabel);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    // 내보내는 것은 UpdatePageTable이 지우는 pass를 더한 뒤다.
    texture.graphTable = created.Value();
    texture.graphFrame = frame.number;
    system_.RequestTableRebuild(texture.id);
    return Result<void>::Success();
}

Result<void> VirtualTextureGpu::ProduceTiles(const SceneGpuFrame& frame,
                                             const RenderSceneId& scene) noexcept {
    for (const TextureState& texture : textures_) {
        if (!(texture.desc.scene == scene)) {
            continue;
        }

        textureTargets_.Clear();
        for (const VirtualTexturePageTarget& target : targets_) {
            if (target.texture != texture.id) {
                continue;
            }

            if (auto added = textureTargets_.TryPushBack(target); !added) {
                return added;
            }
        }

        if (textureTargets_.IsEmpty()) {
            continue;
        }

        PoolState& pool = *FindPool(texture.desc.pool);
        if (auto opened = OpenLayers(frame, pool); !opened) {
            return opened;
        }

        const VirtualTextureProduceContext context{
            frame.graph,
            frame.device,
            pool.layout,
            Span<const GraphTexture>(pool.graphLayers, pool.layout.layerCount),
            static_cast<uint32>(pool.tiles.x),
            frame.number};
        if (auto drawn = texture.desc.producer->Produce(context, textureTargets_.View()); !drawn) {
            Log::Error(LogRenderer, "Virtual texture pages could not be drawn: {Error}",
                       ErrorCodeName(drawn.Error()));
            return drawn;
        }

        if (auto kept = KeepLayers(frame, texture.desc.pool); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> VirtualTextureGpu::UpdatePageTable(const SceneGpuFrame& frame,
                                                TextureState& texture) noexcept {
    if (!texture.pageTable.IsNull() && !system_.HasTableChanges(texture.id)) {
        return Result<void>::Success();
    }

    if (auto opened = OpenPageTable(frame, texture); !opened) {
        return opened;
    }

    if (auto built = system_.BuildEdits(texture.id, edits_); !built) {
        return built;
    }

    PageTableRecord record;
    const uint32 count = static_cast<uint32>(edits_.edits.Size());
    if (count > 0) {
        if (auto sized = editWords_.TryResize(usize{count} * WordsPerEdit); !sized) {
            return sized;
        }

        for (uint32 index = 0; index < count; ++index) {
            editWords_[index * WordsPerEdit] = edits_.edits[index].place.Key();
            editWords_[index * WordsPerEdit + 1] = edits_.edits[index].entry;
        }

        // 수가 프레임마다 달라도 그래프의 버퍼 풀이 다시 쓰도록 크기를 올린다.
        const uint32 words = count * WordsPerEdit;
        const uint32 capacity =
            math::Max(words, math::Min(RoundUpToPowerOfTwo(words),
                                       frame.device.Caps().limits.texelBufferElements));
        graphics::BufferDesc desc;
        desc.size = usize{capacity} * sizeof(uint32);
        desc.usage = graphics::BufferUsage::ShaderRead;
        auto buffer = frame.graph.CreateBuffer(desc, EditsLabel);
        if (!buffer) {
            return Result<void>::Failure(buffer.Error());
        }

        if (auto uploaded = frame.graph.UploadBuffer(
                buffer.Value(), Span<const uint8>(reinterpret_cast<const uint8*>(editWords_.Data()),
                                                  editWords_.Size() * sizeof(uint32)));
            !uploaded) {
            return uploaded;
        }

        graphics::BufferViewDesc viewDesc;
        viewDesc.format = graphics::PixelFormat::R32Uint;
        auto view = frame.graph.CreateBufferView(buffer.Value(), viewDesc);
        if (!view) {
            return Result<void>::Failure(view.Error());
        }

        auto* parameters = frame.graph.AllocateParameters<VirtualTexturePageTableParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto pipeline = frame.cache.FindOrCreate(PageTableRequest(frame.shaders));
        if (!pipeline) {
            Log::Error(LogRenderer,
                       "Virtual texture page table pipeline could not be created: {Error}",
                       ErrorCodeName(pipeline.Error()));
            return Result<void>::Failure(pipeline.Error());
        }

        parameters->pageTableEdits.view = view.Value();
        record.pipeline = pipeline.Value();
        record.resourceMap = pageTableMap_.Get();
        record.parameters = parameters;
        record.failures = tableFailures_.Counter();
    }

    const VirtualTextureTableExtent extent = TableExtentOf(texture.desc);
    for (uint32 mip = 0; mip < extent.mips; ++mip) {
        record.edits = edits_.CountForMip(mip);
        if (record.edits == 0 && !edits_.clear) {
            // 더 거친 mip에는 고칠 것이 없다.
            break;
        }

        const uint32 width = graphics::MipExtent(extent.width, mip);
        const uint32 height = graphics::MipExtent(extent.height, mip);
        record.viewport = graphics::Viewport{
            0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        record.scissor = graphics::ScissorRect{0, 0, width, height};
        record.constants.pageTableScale = shader::ShaderFloat4{
            2.0f / static_cast<float>(width), 2.0f / static_cast<float>(height), 0.0f, 0.0f};
        record.constants.pageTableMip = shader::ShaderUint4{mip, 0u, 0u, 0u};

        GraphColorTarget target;
        target.texture = texture.graphTable;
        target.mipLevel = mip;
        target.load = edits_.clear ? GraphLoadAction::Clear : GraphLoadAction::Load;
        GraphPassAccesses accesses(frame.graph);
        if (record.edits > 0) {
            accesses.BufferView(record.parameters->pageTableEdits.view,
                                graphics::ResourceAccess::SrvGraphics);
        }

        accesses.ColorTarget(target);
        auto added = frame.graph.AddPass(
            VirtualTexturePageTableName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
            [record](GraphPassContext& pass) noexcept { ExecutePageTable(pass, record); });
        if (!added) {
            Log::Error(LogRenderer, "Virtual texture page table pass could not be added: {Error}",
                       frame.graph.LastError());
            return Result<void>::Failure(added.Error());
        }
    }

    if (texture.pageTable.IsNull()) {
        auto exported = frame.graph.ExportTexture(texture.graphTable);
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        texture.pageTable = exported.Value();
    }

    return Result<void>::Success();
}

Result<void> VirtualTextureGpu::AddPasses(const SceneGpuFrame& frame,
                                          const RenderSceneId& scene) noexcept {
    if (FindUpdated(scene) == nullptr) {
        return Result<void>::Success();
    }

    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto drawn = ProduceTiles(frame, scene); !drawn) {
        return drawn;
    }

    for (TextureState& texture : textures_) {
        if (!(texture.desc.scene == scene)) {
            continue;
        }

        if (auto updated = UpdatePageTable(frame, texture); !updated) {
            return updated;
        }
    }

    return Result<void>::Success();
}

Result<void> VirtualTextureGpu::PrepareFeedback(const SceneGpuFrame& frame,
                                                const RenderSceneId& scene,
                                                Span<const IntVec2> renderSizes) noexcept {
    SceneFeedback* feedback = FindFeedback(scene);
    bool ready = false;
    for (const TextureState& texture : textures_) {
        ready = ready || (texture.desc.scene == scene && system_.IsReady(texture.id));
    }

    if (feedback == nullptr || !ready || renderSizes.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto sized = feedback->firstRows.TryResize(renderSizes.Size()); !sized) {
        return sized;
    }

    // 아주 큰 화면이 판의 한도를 넘으면 칸 하나가 맡는 화면을 넓힌다.
    const uint32 limit = frame.device.Caps().limits.textureSize2D;
    uint32 tileSize = settings_.feedbackTileSize;
    graphics::TextureDesc desc;
    for (;; tileSize *= 2) {
        uint32 columns = 0;
        uint32 rows = 0;
        for (usize view = 0; view < renderSizes.Size(); ++view) {
            const IntVec2 tiles = VirtualTextureFeedbackTiles(renderSizes[view], tileSize);
            const bool isWritten = tiles.x > 0 && tiles.y > 0;
            feedback->firstRows[view] = isWritten ? rows : NoFeedbackRow;
            if (!isWritten) {
                continue;
            }

            columns = math::Max(columns, static_cast<uint32>(tiles.x));
            rows += static_cast<uint32>(tiles.y);
        }

        desc.width = columns * VirtualTextureFeedbackColumns;
        desc.height = rows;
        if ((desc.width <= limit && desc.height <= limit) ||
            tileSize >= VirtualTextureMaxFeedbackTileSize) {
            break;
        }
    }

    if (desc.height == 0) {
        return Result<void>::Success();
    }

    desc.format = graphics::PixelFormat::R32Uint;
    // readback은 RenderTarget 텍스처만 읽는다.
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    auto board = frame.graph.CreateTexture(desc, FeedbackLabel);
    if (!board) {
        return Result<void>::Failure(board.Error());
    }

    graphics::TextureViewDesc viewDesc;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    viewDesc.mipCount = 1;
    auto view = frame.graph.CreateTextureView(board.Value(), viewDesc);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    GraphPassAccesses accesses(frame.graph);
    accesses.TextureView(view.Value(), graphics::ResourceAccess::UavCompute);
    WritableTextureRegion region;
    region.width = desc.width;
    region.height = desc.height;
    ShaderSet* shaders = &frame.shaders;
    PipelineCache* cache = &frame.cache;
    const GraphTextureView target = view.Value();
    auto cleared = frame.graph.AddPass(
        VirtualTextureFeedbackClearName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [shaders, cache, target, region](GraphPassContext& pass) noexcept {
            constexpr uint32 None = VirtualTextureRequestNone;
            const auto result = ClearWritableTexture(
                pass.Device(), pass.Commands(), *shaders, *cache, pass.View(target),
                ClearValue::Uint(None, None, None, None), region);
            if (!result) {
                Log::Error(LogRenderer,
                           "Virtual texture feedback could not be cleared ({Error}); it may ask "
                           "for pages that nothing shows",
                           ErrorCodeName(result.Error()));
            }
        });
    if (!cleared) {
        return Result<void>::Failure(cleared.Error());
    }

    auto exported = frame.graph.ExportTexture(board.Value(), graphics::ResourceAccess::CopySource);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    feedback->board = board.Value();
    feedback->boardFrame = frame.number;
    feedback->tileSize = tileSize;
    feedback->latest = exported.Value();
    feedback->latestBytes = usize{desc.width} * desc.height * sizeof(uint32);
    feedback->latestFrame = frame.number;
    return Result<void>::Success();
}

Result<VirtualTextureBinding> VirtualTextureGpu::Binding(const SceneGpuFrame& frame,
                                                         VirtualTextureId id) noexcept {
    using Out = Result<VirtualTextureBinding>;
    VirtualTextureBinding binding;
    TextureState* texture = FindTexture(id);
    if (texture == nullptr || !system_.IsReady(id)) {
        return Out::Success(binding);
    }

    // 이 프레임에 고치지 못한 테이블은 없거나, 이미 다른 페이지가 쓰는 타일을 가리킬 수 있다.
    const bool stale = texture->pageTable.IsNull() || system_.HasTableChanges(id);
    const UpdatedScene* const updated = FindUpdated(texture->desc.scene);
    if (updated == nullptr ? stale : updated->hasFailed) {
        return Out::Success(binding);
    }

    PoolState& pool = *FindPool(texture->desc.pool);
    if (auto opened = OpenLayers(frame, pool); !opened) {
        return Out::Failure(opened.Error());
    }

    if (auto opened = OpenPageTable(frame, *texture); !opened) {
        return Out::Failure(opened.Error());
    }

    binding.ready = true;
    binding.pageTable = texture->graphTable;
    for (uint32 layer = 0; layer < pool.layout.layerCount; ++layer) {
        binding.layers[layer] = pool.graphLayers[layer];
    }

    binding.constants = MakeVirtualTextureLookupConstants(
        texture->desc, pool.layout, pool.tiles, system_.Space(id),
        system_.Pool(pool.id)->MipBias() + settings_.mipBias, settings_.maxAnisotropy);
    return Out::Success(binding);
}

VirtualTextureFeedbackBinding VirtualTextureGpu::Feedback(const RenderSceneId& scene,
                                                          usize view) const noexcept {
    VirtualTextureFeedbackBinding binding;
    const SceneFeedback* feedback = FindFeedback(scene);
    if (feedback == nullptr || feedback->boardFrame != frame_ ||
        view >= feedback->firstRows.Size() || feedback->firstRows[view] == NoFeedbackRow) {
        return binding;
    }

    binding.board = feedback->board;
    binding.constants =
        MakeVirtualTextureFeedbackConstants(frame_, feedback->tileSize, feedback->firstRows[view]);
    return binding;
}

uint32 VirtualTextureGpu::FeedbackLap(const RenderSceneId& scene) const noexcept {
    const SceneFeedback* feedback = FindFeedback(scene);
    const uint32 tileSize = feedback != nullptr && feedback->tileSize != 0
                                ? feedback->tileSize
                                : settings_.feedbackTileSize;
    return tileSize * tileSize;
}

VirtualTextureGpu::UpdatedScene*
VirtualTextureGpu::FindUpdated(const RenderSceneId& scene) noexcept {
    for (UpdatedScene& updated : updatedScenes_) {
        if (updated.scene == scene) {
            return &updated;
        }
    }

    return nullptr;
}

void VirtualTextureGpu::Fail(const RenderSceneId& scene) noexcept {
    if (UpdatedScene* const updated = FindUpdated(scene)) {
        updated->hasFailed = true;
    }
}

void VirtualTextureGpu::Complete(bool succeeded) noexcept {
    // 그래프는 pass 안의 실패를 모른다. 고치지 못한 테이블은 실패한 그래프처럼 처음부터 다시 쓴다.
    if (tableFailures_.Take() != 0) {
        succeeded = false;
    }

    for (const UpdatedScene& updated : updatedScenes_) {
        system_.Complete(updated.scene, succeeded && !updated.hasFailed);
    }

    updatedScenes_.Clear();
    targets_.Clear();
}

VirtualTexturePoolStatistics VirtualTextureGpu::PoolStatistics(usize index) const noexcept {
    const PoolState& state = pools_[index];
    const VirtualTexturePool& pool = *system_.Pool(state.id);
    VirtualTexturePoolStatistics statistics;
    statistics.layout = state.layout;
    statistics.tiles = state.tiles;
    statistics.used = pool.UsedCount();
    statistics.locked = pool.LockedCount();
    statistics.mipBias = pool.MipBias();
    return statistics;
}

} // namespace rocks::render
