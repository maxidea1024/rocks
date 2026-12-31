#include <AssetRuntime/OutermostPackage.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/Lightmap/LightmapDecode.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include "LevelLightingCopy.h"
#include "LevelLightingRegistryInternal.h"

// 등록부가 조명 자료를 읽고 올리고 새 판으로 바꾸는 부분이다(Docs/Design/Ignis 14.6.8·14.16.3절).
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

// AcquireResidentLease의 오류가 "요청하면 읽을 수도 있다"인지다. 에디터의 로더는 아직 아무도
// 요청하지 않은 에셋을 모른다(NotFound). 정말 없는 에셋이면 요청이 NotFound로 끝난다.
bool IsLevelLightingRequestable(ErrorCode error) noexcept {
    return error == ErrorCode::NotReady || error == ErrorCode::NotFound;
}

} // namespace

void LevelLightingRegistry::Start(LevelData& data) noexcept {
    if (manager_ == nullptr) {
        data.state = DataState::Unbound;
        return;
    }

    data.watch.Note(*manager_, data.asset);
    // 게임 편입은 로더가 미리 읽어 상주다(14.6.7절). 형은 Read가 본다.
    auto resident = manager_->AcquireResidentLease(data.asset);
    if (resident) {
        Register(data, Move(resident.Value()));
        return;
    }

    if (!IsLevelLightingRequestable(resident.Error())) {
        Drop(data, resident.Error());
        return;
    }

    if (auto requested = Request(data, data.ticket, data.serial); !requested) {
        Drop(data, requested.Error());
        return;
    }

    data.state = DataState::Requested;
}

Result<void> LevelLightingRegistry::Request(const LevelData& data, LoadTicket& ticket,
                                            uint64& serial) noexcept {
    // 앞 티켓의 늦은 통지(Cancelled)는 순번이 달라 버려진다.
    ticket = LoadTicket();
    serial = 0;
    AssetRequest request;
    request.id = data.asset;
    request.expectedType = GeneratedType<LevelLightingData>::Id();
    auto requested = manager_->RequestAsset(request);
    if (!requested) {
        return Result<void>::Failure(requested.Error());
    }

    const uint64 next = nextSerial_++;
    auto callback = AssetReadyCallback::TryCreate(
        allocator_, [inbox = inbox_, level = data.level, next](Result<AssetLease> lease,
                                                               const AssetDiagnostic&) noexcept {
            // 등록부가 사라진 뒤(World 종료)면 받은 lease를 놓기만 한다.
            if (inbox->owner != nullptr) {
                inbox->owner->OnReady(level, next, Move(lease));
            }
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    // 등록이 실패하면 callback은 등록되지 않으므로 티켓을 놓아도 늦은 통지가 없다.
    if (auto registered =
            manager_->OnReady(requested.Value(), TaskLane::Game, Move(callback.Value()));
        !registered) {
        return registered;
    }

    ticket = Move(requested.Value());
    serial = next;
    return Result<void>::Success();
}

void LevelLightingRegistry::RequestChangedData() noexcept {
    if (closed_ || notifying_ || manager_ == nullptr) {
        return;
    }

    // 올리면 그 자료가 배열 끝으로 가므로 handle로 다시 찾는다.
    Array<ObjectHandle> changed(allocator_);
    for (usize index = 0; index < data_.Size(); ++index) {
        // 담지 못한 자료는 다음 프레임에 다시 본다.
        if (NeedsNewVersion(*data_[index]) && !changed.TryPushBack(data_[index]->level)) {
            break;
        }
    }

    for (const ObjectHandle level : changed) {
        LevelData* data = FindData(level);
        if (data == nullptr || !NeedsNewVersion(*data)) {
            continue;
        }

        if (data->state == DataState::Requested) {
            // 첫 읽기가 끝나기 전에 바뀌었다. 올린 것이 없으므로 처음부터 다시 읽는다.
            Start(*data);
        } else {
            RequestNext(*data);
        }
    }
}

bool LevelLightingRegistry::NeedsNewVersion(const LevelData& data) const noexcept {
    // 쿠킹한 몫은 바뀌지 않고, 묶이지 않은 자료는 묶일 때 읽는다.
    if (data.part != nullptr || data.state == DataState::Unbound) {
        return false;
    }

    const bool failed =
        data.nextSerial == 0 && (data.state == DataState::Failed || data.nextFailed);
    return data.watch.NeedsRequest(*manager_, data.asset, failed);
}

void LevelLightingRegistry::RequestNext(LevelData& data) noexcept {
    data.watch.Note(*manager_, data.asset);
    data.nextTicket = LoadTicket();
    data.nextSerial = 0;
    // 다른 곳이 먼저 읽어 두었으면 바로 바꾼다.
    auto resident = manager_->AcquireResidentLease(data.asset);
    if (resident) {
        Replace(data, Move(resident.Value()));
        return;
    }

    if (!IsLevelLightingRequestable(resident.Error())) {
        FailNext(data, resident.Error());
        return;
    }

    if (auto requested = Request(data, data.nextTicket, data.nextSerial); !requested) {
        FailNext(data, requested.Error());
    }
}

void LevelLightingRegistry::Replace(LevelData& data, AssetLease lease) noexcept {
    LightingTables tables(allocator_);
    if (auto read = Read(lease, tables); !read) {
        FailNext(data, read.Error());
        return;
    }

    if (data.state == DataState::Registered) {
        // 같은 게시의 자료면 텍스처만 다시 저장한 것이다. 텍스처의 새 판은 장면 연결이 바꾼다.
        if (!(tables.publishId == Guid{}) && tables.publishId == data.tables.publishId) {
            data.nextFailed = false;
            data.lastError = ErrorCode::None;
            data.lease = Move(lease);
            return;
        }

        RaiseRevision(data);
        Notify(data.level, LevelLightingChange::Unregistering);
        NotifyInstanceLevels(LevelLightingChange::Unregistering);
        --stats_.registered;
    }

    Publish(data, Move(tables), Move(lease));
}

void LevelLightingRegistry::FailNext(LevelData& data, ErrorCode error) noexcept {
    // 실패한 자료는 어느 에셋이든 바뀔 때마다 다시 요청하므로, 같은 까닭을 되풀이해 알리지 않는다.
    const bool isKnown = data.lastError == error;
    data.nextFailed = true;
    data.lastError = error;
#if ROCKS_WITH_EDITOR_DATA
    ++data.readFailures;
#endif
    if (isKnown) {
        return;
    }

    ++stats_.failed;
    if (data.state == DataState::Registered) {
        Log::Warning(LogLevelLightingRegistry,
                     "The new version of lighting data {Asset} of level {Level} could not be "
                     "loaded: {Error}; the previous version stays",
                     data.asset.value, data.levelAsset.value, ErrorCodeName(error));
        return;
    }

    WarnUnbuilt(data, error);
}

Result<void> LevelLightingRegistry::Read(const AssetLease& lease,
                                         LightingTables& out) const noexcept {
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

        out.publishId = source.publishId;
        for (const LightmapInstanceEntry& entry : source.instances) {
            auto slot = out.instances.TryEmplaceBack(allocator_);
            if (!slot || !CopyLightmapInstanceEntry(*slot.Value(), entry)) {
                error = ErrorCode::OutOfMemory;
                return;
            }

            NormalizeLightmapScaleAdd(*slot.Value());
        }

        if (!out.lights.TryAppend(source.lights.View())) {
            error = ErrorCode::OutOfMemory;
            return;
        }

#if ROCKS_WITH_EDITOR_DATA
        if (!out.lightAnswers.TryResize(out.lights.Size())) {
            error = ErrorCode::OutOfMemory;
            return;
        }
#endif

        for (const VolumeLightmapEntry& entry : source.volumes) {
            auto slot = out.volumes.TryEmplaceBack(allocator_);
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
            if (!out.atlases.TryPushBack(textures)) {
                error = ErrorCode::OutOfMemory;
                return;
            }
        }
    });
    if (!opened) {
        error = opened.Error();
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

void LevelLightingRegistry::Register(LevelData& data, AssetLease lease) noexcept {
    data.ticket = LoadTicket();
    data.serial = 0;
    LightingTables tables(allocator_);
    if (auto read = Read(lease, tables); !read) {
        Drop(data, read.Error());
        return;
    }

    LeaveWaiting(data);
    Publish(data, Move(tables), Move(lease));
}

void LevelLightingRegistry::Publish(LevelData& data, LightingTables tables,
                                    AssetLease lease) noexcept {
    data.tables = Move(tables);
    data.lease = Move(lease);
    data.nextFailed = false;
    data.lastError = ErrorCode::None;
#if ROCKS_WITH_EDITOR_DATA
    // 지난 자료 표지는 다음 UpdateValidity가 정한다.
    data.outdatedUpdates = 0;
    data.awaitedPublishId = Guid{};
#endif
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
    if (data != nullptr && data->state == DataState::Requested && data->serial == serial) {
        data->ticket = LoadTicket();
        data->serial = 0;
        if (lease) {
            Register(*data, Move(lease.Value()));
        } else {
            Drop(*data, lease.Error());
        }

        return;
    }

    if (data != nullptr && data->nextSerial == serial) {
        data->nextTicket = LoadTicket();
        data->nextSerial = 0;
        if (lease) {
            Replace(*data, Move(lease.Value()));
        } else {
            FailNext(*data, lease.Error());
        }

        return;
    }

    // 내린 뒤, 다시 편입한 뒤, 다시 요청한 뒤의 callback(Cancelled·늦은 성공)은 버린다(받은 lease는
    // 여기서 놓인다).
    ++stats_.staleNotices;
}

void LevelLightingRegistry::WarnUnbuilt(const LevelData& data, ErrorCode error) noexcept {
    Log::Warning(LogLevelLightingRegistry,
                 "Lighting data {Asset} of level {Level} could not be loaded: {Error}; the level "
                 "is drawn unbuilt",
                 data.asset.value, data.levelAsset.value, ErrorCodeName(error));
}

void LevelLightingRegistry::Drop(LevelData& data, ErrorCode error) noexcept {
    WarnUnbuilt(data, error);
    LeaveWaiting(data);
    data.ticket = LoadTicket();
    data.serial = 0;
    data.state = DataState::Failed;
    data.lastError = error;
#if ROCKS_WITH_EDITOR_DATA
    ++data.readFailures;
    // 이 자료를 기다리느라 유효로 본 관련 광원이 있을 수 있다.
    levelsChanged_ = true;
#endif
    ++stats_.failed;
}

} // namespace rocks
