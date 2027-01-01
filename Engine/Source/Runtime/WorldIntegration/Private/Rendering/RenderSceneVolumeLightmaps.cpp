#include <WorldIntegration/Rendering/RenderSceneVolumeLightmaps.h>

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <RenderData/SceneChangeList.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

#include "RenderVolumeLightmapHold.h"

namespace rocks {

namespace render_scene_volume_lightmaps_cpp {

inline constexpr LogCategory LogRenderVolumeLightmaps{"WorldIntegration.RenderScene"};

static_assert(render::RenderVolumeLightmapShLayerCount == VolumeLightmapShLayerCount);

render::RenderVolumeLightmapLayer LayerOf(const VolumeLightmapLayerView& view) noexcept {
    render::RenderVolumeLightmapLayer layer;
    layer.format = view.format;
    layer.texels = view.texels;
    return layer;
}

render::RenderVolumeLightmapDesc DescOf(RenderVolumeLightmapHold& hold, bool isCell) noexcept {
    const bool isPreview = hold.preview.Get() != nullptr;
    const VolumeLightmapView view = isPreview ? hold.preview->view : hold.load->View();
    render::RenderVolumeLightmapDesc desc;
    desc.bounds = view.bounds;
    desc.indirectionDimensions = view.indirectionDimensions;
    desc.indirection = view.indirection;
    if (!isPreview) {
        desc.subLevelBrickPositions = hold.load->SubLevelBrickPositions();
    }

    desc.isCell = isCell;
    desc.isPreview = isPreview;
    desc.brickSize = view.brickSize;
    desc.brickDataDimensions = view.brickDataDimensions;
    desc.ambientVector = LayerOf(view.ambientVector);
    for (uint32 index = 0; index < VolumeLightmapShLayerCount; ++index) {
        desc.shCoefficients[index] = LayerOf(view.shCoefficients[index]);
    }

    desc.skyBentNormal = LayerOf(view.skyBentNormal);
    desc.directionalLightShadowing = LayerOf(view.directionalLightShadowing);
    desc.status = &hold.status;
    return desc;
}

// 벽돌이 하나도 없는가다(구울 것이 없던 Level).
bool HasNoBricks(const VolumeLightmapData& data) noexcept {
    return data.brickSize <= 0 ||
           (data.indirection.IsEmpty() && data.subLevelBrickPositions.IsEmpty());
}

} // namespace render_scene_volume_lightmaps_cpp

RenderSceneVolumeLightmaps::RenderSceneVolumeLightmaps(Allocator& allocator) noexcept
    : allocator_(allocator), volumes_(allocator), numbers_(allocator), previews_(allocator),
      removals_(allocator) {
}

RenderSceneVolumeLightmaps::~RenderSceneVolumeLightmaps() noexcept {
    // 연결을 뗄 때 Clear가 이미 비웠다.
    ROCKS_ASSERT(volumes_.IsEmpty() && previews_.IsEmpty() && removals_.IsEmpty());
}

void RenderSceneVolumeLightmaps::Prepare(World& world, LevelLightingRegistry* registry,
                                         RenderSceneConnection& connection) noexcept {
    const uint64 revision = registry != nullptr ? registry->VolumeRevision() : 0;
    if (revision != revision_ || hasLeaving_) {
        revision_ = revision;
        Synchronize(world, registry, connection);
    }

    // 조각은 바탕의 상태를 따르므로 바탕을 먼저 본다.
    PollBases(registry, connection);
    PollParts(registry, connection);
}

void RenderSceneVolumeLightmaps::Synchronize(World& world, LevelLightingRegistry* registry,
                                             RenderSceneConnection& connection) noexcept {
    for (Volume& volume : volumes_) {
        volume.isSeen = false;
    }

    if (registry != nullptr) {
        registry->ForEachVolume([this, &world](const VolumeLightmapFound& found) noexcept {
            if (const uint32* number = numbers_.Find(found.Key()); number != nullptr) {
                volumes_[*number].isSeen = true;
            } else {
                Record(world, found);
            }
        });
    }

    hasLeaving_ = false;
    usize kept = 0;
    for (usize index = 0; index < volumes_.Size(); ++index) {
        Volume& volume = volumes_[index];
        if (volume.isSeen) {
            // ForEachVolume 안에서는 등록부를 바꿀 수 없어 유효성을 따로 본다. 쿠킹한 셀은 편집할
            // 수 없어 묻지 않는다.
            volume.isValid = volume.isCell || registry->FindValidVolume(volume.key).IsFound();
        } else {
            const auto leaving = world.IsLevelPendingDestroy(volume.key.level);
            if (!leaving || !leaving.Value()) {
                Drop(volume, connection);
                continue;
            }

            hasLeaving_ = true;
            Leave(volume, connection);
        }

        if (kept != index) {
            volumes_[kept] = Move(volume);
        }

        ++kept;
    }

    while (volumes_.Size() > kept) {
        (void)volumes_.TryPopBack();
    }

    IndexVolumes();
}

void RenderSceneVolumeLightmaps::IndexVolumes() noexcept {
    numbers_.Clear();
    for (usize index = 0; index < volumes_.Size(); ++index) {
        const bool added = numbers_.Insert(volumes_[index].key, static_cast<uint32>(index)).IsOk();
        ROCKS_ASSERT(added);
        (void)added;
    }
}

void RenderSceneVolumeLightmaps::Leave(Volume& volume, RenderSceneConnection& connection) noexcept {
    if (volume.key.isBase || volume.isLeaving) {
        return;
    }

    volume.isLeaving = true;
    if (volume.state == VolumeState::Loading || volume.state == VolumeState::Loaded) {
        Drop(volume, connection);
        volume.state = VolumeState::Waiting;
    }
}

void RenderSceneVolumeLightmaps::Record(const World& world,
                                        const VolumeLightmapFound& found) noexcept {
    using namespace render_scene_volume_lightmaps_cpp;
    const VolumeLightmapData& data = found.entry->data;
    if (HasNoBricks(data)) {
        return;
    }

    Result<void> reserved = ReserveRemovals(1);
    if (reserved) {
        reserved = numbers_.Reserve(volumes_.Size() + 1);
    }

    if (reserved) {
        reserved = volumes_.TryPushBack(Volume{});
    }

    if (!reserved) {
        Log::Warning(LogRenderVolumeLightmaps,
                     "A volume lightmap could not be recorded ({Error}); it is not used",
                     ErrorCodeName(reserved.Error()));
        return;
    }

    Volume& volume = volumes_[volumes_.Size() - 1];
    volume.key = found.Key();
    volume.isCell = found.isCell;
    if (const auto asset = world.GetLevelAsset(found.level); asset) {
        volume.levelAsset = asset.Value();
    }

    volume.isSeen = true;
    if (found.isBase == data.indirection.IsEmpty()) {
        volume.state = VolumeState::Refused;
        Log::Warning(LogRenderVolumeLightmaps,
                     "The volume lightmap of level {Level} does not match its role "
                     "(main level {Main}); it is not used until the main level is baked together "
                     "with it",
                     volume.levelAsset.value, found.isBase);
    }
}

void RenderSceneVolumeLightmaps::PollBases(LevelLightingRegistry* registry,
                                           RenderSceneConnection& connection) noexcept {
    // 먼저 올린 바탕이 살아 있는 동안 다음 바탕은 기다린다(장면의 바탕은 하나다).
    bool hasBase = false;
    for (Volume& volume : volumes_) {
        if (!volume.key.isBase) {
            continue;
        }

        if (volume.state == VolumeState::Waiting && !hasBase) {
            StartLoad(volume, registry, connection);
        }

        Poll(volume, connection);
        hasBase = hasBase ||
                  (volume.state != VolumeState::Refused && volume.state != VolumeState::Failed);
    }
}

void RenderSceneVolumeLightmaps::PollParts(LevelLightingRegistry* registry,
                                           RenderSceneConnection& connection) noexcept {
    const bool isBaseReady = FindReadyBase() != nullptr;
    uint32 cellLoads = 0;
    for (Volume& volume : volumes_) {
        if (volume.key.isBase || volume.state == VolumeState::Refused) {
            continue;
        }

        if (!isBaseReady) {
            // 바탕과 함께 거부된 조각도 여기로 온다. 새 바탕이 준비되면 다시 읽는다.
            Drop(volume, connection);
            volume.state = VolumeState::Waiting;
            continue;
        }

        Poll(volume, connection);
        cellLoads += volume.isCell && !volume.isLeaving && IsInFlight(volume) ? 1u : 0u;
    }

    if (!isBaseReady) {
        return;
    }

    for (Volume& volume : volumes_) {
        if (volume.key.isBase || volume.isLeaving || volume.state != VolumeState::Waiting ||
            (volume.isCell && cellLoads >= MaximumCellLoads)) {
            continue;
        }

        StartLoad(volume, registry, connection);
        // 패키지 안의 byte는 바로 준비된다.
        Poll(volume, connection);
        cellLoads += volume.isCell && IsInFlight(volume) ? 1u : 0u;
    }
}

void RenderSceneVolumeLightmaps::StartLoad(Volume& volume, LevelLightingRegistry* registry,
                                           RenderSceneConnection& connection) noexcept {
    const VolumeLightmapFound found =
        registry != nullptr ? registry->FindVolume(volume.key) : VolumeLightmapFound{};
    if (!found.IsFound() || registry->Manager() == nullptr) {
        // 떠나는 Level의 볼륨이다. 읽지 않은 채 Level과 함께 사라진다.
        return;
    }

    // 셀이 들어올 때는 그 셀의 텍스처와 메시가 먼저다.
    const BulkReadPriority priority =
        volume.isCell ? BulkReadPriority::Low : BulkReadPriority::Normal;
    auto load = VolumeLightmapLoad::Start(allocator_, *registry->Manager(), found, priority);
    if (!load) {
        Fail(volume, load.Error(), "read", connection);
        return;
    }

    auto hold = UniquePtr<RenderVolumeLightmapHold>::TryMake(allocator_);
    if (!hold) {
        load.Value()->Cancel();
        Fail(volume, hold.Error(), "record", connection);
        return;
    }

    hold.Value()->load = Move(load.Value());
    // 거부된 packet이 이어지면 앞의 제거가 남아 있는 채 다시 읽을 수 있다.
    const auto reserved = ReserveRemovals(0);
    auto id = reserved ? connection.AllocateVolumeLightmap()
                       : Result<render::RenderVolumeLightmapId>::Failure(reserved.Error());
    if (!id) {
        hold.Value()->load->Cancel();
        Fail(volume, id.Error(), "number", connection);
        return;
    }

    volume.id = id.Value();
    volume.hold = Move(hold.Value());
    volume.state = VolumeState::Loading;
}

void RenderSceneVolumeLightmaps::Poll(Volume& volume, RenderSceneConnection& connection) noexcept {
    if (volume.state == VolumeState::Loading) {
        VolumeLightmapLoad& load = *volume.hold->load;
        const VolumeLightmapLoad::State state = load.Poll();
        if (state == VolumeLightmapLoad::State::Failed) {
            Fail(volume, load.Error(), "read", connection);
        } else if (state == VolumeLightmapLoad::State::Ready) {
            volume.state = VolumeState::Loaded;
        }

        return;
    }

    if (volume.state != VolumeState::Uploading && volume.state != VolumeState::Ready) {
        return;
    }

    // 준비된 뒤에도 장치를 잃으면 거부될 수 있다.
    const render::RenderVolumeLightmapState state = volume.hold->status.State();
    if (state == render::RenderVolumeLightmapState::Rejected) {
        Fail(volume, volume.hold->status.Reason(), "upload", connection);
    } else if (state == render::RenderVolumeLightmapState::Ready) {
        volume.state = VolumeState::Ready;
        // 렌더러가 복사했다.
        volume.hold->load.Reset();
    }
}

void RenderSceneVolumeLightmaps::Fail(Volume& volume, ErrorCode error, const char* step,
                                      RenderSceneConnection& connection) noexcept {
    using namespace render_scene_volume_lightmaps_cpp;
    Log::Warning(LogRenderVolumeLightmaps,
                 "The volume lightmap of level {Level} is not used (main level "
                 "{Main}, step {Step}, {Error}); moving objects get no baked light from it",
                 volume.levelAsset.value, volume.key.isBase, step, ErrorCodeName(error));
    Drop(volume, connection);
    volume.state = VolumeState::Failed;
}

void RenderSceneVolumeLightmaps::Drop(Volume& volume, RenderSceneConnection& connection) noexcept {
    droppedUsed_ = droppedUsed_ || (volume.isUsed && !volume.isCell);
    volume.isUsed = false;
    volume.usedSent = false;
    if (volume.hold.Get() == nullptr) {
        return;
    }

    if (volume.hold->load.Get() != nullptr) {
        volume.hold->load->Cancel();
    }

    ReleaseHold(volume.id, Move(volume.hold), volume.addSent, connection);
    volume.hold.Reset();
    volume.id = {};
    volume.addSent = false;
}

Result<void> RenderSceneVolumeLightmaps::ReserveRemovals(usize more) noexcept {
    return removals_.TryReserve(removals_.Size() + volumes_.Size() + previews_.Size() + more);
}

void RenderSceneVolumeLightmaps::ReleaseHold(render::RenderVolumeLightmapId id,
                                             UniquePtr<RenderVolumeLightmapHold> hold, bool wasSent,
                                             RenderSceneConnection& connection) noexcept {
    if (!wasSent) {
        connection.RetireVolumeLightmap(id, Move(hold), false);
        return;
    }

    // Record, StartLoad와 AddPreview가 자리를 잡아 두었다.
    const bool pushed = removals_.TryPushBack(Removal{id, Move(hold)}).IsOk();
    ROCKS_ASSERT(pushed);
    (void)pushed;
}

const RenderSceneVolumeLightmaps::Volume*
RenderSceneVolumeLightmaps::FindReadyBase() const noexcept {
    for (const Volume& volume : volumes_) {
        if (volume.key.isBase && volume.state == VolumeState::Ready) {
            return &volume;
        }
    }

    return nullptr;
}

bool RenderSceneVolumeLightmaps::IsBaseSettled(uint64 serial) const noexcept {
    for (const Volume& volume : volumes_) {
        if (volume.key.isBase && volume.key.serial == serial) {
            return volume.state == VolumeState::Ready || volume.state == VolumeState::Failed ||
                   volume.state == VolumeState::Refused;
        }
    }

    return true;
}

bool RenderSceneVolumeLightmaps::AreVolumesSettled(uint64 serial) const noexcept {
    bool isBaseComing = false;
    for (const Volume& volume : volumes_) {
        isBaseComing = isBaseComing || (volume.key.isBase && volume.state != VolumeState::Refused &&
                                        volume.state != VolumeState::Failed);
    }

    for (const Volume& volume : volumes_) {
        if (volume.key.serial != serial || volume.isCell || volume.isLeaving) {
            continue;
        }

        const bool isWaiting =
            volume.state == VolumeState::Waiting && (volume.key.isBase || isBaseComing);
        if (isWaiting || IsInFlight(volume)) {
            return false;
        }
    }

    return true;
}

void RenderSceneVolumeLightmaps::AddPreview(uint64 owner,
                                            const SharedPtr<const LightmapPreviewVolume>& volume,
                                            RenderSceneConnection& connection) noexcept {
    using namespace render_scene_volume_lightmaps_cpp;
    ForgetLostPlace(owner);
    if (volume.Get() == nullptr || volume->view.brickSize <= 0 ||
        volume->view.indirection.IsEmpty()) {
        RemovePreviews(owner, connection);
        return;
    }

    MakeRoomForPreview(owner, connection);
    if (auto added = UploadPreview(owner, volume, connection); !added) {
        Log::Warning(LogRenderVolumeLightmaps,
                     "The volume lightmap of the bake in progress could not be uploaded ({Error}); "
                     "the previous one stays",
                     ErrorCodeName(added.Error()));
    }
}

void RenderSceneVolumeLightmaps::RemovePreviews(uint64 owner,
                                                RenderSceneConnection& connection) noexcept {
    ForgetLostPlace(owner);
    for (usize index = previews_.Size(); index-- > 0;) {
        if (previews_[index].owner == owner) {
            RemovePreview(index, connection);
        }
    }
}

void RenderSceneVolumeLightmaps::ForgetLostPlace(uint64 owner) noexcept {
    crowdedOwner_ = crowdedOwner_ == owner ? 0 : crowdedOwner_;
    yieldedOwner_ = yieldedOwner_ == owner ? 0 : yieldedOwner_;
}

bool RenderSceneVolumeLightmaps::HasFreedPlace(uint64 owner) const noexcept {
    if (owner == 0 || (owner != crowdedOwner_ && owner != yieldedOwner_)) {
        return false;
    }

    for (const PreviewVolume& preview : previews_) {
        if (preview.owner != owner) {
            return false;
        }
    }

    return true;
}

void RenderSceneVolumeLightmaps::MakeRoomForPreview(uint64 owner,
                                                    RenderSceneConnection& connection) noexcept {
    usize count = 0;
    for (usize index = previews_.Size(); index-- > 0;) {
        const PreviewVolume& preview = previews_[index];
        if (preview.owner < owner && preview.state != VolumeState::Ready) {
            yieldedOwner_ = preview.owner;
            RemovePreview(index, connection);
        } else {
            count += preview.owner == owner ? 1u : 0u;
        }
    }

    // 자리를 이으려던 것은 더 새것에 내준다. 켜진 것은 둔다. 둘뿐이라 켜지지 않은 것이 있다.
    for (usize index = previews_.Size(); count == MaximumPreviewsPerOwner && index-- > 0;) {
        if (previews_[index].owner == owner && !previews_[index].isUsed) {
            RemovePreview(index, connection);
            --count;
        }
    }
}

Result<void>
RenderSceneVolumeLightmaps::UploadPreview(uint64 owner,
                                          const SharedPtr<const LightmapPreviewVolume>& volume,
                                          RenderSceneConnection& connection) noexcept {
    if (auto reserved = ReserveRemovals(1); !reserved) {
        return reserved;
    }

    if (auto reserved = previews_.TryReserve(previews_.Size() + 1); !reserved) {
        return reserved;
    }

    auto hold = UniquePtr<RenderVolumeLightmapHold>::TryMake(allocator_);
    if (!hold) {
        return Result<void>::Failure(hold.Error());
    }

    auto id = connection.AllocateVolumeLightmap();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    hold.Value()->preview = volume;
    PreviewVolume preview;
    preview.owner = owner;
    preview.id = id.Value();
    preview.hold = Move(hold.Value());
    // 위에서 자리를 잡아 실패하지 않는다.
    (void)previews_.TryPushBack(Move(preview));
    return Result<void>::Success();
}

void RenderSceneVolumeLightmaps::RemovePreview(usize index,
                                               RenderSceneConnection& connection) noexcept {
    PreviewVolume& preview = previews_[index];
    ReleaseHold(preview.id, Move(preview.hold), preview.addSent, connection);
    (void)previews_.TryRemoveAt(index);
}

void RenderSceneVolumeLightmaps::RejectPreview(usize index,
                                               RenderSceneConnection& connection) noexcept {
    using namespace render_scene_volume_lightmaps_cpp;
    const uint64 owner = previews_[index].owner;
    const ErrorCode reason = previews_[index].hold->status.Reason();
    bool hasOlderOwner = false;
    for (const PreviewVolume& other : previews_) {
        hasOlderOwner = hasOlderOwner || other.owner < owner;
    }

    if (reason == ErrorCode::CapacityExceeded && hasOlderOwner) {
        crowdedOwner_ = owner;
    } else {
        Log::Warning(LogRenderVolumeLightmaps,
                     "The volume lightmap of the bake in progress is not shown ({Error})",
                     ErrorCodeName(reason));
    }

    RemovePreview(index, connection);
}

void RenderSceneVolumeLightmaps::PollPreviews(RenderSceneConnection& connection) noexcept {
    // 새것부터 본다. 같은 미리보기의 새것이 준비된 뒤에는 켜지지 않은 옛것이 필요 없다. 새
    // 미리보기의 것은 늘 더 뒤에 있다.
    uint64 readyOwner = 0;
    for (usize index = previews_.Size(); index-- > 0;) {
        PreviewVolume& preview = previews_[index];
        const bool wasSent =
            preview.state == VolumeState::Uploading || preview.state == VolumeState::Ready;
        const render::RenderVolumeLightmapState state =
            wasSent ? preview.hold->status.State() : render::RenderVolumeLightmapState::Uploading;
        if (state == render::RenderVolumeLightmapState::Rejected) {
            RejectPreview(index, connection);
            continue;
        }

        if (state == render::RenderVolumeLightmapState::Ready) {
            preview.state = VolumeState::Ready;
            // 렌더러가 복사했다.
            preview.hold->preview.Reset();
        }

        if (preview.owner == readyOwner && !preview.isUsed && !preview.usedSent) {
            RemovePreview(index, connection);
            continue;
        }

        readyOwner = preview.state == VolumeState::Ready ? preview.owner : readyOwner;
    }
}

bool RenderSceneVolumeLightmaps::IsPreviewSettled(uint64 owner) const noexcept {
    bool isWaiting = false;
    for (const PreviewVolume& preview : previews_) {
        if (preview.owner != owner) {
            continue;
        }

        if (preview.state == VolumeState::Ready) {
            return true;
        }

        isWaiting = true;
    }

    return !isWaiting;
}

void RenderSceneVolumeLightmaps::UsePreview(uint64 owner) noexcept {
    bool isTaken = owner == 0;
    for (usize index = previews_.Size(); index-- > 0;) {
        PreviewVolume& preview = previews_[index];
        preview.isUsed = !isTaken && preview.owner == owner && preview.state == VolumeState::Ready;
        isTaken = isTaken || preview.isUsed;
    }
}

bool RenderSceneVolumeLightmaps::UsesPreview() const noexcept {
    for (const PreviewVolume& preview : previews_) {
        if (preview.isUsed) {
            return true;
        }
    }

    return false;
}

Result<void> RenderSceneVolumeLightmaps::BuildChanges(FrameArena& arena,
                                                      render::SceneChangeList& out) noexcept {
    using namespace render_scene_volume_lightmaps_cpp;
    usize addCount = 0;
    usize useCount = 0;
    const auto count = [&addCount, &useCount](auto& volume) noexcept {
        volume.addInFlight = volume.state == VolumeState::Loaded;
        volume.useInFlight = volume.addSent && volume.isUsed != volume.usedSent;
        addCount += volume.addInFlight ? 1u : 0u;
        useCount += volume.useInFlight ? 1u : 0u;
    };
    for (Volume& volume : volumes_) {
        count(volume);
    }

    for (PreviewVolume& preview : previews_) {
        count(preview);
    }

    removalsInFlight_ = removals_.Size();
    auto removes = arena.TryNewArray<render::RenderVolumeLightmapId>(removalsInFlight_);
    auto adds = arena.TryNewArray<render::RenderVolumeLightmapAdd>(addCount);
    auto uses = arena.TryNewArray<render::RenderVolumeLightmapUse>(useCount);
    if (!removes || !adds || !uses) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < removalsInFlight_; ++index) {
        removes.Value()[index] = removals_[index].id;
    }

    usize add = 0;
    usize use = 0;
    const auto fill = [&](auto& volume, bool isCell) noexcept {
        if (volume.addInFlight) {
            adds.Value()[add++] =
                render::RenderVolumeLightmapAdd{volume.id, DescOf(*volume.hold, isCell)};
        }

        if (volume.useInFlight) {
            uses.Value()[use++] = render::RenderVolumeLightmapUse{volume.id, volume.isUsed};
        }
    };
    for (Volume& volume : volumes_) {
        fill(volume, volume.isCell);
    }

    for (PreviewVolume& preview : previews_) {
        fill(preview, false);
    }

    out.volumeLightmapRemoves =
        Span<const render::RenderVolumeLightmapId>(removes.Value().Data(), removalsInFlight_);
    out.volumeLightmapAdds =
        Span<const render::RenderVolumeLightmapAdd>(adds.Value().Data(), addCount);
    out.volumeLightmapUses =
        Span<const render::RenderVolumeLightmapUse>(uses.Value().Data(), useCount);
    return Result<void>::Success();
}

void RenderSceneVolumeLightmaps::Commit(bool accepted, RenderSceneConnection& connection) noexcept {
    const auto commit = [accepted](auto& volume) noexcept {
        if (accepted && volume.addInFlight) {
            volume.addSent = true;
            volume.state = VolumeState::Uploading;
        }

        if (accepted && volume.useInFlight) {
            volume.usedSent = volume.isUsed;
        }

        volume.addInFlight = false;
        volume.useInFlight = false;
    };
    for (Volume& volume : volumes_) {
        commit(volume);
    }

    for (PreviewVolume& preview : previews_) {
        commit(preview);
    }

    if (accepted && removalsInFlight_ != 0) {
        for (usize index = 0; index < removalsInFlight_; ++index) {
            Removal& removal = removals_[index];
            connection.RetireVolumeLightmap(removal.id, Move(removal.hold), true);
        }

        (void)removals_.TryRemoveAt(0, removalsInFlight_);
    }

    removalsInFlight_ = 0;
}

void RenderSceneVolumeLightmaps::Clear(RenderSceneConnection& connection) noexcept {
    for (Volume& volume : volumes_) {
        Drop(volume, connection);
    }

    while (!previews_.IsEmpty()) {
        RemovePreview(previews_.Size() - 1, connection);
    }

    crowdedOwner_ = 0;
    yieldedOwner_ = 0;
    // 렌더러는 장면과 함께 볼륨을 뺀다. 연결이 그 packet의 마커까지 상태 칸을 쥔다.
    for (Removal& removal : removals_) {
        connection.RetireVolumeLightmap(removal.id, Move(removal.hold), true);
    }

    volumes_.Clear();
    numbers_.Clear();
    removals_.Clear();
    removalsInFlight_ = 0;
    // 다음 연결에서 처음부터 다시 잡는다.
    revision_ = 0;
    hasLeaving_ = false;
    droppedUsed_ = false;
}

bool RenderSceneVolumeLightmaps::IsInFlight(const Volume& volume) noexcept {
    return volume.state == VolumeState::Loading || volume.state == VolumeState::Loaded ||
           volume.state == VolumeState::Uploading;
}

uint32 RenderSceneVolumeLightmaps::PendingVolumes() const noexcept {
    uint32 count = 0;
    for (const Volume& volume : volumes_) {
        // 바탕을 기다리는 조각은 세지 않는다. 바탕이 실패하면 끝나지 않는다.
        const bool isPending =
            IsInFlight(volume) || (volume.key.isBase && volume.state == VolumeState::Waiting);
        count += isPending && !volume.isCell && !volume.isLeaving ? 1u : 0u;
    }

    return count;
}

uint32 RenderSceneVolumeLightmaps::PendingCellVolumes() const noexcept {
    // 바탕이 준비되지 않았으면 그 바탕이 대기에 들고, 실패했으면 조각의 대기는 끝나지 않는다.
    const bool isBaseReady = FindReadyBase() != nullptr;
    uint32 count = 0;
    for (const Volume& volume : volumes_) {
        const bool isPending =
            IsInFlight(volume) || (isBaseReady && volume.state == VolumeState::Waiting);
        count += isPending && volume.isCell && !volume.isLeaving ? 1u : 0u;
    }

    return count;
}

uint32 RenderSceneVolumeLightmaps::UsedVolumes() const noexcept {
    uint32 count = 0;
    for (const Volume& volume : volumes_) {
        count += volume.isUsed ? 1u : 0u;
    }

    return count;
}

} // namespace rocks
