// 글꼴 원본 자료다(Docs/Design/Font 13.4절).
#include <Platform/Clock.h>
#include <TextLayout/FontFaceData.h>
#include <string.h>

namespace rocks::text {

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

Result<void> FontFaceData::LoadAll() const noexcept {
    // 실패하면 읽던 byte를 버리게 따로 채운다.
    Array<uint8> bytes(allocator_);
    if (auto sized = bytes.TryResize(static_cast<usize>(byteCount_)); !sized) {
        return sized;
    }

    // 블록 경계에서 끊은 조각으로 읽는다. 블록 중간에서 끊으면 소스가 그 블록을 두 번 읽는다.
    uint64 offset = 0;
    while (offset < byteCount_) {
        uint64 end = byteCount_;
        if (byteCount_ - offset > ReadChunkBytes) {
            auto block = BlockAt(offset + ReadChunkBytes);
            if (!block) {
                return Result<void>::Failure(block.Error());
            }

            // 블록이 조각보다 크면 그 블록 끝까지 읽는다.
            end = block.Value().offset > offset ? block.Value().offset
                                                : block.Value().offset + block.Value().size;
        }

        if (auto read = source_->Read(
                offset, Span<uint8>(bytes.Data() + offset, static_cast<usize>(end - offset)));
            !read) {
            return read;
        }

        offset = end;
    }

    bytes_ = Move(bytes);
    return Result<void>::Success();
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

        if (loadError_ != ErrorCode::None) {
            return Loaded::Failure(loadError_);
        }

        if (bytes_.IsEmpty()) {
            if (auto ready = CheckSource(); !ready) {
                return Loaded::Failure(ready.Error());
            }

            const Result<void> loaded = LoadAll();
            if (!loaded && IsRetryableFontError(loaded.Error())) {
                return Loaded::Failure(loaded.Error());
            }

            // 다 읽었거나 더 읽지 않을 소스다.
            CloseSource();
            if (!loaded) {
                loadError_ = loaded.Error();
                return Loaded::Failure(loadError_);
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

    Result<void> read = ReadBlocks(offset, destination);
    if (!read) {
        readError_ = read.Error();
    }

    return read;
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
    Result<void> read = slot->bytes.TryResize(static_cast<usize>(block.size));
    if (read) {
        read = source_->Read(block.offset, slot->bytes.View());
    }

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
