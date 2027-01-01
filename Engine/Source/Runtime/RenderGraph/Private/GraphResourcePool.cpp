#include <RenderGraph/GraphResourcePool.h>

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Memory.h>

namespace rocks::render {

namespace {

constexpr LogCategory LogGraphPool{"RenderGraph.Pool"};

// 텍스처 byte 추정이다(모든 mip·slice·깊이 면, 장치 정렬 제외, TextureDataBytes).
uint64 TextureBytes(const graphics::TextureDesc& desc) noexcept {
    return graphics::TextureDataBytes(desc);
}

} // namespace

GraphResourcePool::GraphResourcePool(Allocator& allocator, graphics::Device& device,
                                     const GraphResourcePoolConfig& config) noexcept
    : allocator_(allocator), device_(device), config_(config), entries_(allocator),
      transientHeaps_(allocator), placed_(allocator) {
}

GraphResourcePool::~GraphResourcePool() noexcept {
    for (const Entry& entry : entries_) {
        // export 중인 자원은 handle에 소유를 넘긴다(그 뒤 handle의 Retire가 장치 Retire다).
        if (entry.state == EntryState::Exported) {
            entry.handles->DetachRetireSink(entry.handle, this);
            continue;
        }

        // 쓰는 중인 자원이 남았으면(그래프가 아직 살아 있다) 그것도 장치 Retire로 넘긴다. 장치가
        // 마지막 사용 fence 뒤에 해제한다.
        RetireEntry(entry);
    }

    entries_.Clear();
    // transient heap과 placed 자원도 장치에 넘긴다(장치가 마지막 사용 뒤 해제한다).
    for (PlacedEntry& entry : placed_) {
        RetirePlaced(entry);
    }

    for (TransientHeapEntry& heap : transientHeaps_) {
        if (heap.live) {
            device_.RetireTransientHeap(heap.handle);
            heap.live = false;
        }
    }
}

bool GraphResourcePool::SameTextureKey(const graphics::TextureDesc& left,
                                       const graphics::TextureDesc& right) noexcept {
    return left.dimension == right.dimension && left.width == right.width &&
           left.height == right.height && left.depth == right.depth &&
           left.arraySize == right.arraySize && left.format == right.format &&
           left.usage == right.usage && left.mipLevels == right.mipLevels &&
           left.sampleCount == right.sampleCount && left.swizzle == right.swizzle &&
           left.sampler == right.sampler;
}

graphics::BufferDesc
GraphResourcePool::PooledBufferDesc(const graphics::BufferDesc& desc) noexcept {
    if (!graphics::ValidateBufferDesc(desc) ||
        graphics::HasAnyBufferUsage(desc.usage, graphics::BufferUsage::Constant |
                                                    graphics::BufferUsage::AccelerationStructure) ||
        desc.size > NumericLimits<uint64>::Max() - GraphBufferPageBytes) {
        return desc;
    }

    graphics::BufferDesc pooled = desc;
    pooled.size =
        (desc.size + GraphBufferPageBytes - 1) / GraphBufferPageBytes * GraphBufferPageBytes;
    // desc의 크기가 원소의 배수이므로 내림해도 desc보다 작아지지 않는다.
    if (desc.stride != 0) {
        pooled.size = pooled.size / desc.stride * desc.stride;
    }

    return pooled;
}

bool GraphResourcePool::SameBufferKey(const graphics::BufferDesc& left,
                                      const graphics::BufferDesc& right) noexcept {
    return left.size == right.size && left.usage == right.usage && left.stride == right.stride;
}

bool GraphResourcePool::SameKey(const Key& left, const Key& right) noexcept {
    if (left.texture != right.texture) {
        return false;
    }

    return left.texture ? SameTextureKey(left.textureDesc, right.textureDesc)
                        : SameBufferKey(left.bufferDesc, right.bufferDesc);
}

void GraphResourcePool::RetireEntry(const Entry& entry) noexcept {
    if (entry.key.texture) {
        device_.Retire(graphics::TextureHandle{entry.device});
    } else {
        device_.Retire(graphics::BufferHandle{entry.device});
    }
}

// Sampled 텍스처의 초기 데이터를 mip(모든 slice)마다 장치 갱신으로 올린다(다시 준 자원).
Result<void> GraphResourcePool::FillTexture(const Entry& entry, Span<const uint8> pixels) noexcept {
    const graphics::TextureDesc& desc = entry.key.textureDesc;
    usize offset = 0;
    for (uint32 mip = 0; mip < desc.mipLevels; ++mip) {
        const usize bytes = static_cast<usize>(graphics::TextureMipBytes(desc, mip));
        auto updated = device_.UpdateTexture(graphics::TextureHandle{entry.device}, mip,
                                             pixels.Slice(offset, bytes));
        if (!updated) {
            return updated;
        }

        offset += bytes;
    }

    return Result<void>::Success();
}

Result<GraphResourcePool::Acquired> GraphResourcePool::Acquire(const Key& key,
                                                               Span<const uint8> pixels) noexcept {
    (void)CollectReturned();
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        Entry& entry = *it;
        if (entry.state != EntryState::Free || !SameKey(entry.key, key)) {
            continue;
        }

        if (!pixels.IsEmpty()) {
            auto filled = FillTexture(entry, pixels);
            if (!filled) {
                return Result<Acquired>::Failure(filled.Error());
            }
        }

        entry.state = EntryState::InUse;
        ++reused_;
        Acquired acquired;
        acquired.entry = GraphPoolEntry{it.Handle()};
        acquired.device = entry.device;
        acquired.reused = true;
        return Result<Acquired>::Success(acquired);
    }

    Entry entry;
    entry.key = key;
    entry.state = EntryState::InUse;
    if (key.texture) {
        auto created = device_.CreateTexture(key.textureDesc, pixels);
        if (!created) {
            return Result<Acquired>::Failure(created.Error());
        }

        entry.device = created.Value().slot;
        entry.bytes = TextureBytes(key.textureDesc);
    } else {
        // 내용이 0인 버퍼로 만든다. 크기만큼의 0을 올리지 않는다. 가속 구조 저장소는 빌드가 채운다.
        auto created = graphics::AllowsBufferTransfer(key.bufferDesc.usage)
                           ? device_.CreateZeroedBuffer(key.bufferDesc)
                           : device_.CreateBuffer(key.bufferDesc, {});
        if (!created) {
            return Result<Acquired>::Failure(created.Error());
        }

        entry.device = created.Value().slot;
        entry.bytes = static_cast<usize>(key.bufferDesc.size);
    }

    auto added = entries_.TryAdd(entry);
    if (!added) {
        RetireEntry(entry);
        return Result<Acquired>::Failure(added.Error());
    }

    bytes_ += entry.bytes;
    textureBytes_ += key.texture ? entry.bytes : 0u;
    ++created_;
    LogChange("created", key, 0);
    Acquired acquired;
    acquired.entry = GraphPoolEntry{added.Value()};
    acquired.device = entry.device;
    return Result<Acquired>::Success(acquired);
}

Result<GraphResourcePool::Acquired>
GraphResourcePool::AcquireTexture(const graphics::TextureDesc& desc,
                                  Span<const uint8> pixels) noexcept {
    if (desc.width == 0 || desc.height == 0 || desc.mipLevels == 0 ||
        graphics::TextureSliceCount(desc) == 0) {
        return Result<Acquired>::Failure(ErrorCode::InvalidArgument);
    }

    if (graphics::TakesInitialPixels(desc.usage)) {
        if (pixels.IsEmpty() || pixels.Size() != TextureBytes(desc)) {
            return Result<Acquired>::Failure(ErrorCode::InvalidArgument);
        }
    } else if (!pixels.IsEmpty()) {
        return Result<Acquired>::Failure(ErrorCode::InvalidArgument);
    }

    Key key;
    key.texture = true;
    key.textureDesc = desc;
    return Acquire(key, pixels);
}

Result<GraphResourcePool::Acquired>
GraphResourcePool::AcquireBuffer(const graphics::BufferDesc& desc) noexcept {
    if (desc.size == 0) {
        return Result<Acquired>::Failure(ErrorCode::InvalidArgument);
    }

    Key key;
    key.texture = false;
    key.bufferDesc = desc;
    return Acquire(key, {});
}

void GraphResourcePool::Release(GraphPoolEntry entry, graphics::GpuFencePoint lastUse,
                                uint64 frame) noexcept {
    Entry* found = entries_.Find(entry.slot);
    if (found == nullptr || found->state != EntryState::InUse) {
        return;
    }

    found->state = EntryState::Free;
    found->lastUse = lastUse;
    found->lastFrame = frame;
    frame_ = frame > frame_ ? frame : frame_;
}

Result<void> GraphResourcePool::Export(GraphPoolEntry entry, RenderHandleTable& handles,
                                       RenderHandle handle) noexcept {
    Entry* found = entries_.Find(entry.slot);
    if (found == nullptr || found->state != EntryState::InUse) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    auto bound = found->key.texture
                     ? handles.BindTexture(handle, graphics::TextureHandle{found->device}, this)
                     : handles.BindBuffer(handle, graphics::BufferHandle{found->device}, this);
    if (!bound) {
        return bound;
    }

    found->state = EntryState::Exported;
    found->handles = &handles;
    found->handle = handle;
    ++exports_;
    return Result<void>::Success();
}

void GraphResourcePool::OnRenderRetire(RenderHandle handle, RenderResourceKind kind,
                                       SlotHandle device,
                                       graphics::GpuFencePoint lastUse) noexcept {
    for (Entry& entry : entries_) {
        if (entry.state != EntryState::Exported || !(entry.handle == handle) ||
            !(entry.device == device)) {
            continue;
        }

        // 반납 대기다. 마지막 사용 fence가 끝나야 다시 준다(CollectReturned).
        entry.state = EntryState::Returning;
        entry.lastUse = lastUse;
        entry.lastFrame = frame_;
        entry.handles = nullptr;
        entry.handle = {};
        return;
    }

    // 이 풀이 export하지 않은 자원이다. 소유자가 없으므로 장치 Retire로 넘긴다.
    if (kind == RenderResourceKind::Texture) {
        device_.Retire(graphics::TextureHandle{device});
    } else if (kind == RenderResourceKind::Buffer) {
        device_.Retire(graphics::BufferHandle{device});
    }
}

usize GraphResourcePool::CollectReturned() noexcept {
    usize collected = 0;
    for (Entry& entry : entries_) {
        if (entry.state != EntryState::Returning) {
            continue;
        }

        auto complete = device_.IsFenceComplete(entry.lastUse);
        if (!complete || !complete.Value()) {
            continue;
        }

        entry.state = EntryState::Free;
        ++returned_;
        ++collected;
    }

    return collected;
}

usize GraphResourcePool::Evict(uint64 frame) noexcept {
    frame_ = frame > frame_ ? frame : frame_;
    ReportUse();
    (void)CollectReturned();
    EvictTransient(frame);
    const bool overBudget = textureBytes_ > config_.budgetBytes;

    // 후보: 쓰지 않음, 유지 프레임 수가 지났고, 마지막 사용 fence가 GPU에서 끝났다.
    struct Candidate {
        SlotHandle slot;
        uint64 lastFrame = 0;
        bool texture = false;
    };

    Array<Candidate> candidates(allocator_);
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        const Entry& entry = *it;
        const uint32 retain = entry.key.texture ? config_.retainFrames : config_.bufferRetainFrames;
        if (entry.state != EntryState::Free || entry.lastFrame + retain > frame ||
            (entry.key.texture && !overBudget)) {
            continue;
        }

        auto complete = device_.IsFenceComplete(entry.lastUse);
        if (!complete || !complete.Value()) {
            continue;
        }

        if (!candidates.TryPushBack(Candidate{it.Handle(), entry.lastFrame, entry.key.texture})) {
            break;
        }
    }

    // 텍스처는 오래된 순으로 예산 아래가 될 때까지, 버퍼는 모두 회수한다.
    algo::Sort(candidates.View(), [](const Candidate& left, const Candidate& right) noexcept {
        return left.lastFrame < right.lastFrame;
    });
    usize evicted = 0;
    for (const Candidate& candidate : candidates) {
        if (candidate.texture && textureBytes_ <= config_.budgetBytes) {
            continue;
        }

        auto taken = entries_.TryTake(candidate.slot);
        if (!taken) {
            continue;
        }

        LogChange("evicted", taken.Value().key, frame - taken.Value().lastFrame);
        RetireEntry(taken.Value());
        bytes_ -= taken.Value().bytes;
        textureBytes_ -= candidate.texture ? taken.Value().bytes : 0u;
        ++evicted_;
        ++evicted;
    }

    return evicted;
}

void GraphResourcePool::LogChange(StringView change, const Key& key, uint64 unusedFrames) noexcept {
    if (!key.texture) {
        Log::Debug(LogGraphPool,
                   "Graph pool {Change} a buffer of {Bytes} bytes (usage {Usage}, unused for "
                   "{Frames} frames)",
                   change, key.bufferDesc.size, static_cast<uint32>(key.bufferDesc.usage),
                   unusedFrames);
        return;
    }

    const graphics::TextureDesc& desc = key.textureDesc;
    Log::Debug(LogGraphPool,
               "Graph pool {Change} a {Width}x{Height} {Format} texture ({Slices} slices, {Mips} "
               "mips, usage {Usage}, unused for {Frames} frames)",
               change, desc.width, desc.height,
               StringView(graphics::GetPixelFormatInfo(desc.format).name),
               graphics::TextureSliceCount(desc), desc.mipLevels, static_cast<uint32>(desc.usage),
               unusedFrames);
}

void GraphResourcePool::ReportUse() noexcept {
    if (++reportFrames_ < GraphPoolReportFrames) {
        return;
    }

    const graphics::UploadStats uploads = device_.UploadStatistics();
    const uint64 created = created_ - reportedCreated_;
    const LogLevel level = created >= reportFrames_ ? LogLevel::Info : LogLevel::Debug;
    Log::Write(level, LogGraphPool,
               RuntimeTemplate{StringView(
                   "Graph pool, last {Frames} graphs: {Created} resources created, {Reused} "
                   "reused, {Dedicated} uploads outside the upload ring, {Wraps} ring wraps; "
                   "holds {Mebibytes} MiB")},
               reportFrames_, created, reused_ - reportedReused_,
               uploads.dedicatedUploads - reportedDedicatedUploads_,
               uploads.ringWraps - reportedRingWraps_, bytes_ >> 20);
    reportFrames_ = 0;
    reportedCreated_ = created_;
    reportedReused_ = reused_;
    reportedDedicatedUploads_ = uploads.dedicatedUploads;
    reportedRingWraps_ = uploads.ringWraps;
}

void GraphResourcePool::Clear() noexcept {
    for (auto it = entries_.begin(); it != entries_.end();) {
        const SlotHandle slot = it.Handle();
        const Entry entry = *it;
        ++it;
        if (entry.state == EntryState::InUse || entry.state == EntryState::Exported) {
            continue;
        }

        RetireEntry(entry);
        bytes_ -= entry.bytes;
        textureBytes_ -= entry.key.texture ? entry.bytes : 0u;
        auto removed = entries_.TryRemove(slot);
        (void)removed;
    }

    // 쓰는 중이 아닌 transient heap과 그 placed 자원을 놓는다.
    for (PlacedEntry& entry : placed_) {
        if (entry.live && !transientHeaps_[entry.heap].inUse) {
            RetirePlaced(entry);
        }
    }

    for (TransientHeapEntry& heap : transientHeaps_) {
        if (heap.live && !heap.inUse) {
            device_.RetireTransientHeap(heap.handle);
            heap.live = false;
        }
    }
}

GraphPoolStats GraphResourcePool::Stats() const noexcept {
    GraphPoolStats stats;
    for (const Entry& entry : entries_) {
        ++stats.resources;
        stats.inUse += entry.state == EntryState::InUse ? 1u : 0u;
        stats.exported += entry.state == EntryState::Exported ? 1u : 0u;
        stats.returning += entry.state == EntryState::Returning ? 1u : 0u;
    }

    stats.bytes = bytes_;
    stats.created = created_;
    stats.reused = reused_;
    stats.evicted = evicted_;
    stats.exports = exports_;
    stats.returned = returned_;
    for (const TransientHeapEntry& heap : transientHeaps_) {
        stats.transientHeaps += heap.live ? 1u : 0u;
        stats.transientHeapBytes += heap.live ? heap.bytes : 0u;
    }

    for (const PlacedEntry& entry : placed_) {
        stats.placedResources += entry.live ? 1u : 0u;
    }

    stats.transientHeapsCreated = transientHeapsCreated_;
    stats.placedCreated = placedCreated_;
    return stats;
}

} // namespace rocks::render
