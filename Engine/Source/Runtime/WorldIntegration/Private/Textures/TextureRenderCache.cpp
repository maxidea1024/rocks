#include <WorldIntegration/Textures/TextureRenderCache.h>

#include "LeasedTexture.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureLightProfile.h>
#include <TextureStreaming/StreamingTextureFromAsset.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogTextureRenderCache{"WorldIntegration.Textures"};

// 패키지 bulk reader 문맥이다(패키지는 With 범위 동안 산다).
struct CachePackageReader {
    const Package* package = nullptr;
};

Result<Span<const uint8>> ReadCachePackageBulk(void* context, const BulkDataRef& ref) noexcept {
    return static_cast<const CachePackageReader*>(context)->package->BulkBytes(ref);
}

} // namespace

bool ReadsAsFloat(const TextureRenderInfo& info) noexcept {
    const graphics::PixelShaderType type = graphics::SampledShaderType(info.format);
    return type == graphics::PixelShaderType::Float || type == graphics::PixelShaderType::None;
}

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
                                       render::RenderLane& lane, graphics::Device& device,
                                       WorkerScheduler* scheduler) noexcept
    : allocator_(allocator), manager_(manager), lane_(lane), device_(device),
      sizes_(allocator, device), mips_(*this), streamer_(allocator, scheduler, lane, device, mips_),
      entries_(allocator), handles_(allocator), retired_(allocator), stores_(allocator),
      reads_(allocator, lane) {
}

TextureRenderCache::~TextureRenderCache() noexcept {
    Shutdown();
}

Result<void> TextureRenderCache::Acquire(const RenderTargetRef& texture,
                                         TextureUserKind kind) noexcept {
    if (texture.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shutDown_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    const bool full = kind == TextureUserKind::Full;
    if (Entry* existing = entries_.Find(texture)) {
        ++existing->users;
        existing->fullUsers += full ? 1u : 0u;
        if (full && existing->fullUsers == 1) {
            UpdateFixedMips(*existing);
        }

        return Result<void>::Success();
    }

    if (texture.IsRuntime()) {
        auto opened = OpenRuntime(texture.runtime);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        ++opened.Value()->users;
        opened.Value()->fullUsers += full ? 1u : 0u;
        return Result<void>::Success();
    }

    Entry entry;
    entry.users = 1;
    entry.fullUsers = full ? 1u : 0u;
    entry.watch.Note(manager_, texture.asset);
    if (auto inserted = entries_.Insert(texture, Move(entry)); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    // 요청이 실패하면 callback은 등록되지 않으므로 항목(티켓)을 지워도 늦은 통지가 없다.
    if (auto requested = Request(texture.asset, entries_.Find(texture)->current); !requested) {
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
        allocator_, [this, texture, serial = version.serial](
                        Result<AssetLease> lease, const AssetDiagnostic& diagnostic) noexcept {
            OnReady(texture, serial, Move(lease), diagnostic.reported);
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    return manager_.OnReady(version.ticket, TaskLane::Game, Move(callback.Value()));
}

Result<void> TextureRenderCache::Release(const RenderTargetRef& texture,
                                         TextureUserKind kind) noexcept {
    Entry* entry = entries_.Find(texture);
    if (entry == nullptr || entry->users == 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const bool full = kind == TextureUserKind::Full;
    if ((full ? entry->fullUsers : entry->users - entry->fullUsers) == 0) {
        // 잡은 종류와 다른 종류로 놓았다. 사용자가 새어 텍스처가 메모리에 남는다.
        Log::Error(LogTextureRenderCache,
                   "Texture {Asset} was released as a {Kind} user but has no such user", texture,
                   full ? "full" : "streamed");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    entry->fullUsers -= full ? 1u : 0u;
    if (--entry->users != 0 || texture.IsRuntime()) {
        // 실행 중 render target의 내용은 저장소에 있는 동안 남는다. 지워졌으면 Update가 놓는다.
        if (full && entry->fullUsers == 0) {
            UpdateFixedMips(*entry);
        }

        return Result<void>::Success();
    }

    // handle Retire → lease·티켓 놓기 순서다(RenderBase 6.5절 — 항목 소멸이 lease를 놓는다).
    // 마지막 사용자이므로 나간 WriteTarget이 있어도 바로 놓는다.
    if (entry->next) {
        RetireHandle(texture, *entry->next);
    }

    RetireHandle(texture, entry->current);
    (void)entries_.Erase(texture);
    return Result<void>::Success();
}

void TextureRenderCache::OnReady(AssetId texture, uint64 serial, Result<AssetLease> lease,
                                 bool reported) noexcept {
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
    } else if (entry->target && entry->target->reload && entry->target->reload->serial == serial) {
        version = entry->target->reload.Get();
    }

    if (version == nullptr) {
        return;
    }

    if (!lease) {
        // 실패한 새 판은 다음 Update가 지운다(여기는 그 티켓의 callback 안이다).
        Fail(texture, *entry, *version, lease.Error(), render::CookedTextureIssue::None, "loaded",
             reported);
        return;
    }

    version->lease = Move(lease.Value());
}

void TextureRenderCache::StartNext(AssetId texture, Entry& entry) noexcept {
    // render target을 장치가 만들지 못한 것은 다시 읽어도 같다(5.2절 6 — ReconcileRenderTarget이
    // 원하는 값이 바뀔 때 다시 만든다). 남은 mip을 올리지 못한 것도 실패다(그 상태는 streamer가
    // 안다).
    const bool currentFailed = entry.current.info.state == TextureRenderState::Failed ||
                               streamer_.HasFixedFailed(entry.current.streamed);
    const bool failed = entry.target ? !entry.target->reload && entry.nextFailed
                                     : !entry.next && (entry.nextFailed || currentFailed);
    if (!entry.watch.NeedsRequest(manager_, texture, failed)) {
        return;
    }

    entry.watch.Note(manager_, texture);
    entry.nextFailed = false;
    if (entry.target) {
        // 만들고 있는 새 판에는 이미 쓴 내용이 있을 수 있어 버리지 않는다.
        RequestNewVersion(texture, entry, entry.target->reload);
        return;
    }

    DropNext(texture, entry);
    RequestNewVersion(texture, entry, entry.next);
}

void TextureRenderCache::RequestNewVersion(AssetId texture, Entry& entry,
                                           UniquePtr<Version>& slot) noexcept {
    // 자리에서 먼저 뗀다 — 놓는 티켓의 늦은 callback이 앞의 요청을 찾지 못하게.
    UniquePtr<Version> dropped = Move(slot);
    slot.Reset();
    auto made = UniquePtr<Version>::TryMake(allocator_);
    Result<void> requested = Result<void>::Success();
    if (!made) {
        requested = Result<void>::Failure(made.Error());
    } else {
        slot = Move(made.Value());
        requested = Request(texture, *slot);
    }

    if (!requested) {
        slot.Reset();
        entry.nextFailed = true;
        Log::Error(LogTextureRenderCache,
                   "The new version of texture {Asset} could not be requested: {Error}; the "
                   "current version stays",
                   texture, ErrorCodeName(requested.Error()));
    }
}

void TextureRenderCache::DropNext(const RenderTargetRef& texture, Entry& entry) noexcept {
    if (!entry.next) {
        return;
    }

    // 항목에서 먼저 뗀다 — 놓는 티켓의 늦은 callback이 이 판을 찾지 못하게.
    UniquePtr<Version> dropped = Move(entry.next);
    entry.next.Reset();
    Discard(texture, *dropped);
}

void TextureRenderCache::Discard(const RenderTargetRef& texture, Version& version) noexcept {
    if (!version.handedOut || version.info.handle.IsNull()) {
        RetireHandle(texture, version);
        return;
    }

    // 이 handle을 실은 packet이 아직 있을 수 있다. 바뀐 옛 판과 같은 때에 놓는다.
    Retired retired;
    retired.texture = texture;
    retired.version = Move(version);
    if (retired_.TryEnsureCapacity(retired_.Size() + 1)) {
        (void)retired_.TryPushBack(Move(retired));
        return;
    }

    Log::Error(LogTextureRenderCache,
               "A replaced version of render target {Asset} is released early (out of memory); "
               "writes of the last frame may be lost",
               texture);
    RetireHandle(texture, retired.version);
}

uint32 TextureRenderCache::Update(const TextureStreamerInput& streaming) noexcept {
    if (shutDown_) {
        return 0;
    }

    reads_.AdvanceFrame();
    uint32 processed = 0;
    const auto advance = [this, &processed](const RenderTargetRef& texture, Entry& entry,
                                            Version& version) noexcept {
        if (version.info.state == TextureRenderState::Loading && version.lease.IsValid()) {
            Upload(texture, entry, version);
            ++processed;
        }
    };
    bool isReleased = false;
    entries_.ForEach([&](const RenderTargetRef& texture, Entry& entry) noexcept {
        if (texture.IsRuntime()) {
            const bool isStored = RecordOf(texture.runtime) != nullptr;
            isReleased = isReleased || (!isStored && entry.users == 0);
        } else {
            StartNext(texture.asset, entry);
        }

        advance(texture, entry, entry.current);
        ApplyReload(texture, entry);
        if (entry.next) {
            advance(texture, entry, *entry.next);
            if (entry.next->info.state == TextureRenderState::Failed) {
                if (entry.target) {
                    NoteRenderTargetFailure(entry);
                } else {
                    entry.nextFailed = true;
                }

                DropNext(texture, entry);
            }
        }

        if (texture.IsRuntime()) {
            SyncRuntime(texture.runtime, entry);
        }

        if (entry.target) {
            // 실패는 안에서 적고 알린다.
            (void)ReconcileRenderTarget(texture, entry);
        }
    });
    while (isReleased) {
        isReleased = DropOneReleased();
    }

    TextureStreamerInput input = streaming;
    input.nonStreamingBytes += nonStreamingBytes_;
    streamer_.Tick(input);
    CollectChanges();
    return processed;
}

void TextureRenderCache::Upload(const RenderTargetRef& texture, Entry& entry,
                                Version& version) noexcept {
    RenderTargetAsset target;
    if (auto read = ReadRenderTargetAsset(version.lease, target); !read) {
        Fail(texture, entry, version, read.Error(), render::CookedTextureIssue::None, "uploaded");
        return;
    }

    if (target.isRenderTarget) {
        AdoptRenderTarget(texture, entry, version, target);
        return;
    }

    render::CookedTextureIssue issue = render::CookedTextureIssue::None;
    ErrorCode error = ErrorCode::None;
    auto opened = WithLeasedTexture(
        manager_, version.lease,
        [&](const Texture& asset, const Package& package,
            const TextureLightProfile* profile) noexcept {
            // UE와 같이 CPU Availability는 GPU에 쿠킹 mip을 두지 않는다(RenderBase 6.5절 — 그리는
            // 쪽이 Black2D로 대체한다).
            if (asset.availability == TextureAvailability::CPU) {
                version.info.state = TextureRenderState::CpuPlaceholder;
                return;
            }

            // sidecar의 mip은 여기서 읽지 않는다. 꼬리로 시작하고 streamer가 마저 올린다.
            const TexturePlatformData& data = asset.platformData;
            const uint32 streamedMips = StreamedMipsOf(asset, package);
            CachePackageReader reader{&package};
            PlatformTextureSource source(allocator_);
            const uint32 firstMip = streamedMips != 0
                                        ? streamedMips
                                        : streaming::TopMipsToSkip(asset, streamer_.GroupLevels());
            if (auto made = MakePlatformTextureSource(data, &ReadCachePackageBulk, &reader, source,
                                                      firstMip);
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

            // 꼬리도 스트리밍 텍스처의 메모리로 센다.
            upload.Value().desc.isStreamed = streamedMips != 0;

            const graphics::TextureDesc resident = upload.Value().desc;
            if (streamedMips != 0) {
                if (auto described =
                        DescribeStreaming(texture.asset, asset, package, version, resident, issue);
                    !described) {
                    error = described.Error();
                    return;
                }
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
            info.compression = asset.compressionSettings;
            info.swizzle = source.swizzle;
            info.width = data.sizeX;
            info.height = data.sizeY;
            info.depth =
                source.source.dimension == graphics::TextureDimension::Texture3D ? data.sizeZ : 1u;
            info.slices = source.source.slices;
            info.mips = data.numMips;
            info.baseMip = data.numMips - resident.mipLevels;
            const uint64 allocated = sizes_.BytesOf(resident);
            uint64 cooked = 0;
            for (uint32 mip = info.baseMip; mip < data.numMips; ++mip) {
                cooked += data.mips[mip].byteSize;
            }

            CountBytes(version, allocated != 0 ? allocated : cooked);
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

void TextureRenderCache::Fail(const RenderTargetRef& texture, const Entry& entry, Version& version,
                              ErrorCode error, render::CookedTextureIssue issue, const char* reason,
                              bool reported) noexcept {
    RetireHandle(texture, version);
    version.info.state = TextureRenderState::Failed;
    version.info.error = error;
    version.info.issue = issue;
    if (reported) {
        Log::Info(LogTextureRenderCache, "Texture {Asset} could not be {Reason}: {Error}", texture,
                  StringView(reason), ErrorCodeName(error));
        return;
    }

    if (&version != &entry.current) {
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

void TextureRenderCache::RetireHandle(const RenderTargetRef& texture, Version& version) noexcept {
    // 등록을 먼저 지운다. 진행 중인 전송은 회수된 handle을 바꾸지 않는다.
    RemoveStreaming(version);
    CountBytes(version, 0);
    if (version.info.handle.IsNull()) {
        return;
    }

    // 놓은 handle은 읽을 수 없다. 쌓아 둔 읽기를 먼저 올린다.
    reads_.PostReadsOf(version.info.handle);
    (void)handles_.Erase(HandleKey(version.info.handle));
    if (auto retired = lane_.Retire(version.info.handle); !retired) {
        Log::Warning(LogTextureRenderCache, "Texture {Asset} handle could not be retired: {Error}",
                     texture, ErrorCodeName(retired.Error()));
    }

    version.info.handle = render::RenderHandle{};
}

bool TextureRenderCache::IsPublishable(const Entry& entry) const noexcept {
    if (!entry.next) {
        return false;
    }

    // Uploading은 옮기지 않는다 — 이미 보이는 텍스처가 대체 그림으로 바뀌는 프레임이 생긴다.
    // 스트리밍하는 판은 옛 판만큼 올라온 뒤에 옮긴다. 꼬리에서 옮기면 저장할 때마다 흐려졌다
    // 선명해진다.
    const Version& next = *entry.next;
    if (next.info.state == TextureRenderState::CpuPlaceholder) {
        return true;
    }

    // 고정 목표가 없는 것은 옛 판이 보일 mip을 갖지 못했을 때다.
    return next.info.state == TextureRenderState::Ready &&
           (next.streamed.IsNull() || streamer_.HasReachedFixedMips(next.streamed) ||
            (streamer_.IsEnabled() && next.fixedMips == 0));
}

uint32 TextureRenderCache::PublishNext(Array<AssetId>& changed,
                                       Array<RuntimeRenderTargetId>& changedTargets) noexcept {
    entries_.ForEach([&](const RenderTargetRef& texture, Entry& entry) noexcept {
        const bool publishable = IsPublishable(entry);
        if (!publishable && !entry.grown) {
            return;
        }

        if (!retired_.TryEnsureCapacity(retired_.Size() + 1) ||
            !(texture.IsRuntime() ? changedTargets.TryPushBack(texture.runtime).IsOk()
                                  : changed.TryPushBack(texture.asset).IsOk())) {
            Log::Error(LogTextureRenderCache,
                       "The change of texture {Asset} could not be shown (out of memory); it is "
                       "tried again next frame",
                       texture);
            return;
        }

        entry.grown = false;
        if (!publishable) {
            return;
        }

        // 옛 판은 놓을 때까지 지금의 mip 그대로 보인다. 등록을 지워도 handle은 산다. 그동안의
        // 바이트는 세지 않는다. 세면 저장할 때마다 풀이 잠깐 줄어 다른 텍스처가 내려간다.
        const bool shown = IsStreamedReady(entry.current);
        // 옛 등록이 있을 때 옮겨야 새 판이 자기 계산을 거둘 때까지 옛 판의 결정을 따른다.
        streamer_.MakePrimary(entry.next->streamed);
        RemoveStreaming(entry.current);
        CountBytes(entry.current, 0);
        Retired retired;
        retired.texture = texture;
        retired.version = Move(entry.current);
        (void)retired_.TryPushBack(Move(retired));
        entry.current = Move(*entry.next);
        entry.next.Reset();
        entry.current.shownStreamed = entry.current.shownStreamed || shown;
        UpdateFixedMips(entry);
    });
    const uint32 unreported = UnreportedRetired();
    reportedRetired_ = RetiredCount();
    return unreported;
}

void TextureRenderCache::ReleaseRetired(uint32 count) noexcept {
    const usize released = count < retired_.Size() ? count : retired_.Size();
    for (usize index = 0; index < released; ++index) {
        RetireHandle(retired_[index].texture, retired_[index].version);
    }

    // 지우면서 lease를 놓는다.
    (void)retired_.TryRemoveAt(0, released);
    const uint32 removed = static_cast<uint32>(released);
    reportedRetired_ -= removed < reportedRetired_ ? removed : reportedRetired_;
}

uint32 TextureRenderCache::NextCount() const noexcept {
    uint32 count = 0;
    entries_.ForEach([&count](const RenderTargetRef&, const Entry& entry) noexcept {
        count += entry.next || (entry.target && entry.target->reload) ? 1u : 0u;
    });
    return count;
}

bool TextureRenderCache::IsRefreshing(const Entry& entry) noexcept {
    if (entry.target && (entry.target->reload || entry.target->assetPending)) {
        return true;
    }

    return entry.next && entry.next->fromAsset;
}

uint32 TextureRenderCache::RefreshingCount() const noexcept {
    uint32 count = 0;
    entries_.ForEach([&count](const RenderTargetRef&, const Entry& entry) noexcept {
        count += IsRefreshing(entry) ? 1u : 0u;
    });
    return count;
}

bool TextureRenderCache::HasReadyNext() const noexcept {
    bool ready = false;
    entries_.ForEach([this, &ready](const RenderTargetRef&, const Entry& entry) noexcept {
        ready = ready || entry.grown || IsPublishable(entry);
    });
    return ready;
}

uint32 TextureRenderCache::HandleNotices(Span<const render::RenderNotice> notices) noexcept {
    reads_.HandleNotices(notices);
    uint32 changed = 0;
    for (const render::RenderNotice& notice : notices) {
        if (notice.kind != render::RenderNoticeKind::ResourceReady &&
            notice.kind != render::RenderNoticeKind::ResourceFailed) {
            continue;
        }

        const RenderTargetRef* texture = handles_.Find(HandleKey(notice.handle));
        Entry* entry = texture != nullptr ? entries_.Find(*texture) : nullptr;
        if (entry == nullptr) {
            continue;
        }

        const bool next = entry->next && entry->next->info.handle == notice.handle;
        Version& version = next ? *entry->next : entry->current;
        TextureRenderInfo& info = version.info;
        if (!(info.handle == notice.handle) || info.state != TextureRenderState::Uploading) {
            continue;
        }

        ++changed;
        ErrorCode error = notice.error;
        if (notice.kind == render::RenderNoticeKind::ResourceReady) {
            info.state = TextureRenderState::Ready;
            auto registered = RegisterStreaming(*entry, version);
            if (registered) {
                continue;
            }

            // 남은 mip을 올릴 수 없다. 꼬리만으로 조용히 그리지 않는다. 꼬리는 handle을 회수할
            // 때까지 메모리를 쓴다.
            error = registered.Error();
        } else {
            CountBytes(version, 0);
        }

        // 첫 판의 handle은 그대로 둔다(그리면 typed 대체 — 마지막 Release가 Retire한다). 새 판은
        // 다음 Update가 handle과 함께 지운다.
        info.state = TextureRenderState::Failed;
        info.error = error;
        if (info.isRenderTarget) {
            LogRenderTargetFailure(*texture, version.target, error);
            continue;
        }

        if (next) {
            Log::Error(LogTextureRenderCache,
                       "The device texture for the new version of {Asset} could not be created: "
                       "{Error}; the current version stays",
                       *texture, ErrorCodeName(error));
            continue;
        }

        Log::Warning(LogTextureRenderCache,
                     "Texture {Asset} device texture could not be created: {Error}", *texture,
                     ErrorCodeName(error));
    }

    return changed;
}

bool TextureRenderCache::Find(const RenderTargetRef& texture, TextureRenderInfo& out,
                              TextureUserKind kind) const noexcept {
    const Entry* entry = entries_.Find(texture);
    if (entry == nullptr) {
        return false;
    }

    // mip을 스트리밍하는 것은 에셋뿐이다.
    out = InfoOf(entry->current, kind);
    out.settledRevision = streamer_.SettledRevisionOf(texture.asset);
    out.contentRevision = entry->contentRevision;
    out.refreshing = IsRefreshing(*entry);
    out.refreshFailed =
        entry->nextFailed ||
        (entry->target && entry->target->failure != ErrorCode::None &&
         entry->target->assetMissing && entry->current.info.state != TextureRenderState::Failed);
    return true;
}

void TextureRenderCache::Shutdown() noexcept {
    if (shutDown_) {
        return;
    }

    shutDown_ = true;
    // 전송이 handle과 sidecar를 놓은 뒤에 나머지를 놓는다.
    streamer_.Shutdown();
    reads_.Shutdown();
    // 모든 handle을 먼저 Retire하고, 그다음 항목을 지워 lease·티켓을 놓는다(RenderBase 6.5절).
    ReleaseRetired(RetiredCount());
    entries_.ForEach([this](const RenderTargetRef& texture, Entry& entry) noexcept {
        if (entry.next) {
            RetireHandle(texture, *entry.next);
        }

        RetireHandle(texture, entry.current);
    });
    entries_.Clear();
    handles_.Clear();
    stores_.Clear();
}

uint32 TextureRenderCache::CountIn(TextureRenderState state) const noexcept {
    uint32 count = 0;
    entries_.ForEach([this, state, &count](const RenderTargetRef&, const Entry& entry) noexcept {
        const TextureUserKind kind =
            entry.fullUsers != 0 ? TextureUserKind::Full : TextureUserKind::Streamed;
        count += InfoOf(entry.current, kind).state == state ? 1u : 0u;
    });
    return count;
}

uint32 TextureRenderCache::UsersOf(const RenderTargetRef& texture) const noexcept {
    const Entry* entry = entries_.Find(texture);
    return entry != nullptr ? entry->users : 0u;
}

} // namespace rocks
