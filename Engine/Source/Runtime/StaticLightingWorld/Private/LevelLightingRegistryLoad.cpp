#include <AssetRuntime/OutermostPackage.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/Lightmap/LightmapDecode.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include "LevelLightingCopy.h"
#include "LevelLightingRegistryInternal.h"

// 등록부가 조명 자료를 읽고 올리는 부분이다(Docs/Design/Ignis 14.6.8·14.16.3절).
namespace rocks {

namespace {

// object(atlas 참조 대상)의 패키지 AssetId다. null·실패면 빈 id다.
AssetId LevelLightingTextureId(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return AssetId{};
    }

    auto id = OutermostPackageId(registry, access, object);
    return id ? id.Value() : AssetId{};
}

} // namespace

void LevelLightingRegistry::Start(LevelData& data) noexcept {
    if (manager_ == nullptr) {
        data.state = DataState::Unbound;
        return;
    }

    // 다시 구운 뒤 옛 판이 내려가기를 기다리는 곳이 있으면 상주한 것은 옛 판이다.
    const auto replacing = manager_->IsReplacementPending(data.asset);
    if (!replacing) {
        Drop(data, replacing.Error());
        return;
    }

    if (data.needsFresh || replacing.Value()) {
        StartFresh(data);
        return;
    }

    // 게임 편입은 로더가 미리 읽어 상주다(14.6.7절). 형은 Register가 본다.
    auto resident = manager_->AcquireResidentLease(data.asset);
    if (resident) {
        Register(data, Move(resident.Value()));
        return;
    }

    if (resident.Error() != ErrorCode::NotReady) {
        Drop(data, resident.Error());
        return;
    }

    Request(data);
}

void LevelLightingRegistry::StartFresh(LevelData& data) noexcept {
    if (manager_ == nullptr) {
        data.state = DataState::Unbound;
        data.needsFresh = true;
        return;
    }

    const auto held = FindHeldAsset(data);
    if (!held) {
        Drop(data, held.Error());
        return;
    }

    if (held.Value().IsNull()) {
        data.staleTextures.Clear();
        Request(data);
        return;
    }

    data.serial = nextSerial_++;
    auto callback = AssetReplaceableCallback::TryCreate(
        allocator_, [inbox = inbox_, level = data.level, serial = data.serial]() noexcept {
            if (inbox->owner != nullptr) {
                inbox->owner->OnReplaceable(level, serial);
            }
        });
    if (!callback) {
        Drop(data, callback.Error());
        return;
    }

    if (auto waiting = manager_->NotifyWhenReplaceable(held.Value(), Move(callback.Value()));
        !waiting) {
        Drop(data, waiting.Error());
        return;
    }

    data.state = DataState::Draining;
    ++stats_.draining;
}

void LevelLightingRegistry::OnReplaceable(ObjectHandle level, uint64 serial) noexcept {
    // 기다리는 동안 Level이 내려갔거나 또 바뀌었다.
    LevelData* data = FindData(level);
    if (data == nullptr || data->serial != serial || data->state != DataState::Draining) {
        ++stats_.staleNotices;
        return;
    }

    --stats_.draining;
    data->state = DataState::Unbound;
    // 남은 옛 텍스처가 있으면 이어서 기다린다.
    StartFresh(*data);
}

Result<AssetId> LevelLightingRegistry::FindHeldAsset(const LevelData& data) const noexcept {
    const auto replaceable = manager_->IsReplaceable(data.asset);
    if (!replaceable) {
        return Result<AssetId>::Failure(replaceable.Error());
    }

    if (!replaceable.Value()) {
        return Result<AssetId>::Success(data.asset);
    }

    for (const AssetId& texture : data.staleTextures) {
        const auto free = manager_->IsReplaceable(texture);
        if (!free) {
            return Result<AssetId>::Failure(free.Error());
        }

        if (!free.Value()) {
            return Result<AssetId>::Success(texture);
        }
    }

    return Result<AssetId>::Success(AssetId{});
}

bool LevelLightingRegistry::CollectStaleTextures(const LevelData& data,
                                                 Array<AssetId>& out) noexcept {
    // 앞선 다시 굽기를 아직 기다리는 중이면 그 목록도 이어받는다.
    if (!out.TryAppend(data.staleTextures.View())) {
        return false;
    }

    for (const LightingAtlasTextures& atlas : data.atlases) {
        const AssetId textures[] = {atlas.hqCoefficients, atlas.lqCoefficients, atlas.skyOcclusion,
                                    atlas.staticShadow};
        for (const AssetId& texture : textures) {
            if (!texture.IsNull() && !out.TryPushBack(texture)) {
                return false;
            }
        }
    }

    return true;
}

void LevelLightingRegistry::Request(LevelData& data) noexcept {
    AssetRequest request;
    request.id = data.asset;
    request.expectedType = GeneratedType<LevelLightingData>::Id();
    auto ticket = manager_->RequestAsset(request);
    if (!ticket) {
        Drop(data, ticket.Error());
        return;
    }

    data.serial = nextSerial_++;
    data.ticket = Move(ticket.Value());
    data.state = DataState::Requested;
    const ObjectHandle level = data.level;
    const uint64 serial = data.serial;
    auto callback = AssetReadyCallback::TryCreate(
        allocator_,
        [inbox = inbox_, level, serial](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            // 등록부가 사라진 뒤(World 종료)면 받은 lease를 놓기만 한다.
            if (inbox->owner != nullptr) {
                inbox->owner->OnReady(level, serial, Move(lease));
            }
        });
    if (!callback) {
        data.ticket = LoadTicket();
        Drop(data, callback.Error());
        return;
    }

    // 등록이 실패하면 callback은 등록되지 않으므로 티켓을 놓아도 늦은 통지가 없다.
    if (auto registered = manager_->OnReady(data.ticket, TaskLane::Game, Move(callback.Value()));
        !registered) {
        data.ticket = LoadTicket();
        Drop(data, registered.Error());
    }
}

void LevelLightingRegistry::Register(LevelData& data, AssetLease lease) noexcept {
    ErrorCode error = ErrorCode::None;
    ObjectRegistry& registry = manager_->Registry();
    auto opened = manager_->With(lease, [&](ObjectHandle object) noexcept {
        const ObjectAccessContext& access = registry.OwnerAccess();
        auto resolved = registry.Resolve<LevelLightingData>(access, object);
        if (!resolved) {
            error = resolved.Error();
            return;
        }

        auto value = resolved.Value().Get();
        if (!value) {
            error = value.Error();
            return;
        }

        const LevelLightingData& source = *value.Value();
        if (auto valid = source.Validate(); !valid) {
            error = valid.Error();
            return;
        }

        for (const LightmapInstanceEntry& entry : source.instances) {
            auto slot = data.instances.TryEmplaceBack(allocator_);
            if (!slot || !CopyLightmapInstanceEntry(*slot.Value(), entry)) {
                error = ErrorCode::OutOfMemory;
                return;
            }

            NormalizeLightmapScaleAdd(*slot.Value());
        }

        if (!data.lights.TryAppend(source.lights.View())) {
            error = ErrorCode::OutOfMemory;
            return;
        }

#if ROCKS_WITH_EDITOR_DATA
        if (!data.lightAnswers.TryResize(data.lights.Size())) {
            error = ErrorCode::OutOfMemory;
            return;
        }

        data.publishId = source.publishId;
#endif

        for (const VolumeLightmapEntry& entry : source.volumes) {
            auto slot = data.volumes.TryEmplaceBack(allocator_);
            if (!slot || !CopyVolumeLightmapEntry(*slot.Value(), entry)) {
                error = ErrorCode::OutOfMemory;
                return;
            }
        }

        for (usize index = 0; index < source.atlases.Size(); ++index) {
            const LightmapAtlas& atlas = source.atlases[index];
            LightingAtlasTextures textures;
            textures.hqCoefficients =
                LevelLightingTextureId(registry, access, atlas.hqCoefficients.Handle());
            textures.lqCoefficients =
                LevelLightingTextureId(registry, access, atlas.lqCoefficients.Handle());
            textures.skyOcclusion =
                LevelLightingTextureId(registry, access, atlas.skyOcclusion.Handle());
            textures.staticShadow =
                LevelLightingTextureId(registry, access, atlas.staticShadow.Handle());
            if (!data.atlases.TryPushBack(textures)) {
                error = ErrorCode::OutOfMemory;
                return;
            }
        }
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        data.instances.Clear();
        data.lights.Clear();
        data.volumes.Clear();
        data.atlases.Clear();
#if ROCKS_WITH_EDITOR_DATA
        data.lightAnswers.Clear();
#endif
        Drop(data, error);
        return;
    }

    data.lease = Move(lease);
    --stats_.pending;
    MarkRegistered(data);
    // 올린 순서로 찾도록 배열 끝으로 옮긴다(뒤 자료를 한 칸씩 당겨 할당이 없다 — 주소는
    // UniquePtr라 그대로다).
    if (const usize index = FindDataIndex(data.level); index != LevelLightingNoIndex) {
        UniquePtr<LevelData> moved = Move(data_[index]);
        for (usize at = index; at + 1 < data_.Size(); ++at) {
            data_[at] = Move(data_[at + 1]);
        }

        data_[data_.Size() - 1] = Move(moved);
    }

    Notify(data.level, LevelLightingChange::Registered);
    NotifyInstanceLevels(LevelLightingChange::Registered);
}

void LevelLightingRegistry::OnReady(ObjectHandle level, uint64 serial,
                                    Result<AssetLease> lease) noexcept {
    LevelData* data = FindData(level);
    // 내린 뒤·다시 편입한 뒤의 callback(Cancelled·늦은 성공)은 버린다(받은 lease는 여기서 놓인다).
    if (data == nullptr || data->serial != serial || data->state != DataState::Requested) {
        ++stats_.staleNotices;
        return;
    }

    data->ticket = LoadTicket();
    if (!lease) {
        Drop(*data, lease.Error());
        return;
    }

    Register(*data, Move(lease.Value()));
}

void LevelLightingRegistry::Drop(LevelData& data, ErrorCode error) noexcept {
    Log::Warning(LogLevelLightingRegistry,
                 "Lighting data {Asset} of level {Level} could not be loaded: {Error}; the level "
                 "is drawn unbuilt",
                 data.asset.value, data.levelAsset.value, ErrorCodeName(error));
    LeaveWaiting(data);
    data.state = DataState::Failed;
#if ROCKS_WITH_EDITOR_DATA
    // 이 자료를 기다리느라 유효로 본 관련 광원이 있을 수 있다.
    levelsChanged_ = true;
#endif
    ++stats_.failed;
}

} // namespace rocks
