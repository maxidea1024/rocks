#include "LeasedTexture.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TextureStreaming/StreamingTextureFromAsset.h>
#include <WorldIntegration/Streaming/StreamedBulkRenderStreamSource.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// 큰 mip을 sidecar에 둔 텍스처의 등록, 사용자에게 보일 상태, mip 읽기다
// (Docs/Design/TextureStreaming 5.7.3절).
namespace rocks {

namespace {

// mip의 가장 긴 변이다(texel).
uint32 MipExtent(const TextureRenderInfo& texture, uint32 mip) noexcept {
    return math::Max(math::Max(math::Max(texture.width, texture.height), texture.depth) >> mip, 1u);
}

// 읽지 않은 mip까지 쿠킹 값의 크기와 byte 수를 본다. 꼬리의 업로드 검사(CheckCookedTexture)는
// 꼬리만 본다. 여기서 거르지 않으면, 데이터가 식보다 긴 mip은 앞부분만 읽어 틀린 그림이 된다.
// 해시는 파일의 내용만 보므로 이것을 알지 못한다. full은 모든 mip이 있는 장치 텍스처의 설명이다.
render::CookedTextureIssue CheckStreamedMips(const TexturePlatformData& data,
                                             const graphics::TextureDesc& full) noexcept {
    const bool isVolume = data.dimension == TextureDimension::Volume;
    for (uint32 level = 0; level < data.numMips; ++level) {
        const TextureMipData& mip = data.mips[level];
        const bool hasExtent = mip.sizeX == graphics::MipExtent(full.width, level) &&
                               mip.sizeY == graphics::MipExtent(full.height, level) &&
                               (!isVolume || mip.sizeZ == graphics::MipExtent(full.depth, level));
        if (!hasExtent) {
            return render::CookedTextureIssue::MipExtent;
        }

        if (mip.byteSize != graphics::TextureMipBytes(full, level)) {
            return render::CookedTextureIssue::MipByteSize;
        }
    }

    return render::CookedTextureIssue::None;
}

// 쿠킹 바이트로 채운 mipBytes를 장치가 할당하는 크기로 바꾼다. describe(첫 mip)는 그 mip부터 가진
// 텍스처의 설정이다. 장치가 답하지 못한 mip 수는 앞의 크기에 쿠킹 바이트만 더한다: 아무것도 답하지
// 못하는 장치에서는 모두 쿠킹 바이트 그대로다.
template <class Describe>
void UseAllocatedSizes(TextureAllocationSizes& sizes, const Describe& describe,
                       streaming::StreamingTextureDesc& plan) noexcept {
    const uint32 tail = plan.residentTailMips;
    uint64 cookedBefore = plan.BytesFor(tail);
    uint64 bytesBefore = 0;
    for (uint32 mips = tail; mips <= plan.mipCount; ++mips) {
        const uint64 cooked = plan.BytesFor(mips);
        uint64 bytes = sizes.BytesOf(describe(plan.mipCount - mips));
        if (bytes == 0) {
            bytes = mips == tail ? cooked : bytesBefore + (cooked - cookedBefore);
        }

        // 계획은 mip이 늘 때 바이트가 줄지 않는다고 본다.
        bytes = math::Max(bytes, bytesBefore);
        plan.mipBytes[mips - 1] = bytes;
        cookedBefore = cooked;
        bytesBefore = bytes;
    }

    // 꼬리보다 적은 mip 수는 쓰이지 않는다. 커지기만 한다는 규칙만 지킨다.
    for (uint32 mips = 1; mips < tail; ++mips) {
        plan.mipBytes[mips - 1] = math::Min(plan.BytesFor(mips), plan.BytesFor(tail));
    }
}

} // namespace

// ---- 등록 ----

uint32 TextureRenderCache::StreamedMipsOf(const Texture& asset, const Package& package) noexcept {
    const TexturePlatformData& data = asset.platformData;
    const uint32 optional = data.streaming.numOptionalMips;
    if (data.mips.Size() != data.numMips || data.residentTailMips >= data.numMips) {
        return 0;
    }

    // 쿠킹은 선택이 아닌 스트리밍 mip을 모두 같은 곳에 둔다.
    const uint32 streamed = data.numMips - data.residentTailMips;
    if (optional == streamed) {
        // 꼬리 말고는 모두 선택이면, 선택 파일이 있을 때만 올릴 것이 있다.
        return package.OptionalPayload() == OptionalPayloadState::Available ? streamed : 0;
    }

    const bool sidecar =
        optional < streamed && IsStreamingSidecar(package, data.mips[optional].bulk);
    return sidecar ? streamed : 0;
}

Result<void> TextureRenderCache::DescribeStreaming(AssetId texture, const Texture& asset,
                                                   const Package& package, Version& version,
                                                   const graphics::TextureDesc& tail,
                                                   render::CookedTextureIssue& issue) noexcept {
    const TexturePlatformData& data = asset.platformData;
    graphics::TextureDesc full = tail;
    full.width = data.sizeX;
    full.height = data.sizeY;
    full.depth = data.dimension == TextureDimension::Volume ? data.sizeZ : tail.depth;
    full.mipLevels = data.numMips;
    issue = CheckStreamedMips(data, full);
    if (issue != render::CookedTextureIssue::None) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const auto describe = [&](uint32 firstMip) noexcept {
        const TextureMipData& top = data.mips[firstMip];
        graphics::TextureDesc desc = full;
        desc.width = top.sizeX;
        desc.height = top.sizeY;
        desc.depth = data.dimension == TextureDimension::Volume ? top.sizeZ : full.depth;
        desc.mipLevels = data.numMips - firstMip;
        return desc;
    };
    // 꼬리는 작아서 한도에 걸리지 않는다. 필수 mip을 다 올렸을 때의 크기를 지금 본다.
    const uint32 optional = data.streaming.numOptionalMips;
    if (!graphics::CheckTextureLimits(device_.Caps(), describe(optional))) {
        issue = render::CookedTextureIssue::DeviceLimit;
        return Result<void>::Failure(ErrorCode::UnsupportedCapability);
    }

    // 선택 mip은 파일이 있고 장치가 그 크기를 만들 수 있을 때만 올린다. 아니면 필수 mip까지 쓴다.
    streaming::StreamingTextureOptions options;
    options.revision = version.serial;
    options.optionalMipsAvailable = package.OptionalPayload() == OptionalPayloadState::Available &&
                                    graphics::CheckTextureLimits(device_.Caps(), full).IsOk();
    auto plan = streaming::MakeStreamingTextureDesc(asset, options);
    if (!plan) {
        return Result<void>::Failure(plan.Error());
    }

    auto pending = UniquePtr<StreamedTextureDesc>::TryMake(allocator_);
    if (!pending) {
        return Result<void>::Failure(pending.Error());
    }

    StreamedTextureDesc& desc = *pending.Value();
    desc.asset = texture;
    desc.handle = version.info.handle;
    desc.fullDesc = full;
    desc.plan = plan.Value();
    desc.group = streaming::MakeTextureGroupLimits(data.streaming);
    UseAllocatedSizes(sizes_, describe, desc.plan);
    desc.residentMips = tail.mipLevels;
    version.pending = Move(pending.Value());
    return Result<void>::Success();
}

Result<void> TextureRenderCache::RegisterStreaming(const Entry& entry, Version& version) noexcept {
    if (!version.pending) {
        return Result<void>::Success();
    }

    const UniquePtr<StreamedTextureDesc> desc = Move(version.pending);
    version.pending.Reset();
    // 새 판은 바꿀 때(PublishNext) 사용 기록을 잇는다.
    desc->primary = &version == &entry.current;
    desc->fixedMips = FixedMipsOf(entry, version);
    auto added = streamer_.Add(*desc);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    version.streamed = added.Value();
    version.fixedMips = desc->fixedMips;
    version.enabledChanges = streamer_.EnabledChanges();
    version.shownStreamed = IsStreamedReady(version);
    // 이제 streamer가 센다.
    CountBytes(version, 0);
    return Result<void>::Success();
}

void TextureRenderCache::RemoveStreaming(Version& version) noexcept {
    version.pending.Reset();
    if (!version.streamed.IsNull()) {
        version.info.baseMip = version.info.mips - streamer_.ResidentMips(version.streamed);
        streamer_.Remove(version.streamed);
        version.streamed = {};
    }
}

void TextureRenderCache::CountBytes(Version& version, uint64 bytes) noexcept {
    nonStreamingBytes_ += bytes;
    nonStreamingBytes_ -= version.countedBytes;
    version.countedBytes = bytes;
}

// ---- 목표와 상태 ----

uint32 TextureRenderCache::ResidentMipsOf(const Version& version) const noexcept {
    const TextureRenderInfo& info = version.info;
    if (!version.streamed.IsNull()) {
        return streamer_.ResidentMips(version.streamed);
    }

    return info.state == TextureRenderState::Ready ? info.mips - info.baseMip : 0;
}

uint32 TextureRenderCache::FixedMipsOf(const Entry& entry, const Version& version) const noexcept {
    // 올릴 수 없는 선택 mip은 streamer가 뺀다.
    if (entry.fullUsers != 0) {
        return version.info.mips;
    }

    const uint32 resident =
        &version == entry.next.Get() ? ResidentMipsOf(entry.current) : uint32{0};
    if (resident == 0) {
        return 0;
    }

    // 지금 화면에 있는 mip보다 작지 않은 mip까지 채운다. mip 수로 견주면 mip을 만들지 않던
    // 텍스처(mip 하나)를 mip이 있게 다시 저장했을 때 1×1만으로 채운 것이 된다.
    const TextureRenderInfo& shown = entry.current.info;
    const uint32 needed = MipExtent(shown, shown.mips - resident);
    uint32 mips = 1;
    while (mips < version.info.mips && MipExtent(version.info, version.info.mips - mips) < needed) {
        ++mips;
    }

    return mips;
}

void TextureRenderCache::UpdateFixedMips(Entry& entry) noexcept {
    const auto update = [this, &entry](Version& version) noexcept {
        if (!version.streamed.IsNull()) {
            version.fixedMips = FixedMipsOf(entry, version);
            streamer_.SetFixedMips(version.streamed, version.fixedMips);
        }
    };
    update(entry.current);
    if (entry.next) {
        update(*entry.next);
    }
}

bool TextureRenderCache::IsStreamedReady(const Version& version) const noexcept {
    if (version.info.state != TextureRenderState::Ready) {
        return false;
    }

    // 꺼져 있으면 필수 mip을 모두 기다린다. 더 올릴 수 없으면 지금 있는 mip으로 그린다. 등록한 뒤
    // 한 번이라도 켜져 있었으면 그때 이미 보였다.
    return version.streamed.IsNull() || version.shownStreamed || streamer_.IsEnabled() ||
           version.enabledChanges != streamer_.EnabledChanges() ||
           streamer_.KeptMips(version.streamed) >= streamer_.RequiredMips(version.streamed) ||
           streamer_.HasFixedFailed(version.streamed);
}

TextureRenderInfo TextureRenderCache::InfoOf(const Version& version,
                                             TextureUserKind kind) const noexcept {
    TextureRenderInfo info = version.info;
    if (version.streamed.IsNull()) {
        return info;
    }

    info.baseMip = info.mips - streamer_.ResidentMips(version.streamed);
    if (kind == TextureUserKind::Streamed) {
        info.state =
            IsStreamedReady(version) ? TextureRenderState::Ready : TextureRenderState::Uploading;
        return info;
    }

    // Full 사용자는 mip 수를 적어 두므로, 더 올라올 것이 있는 동안에는 Ready를 주지 않는다. 읽을 수
    // 있는 선택 mip도 기다린다. 전에 읽지 못한 것을 다시 올리는 동안에는 준 Ready를 거두지 않는다.
    // 거두면 보이던 그림이 깜빡인다. 곧 내려갈 mip은 세지 않는다.
    if (streamer_.HasAllMips(version.streamed) ||
        (version.readyMips != 0 && streamer_.KeptMips(version.streamed) >= version.readyMips)) {
        return info;
    }

    const bool failed = streamer_.HasFixedFailed(version.streamed);
    info.state = failed ? TextureRenderState::Failed : TextureRenderState::Uploading;
    info.error = failed ? version.streamError : ErrorCode::None;
    return info;
}

TexturePinStatus TextureRenderCache::PinStatus(TexturePinId pin) const noexcept {
    TexturePinStatus status = streamer_.PinStatus(pin);
    const TexturePinDesc* desc = streamer_.FindPin(pin);
    const Entry* entry = desc != nullptr ? entries_.Find(desc->texture) : nullptr;
    // 등록한 텍스처는 streamer가 답한다.
    if (entry == nullptr || !entry->current.streamed.IsNull()) {
        return status;
    }

    const TextureRenderInfo& info = entry->current.info;
    if (info.state == TextureRenderState::Ready) {
        status.state = TexturePinState::Ready;
        status.mips = math::Min(desc->mips, info.mips - info.baseMip);
    } else if (info.state == TextureRenderState::Failed ||
               info.state == TextureRenderState::CpuPlaceholder) {
        status.state = TexturePinState::Failed;
    }

    return status;
}

void TextureRenderCache::CollectChanges() noexcept {
    for (const StreamedTextureChange& change : streamer_.Changes()) {
        Entry* entry = entries_.Find(change.asset);
        if (entry == nullptr) {
            continue;
        }

        const bool next = entry->next && entry->next->streamed == change.texture;
        Version& version = next ? *entry->next : entry->current;
        if (version.streamed != change.texture) {
            continue;
        }

        if (change.error != ErrorCode::None) {
            // 까닭은 streamer가 로그에 적었다.
            version.streamError = change.error;
            if (next && streamer_.HasFixedFailed(version.streamed)) {
                // 새 판을 옛 판만큼 채우지 못했다. 다음 Update가 지운다.
                Fail(change.asset, *entry, version, change.error, render::CookedTextureIssue::None,
                     "streamed");
                continue;
            }
        }

        version.shownStreamed = IsStreamedReady(version);
        if (streamer_.HasFixedFailed(version.streamed)) {
            version.fullFailed = true;
        } else if (streamer_.HasAllMips(version.streamed)) {
            // Failed나 더 적은 mip의 Ready를 보고 멈춘 Full 사용자에게 알린다. 실패를 잊고 다시
            // 올린 때다. handle이 그대로라 쓰는 쪽은 모른다.
            const uint32 resident = streamer_.ResidentMips(version.streamed);
            entry->grown = entry->grown || version.fullFailed ||
                           (version.readyMips != 0 && version.readyMips != resident);
            version.fullFailed = false;
            version.readyMips = resident;
        }

        // 새 판을 채우는 동안 옛 판이 올라갔으면 새 판도 그만큼 채운 뒤 바꾼다.
        if (!next && entry->next && !entry->next->streamed.IsNull()) {
            Version& filling = *entry->next;
            const uint32 mips = FixedMipsOf(*entry, filling);
            if (mips > filling.fixedMips) {
                filling.fixedMips = mips;
                streamer_.SetFixedMips(filling.streamed, mips);
            }
        }
    }
}

// ---- mip 읽기 ----

Result<render::RenderStreamSource*>
TextureRenderCache::MipProvider::OpenMips(AssetId asset, render::RenderHandle texture,
                                          uint32 firstMip, uint32 mipCount) noexcept {
    using Opened = Result<render::RenderStreamSource*>;
    using Source = StreamedBulkRenderStreamSource;
    const Entry* entry = cache_.entries_.Find(asset);
    if (entry == nullptr) {
        return Opened::Failure(ErrorCode::NotFound);
    }

    const bool next = entry->next && entry->next->info.handle == texture;
    const Version& version = next ? *entry->next : entry->current;
    if (!(version.info.handle == texture)) {
        return Opened::Failure(ErrorCode::NotFound);
    }

    // 조각 번호가 mip 번호다. 읽지 않을 mip은 0바이트로 두면 열지 않는다.
    Array<Source::Part> parts(cache_.allocator_);
    Result<void> listed = Result<void>::Success();
    auto opened = WithLeasedTexture(
        cache_.manager_, version.lease,
        [&](const Texture& value, const Package&, const TextureLightProfile*) noexcept {
            const Array<TextureMipData>& mips = value.platformData.mips;
            if (firstMip >= mips.Size() || mipCount > mips.Size() - firstMip) {
                listed = Result<void>::Failure(ErrorCode::NotFound);
                return;
            }

            listed = parts.TryResize(firstMip + mipCount);
            for (uint32 mip = firstMip; listed && mip < firstMip + mipCount; ++mip) {
                parts[mip] = {mips[mip].bulk, mips[mip].byteSize};
            }
        });
    if (!opened || !listed) {
        return Opened::Failure(!opened ? opened.Error() : listed.Error());
    }

    auto source = Source::Create(cache_.allocator_, cache_.manager_, version.lease, parts.View());
    return source ? Opened::Success(source.Value()) : Opened::Failure(source.Error());
}

Result<void> TextureRenderCache::WithPlatformData(AssetId texture, TexturePlatformDataVisitor visit,
                                                  void* context) noexcept {
    const Entry* entry = entries_.Find(texture);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const AssetLease& lease = !entry->current.lease.IsValid() && entry->target
                                  ? entry->target->lease
                                  : entry->current.lease;
    if (!lease.IsValid()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return VisitTexturePlatformData(allocator_, manager_, lease, visit, context);
}

} // namespace rocks
