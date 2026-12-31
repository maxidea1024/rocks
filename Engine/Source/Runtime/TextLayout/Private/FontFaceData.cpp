// 글꼴 원본 자료다(Docs/Design/Font 13.4절).
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Sync/ParkingLot.h>
#include <TextLayout/FontFaceData.h>
#include <string.h>

namespace rocks::text {

namespace {

// 소스가 준 오류를 기억하거나 돌려줄 오류로 바꾼다. NotReady는 소스의 계약 위반이다 — 그대로 두면
// face cache가 비동기로 읽는 중인 것으로 안다.
ErrorCode SourceReadError(ErrorCode error) noexcept {
    return error == ErrorCode::NotReady ? ErrorCode::InvalidArgument : error;
}

} // namespace

Result<void> FontFaceSource::BeginRead(uint64 offset, Span<uint8> destination, FontReadDone done,
                                       void* context) noexcept {
    const Result<void> read = Read(offset, destination);
    done(context, read ? ErrorCode::None : read.Error());
    return Result<void>::Success();
}

void FontFaceData::PendingLoad::Fail(ErrorCode failure) noexcept {
    ErrorCode none = ErrorCode::None;
    (void)platform::AtomicCompareExchangeStrong(&error, none, failure);
}

bool FontFaceData::PendingLoad::IsDone() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&remaining) == 0;
}

void FontFaceData::PendingLoad::OnRead(void* context, ErrorCode error) noexcept {
    PendingLoad& load = *static_cast<PendingLoad*>(context);
    if (error != ErrorCode::None) {
        load.Fail(error);
    }

    // 마지막 조각이면 수를 내린 순간부터 load가 없어질 수 있다. 그 뒤에는 미리 꺼낸 값과 주소만
    // 쓴다.
    const FontLoadWake wake = load.wake;
    const uint32* const remaining = &load.remaining;
    if (platform::AtomicFetchSub<platform::MemoryOrder::AcquireRelease>(&load.remaining, 1) == 1) {
        platform::ParkingLot::WakeAll(remaining);
        if (wake != nullptr) {
            wake();
        }
    }
}

FontFaceData::FontFaceData(Allocator& allocator) noexcept
    : allocator_(allocator), ownerThread_(platform::CurrentThreadId()), bytes_(allocator),
      cache_(allocator) {
}

FontFaceData::~FontFaceData() noexcept {
    CloseSource();
}

Result<SharedPtr<const FontFaceData>> FontFaceData::TryCreate(Allocator& allocator,
                                                              Span<const uint8> bytes) noexcept {
    using Created = Result<SharedPtr<const FontFaceData>>;
    if (bytes.Size() == 0) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    if (bytes.Size() > MaxByteCount) {
        return Created::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = SharedPtr<FontFaceData>::TryMake(allocator, allocator);
    if (!made) {
        return Created::Failure(made.Error());
    }

    FontFaceData& data = *made.Value();
    if (auto copied = data.bytes_.TryAppend(bytes); !copied) {
        return Created::Failure(copied.Error());
    }

    data.byteCount_ = bytes.Size();
    return Created::Success(SharedPtr<const FontFaceData>(Move(made.Value())));
}

Result<SharedPtr<FontFaceData>>
FontFaceData::TryCreateFromSource(Allocator& allocator, UniquePtr<FontFaceSource>&& source,
                                  FontFaceDataKind kind) noexcept {
    using Created = Result<SharedPtr<FontFaceData>>;
    if (source.Get() == nullptr) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 byteCount = source->Bytes();
    auto made = SharedPtr<FontFaceData>::TryMake(allocator, allocator);
    if (!made || byteCount == 0 || byteCount > MaxByteCount) {
        source->Close();
        source.Reset();
        return Created::Failure(byteCount == 0             ? ErrorCode::InvalidArgument
                                : byteCount > MaxByteCount ? ErrorCode::CapacityExceeded
                                                           : made.Error());
    }

    FontFaceData& data = *made.Value();
    data.kind_ = kind;
    data.byteCount_ = byteCount;
    data.source_ = Move(source);
    return made;
}

Result<SharedPtr<FontFaceData>>
FontFaceData::TryCreateDeferred(Allocator& allocator, UniquePtr<FontFaceSource> source) noexcept {
    return TryCreateFromSource(allocator, Move(source), FontFaceDataKind::Deferred);
}

Result<SharedPtr<FontFaceData>> FontFaceData::TryCreateStream(Allocator& allocator,
                                                              UniquePtr<FontFaceSource> source,
                                                              usize cacheBlocks) noexcept {
    auto made = TryCreateFromSource(allocator, Move(source), FontFaceDataKind::Stream);
    if (made && cacheBlocks == 0) {
        // 자료를 부수면서 소스를 닫는다.
        return Result<SharedPtr<FontFaceData>>::Failure(ErrorCode::InvalidArgument);
    }

    if (made) {
        made.Value()->cacheBlocks_ = cacheBlocks;
    }

    return made;
}

Result<SharedPtr<FontFaceData>> FontFaceData::TryCreateAbsent(Allocator& allocator) noexcept {
    auto made = SharedPtr<FontFaceData>::TryMake(allocator, allocator);
    if (made) {
        made.Value()->kind_ = FontFaceDataKind::Absent;
    }

    return made;
}

Result<void> FontFaceData::CheckSource() const noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    return source_.Get() != nullptr ? Result<void>::Success()
                                    : Result<void>::Failure(ErrorCode::ShuttingDown);
}

void FontFaceData::CloseSource() const noexcept {
    if (source_.Get() != nullptr) {
        source_->Close();
        // 취소한 읽기도 버퍼를 쓰고 있을 수 있다.
        WaitForLoad();
        loading_.Reset();
        source_.Reset();
    }
}

Result<FontByteRange> FontFaceData::BlockAt(uint64 offset) const noexcept {
    const FontByteRange block = source_->Block(offset);
    const bool valid = block.offset <= offset && block.offset < byteCount_ && block.size != 0 &&
                       block.size <= byteCount_ - block.offset &&
                       offset - block.offset < block.size;
    return valid ? Result<FontByteRange>::Success(block)
                 : Result<FontByteRange>::Failure(ErrorCode::InvalidArgument);
}

Result<uint64> FontFaceData::ChunkEnd(uint64 offset) const noexcept {
    if (byteCount_ - offset <= ReadChunkBytes) {
        return Result<uint64>::Success(byteCount_);
    }

    // 블록 중간에서 끊으면 소스가 그 블록을 두 번 읽는다.
    auto block = BlockAt(offset + ReadChunkBytes);
    if (!block) {
        return Result<uint64>::Failure(block.Error());
    }

    // 블록이 조각보다 크면 그 블록 끝까지 읽는다.
    return Result<uint64>::Success(block.Value().offset > offset
                                       ? block.Value().offset
                                       : block.Value().offset + block.Value().size);
}

Result<void> FontFaceData::LoadAll(Array<uint8>& bytes) const noexcept {
    if (auto sized = bytes.TryAppendUninitialized(static_cast<usize>(byteCount_)); !sized) {
        return Result<void>::Failure(sized.Error());
    }

    uint64 offset = 0;
    while (offset < byteCount_) {
        auto end = ChunkEnd(offset);
        if (!end) {
            return Result<void>::Failure(end.Error());
        }

        if (auto read =
                source_->Read(offset, Span<uint8>(bytes.Data() + offset,
                                                  static_cast<usize>(end.Value() - offset)));
            !read) {
            return read;
        }

        offset = end.Value();
    }

    return Result<void>::Success();
}

Result<void> FontFaceData::StartLoad(FontLoadWake wake) const noexcept {
    auto made = UniquePtr<PendingLoad>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    PendingLoad& load = *made.Value();
    if (auto sized = load.bytes.TryAppendUninitialized(static_cast<usize>(byteCount_)); !sized) {
        return Result<void>::Failure(sized.Error());
    }

    load.wake = wake;
    loading_ = Move(made.Value());
    // 조각을 모두 한꺼번에 부탁한다. 동시에 나가는 수는 소스가 제한한다. 부탁하지 못한 조각이
    // 있으면 멈추고, 이미 부탁한 것이 끝난 뒤 그 오류로 끝낸다.
    uint64 offset = 0;
    while (offset < byteCount_) {
        auto end = ChunkEnd(offset);
        if (!end) {
            load.Fail(end.Error());
            break;
        }

        (void)platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&load.remaining, 1);
        const Span<uint8> chunk(load.bytes.Data() + offset,
                                static_cast<usize>(end.Value() - offset));
        if (auto begun = source_->BeginRead(offset, chunk, &PendingLoad::OnRead, &load); !begun) {
            load.Fail(begun.Error());
            (void)platform::AtomicFetchSub<platform::MemoryOrder::Relaxed>(&load.remaining, 1);
            break;
        }

        offset = end.Value();
    }

    // 부탁하는 동안 쥔 하나를 놓는다. 여기서 0이 되면 부른 쪽이 바로 거두므로 깨우지 않는다.
    (void)platform::AtomicFetchSub<platform::MemoryOrder::AcquireRelease>(&load.remaining, 1);
    return Result<void>::Success();
}

Result<void> FontFaceData::CollectLoad() const noexcept {
    const UniquePtr<PendingLoad> load = Move(loading_);
    const ErrorCode error = load->error;
    return SettleLoad(error == ErrorCode::None ? Result<void>::Success()
                                               : Result<void>::Failure(error),
                      Move(load->bytes));
}

Result<void> FontFaceData::SettleLoad(Result<void> loaded, Array<uint8>&& bytes) const noexcept {
    const ErrorCode error = loaded ? ErrorCode::None : SourceReadError(loaded.Error());
    if (IsRetryableFontError(error)) {
        return loaded;
    }

    // 다 읽었거나 더 읽지 않을 소스다.
    CloseSource();
    if (error != ErrorCode::None) {
        loadError_ = error;
        return Result<void>::Failure(error);
    }

    bytes_ = Move(bytes);
    return Result<void>::Success();
}

Result<bool> FontFaceData::BeginLoad(FontLoadWake wake) const noexcept {
    if (kind_ != FontFaceDataKind::Deferred) {
        return Result<bool>::Success(true);
    }

    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<bool>::Failure(ErrorCode::WrongThread);
    }

    if (loading_.Get() == nullptr) {
        if (loadError_ != ErrorCode::None || !bytes_.IsEmpty()) {
            return Result<bool>::Success(true);
        }

        if (auto ready = CheckSource(); !ready) {
            return Result<bool>::Failure(ready.Error());
        }

        if (auto started = StartLoad(wake); !started) {
            return Result<bool>::Failure(started.Error());
        }
    }

    if (!loading_->IsDone()) {
        return Result<bool>::Success(false);
    }

    // 기억한 실패는 Load가 준다.
    const Result<void> collected = CollectLoad();
    return collected || loadError_ != ErrorCode::None ? Result<bool>::Success(true)
                                                      : Result<bool>::Failure(collected.Error());
}

bool FontFaceData::IsLoading() const noexcept {
    return loading_.Get() != nullptr && !loading_->IsDone();
}

void FontFaceData::WaitForLoad() const noexcept {
    while (IsLoading()) {
        const PendingLoad& load = *loading_;
        (void)platform::ParkingLot::Wait(
            &load.remaining, [&load]() noexcept { return !load.IsDone(); }, []() noexcept {});
    }
}

Result<Span<const uint8>> FontFaceData::Load() const noexcept {
    using Loaded = Result<Span<const uint8>>;
    if (kind_ == FontFaceDataKind::Stream || kind_ == FontFaceDataKind::Absent) {
        return Loaded::Failure(ErrorCode::Unsupported);
    }

    if (kind_ == FontFaceDataKind::Deferred) {
        if (platform::CurrentThreadId() != ownerThread_) {
            return Loaded::Failure(ErrorCode::WrongThread);
        }

        if (loading_.Get() != nullptr) {
            WaitForLoad();
            if (auto collected = CollectLoad(); !collected) {
                return Loaded::Failure(collected.Error());
            }
        }

        if (loadError_ != ErrorCode::None) {
            return Loaded::Failure(loadError_);
        }

        if (bytes_.IsEmpty()) {
            if (auto ready = CheckSource(); !ready) {
                return Loaded::Failure(ready.Error());
            }

            Array<uint8> bytes(allocator_);
            Result<void> loaded = LoadAll(bytes);
            if (auto settled = SettleLoad(Move(loaded), Move(bytes)); !settled) {
                return Loaded::Failure(settled.Error());
            }
        }
    }

    return Loaded::Success(Span<const uint8>(bytes_.Data(), bytes_.Size()));
}

Result<void> FontFaceData::BeginReads() const noexcept {
    if (kind_ != FontFaceDataKind::Stream) {
        return Result<void>::Success();
    }

    if (auto ready = CheckSource(); !ready) {
        return ready;
    }

    readError_ = ErrorCode::None;
    return Result<void>::Success();
}

Result<void> FontFaceData::Read(uint64 offset, Span<uint8> destination) const noexcept {
    if (kind_ != FontFaceDataKind::Stream) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto ready = CheckSource(); !ready) {
        return ready;
    }

    if (offset > byteCount_ || destination.Size() > byteCount_ - offset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (readError_ != ErrorCode::None) {
        return Result<void>::Failure(readError_);
    }

    if (auto read = ReadBlocks(offset, destination); !read) {
        readError_ = SourceReadError(read.Error());
        return Result<void>::Failure(readError_);
    }

    return Result<void>::Success();
}

FontFaceData::CachedBlock* FontFaceData::FindCached(uint64 blockOffset) const noexcept {
    for (CachedBlock& block : cache_) {
        if (!block.bytes.IsEmpty() && block.offset == blockOffset) {
            return &block;
        }
    }

    return nullptr;
}

Result<FontFaceData::CachedBlock*>
FontFaceData::FillCache(const FontByteRange& block) const noexcept {
    using Filled = Result<CachedBlock*>;
    CachedBlock* slot = nullptr;
    if (cache_.Size() < cacheBlocks_) {
        auto added = cache_.TryEmplaceBack(allocator_);
        if (!added) {
            return added;
        }

        slot = added.Value();
    } else {
        // 가장 오래 쓰지 않은 칸이다(실패해 빈 칸은 lastUse가 0이라 먼저다).
        for (CachedBlock& candidate : cache_) {
            if (slot == nullptr || candidate.lastUse < slot->lastUse) {
                slot = &candidate;
            }
        }
    }

    // 읽다 실패한 칸이 옛 블록으로 보이지 않게 먼저 비운다.
    slot->bytes.Clear();
    slot->lastUse = 0;
    auto sized = slot->bytes.TryAppendUninitialized(static_cast<usize>(block.size));
    const Result<void> read =
        sized ? source_->Read(block.offset, sized.Value()) : Result<void>::Failure(sized.Error());

    if (!read) {
        slot->bytes.Clear();
        return Filled::Failure(read.Error());
    }

    slot->offset = block.offset;
    return Filled::Success(slot);
}

Result<void> FontFaceData::ReadBlocks(uint64 offset, Span<uint8> destination) const noexcept {
    usize done = 0;
    while (done < destination.Size()) {
        const uint64 position = offset + done;
        const usize remaining = destination.Size() - done;
        auto found = BlockAt(position);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        const FontByteRange block = found.Value();
        CachedBlock* cached = FindCached(block.offset);
        if (cached == nullptr && position == block.offset && remaining >= block.size) {
            // 통째로 덮는 이웃 블록은 묶어서 바로 읽는다. 큰 표 하나가 cache를 밀어내지 않는다.
            usize length = static_cast<usize>(block.size);
            while (length < remaining && length < ReadChunkBytes) {
                auto next = BlockAt(position + length);
                if (!next) {
                    return Result<void>::Failure(next.Error());
                }

                if (next.Value().offset != position + length ||
                    next.Value().size > remaining - length ||
                    FindCached(next.Value().offset) != nullptr) {
                    break;
                }

                length += static_cast<usize>(next.Value().size);
            }

            if (auto read = source_->Read(position, Span<uint8>(destination.Data() + done, length));
                !read) {
                return read;
            }

            done += length;
            continue;
        }

        if (cached == nullptr) {
            auto filled = FillCache(block);
            if (!filled) {
                return Result<void>::Failure(filled.Error());
            }

            cached = filled.Value();
        }

        cached->lastUse = ++useCounter_;
        const usize inside = static_cast<usize>(position - block.offset);
        const usize available = cached->bytes.Size() - inside;
        const usize length = available < remaining ? available : remaining;
        memcpy(destination.Data() + done, cached->bytes.Data() + inside, length);
        done += length;
    }

    return Result<void>::Success();
}

Result<void> FontFaceData::Close() noexcept {
    if (kind_ != FontFaceDataKind::Deferred && kind_ != FontFaceDataKind::Stream) {
        return Result<void>::Success();
    }

    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    CloseSource();
    cache_.Reset();
    return Result<void>::Success();
}

} // namespace rocks::text
