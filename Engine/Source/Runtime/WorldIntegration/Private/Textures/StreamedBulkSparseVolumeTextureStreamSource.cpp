#include <WorldIntegration/Textures/StreamedBulkSparseVolumeTextureStreamSource.h>

#include <Base/PlacementNew.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Fatal.h>

namespace rocks {

// 읽기 하나의 기록이다. pins는 손잡이를 쓰는 Read·Cancel 수다(그동안 callback이 기록을 지우지
// 않는다). finished는 callback이 시작됐다는 뜻이고 그 뒤 손잡이는 Pending이 아니다.
struct StreamedBulkSparseVolumeTextureStreamSource::Op {
    StreamedBulkSparseVolumeTextureStreamSource* source = nullptr;
    render::RenderSparseVolumeTextureStreamRead* read = nullptr;
    BulkReadHandle handle;
    uint32 pins = 0;
    bool finished = false;
};

StreamedBulkSparseVolumeTextureStreamSource::StreamedBulkSparseVolumeTextureStreamSource(
    Allocator& allocator) noexcept
    : allocator_(allocator), bulks_(allocator), ops_(allocator) {
}

StreamedBulkSparseVolumeTextureStreamSource::
    ~StreamedBulkSparseVolumeTextureStreamSource() noexcept {
    if (!ops_.IsEmpty()) {
        platform::Fatal("Sparse volume texture stream source destroyed with reads in flight");
    }
}

Result<StreamedBulkSparseVolumeTextureStreamSource*>
StreamedBulkSparseVolumeTextureStreamSource::Create(Allocator& allocator, AssetManager& manager,
                                                    const AssetLease& lease,
                                                    Span<const Frame> frames) noexcept {
    using Created = Result<StreamedBulkSparseVolumeTextureStreamSource*>;
    auto memory = allocator.Allocate(sizeof(StreamedBulkSparseVolumeTextureStreamSource),
                                     alignof(StreamedBulkSparseVolumeTextureStreamSource));
    if (!memory) {
        return Created::Failure(memory.Error());
    }

    auto* source = ::new (memory.Value()) StreamedBulkSparseVolumeTextureStreamSource(allocator);
    const auto fail = [source](ErrorCode error) noexcept {
        source->Drop();
        return Created::Failure(error);
    };
    if (auto reserved = source->bulks_.TryReserve(frames.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const Frame& frame : frames) {
        StreamedBulk bulk;
        if (frame.bytes != 0) {
            auto opened = manager.OpenStreamedBulk(lease, frame.bulk);
            if (!opened) {
                return fail(opened.Error());
            }

            if (opened.Value().Bytes() != frame.bytes) {
                return fail(ErrorCode::CorruptData);
            }

            bulk = Move(opened.Value());
        }

        if (auto pushed = source->bulks_.TryPushBack(Move(bulk)); !pushed) {
            return fail(pushed.Error());
        }
    }

    return Created::Success(source);
}

UniquePtr<StreamedBulkSparseVolumeTextureStreamSource::Op>
StreamedBulkSparseVolumeTextureStreamSource::TakeOp(const Op* op) noexcept {
    for (usize index = 0; index < ops_.Size(); ++index) {
        if (ops_[index].Get() == op) {
            UniquePtr<Op> taken = Move(ops_[index]);
            (void)ops_.TryRemoveAtSwap(index);
            return taken;
        }
    }

    return UniquePtr<Op>();
}

Result<void>
StreamedBulkSparseVolumeTextureStreamSource::Read(render::RenderSparseVolumeTextureStreamRead& read,
                                                  bool critical) noexcept {
    Op* op = nullptr;
    StreamedBulk* bulk = nullptr;
    {
        platform::LockGuard lock(mutex_);
        if (detached_) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }

        if (read.frame >= bulks_.Size() || !bulks_[read.frame].IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto made = UniquePtr<Op>::TryMake(allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        op = made.Value().Get();
        op->source = this;
        op->read = &read;
        op->pins = 1;
        if (auto pushed = ops_.TryPushBack(Move(made.Value())); !pushed) {
            return pushed;
        }

        bulk = &bulks_[read.frame];
        ++bulkUsers_;
    }

    // callback은 mutex_ 밖에서 돈다(제출 실패면 이 Read 안에서 — 그때도 pin이 기록을 지킨다).
    auto handle =
        bulk->Read(read.offset, read.destination,
                   critical ? BulkReadPriority::Critical : BulkReadPriority::Low, &OnBulkRead, op);
    Array<StreamedBulk> dropped(allocator_);
    UniquePtr<Op> reclaimed;
    {
        platform::LockGuard lock(mutex_);
        --bulkUsers_;
        if (detached_ && bulkUsers_ == 0) {
            dropped = Move(bulks_);
        }

        if (!handle) {
            reclaimed = TakeOp(op);
        } else {
            op->handle = Move(handle.Value());
            --op->pins;
            if (op->finished && op->pins == 0) {
                reclaimed = TakeOp(op);
            }
        }
    }

    return handle ? Result<void>::Success() : Result<void>::Failure(handle.Error());
}

void StreamedBulkSparseVolumeTextureStreamSource::Cancel(
    render::RenderSparseVolumeTextureStreamRead& read) noexcept {
    Op* op = nullptr;
    {
        platform::LockGuard lock(mutex_);
        for (UniquePtr<Op>& entry : ops_) {
            if (entry->read == &read && !entry->finished) {
                op = entry.Get();
                ++op->pins;
                break;
            }
        }
    }

    if (op == nullptr) {
        // 이미 끝났다(complete와 겹치거나 뒤에 온 Cancel — 무동작).
        return;
    }

    op->handle.Cancel();
    UniquePtr<Op> reclaimed;
    {
        platform::LockGuard lock(mutex_);
        --op->pins;
        if (op->finished && op->pins == 0) {
            reclaimed = TakeOp(op);
        }
    }
}

void StreamedBulkSparseVolumeTextureStreamSource::OnBulkRead(
    void* context, const BulkReadResult& result) noexcept {
    Op* op = static_cast<Op*>(context);
    StreamedBulkSparseVolumeTextureStreamSource& source = *op->source;
    render::RenderSparseVolumeTextureStreamRead& read = *op->read;
    ErrorCode error = result.error;
    if (error == ErrorCode::None && result.bytes != read.destination.Size()) {
        error = ErrorCode::CorruptData;
    }

    UniquePtr<Op> reclaimed;
    {
        platform::LockGuard lock(source.mutex_);
        op->finished = true;
        if (op->pins == 0) {
            reclaimed = source.TakeOp(op);
        }
    }

    // 손잡이 파괴는 callback 안에서 해도 된다(상태가 먼저 정해진다). complete가 소스에 대한 마지막
    // 접근 뒤다 — 렌더러는 complete를 본 뒤에야 소스를 놓는다.
    reclaimed.Reset();
    read.complete(read, error);
}

void StreamedBulkSparseVolumeTextureStreamSource::OnRendererReleased() noexcept {
    Drop();
}

void StreamedBulkSparseVolumeTextureStreamSource::Retain() noexcept {
    (void)platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&references_, 1u);
}

void StreamedBulkSparseVolumeTextureStreamSource::Drop() noexcept {
    if (platform::AtomicFetchSub<platform::MemoryOrder::AcquireRelease>(&references_, 1u) != 1u) {
        return;
    }

    Allocator& allocator = allocator_;
    this->~StreamedBulkSparseVolumeTextureStreamSource();
    (void)allocator.Deallocate(this);
}

void StreamedBulkSparseVolumeTextureStreamSource::Detach() noexcept {
    Array<StreamedBulk> dropped(allocator_);
    platform::LockGuard lock(mutex_);
    detached_ = true;
    if (bulkUsers_ == 0) {
        dropped = Move(bulks_);
    }
}

uint32 StreamedBulkSparseVolumeTextureStreamSource::PendingReads() const noexcept {
    platform::LockGuard lock(mutex_);
    return static_cast<uint32>(ops_.Size());
}

uint32 StreamedBulkSparseVolumeTextureStreamSource::References() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&references_);
}

} // namespace rocks
