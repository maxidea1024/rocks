#include <WorldIntegration/Textures/SparseVolumeTextureRenderCache.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/SparseVolumeTextureFrame.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogSparseVolumeTextureRenderCache{"WorldIntegration.Textures"};

// 프레임의 resident bulk를 패키지에서 읽어 data에 풀고 에셋 값과 맞는지 본다.
Result<void> ReadFrame(const SparseVolumeTexture& asset, const Package& package,
                       const SparseVolumeTextureFrame& frame,
                       SparseVolumeTextureFrameData& data) noexcept {
    auto resident = package.BulkBytes(frame.resident);
    if (!resident) {
        return Result<void>::Failure(resident.Error());
    }

    if (auto decoded = DecodeSparseVolumeTextureFrame(frame.header, resident.Value(),
                                                      frame.streamableMips.rawBytes, data);
        !decoded) {
        return decoded;
    }

    // 작은 프레임과 빈 프레임은 mip이 에셋보다 적다(UE와 같다 — 48.11절 4).
    const bool matches = frame.header.formatA == asset.formatA &&
                         frame.header.formatB == asset.formatB && data.mipCount <= asset.mipCount;
    return matches ? Result<void>::Success() : Result<void>::Failure(ErrorCode::CorruptData);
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
        allocator_, [this, svt, serial = version.serial](
                        Result<AssetLease> lease, const AssetDiagnostic& diagnostic) noexcept {
            OnReady(svt, serial, Move(lease), diagnostic.reported);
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

void SparseVolumeTextureRenderCache::OnReady(AssetId svt, uint64 serial, Result<AssetLease> lease,
                                             bool reported) noexcept {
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
        Fail(svt, *entry, *version, lease.Error(), "loaded", reported);
        return;
    }

    version->lease = Move(lease.Value());
}

void SparseVolumeTextureRenderCache::Fail(AssetId svt, const Entry& entry, Version& version,
                                          ErrorCode error, const char* reason,
                                          bool reported) noexcept {
    version.info.state = SparseVolumeTextureRenderState::Failed;
    version.info.error = error;
    if (reported) {
        Log::Info(LogSparseVolumeTextureRenderCache,
                  "Sparse volume texture {Asset} could not be {Reason}: {Error}", svt,
                  StringView(reason), ErrorCodeName(error));
        return;
    }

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

Result<void>
SparseVolumeTextureRenderCache::Fill(const SparseVolumeTexture& asset, const Package& package,
                                     Storage& storage,
                                     Array<StreamedBulkRenderStreamSource::Part>& bulks) noexcept {
    if (asset.frames.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // desc의 span이 data와 mips를 가리키므로 용량을 한 번에 잡아 주소가 바뀌지 않게 한다.
    const usize frameCount = asset.frames.Size();
    if (auto reserved = storage.data.TryReserve(frameCount); !reserved) {
        return reserved;
    }

    if (auto reserved = storage.frames.TryReserve(frameCount); !reserved) {
        return reserved;
    }

    if (auto reserved = storage.placements.TryReserve(frameCount); !reserved) {
        return reserved;
    }

    if (auto reserved = bulks.TryReserve(frameCount); !reserved) {
        return reserved;
    }

    usize mipTotal = 0;
    for (const SparseVolumeTextureFrame& frame : asset.frames) {
        auto data = storage.data.TryEmplaceBack(storage.data.GetAllocator());
        if (!data) {
            return Result<void>::Failure(data.Error());
        }

        if (auto read = ReadFrame(asset, package, frame, *data.Value()); !read) {
            return read;
        }

        mipTotal += data.Value()->topology.mips.Size();
    }

    if (auto reserved = storage.mips.TryReserve(mipTotal); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < frameCount; ++index) {
        const SparseVolumeTextureFrame& frame = asset.frames[index];
        const SparseVolumeTextureFrameData& data = storage.data[index];
        render::RenderSparseVolumeTextureFrameDesc desc;
        desc.pageTableResolution = frame.header.pageTableResolution;
        desc.pageTableAabbMin = frame.header.pageTableAabbMin;
        const usize mipStart = storage.mips.Size();
        for (const SparseVolumeTextureMipPages& pages : data.topology.mips) {
            if (auto pushed = storage.mips.TryPushBack(
                    render::RenderSparseVolumeMipPages{pages.pageOffset, pages.pageCount});
                !pushed) {
                return pushed;
            }
        }

        desc.mips = Span<const render::RenderSparseVolumeMipPages>(storage.mips.Data() + mipStart,
                                                                   data.topology.mips.Size());
        desc.pageCoords = data.topology.pageCoords.View();
        desc.tileIndices = data.topology.tileIndices.View();
        desc.parentIndices = data.topology.parentIndices.View();
        desc.tileDataOffsets = data.streaming.tileDataOffsets.View();
        desc.voxelCountsA = data.streaming.voxelCountsA.View();
        desc.firstStreamingTile = data.streaming.firstStreamingTile;
        desc.rootData = data.rootData.View();
        desc.streamableBytes = data.streamableBytes;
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

        StreamedBulkRenderStreamSource::Part bulk;
        bulk.bulk = frame.streamableMips;
        bulk.bytes = data.streamableBytes;
        if (auto pushed = bulks.TryPushBack(bulk); !pushed) {
            return pushed;
        }
    }

    // 형식은 프레임 header의 PixelFormat 번호로 정한다(모든 프레임이 같다 — 위에서 보았다).
    const SparseVolumeTextureHeader& header = asset.frames[0].header;
    storage.mipCount = asset.mipCount;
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
    Array<StreamedBulkRenderStreamSource::Part> bulks(allocator_);
    Result<void> filled = Result<void>::Failure(ErrorCode::OutOfMemory);
    if (storage) {
        auto opened = manager_.With(version.lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = manager_.Registry();
            const ObjectAccessContext access = registry.OwnerAccess();
            auto asset = registry.Resolve<SparseVolumeTexture>(access, object);
            auto package = registry.Resolve<Package>(access, version.lease.Package());
            if (!asset || !package) {
                filled = Result<void>::Failure(!asset ? asset.Error() : package.Error());
                return;
            }

            auto assetValue = asset.Value().Get();
            auto packageValue = package.Value().Get();
            if (!assetValue || !packageValue) {
                filled =
                    Result<void>::Failure(!assetValue ? assetValue.Error() : packageValue.Error());
                return;
            }

            filled = Fill(*assetValue.Value(), *packageValue.Value(), *storage.Value(), bulks);
        });
        if (!opened) {
            filled = Result<void>::Failure(opened.Error());
        }
    }

    // root 밖 tile 바이트가 있는 프레임이 있으면 소스를 연다(manager.With 밖에서).
    bool streamable = false;
    for (const StreamedBulkRenderStreamSource::Part& bulk : bulks) {
        streamable = streamable || bulk.bytes != 0;
    }

    if (filled && streamable) {
        auto source = StreamedBulkRenderStreamSource::Create(allocator_, manager_, version.lease,
                                                             bulks.View());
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
    version.info.mipCount = version.storage->mipCount;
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

const StreamedBulkRenderStreamSource*
SparseVolumeTextureRenderCache::SourceOf(AssetId svt) const noexcept {
    const Entry* entry = entries_.Find(svt);
    return entry != nullptr ? entry->current.source : nullptr;
}

} // namespace rocks
