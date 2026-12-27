#include "LevelLoaderLighting.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <World/WorldTypes.h>
#include <WorldBody/WorldBody.h>

namespace rocks::level_detail {

namespace {

constexpr LogCategory LogLevelLoaderLighting{"LevelAssets"};

} // namespace

LevelLoaderLighting::LevelLoaderLighting(Allocator& allocator) noexcept
    : allocator_(allocator), bulk_(allocator), textures_(allocator), buffer_(allocator),
      decoded_(allocator) {
}

Result<void> LevelLoaderLighting::Open(AssetId asset, const LevelAsset& level,
                                       int32 cell) noexcept {
    const StreamingCellRecord* record =
        cell == NoStreamingCell ? nullptr : &level.streamingCells[static_cast<usize>(cell)];
    const BulkDataRef& part = record != nullptr ? record->lightingPart : level.lightingPart;
    if (part.IsEmpty()) {
        return Result<void>::Success();
    }

    asset_ = asset;
    cell_ = cell;
    part_ = part;
    codec_ = record != nullptr ? record->lightingCodec : level.lightingCodec;
    rawBytes_ = record != nullptr ? record->lightingRawBytes : level.lightingRawBytes;
    // 셀 몫이 가리키는 bulk는 고운 벽돌을 이은 것 하나뿐이다(벽돌이 없는 셀은 없다).
    if (record == nullptr) {
        if (auto copied = bulk_.TryAppend(level.lightingBulk.View()); !copied) {
            return copied;
        }
    } else if (!record->lightingVolume.IsEmpty()) {
        if (auto pushed = bulk_.TryPushBack(record->lightingVolume); !pushed) {
            return pushed;
        }
    }

    const Array<SoftObjectRef<>>& textures =
        record != nullptr ? record->lightingTextures : level.lightingTextures;
    if (auto reserved = textures_.TryReserve(textures.Size()); !reserved) {
        return reserved;
    }

    for (const SoftObjectRef<>& texture : textures) {
        Texture entry;
        entry.asset = texture.asset;
        (void)textures_.TryPushBack(Move(entry));
    }

    active_ = true;
    return Result<void>::Success();
}

void LevelLoaderLighting::Drop(StringView step, ErrorCode error) noexcept {
    if (!active_) {
        return;
    }

    if (cell_ == NoStreamingCell) {
        Log::Warning(LogLevelLoaderLighting,
                     "Baked lighting of level {Level} could not be {Step} ({Error}); the level is "
                     "drawn unbuilt",
                     asset_.value, step, ErrorCodeName(error));
    } else {
        Log::Warning(LogLevelLoaderLighting,
                     "Baked lighting of streaming cell {Cell} of level {Level} could not be {Step} "
                     "({Error}); the cell is adopted without lightmaps",
                     cell_, asset_.value, step, ErrorCodeName(error));
    }

    Release();
}

void LevelLoaderLighting::Release() noexcept {
    // Decode가 돌고 있을 수 있어 그 칸과 buffer_는 두고, 결과는 Take가 active_를 보고 버린다.
    active_ = false;
    CancelRead();
    ReleaseTextures();
}

void LevelLoaderLighting::ReleaseTextures() noexcept {
    for (Texture& texture : textures_) {
        texture.ticket = LoadTicket();
        texture.lease = AssetLease();
        texture.waiting = false;
    }

    waiting_ = 0;
}

void LevelLoaderLighting::RequestTexture(AssetManager& manager, usize index, LoadPriority priority,
                                         AssetReadyCallback&& ready) noexcept {
    if (!active_ || volumeOnly_) {
        return;
    }

    Texture& texture = textures_[index];
    texture.waiting = true;
    ++waiting_;
    AssetRequest request;
    request.id = texture.asset;
    request.priority = priority;
    auto ticket = manager.RequestAsset(request);
    if (!ticket) {
        FinishTexture(index, Result<AssetLease>::Failure(ticket.Error()));
        return;
    }

    texture.ticket = Move(ticket.Value());
    if (!ready) {
        return;
    }

    // 등록이 실패하면 callback은 오지 않는다.
    if (auto registered = manager.OnReady(texture.ticket, TaskLane::Game, Move(ready));
        !registered) {
        FinishTexture(index, Result<AssetLease>::Failure(registered.Error()));
    }
}

void LevelLoaderLighting::FinishTexture(usize index, Result<AssetLease> lease) noexcept {
    if (!active_ || index >= textures_.Size() || !textures_[index].waiting) {
        return;
    }

    Texture& texture = textures_[index];
    texture.ticket = LoadTicket();
    texture.waiting = false;
    --waiting_;
    if (lease) {
        texture.lease = Move(lease.Value());
        return;
    }

    if (cell_ == NoStreamingCell) {
        Log::Warning(LogLevelLoaderLighting,
                     "Lightmap texture {Texture} of level {Level} could not be loaded ({Error}); "
                     "the level is drawn unbuilt",
                     texture.asset.value, asset_.value, ErrorCodeName(lease.Error()));
    } else {
        Log::Warning(LogLevelLoaderLighting,
                     "Lightmap texture {Texture} of streaming cell {Cell} of level {Level} could "
                     "not be loaded ({Error}); the cell is adopted without lightmaps",
                     texture.asset.value, cell_, asset_.value, ErrorCodeName(lease.Error()));
    }

    if (cell_ == NoStreamingCell || bulk_.IsEmpty()) {
        Release();
        return;
    }

    ReleaseTextures();
    volumeOnly_ = true;
}

void LevelLoaderLighting::BlockTextures(AssetManager& manager, LoadPriority priority,
                                        const char* site) noexcept {
    for (usize index = 0; index < textures_.Size(); ++index) {
        if (!textures_[index].waiting) {
            continue;
        }

        AssetRequest request;
        request.id = textures_[index].asset;
        request.priority = priority;
        // 기다리는 동안 이 텍스처의 준비 callback이 먼저 올 수 있다. FinishTexture가 거른다.
        FinishTexture(index, manager.LoadBlocking(request, site));
    }
}

void LevelLoaderLighting::StartRead(AssetManager& manager, const AssetLease& lease,
                                    ObjectHandle package, LoadPriority priority) noexcept {
    if (!active_) {
        return;
    }

    constexpr StringView Step = "read";
    auto streamed = manager.OpenStreamedBulk(lease, part_);
    if (streamed) {
        streamed_ = Move(streamed.Value());
        if (auto sized = buffer_.TryResize(static_cast<usize>(streamed_.Bytes())); !sized) {
            Drop(Step, sized.Error());
            return;
        }

        auto read = streamed_.Read(0, Span<uint8>(buffer_.Data(), buffer_.Size()),
                                   ReadPriorityOf(priority), &CompleteReadMark, &mark_);
        if (!read) {
            Drop(Step, read.Error());
            return;
        }

        read_ = Move(read.Value());
        return;
    }

    if (streamed.Error() != ErrorCode::Unsupported) {
        Drop(Step, streamed.Error());
        return;
    }

    // 패키지 안 bulk다. lease가 상주를 쥐는 동안 span이 바뀌지 않는다.
    ErrorCode error = ErrorCode::None;
    auto opened = manager.With(lease, [&](ObjectHandle) noexcept {
        ObjectRegistry& registry = manager.Registry();
        auto owner = registry.Resolve<Package>(registry.OwnerAccess(), package);
        if (!owner) {
            error = owner.Error();
            return;
        }

        auto value = owner.Value().Get();
        if (!value) {
            error = value.Error();
            return;
        }

        auto bytes = value.Value()->BulkBytes(part_);
        if (!bytes) {
            error = bytes.Error();
            return;
        }

        stored_ = bytes.Value();
    });
    if (!opened || error != ErrorCode::None) {
        Drop(Step, opened ? error : opened.Error());
    }
}

void LevelLoaderLighting::WaitRead() noexcept {
    if (read_.IsValid()) {
        mark_.WaitDone();
    }
}

void LevelLoaderLighting::CancelRead() noexcept {
    if (IsReading()) {
        read_.Cancel();
    }
}

Result<void> LevelLoaderLighting::SetPriority(AssetManager& manager,
                                              LoadPriority priority) noexcept {
    // 끝났거나 시작한 읽기에는 효과가 없다.
    read_.SetPriority(ReadPriorityOf(priority));
    for (const Texture& texture : textures_) {
        if (!texture.waiting) {
            continue;
        }

        if (auto changed = manager.SetPriority(texture.ticket, priority); !changed) {
            return changed;
        }
    }

    return Result<void>::Success();
}

void LevelLoaderLighting::BeginDecode() noexcept {
    if (!active_) {
        return;
    }

    if (read_.IsValid()) {
        if (mark_.error != ErrorCode::None) {
            Drop("read", mark_.error);
            return;
        }

        stored_ = buffer_.View();
    }

    auto made = SharedPtr<LightingPartPayload>::TryMake(allocator_, allocator_);
    if (!made) {
        Drop("decoded", made.Error());
        return;
    }

    payload_ = Move(made.Value());
    decoding_ = true;
}

void LevelLoaderLighting::Decode() noexcept {
    if (!decoding_) {
        return;
    }

    auto bytes = DecodeWorldBodyBytes(codec_, rawBytes_, MaxLevelBodyBytes, stored_, decoded_);
    if (!bytes) {
        decodeError_ = bytes.Error();
        return;
    }

    if (auto read = payload_->Read(bytes.Value(), bulk_.View()); !read) {
        decodeError_ = read.Error();
    }
}

SharedPtr<const LevelLightingPayload>
LevelLoaderLighting::Take(AssetManager& manager, const AssetLease& package,
                          Array<AssetLease>& leases) noexcept {
    if (active_ && decodeError_ != ErrorCode::None) {
        Drop("decoded", decodeError_);
    }

    if (!active_) {
        return {};
    }

    auto held = manager.DuplicateLease(package);
    if (!held) {
        Drop("loaded", held.Error());
        return {};
    }

    if (auto reserved = leases.TryReserve(leases.Size() + textures_.Size()); !reserved) {
        Drop("loaded", reserved.Error());
        return {};
    }

    if (volumeOnly_) {
        payload_->DropLightmaps();
    } else {
        for (Texture& texture : textures_) {
            (void)leases.TryPushBack(Move(texture.lease));
        }
    }

    payload_->SetPackage(Move(held.Value()));
    active_ = false;
    return Move(payload_);
}

} // namespace rocks::level_detail
