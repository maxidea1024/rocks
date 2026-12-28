#include <WorldIntegration/Textures/TextureRenderCache.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureLightProfile.generated.h>
#include <Texture/TextureLightProfile.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogTextureRenderCache{"WorldIntegration.Textures"};

// 패키지 bulk reader 문맥이다(패키지는 With 범위 동안 산다).
struct CachePackageReader {
    const Package* package = nullptr;
};

Result<Span<const uint8>> ReadCachePackageBulk(void* context, const BulkDataRef& ref) noexcept {
    const auto* reader = static_cast<const CachePackageReader*>(context);
    return reader->package->BulkBytes(ref);
}

// lease의 대표 텍스처와 그 패키지를 열어 fn(texture, reader, profile)을 부른다(With 범위 안 —
// profile은 대표 객체가 TextureLightProfile일 때만 null이 아니다).
template <class Fn>
Result<void> WithLeasedTexture(AssetManager& manager, const AssetLease& lease, Fn&& fn) noexcept {
    Result<void> result = Result<void>::Success();
    auto opened = manager.With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager.Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        auto texture = registry.Resolve<Texture>(access, object);
        auto profile = registry.Resolve<TextureLightProfile>(access, object);
        auto package = registry.Resolve<Package>(access, lease.Package());
        if (!texture || !package) {
            result = Result<void>::Failure(!texture ? texture.Error() : package.Error());
            return;
        }

        auto textureValue = texture.Value().Get();
        auto packageValue = package.Value().Get();
        if (!textureValue || !packageValue) {
            result =
                Result<void>::Failure(!textureValue ? textureValue.Error() : packageValue.Error());
            return;
        }

        CachePackageReader reader;
        reader.package = packageValue.Value();
        // TextureLightProfile이 아니면 Resolve가 형식 불일치로 실패한다(profile 없음).
        const TextureLightProfile* profileValue = nullptr;
        if (profile) {
            if (auto borrowed = profile.Value().Get(); borrowed) {
                profileValue = borrowed.Value();
            }
        }

        fn(*textureValue.Value(), reader, profileValue);
    });
    if (!opened) {
        return opened;
    }

    return result;
}

} // namespace

const char* TextureRenderStateName(TextureRenderState state) noexcept {
    switch (state) {
    case TextureRenderState::Loading:
        return "Loading";
    case TextureRenderState::Uploading:
        return "Uploading";
    case TextureRenderState::Ready:
        return "Ready";
    case TextureRenderState::Failed:
        return "Failed";
    case TextureRenderState::CpuPlaceholder:
        return "CpuPlaceholder";
    }

    return "Unknown";
}

TextureRenderCache::TextureRenderCache(Allocator& allocator, AssetManager& manager,
                                       render::RenderLane& lane,
                                       const graphics::Device& device) noexcept
    : allocator_(allocator), manager_(manager), lane_(lane), device_(device), entries_(allocator),
      handles_(allocator), retired_(allocator) {
}

TextureRenderCache::~TextureRenderCache() noexcept {
    Shutdown();
}

Result<void> TextureRenderCache::Acquire(AssetId texture) noexcept {
    if (texture.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shutDown_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (Entry* existing = entries_.Find(texture)) {
        ++existing->users;
        return Result<void>::Success();
    }

    Entry entry;
    entry.users = 1;
    entry.watch.Note(manager_, texture);
    if (auto inserted = entries_.Insert(texture, Move(entry)); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    // 요청이 실패하면 callback은 등록되지 않으므로 항목(티켓)을 지워도 늦은 통지가 없다.
    if (auto requested = Request(texture, entries_.Find(texture)->current); !requested) {
        (void)entries_.Erase(texture);
        return requested;
    }

    return Result<void>::Success();
}

Result<void> TextureRenderCache::Request(AssetId texture, Version& version) noexcept {
    AssetRequest request;
    request.id = texture;
    request.expectedType = GeneratedType<Texture>::Id();
    auto ticket = manager_.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    version.serial = nextSerial_++;
    version.ticket = Move(ticket.Value());
    auto callback = AssetReadyCallback::TryCreate(
        allocator_, [this, texture, serial = version.serial](Result<AssetLease> lease,
                                                             const AssetDiagnostic&) noexcept {
            OnReady(texture, serial, Move(lease));
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    return manager_.OnReady(version.ticket, TaskLane::Game, Move(callback.Value()));
}

Result<void> TextureRenderCache::Release(AssetId texture) noexcept {
    Entry* entry = entries_.Find(texture);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (--entry->users != 0) {
        return Result<void>::Success();
    }

    // handle Retire → lease·티켓 놓기 순서다(RenderBase 6.5절 — 항목 소멸이 lease를 놓는다).
    DropNext(texture, *entry);
    RetireHandle(texture, entry->current);
    (void)entries_.Erase(texture);
    return Result<void>::Success();
}

void TextureRenderCache::OnReady(AssetId texture, uint64 serial,
                                 Result<AssetLease> lease) noexcept {
    // Release·Shutdown 뒤 늦게 온 callback(놓은 티켓의 Cancelled, 종료의 ShuttingDown)은 무시한다.
    if (shutDown_) {
        return;
    }

    Entry* entry = entries_.Find(texture);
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
        Fail(texture, *entry, *version, lease.Error(), render::CookedTextureIssue::None, "loaded");
        return;
    }

    version->lease = Move(lease.Value());
}

void TextureRenderCache::StartNext(AssetId texture, Entry& entry) noexcept {
    const bool failed =
        !entry.next && (entry.nextFailed || entry.current.info.state == TextureRenderState::Failed);
    if (!entry.watch.NeedsRequest(manager_, texture, failed)) {
        return;
    }

    entry.watch.Note(manager_, texture);
    entry.nextFailed = false;
    DropNext(texture, entry);
    auto made = UniquePtr<Version>::TryMake(allocator_);
    Result<void> requested = Result<void>::Success();
    if (!made) {
        requested = Result<void>::Failure(made.Error());
    } else {
        entry.next = Move(made.Value());
        requested = Request(texture, *entry.next);
    }

    if (!requested) {
        entry.next.Reset();
        entry.nextFailed = true;
        Log::Error(LogTextureRenderCache,
                   "The new version of texture {Asset} could not be requested: {Error}; the "
                   "current version stays",
                   texture, ErrorCodeName(requested.Error()));
    }
}

void TextureRenderCache::DropNext(AssetId texture, Entry& entry) noexcept {
    if (!entry.next) {
        return;
    }

    // 항목에서 먼저 뗀다 — 놓는 티켓의 늦은 callback이 이 판을 찾지 못하게.
    UniquePtr<Version> dropped = Move(entry.next);
    entry.next.Reset();
    RetireHandle(texture, *dropped);
}

uint32 TextureRenderCache::Update() noexcept {
    if (shutDown_) {
        return 0;
    }

    uint32 processed = 0;
    const auto advance = [this, &processed](AssetId texture, const Entry& entry,
                                            Version& version) noexcept {
        if (version.info.state == TextureRenderState::Loading && version.lease.IsValid()) {
            Upload(texture, entry, version);
            ++processed;
        }
    };
    entries_.ForEach([this, &advance](const AssetId& texture, Entry& entry) noexcept {
        StartNext(texture, entry);
        advance(texture, entry, entry.current);
        if (!entry.next) {
            return;
        }

        advance(texture, entry, *entry.next);
        if (entry.next->info.state == TextureRenderState::Failed) {
            DropNext(texture, entry);
            entry.nextFailed = true;
        }
    });
    return processed;
}

void TextureRenderCache::Upload(AssetId texture, const Entry& entry, Version& version) noexcept {
    render::CookedTextureIssue issue = render::CookedTextureIssue::None;
    ErrorCode error = ErrorCode::None;
    auto opened = WithLeasedTexture(
        manager_, version.lease,
        [&](const Texture& asset, CachePackageReader& reader,
            const TextureLightProfile* profile) noexcept {
            // UE와 같이 CPU Availability는 GPU에 쿠킹 mip을 두지 않는다(RenderBase 6.5절 — 그리는
            // 쪽이 Black2D로 대체한다).
            if (asset.availability == TextureAvailability::CPU) {
                version.info.state = TextureRenderState::CpuPlaceholder;
                return;
            }

            PlatformTextureSource source(allocator_);
            if (auto made = MakePlatformTextureSource(asset.platformData, &ReadCachePackageBulk,
                                                      &reader, source);
                !made) {
                error = made.Error();
                return;
            }

            auto handle = lane_.ReserveHandle(render::RenderResourceKind::Texture);
            if (!handle) {
                error = handle.Error();
                return;
            }

            // 뒤 단계가 실패하면 Fail이 이 handle을 Retire한다.
            version.info.handle = handle.Value();
            auto upload = render::PrepareCookedTexture(allocator_, source.source, device_,
                                                       handle.Value(), &issue);
            if (!upload) {
                error = upload.Error();
                return;
            }

            if (auto mapped = handles_.Insert(HandleKey(handle.Value()), texture); !mapped) {
                error = mapped.Error();
                return;
            }

            if (auto posted =
                    lane_.PostResource(Move(upload.Value()), &render::CreateCookedTextureOnLane);
                !posted) {
                error = posted.Error();
                return;
            }

            TextureRenderInfo& info = version.info;
            info.state = TextureRenderState::Uploading;
            info.dimension = source.source.dimension;
            info.format = source.source.format;
            info.group = asset.lodGroup;
            info.swizzle = source.swizzle;
            const TexturePlatformData& data = asset.platformData;
            info.width = data.sizeX;
            info.height = data.sizeY;
            info.depth =
                source.source.dimension == graphics::TextureDimension::Texture3D ? data.sizeZ : 1u;
            info.slices = source.source.slices;
            info.mips = data.numMips;
            info.baseMip = data.streaming.numOptionalMips;
            info.distanceField = data.distanceField;
            info.lightProfile = profile != nullptr;
            info.lightProfileBrightness = profile != nullptr ? profile->brightness : 0.0f;
            info.lightProfileTextureMultiplier =
                profile != nullptr ? profile->textureMultiplier : 0.0f;
        });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        Fail(texture, entry, version, error, issue, "uploaded");
    }
}

void TextureRenderCache::Fail(AssetId texture, const Entry& entry, Version& version,
                              ErrorCode error, render::CookedTextureIssue issue,
                              const char* reason) noexcept {
    RetireHandle(texture, version);
    version.info.state = TextureRenderState::Failed;
    version.info.error = error;
    version.info.issue = issue;
    if (&version == entry.next.Get()) {
        Log::Error(LogTextureRenderCache,
                   "The new version of texture {Asset} could not be {Reason}: {Error} ({Issue}); "
                   "the current version stays",
                   texture, StringView(reason), ErrorCodeName(error),
                   render::CookedTextureIssueName(issue));
        return;
    }

    Log::Warning(LogTextureRenderCache, "Texture {Asset} could not be {Reason}: {Error} ({Issue})",
                 texture, StringView(reason), ErrorCodeName(error),
                 render::CookedTextureIssueName(issue));
}

void TextureRenderCache::RetireHandle(AssetId texture, Version& version) noexcept {
    if (version.info.handle.IsNull()) {
        return;
    }

    (void)handles_.Erase(HandleKey(version.info.handle));
    if (auto retired = lane_.Retire(version.info.handle); !retired) {
        Log::Warning(LogTextureRenderCache, "Texture {Asset} handle could not be retired: {Error}",
                     texture, ErrorCodeName(retired.Error()));
    }

    version.info.handle = render::RenderHandle{};
}

bool TextureRenderCache::IsPublishable(const Version& version) noexcept {
    // Uploading은 옮기지 않는다 — 이미 보이는 텍스처가 대체 그림으로 바뀌는 프레임이 생긴다.
    return version.info.state == TextureRenderState::Ready ||
           version.info.state == TextureRenderState::CpuPlaceholder;
}

uint32 TextureRenderCache::PublishNext(Array<AssetId>& changed) noexcept {
    uint32 published = 0;
    entries_.ForEach([&](const AssetId& texture, Entry& entry) noexcept {
        if (!entry.next || !IsPublishable(*entry.next)) {
            return;
        }

        if (!retired_.TryEnsureCapacity(retired_.Size() + 1) || !changed.TryPushBack(texture)) {
            Log::Error(LogTextureRenderCache,
                       "The new version of texture {Asset} could not be shown (out of memory); it "
                       "is tried again next frame",
                       texture);
            return;
        }

        Retired retired;
        retired.texture = texture;
        retired.version = Move(entry.current);
        (void)retired_.TryPushBack(Move(retired));
        entry.current = Move(*entry.next);
        entry.next.Reset();
        ++published;
    });
    return published;
}

void TextureRenderCache::ReleaseRetired(uint32 count) noexcept {
    const usize released = count < retired_.Size() ? count : retired_.Size();
    for (usize index = 0; index < released; ++index) {
        RetireHandle(retired_[index].texture, retired_[index].version);
    }

    // 지우면서 lease를 놓는다.
    (void)retired_.TryRemoveAt(0, released);
}

uint32 TextureRenderCache::NextCount() const noexcept {
    uint32 count = 0;
    entries_.ForEach(
        [&count](const AssetId&, const Entry& entry) noexcept { count += entry.next ? 1u : 0u; });
    return count;
}

bool TextureRenderCache::HasReadyNext() const noexcept {
    bool ready = false;
    entries_.ForEach([&ready](const AssetId&, const Entry& entry) noexcept {
        ready = ready || (entry.next && IsPublishable(*entry.next));
    });
    return ready;
}

uint32 TextureRenderCache::HandleNotices(Span<const render::RenderNotice> notices) noexcept {
    uint32 changed = 0;
    for (const render::RenderNotice& notice : notices) {
        if (notice.kind != render::RenderNoticeKind::ResourceReady &&
            notice.kind != render::RenderNoticeKind::ResourceFailed) {
            continue;
        }

        const AssetId* texture = handles_.Find(HandleKey(notice.handle));
        Entry* entry = texture != nullptr ? entries_.Find(*texture) : nullptr;
        if (entry == nullptr) {
            continue;
        }

        const bool next = entry->next && entry->next->info.handle == notice.handle;
        TextureRenderInfo& info = next ? entry->next->info : entry->current.info;
        if (!(info.handle == notice.handle) || info.state != TextureRenderState::Uploading) {
            continue;
        }

        ++changed;
        if (notice.kind == render::RenderNoticeKind::ResourceReady) {
            info.state = TextureRenderState::Ready;
            continue;
        }

        // 첫 판의 handle은 그대로 둔다(그리면 typed 대체 — 마지막 Release가 Retire한다). 새 판은
        // 다음 Update가 handle과 함께 지운다.
        info.state = TextureRenderState::Failed;
        info.error = notice.error;
        if (next) {
            Log::Error(LogTextureRenderCache,
                       "The device texture for the new version of {Asset} could not be created: "
                       "{Error}; the current version stays",
                       *texture, ErrorCodeName(notice.error));
            continue;
        }

        Log::Warning(LogTextureRenderCache,
                     "Texture {Asset} device texture could not be created: {Error}", *texture,
                     ErrorCodeName(notice.error));
    }

    return changed;
}

bool TextureRenderCache::Find(AssetId texture, TextureRenderInfo& out) const noexcept {
    const Entry* entry = entries_.Find(texture);
    if (entry == nullptr) {
        return false;
    }

    out = entry->current.info;
    out.refreshing = static_cast<bool>(entry->next);
    out.refreshFailed = entry->nextFailed;
    return true;
}

Result<void> TextureRenderCache::WithPlatformData(AssetId texture, PlatformDataVisitor visit,
                                                  void* context) noexcept {
    const Entry* entry = entries_.Find(texture);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!entry->current.lease.IsValid()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return WithLeasedTexture(
        manager_, entry->current.lease,
        [&](const Texture& asset, CachePackageReader& reader, const TextureLightProfile*) noexcept {
            visit(context, asset.platformData, &ReadCachePackageBulk, &reader);
        });
}

void TextureRenderCache::Shutdown() noexcept {
    if (shutDown_) {
        return;
    }

    shutDown_ = true;
    // 모든 handle을 먼저 Retire하고, 그다음 항목을 지워 lease·티켓을 놓는다(RenderBase 6.5절).
    ReleaseRetired(RetiredCount());
    entries_.ForEach([this](const AssetId& texture, Entry& entry) noexcept {
        DropNext(texture, entry);
        RetireHandle(texture, entry.current);
    });
    entries_.Clear();
    handles_.Clear();
}

uint32 TextureRenderCache::CountIn(TextureRenderState state) const noexcept {
    uint32 count = 0;
    entries_.ForEach([state, &count](const AssetId&, const Entry& entry) noexcept {
        count += entry.current.info.state == state ? 1u : 0u;
    });
    return count;
}

uint32 TextureRenderCache::UsersOf(AssetId texture) const noexcept {
    const Entry* entry = entries_.Find(texture);
    return entry != nullptr ? entry->users : 0u;
}

} // namespace rocks
