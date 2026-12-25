#include <WorldIntegration/Textures/SparseVolumeTextureRenderCache.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/SparseVolumeTextureData.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogSparseVolumeTextureRenderCache{"WorldIntegration.Textures"};

// 배열 끝에 values를 붙이고 붙인 구간을 돌려준다(용량을 미리 잡아 주소가 바뀌지 않는다).
template <class T>
Result<Span<const T>> AppendSpan(Array<T>& out, Span<const T> values) noexcept {
    const usize start = out.Size();
    if (auto appended = out.TryAppend(values); !appended) {
        return Result<Span<const T>>::Failure(appended.Error());
    }

    return Result<Span<const T>>::Success(Span<const T>(out.Data() + start, values.Size()));
}

} // namespace

const char* SparseVolumeTextureRenderStateName(SparseVolumeTextureRenderState state) noexcept {
    switch (state) {
    case SparseVolumeTextureRenderState::Loading:
        return "Loading";
    case SparseVolumeTextureRenderState::Ready:
        return "Ready";
    case SparseVolumeTextureRenderState::Failed:
        return "Failed";
    }

    return "Unknown";
}

SparseVolumeTextureRenderCache::SparseVolumeTextureRenderCache(Allocator& allocator,
                                                               AssetManager& manager) noexcept
    : allocator_(allocator), manager_(manager), entries_(allocator), retired_(allocator) {
}

SparseVolumeTextureRenderCache::~SparseVolumeTextureRenderCache() noexcept {
    Shutdown();
}

Result<void> SparseVolumeTextureRenderCache::Acquire(AssetId svt) noexcept {
    if (svt.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shutDown_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (Entry* existing = entries_.Find(svt)) {
        ++existing->users;
        return Result<void>::Success();
    }

    Entry entry;
    entry.users = 1;
    entry.watch.Note(manager_, svt);
    if (auto inserted = entries_.Insert(svt, Move(entry)); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    // 요청이 실패하면 callback은 등록되지 않으므로 항목(티켓)을 지워도 늦은 통지가 없다.
    if (auto requested = Request(svt, entries_.Find(svt)->current); !requested) {
        (void)entries_.Erase(svt);
        return requested;
    }

    return Result<void>::Success();
}

Result<void> SparseVolumeTextureRenderCache::Request(AssetId svt, Version& version) noexcept {
    AssetRequest request;
    request.id = svt;
    request.expectedType = GeneratedType<SparseVolumeTexture>::Id();
    auto ticket = manager_.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    version.serial = nextSerial_++;
    version.ticket = Move(ticket.Value());
    auto callback = AssetReadyCallback::TryCreate(
        allocator_, [this, svt, serial = version.serial](Result<AssetLease> lease,
                                                         const AssetDiagnostic&) noexcept {
            OnReady(svt, serial, Move(lease));
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    return manager_.OnReady(version.ticket, TaskLane::Game, Move(callback.Value()));
}

Result<void> SparseVolumeTextureRenderCache::Release(AssetId svt) noexcept {
    Entry* entry = entries_.Find(svt);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (--entry->users != 0) {
        return Result<void>::Success();
    }

    // 소스 → lease·티켓·사본 순으로 놓는다(항목 소멸이 lease를 놓는다).
    DropNext(*entry);
    ReleaseSource(entry->current);
    (void)entries_.Erase(svt);
    return Result<void>::Success();
}

void SparseVolumeTextureRenderCache::ReleaseSource(Version& version) noexcept {
    if (version.source == nullptr) {
        return;
    }

    version.source->Detach();
    version.source->Drop();
    version.source = nullptr;
}

void SparseVolumeTextureRenderCache::OnReady(AssetId svt, uint64 serial,
                                             Result<AssetLease> lease) noexcept {
    // Release·Shutdown 뒤 늦게 온 callback은 무시한다.
    if (shutDown_) {
        return;
    }

    Entry* entry = entries_.Find(svt);
    if (entry == nullptr) {
        return;
    }

    Version* version = nullptr;
    if (entry->current.serial == serial) {
        version = &entry->current;
    } else if (entry->next && entry->next->serial == serial) {
        version = entry->next.Get();
    }

    if (version == nullptr) {
        return;
    }

    if (!lease) {
        // 실패한 새 판은 다음 Update가 지운다(여기는 그 티켓의 callback 안이다).
        Fail(svt, *entry, *version, lease.Error(), "loaded");
        return;
    }

    version->lease = Move(lease.Value());
}

void SparseVolumeTextureRenderCache::Fail(AssetId svt, const Entry& entry, Version& version,
                                          ErrorCode error, const char* reason) noexcept {
    version.info.state = SparseVolumeTextureRenderState::Failed;
    version.info.error = error;
    if (&version == entry.next.Get()) {
        Log::Error(LogSparseVolumeTextureRenderCache,
                   "The new version of sparse volume texture {Asset} could not be {Reason}: "
                   "{Error}; the current version stays",
                   svt, StringView(reason), ErrorCodeName(error));
        return;
    }

    Log::Warning(LogSparseVolumeTextureRenderCache,
                 "Sparse volume texture {Asset} could not be {Reason}: {Error}", svt,
                 StringView(reason), ErrorCodeName(error));
}

void SparseVolumeTextureRenderCache::StartNext(AssetId svt, Entry& entry) noexcept {
    const bool failed =
        !entry.next &&
        (entry.nextFailed || entry.current.info.state == SparseVolumeTextureRenderState::Failed);
    if (!entry.watch.NeedsRequest(manager_, svt, failed)) {
        return;
    }

    entry.watch.Note(manager_, svt);
    entry.nextFailed = false;
    DropNext(entry);
    auto made = UniquePtr<Version>::TryMake(allocator_);
    Result<void> requested = Result<void>::Success();
    if (!made) {
        requested = Result<void>::Failure(made.Error());
    } else {
        entry.next = Move(made.Value());
        requested = Request(svt, *entry.next);
    }

    if (!requested) {
        entry.next.Reset();
        entry.nextFailed = true;
        Log::Error(LogSparseVolumeTextureRenderCache,
                   "The new version of sparse volume texture {Asset} could not be requested: "
                   "{Error}; the current version stays",
                   svt, ErrorCodeName(requested.Error()));
    }
}

void SparseVolumeTextureRenderCache::DropNext(Entry& entry) noexcept {
    if (!entry.next) {
        return;
    }

    // 항목에서 먼저 뗀다 — 놓는 티켓의 늦은 callback이 이 판을 찾지 못하게.
    UniquePtr<Version> dropped = Move(entry.next);
    entry.next.Reset();
    ReleaseSource(*dropped);
}

uint32 SparseVolumeTextureRenderCache::Update() noexcept {
    if (shutDown_) {
        return 0;
    }

    uint32 processed = 0;
    const auto advance = [this, &processed](AssetId svt, const Entry& entry,
                                            Version& version) noexcept {
        if (version.info.state == SparseVolumeTextureRenderState::Loading &&
            version.lease.IsValid()) {
            Build(svt, entry, version);
            ++processed;
        }
    };
    entries_.ForEach([this, &advance](const AssetId& svt, Entry& entry) noexcept {
        StartNext(svt, entry);
        advance(svt, entry, entry.current);
        if (!entry.next) {
            return;
        }

        advance(svt, entry, *entry.next);
        if (entry.next->info.state == SparseVolumeTextureRenderState::Failed) {
            DropNext(entry);
            entry.nextFailed = true;
        }
    });
    return processed;
}

uint32 SparseVolumeTextureRenderCache::PublishNext(Array<AssetId>& changed) noexcept {
    uint32 published = 0;
    entries_.ForEach([&](const AssetId& svt, Entry& entry) noexcept {
        if (!entry.next || entry.next->info.state != SparseVolumeTextureRenderState::Ready) {
            return;
        }

        if (!retired_.TryEnsureCapacity(retired_.Size() + 1) || !changed.TryPushBack(svt)) {
            Log::Error(LogSparseVolumeTextureRenderCache,
                       "The new version of sparse volume texture {Asset} could not be shown (out "
                       "of memory); it is tried again next frame",
                       svt);
            return;
        }

        (void)retired_.TryPushBack(Move(entry.current));
        entry.current = Move(*entry.next);
        entry.next.Reset();
        ++published;
    });
    return published;
}

void SparseVolumeTextureRenderCache::ReleaseRetired(uint32 count) noexcept {
    const usize released = count < retired_.Size() ? count : retired_.Size();
    for (usize index = 0; index < released; ++index) {
        ReleaseSource(retired_[index]);
    }

    // 지우면서 사본과 lease를 놓는다.
    (void)retired_.TryRemoveAt(0, released);
}

uint32 SparseVolumeTextureRenderCache::NextCount() const noexcept {
    uint32 count = 0;
    entries_.ForEach(
        [&count](const AssetId&, const Entry& entry) noexcept { count += entry.next ? 1u : 0u; });
    return count;
}

bool SparseVolumeTextureRenderCache::HasReadyNext() const noexcept {
    bool ready = false;
    entries_.ForEach([&ready](const AssetId&, const Entry& entry) noexcept {
        ready = ready ||
                (entry.next && entry.next->info.state == SparseVolumeTextureRenderState::Ready);
    });
    return ready;
}

Result<void> SparseVolumeTextureRenderCache::Fill(
    const SparseVolumeTexture& asset, Storage& storage,
    Array<StreamedBulkSparseVolumeTextureStreamSource::Frame>& bulks) noexcept {
    if (asset.frames.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // 검증하고 사본 크기를 센다(용량을 한 번에 잡아 span 주소가 바뀌지 않게).
    usize mipTotal = 0;
    usize wordTotal = 0;
    usize countTotal = 0;
    usize byteTotal = 0;
    for (const SparseVolumeTextureFrameData& frame : asset.frames) {
        if (auto valid = ValidateSparseVolumeTextureFrame(frame); !valid) {
            return valid;
        }

        if (frame.header.formatA != asset.formatA || frame.header.formatB != asset.formatB ||
            frame.mipCount != asset.mipCount) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const SparseVolumeTexturePageTopology& topology = frame.topology;
        mipTotal += topology.mips.Size();
        wordTotal += topology.pageCoords.Size() + topology.tileIndices.Size() +
                     topology.parentIndices.Size() + frame.streaming.tileDataOffsets.Size();
        countTotal += frame.streaming.voxelCountsA.Size();
        byteTotal += frame.rootData.Size();
    }

    const usize frameCount = asset.frames.Size();
    if (auto reserved = storage.frames.TryReserve(frameCount); !reserved) {
        return reserved;
    }

    if (auto reserved = storage.placements.TryReserve(frameCount); !reserved) {
        return reserved;
    }

    if (auto reserved = storage.mips.TryReserve(mipTotal); !reserved) {
        return reserved;
    }

    if (auto reserved = storage.words.TryReserve(wordTotal); !reserved) {
        return reserved;
    }

    if (auto reserved = storage.counts.TryReserve(countTotal); !reserved) {
        return reserved;
    }

    if (auto reserved = storage.bytes.TryReserve(byteTotal); !reserved) {
        return reserved;
    }

    if (auto reserved = bulks.TryReserve(frameCount); !reserved) {
        return reserved;
    }

    for (const SparseVolumeTextureFrameData& frame : asset.frames) {
        render::RenderSparseVolumeTextureFrameDesc desc;
        desc.pageTableResolution = frame.header.pageTableResolution;
        desc.pageTableAabbMin = frame.header.pageTableAabbMin;
        const usize mipStart = storage.mips.Size();
        for (const SparseVolumeTextureMipPages& pages : frame.topology.mips) {
            if (auto pushed = storage.mips.TryPushBack(
                    render::RenderSparseVolumeMipPages{pages.pageOffset, pages.pageCount});
                !pushed) {
                return pushed;
            }
        }

        desc.mips = Span<const render::RenderSparseVolumeMipPages>(storage.mips.Data() + mipStart,
                                                                   frame.topology.mips.Size());
        auto pageCoords = AppendSpan(storage.words, frame.topology.pageCoords.View());
        auto tileIndices = AppendSpan(storage.words, frame.topology.tileIndices.View());
        auto parentIndices = AppendSpan(storage.words, frame.topology.parentIndices.View());
        auto offsets = AppendSpan(storage.words, frame.streaming.tileDataOffsets.View());
        auto counts = AppendSpan(storage.counts, frame.streaming.voxelCountsA.View());
        auto root = AppendSpan(storage.bytes, frame.rootData.View());
        if (!pageCoords || !tileIndices || !parentIndices || !offsets || !counts || !root) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        desc.pageCoords = pageCoords.Value();
        desc.tileIndices = tileIndices.Value();
        desc.parentIndices = parentIndices.Value();
        desc.tileDataOffsets = offsets.Value();
        desc.voxelCountsA = counts.Value();
        desc.firstStreamingTile = frame.streaming.firstStreamingTile;
        desc.rootData = root.Value();
        desc.streamableBytes = frame.streamableBytes;
        if (auto pushed = storage.frames.TryPushBack(desc); !pushed) {
            return pushed;
        }

        SparseVolumeTextureFramePlacement placement;
        placement.volumeResolution = frame.header.virtualResolution;
        placement.transform =
            Transform(frame.transform.rotation, frame.transform.translation, frame.transform.scale);
        if (auto pushed = storage.placements.TryPushBack(placement); !pushed) {
            return pushed;
        }

        StreamedBulkSparseVolumeTextureStreamSource::Frame bulk;
        bulk.bulk = frame.streamableMips;
        bulk.bytes = frame.streamableBytes;
        if (auto pushed = bulks.TryPushBack(bulk); !pushed) {
            return pushed;
        }
    }

    // 형식은 프레임 header의 PixelFormat 번호로 정한다(모든 프레임이 같다 — 위에서 보았다).
    const SparseVolumeTextureHeader& header = asset.frames[0].header;
    render::RenderSparseVolumeTextureDesc& desc = storage.desc;
    desc.volumeResolution = asset.volumeResolution;
    desc.formatA = SparseVolumeAttributeFormat(header, 0);
    desc.formatB = SparseVolumeAttributeFormat(header, 1);
    desc.fallbackA = asset.fallbackA;
    desc.fallbackB = asset.fallbackB;
    desc.streamingPoolSizeFactor = asset.streamingPoolSizeFactor;
    desc.residency = render::RenderSparseVolumeTextureResidency::RootOnly;
    desc.frames = storage.frames.View();
    desc.prefetchFrameCount = asset.prefetchFrameCount;
    desc.prefetchPercentageStepSize = asset.prefetchPercentageStepSize;
    desc.prefetchPercentageBias = asset.prefetchPercentageBias;
    return Result<void>::Success();
}

void SparseVolumeTextureRenderCache::Build(AssetId svt, const Entry& entry,
                                           Version& version) noexcept {
    auto storage = UniquePtr<Storage>::TryMake(allocator_, allocator_);
    Array<StreamedBulkSparseVolumeTextureStreamSource::Frame> bulks(allocator_);
    Result<void> filled = Result<void>::Failure(ErrorCode::OutOfMemory);
    if (storage) {
        auto opened = manager_.With(version.lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = manager_.Registry();
            auto resolved = registry.Resolve<SparseVolumeTexture>(registry.OwnerAccess(), object);
            if (!resolved) {
                filled = Result<void>::Failure(resolved.Error());
                return;
            }

            auto value = resolved.Value().Get();
            if (!value) {
                filled = Result<void>::Failure(value.Error());
                return;
            }

            filled = Fill(*value.Value(), *storage.Value(), bulks);
        });
        if (!opened) {
            filled = Result<void>::Failure(opened.Error());
        }
    }

    // root 밖 tile 바이트가 있는 프레임이 있으면 소스를 연다(manager.With 밖에서).
    bool streamable = false;
    for (const StreamedBulkSparseVolumeTextureStreamSource::Frame& bulk : bulks) {
        streamable = streamable || bulk.bytes != 0;
    }

    if (filled && streamable) {
        auto source = StreamedBulkSparseVolumeTextureStreamSource::Create(
            allocator_, manager_, version.lease, bulks.View());
        if (source) {
            version.source = source.Value();
            storage.Value()->desc.streamSource = source.Value();
        } else {
            filled = Result<void>::Failure(source.Error());
        }
    }

    if (!filled) {
        Fail(svt, entry, version, filled.Error(), "prepared");
        return;
    }

    version.storage = Move(storage.Value());
    version.info.state = SparseVolumeTextureRenderState::Ready;
    version.info.error = ErrorCode::None;
    version.info.desc = &version.storage->desc;
    version.info.placements = version.storage->placements.View();
}

bool SparseVolumeTextureRenderCache::Find(AssetId svt,
                                          SparseVolumeTextureRenderInfo& out) const noexcept {
    const Entry* entry = entries_.Find(svt);
    if (entry == nullptr) {
        return false;
    }

    out = entry->current.info;
    return true;
}

void SparseVolumeTextureRenderCache::NoteAddSent(AssetId svt) noexcept {
    const Entry* entry = entries_.Find(svt);
    if (entry != nullptr && entry->current.source != nullptr) {
        entry->current.source->Retain();
    }
}

void SparseVolumeTextureRenderCache::NoteAddUnsent(AssetId svt) noexcept {
    const Entry* entry = entries_.Find(svt);
    if (entry != nullptr && entry->current.source != nullptr) {
        entry->current.source->Drop();
    }
}

void SparseVolumeTextureRenderCache::Shutdown() noexcept {
    if (shutDown_) {
        return;
    }

    shutDown_ = true;
    ReleaseRetired(RetiredCount());
    entries_.ForEach([](const AssetId&, Entry& entry) noexcept {
        DropNext(entry);
        ReleaseSource(entry.current);
    });
    entries_.Clear();
}

uint32 SparseVolumeTextureRenderCache::UsersOf(AssetId svt) const noexcept {
    const Entry* entry = entries_.Find(svt);
    return entry != nullptr ? entry->users : 0u;
}

const StreamedBulkSparseVolumeTextureStreamSource*
SparseVolumeTextureRenderCache::SourceOf(AssetId svt) const noexcept {
    const Entry* entry = entries_.Find(svt);
    return entry != nullptr ? entry->current.source : nullptr;
}

} // namespace rocks
