// 지형 World subsystem과 등록 색인(Docs/Design/Terrain 2.7절 TN2c1 — UE
// ULandscapeInfo::RegisterActor· UnregisterActor·RegisterActorComponent·UnregisterActorComponent,
// L/Private/Landscape.cpp:6570–7130, FixupSharedData :5629–5700).
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Object/Object.h>
#include <World/World.h>

namespace rocks {

namespace {

// 로그용 객체 이름이다(읽지 못하면 빈 문자열 — 로그는 handle slot도 남긴다).
String TerrainWorldObjectName(World& world, ObjectHandle object) noexcept {
    String name(TerrainAllocator());
    if (!world.Objects().GetName(world.Access(), object, name)) {
        name.Clear();
    }

    return name;
}

// GUID 순 목록에서 guid 이상인 첫 자리다.
usize TerrainWorldLowerBound(const Array<UniquePtr<TerrainInfo>>& infos,
                             const Guid& guid) noexcept {
    usize low = 0;
    usize high = infos.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(infos[middle]->TerrainGuid(), guid)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

// region 정렬 순서다(UE LandscapeProxySortPredicate — x 먼저, 그다음 y).
bool TerrainWorldRegionBefore(IntVec2 left, IntVec2 right) noexcept {
    if (left.x != right.x) {
        return left.x < right.x;
    }

    return left.y < right.y;
}

// object가 해제 hook 없이 사라졌는지다(World API 밖 파괴 — 회수됐거나 파괴 요청 상태). 조회가
// 다른 이유(Busy 등)로 실패하면 사라졌다고 보지 않는다(색인을 바꾸지 않는다).
bool TerrainWorldIsGone(World& world, ObjectHandle object) noexcept {
    auto lifecycle = world.Objects().InspectLifecycle(world.Access(), object);
    if (!lifecycle) {
        return lifecycle.Error() == ErrorCode::StaleHandle;
    }

    return lifecycle.Value() != ObjectLifecycle::Alive;
}

} // namespace

TerrainWorldSubsystem::TerrainWorldSubsystem() noexcept = default;

TerrainWorldSubsystem::~TerrainWorldSubsystem() = default;

WorldSubsystemType TerrainWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<TerrainWorldSubsystem>();
    type.name = "Terrain";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<TerrainWorldSubsystem>::TryMake(allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> TerrainWorldSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    return Result<void>::Success();
}

void TerrainWorldSubsystem::Deinitialize(World& world) noexcept {
    (void)world;
    infos_.Clear();
    proxies_.Clear();
    world_ = nullptr;
}

const TerrainInfo* TerrainWorldSubsystem::FindInfo(const Guid& guid) const noexcept {
    const usize at = TerrainWorldLowerBound(infos_, guid);
    if (at < infos_.Size() && infos_[at]->TerrainGuid() == guid) {
        return infos_[at].Get();
    }

    return nullptr;
}

Result<void> TerrainWorldSubsystem::LodGroupMembers(uint32 key, Array<Guid>& out) const noexcept {
    out.Clear();
    if (key == 0) {
        return Result<void>::Success();
    }

    for (const UniquePtr<TerrainInfo>& info : infos_) {
        if (info->LodGroupKey() != key) {
            continue;
        }

        if (auto added = out.TryPushBack(info->TerrainGuid()); !added) {
            out.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

TerrainInfo* TerrainWorldSubsystem::FindMutableInfo(const Guid& guid) noexcept {
    return const_cast<TerrainInfo*>(FindInfo(guid));
}

Result<TerrainInfo*> TerrainWorldSubsystem::FindOrCreateInfo(const Guid& guid) noexcept {
    const usize at = TerrainWorldLowerBound(infos_, guid);
    if (at < infos_.Size() && infos_[at]->TerrainGuid() == guid) {
        return Result<TerrainInfo*>::Success(infos_[at].Get());
    }

    auto made = UniquePtr<TerrainInfo>::TryMake(TerrainAllocator(), guid);
    if (!made) {
        return Result<TerrainInfo*>::Failure(made.Error());
    }

    TerrainInfo* info = made.Value().Get();
    if (auto inserted = infos_.TryInsert(Move(made.Value()), at); !inserted) {
        return Result<TerrainInfo*>::Failure(inserted.Error());
    }

    return Result<TerrainInfo*>::Success(info);
}

void TerrainWorldSubsystem::RemoveInfo(const TerrainInfo& info) noexcept {
    const usize at = TerrainWorldLowerBound(infos_, info.TerrainGuid());
    if (at < infos_.Size() && infos_[at].Get() == &info) {
        (void)infos_.TryRemoveAt(at);
    }
}

void TerrainWorldSubsystem::RegisterProxy(TerrainProxy& proxy) noexcept {
    if (world_ == nullptr) {
        return;
    }

    World& world = *world_;
    const ObjectHandle handle = proxy.Handle();
    if (proxies_.Find(handle) != nullptr) {
        return;
    }

    // GUID가 없는 지형은 아직 만들어지는 중이다(만들기가 GUID를 정한 뒤 등록된다 — UE와 같다).
    const Guid guid = proxy.terrainGuid;
    if (guid == Guid{}) {
        return;
    }

    Terrain* owner = proxy.AsTerrain();
    TerrainRegion* region = proxy.AsRegion();
    if (owner == nullptr && region == nullptr) {
        Log::Error(terrain::LogTerrain,
                   "Terrain actor '{Name}' (slot {Slot}) was not registered with the terrain "
                   "index: it is neither a terrain nor a terrain region",
                   TerrainWorldObjectName(world, handle).View(), handle.slot);
        return;
    }

    auto found = FindOrCreateInfo(guid);
    if (!found) {
        Log::Error(terrain::LogTerrain,
                   "Terrain actor '{Name}' (slot {Slot}) was not registered with the terrain "
                   "index: {Error}",
                   TerrainWorldObjectName(world, handle).View(), handle.slot,
                   ErrorCodeName(found.Error()));
        return;
    }

    TerrainInfo& info = *found.Value();
    const bool fresh = info.proxies_.IsEmpty();
    if (fresh) {
        info.componentSizeQuads_ = proxy.componentSizeQuads;
        info.subsectionSizeQuads_ = proxy.subsectionSizeQuads;
        info.numSubsections_ = proxy.numSubsections;
        info.lodGroupKey_ = proxy.lodGroupKey;
    } else if (info.componentSizeQuads_ != proxy.componentSizeQuads ||
               info.subsectionSizeQuads_ != proxy.subsectionSizeQuads ||
               info.numSubsections_ != proxy.numSubsections) {
        // UE는 check로 멈춘다. Rocks는 이 Actor와 그 component를 색인에서 뺀다.
        Log::Error(terrain::LogTerrain,
                   "Terrain actor '{Name}' (slot {Slot}) was not registered with the terrain "
                   "index: its component size ({Quads} quads, {Subsections} x {SubsectionQuads} "
                   "quads) differs from the other actors of the same terrain ({InfoQuads} quads, "
                   "{InfoSubsections} x {InfoSubsectionQuads} quads)",
                   TerrainWorldObjectName(world, handle).View(), handle.slot,
                   proxy.componentSizeQuads, proxy.numSubsections, proxy.subsectionSizeQuads,
                   info.componentSizeQuads_, info.numSubsections_, info.subsectionSizeQuads_);
        return;
    }

    auto failRegistration = [&](ErrorCode error) noexcept {
        Log::Error(terrain::LogTerrain,
                   "Terrain actor '{Name}' (slot {Slot}) was not registered with the terrain "
                   "index: {Error}",
                   TerrainWorldObjectName(world, handle).View(), handle.slot, ErrorCodeName(error));
        if (fresh) {
            RemoveInfo(info);
        }
    };

    if (auto added = info.proxies_.TryPushBack(handle); !added) {
        failRegistration(added.Error());
        return;
    }

    if (auto inserted = proxies_.Insert(handle, ProxyEntry{guid, 0}); !inserted) {
        (void)info.proxies_.TryRemoveAt(info.proxies_.Size() - 1);
        failRegistration(inserted.Error());
        return;
    }

    bool becameOwner = false;
    if (owner != nullptr) {
        // 앞 주인이 해제 hook 없이 사라졌으면 그 자리를 비운다.
        if (!info.owner_.IsNull() && TerrainWorldIsGone(world, info.owner_)) {
            (void)PurgeGone(info);
        }

        if (info.owner_.IsNull()) {
            info.owner_ = handle;
            // 키는 주인 값이다(region이 먼저 와 다른 값을 정했을 수 있다 — 복사가 region도 맞춘다).
            info.lodGroupKey_ = proxy.lodGroupKey;
            becameOwner = true;
        } else {
            // UE와 같다: 먼저 온 주인을 지키고, 이 Actor의 component는 칸 표에 넣는다.
            Log::Warning(terrain::LogTerrain,
                         "Multiple terrain actors with the same GUID: '{Existing}' (slot "
                         "{ExistingSlot}) stays the terrain owner, '{Name}' (slot {Slot}) does not",
                         TerrainWorldObjectName(world, info.owner_).View(), info.owner_.slot,
                         TerrainWorldObjectName(world, handle).View(), handle.slot);
        }
    } else {
        // UE Algo::LowerBound와 같다: 같은 자리 앞에 넣으므로 나중에 온 것이 앞이다.
        usize at = info.regions_.Size();
        for (usize index = 0; index < info.regions_.Size(); ++index) {
            if (!TerrainWorldRegionBefore(info.regions_[index].sectionBase, proxy.sectionBase)) {
                at = index;
                break;
            }
        }

        if (auto inserted =
                info.regions_.TryInsert(TerrainInfo::RegionEntry{handle, proxy.sectionBase}, at);
            !inserted) {
            Log::Error(terrain::LogTerrain,
                       "Terrain region '{Name}' (slot {Slot}) is missing from the region list of "
                       "its terrain index: {Error}",
                       TerrainWorldObjectName(world, handle).View(), handle.slot,
                       ErrorCodeName(inserted.Error()));
        }
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = proxy.TerrainComponents(components); !listed) {
        Log::Error(terrain::LogTerrain,
                   "The components of terrain actor '{Name}' (slot {Slot}) were not added to the "
                   "terrain index: {Error}",
                   TerrainWorldObjectName(world, handle).View(), handle.slot,
                   ErrorCodeName(listed.Error()));
    }

    for (const ObjectHandle component : components) {
        struct Placement {
            bool registered = false;
            IntVec2 sectionBase{};
        };

        auto placement =
            world.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
                return Placement{value.IsRegistered(), value.sectionBase};
            });
        if (!placement) {
            Log::Error(terrain::LogTerrain,
                       "Terrain component (slot {Slot}) of terrain actor '{Name}' (slot "
                       "{ActorSlot}) was not added to the terrain index: {Error}",
                       component.slot, TerrainWorldObjectName(world, handle).View(), handle.slot,
                       ErrorCodeName(placement.Error()));
            continue;
        }

        // 등록되지 않은 component(등록 거부로 파괴 대기)는 넣지 않는다.
        if (placement.Value().registered) {
            AddComponent(info, handle, component, placement.Value().sectionBase);
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    // 주인과 region이 둘 다 등록되는 순간 region을 맞춘다(편집 World만 — UE FixupSharedData·
    // FixupProxiesTransform). 주인이 늦게 오면 그때까지 등록된 region 모두다.
    if (world.Kind() == WorldKind::Editor) {
        if (becameOwner) {
            for (usize index = 0; index < info.regions_.Size(); ++index) {
                SyncRegion(info, owner, handle, nullptr, info.regions_[index].proxy);
            }
        } else if (region != nullptr && !info.owner_.IsNull()) {
            SyncRegion(info, nullptr, info.owner_, region, handle);
        }
    }
#else
    (void)becameOwner;
#endif
}

void TerrainWorldSubsystem::UnregisterProxy(TerrainProxy& proxy) noexcept {
    if (world_ == nullptr) {
        return;
    }

    const ObjectHandle handle = proxy.Handle();
    const ProxyEntry* entry = proxies_.Find(handle);
    if (entry == nullptr) {
        return;
    }

    TerrainInfo* info = FindMutableInfo(entry->guid);
    if (info == nullptr) {
        (void)proxies_.Erase(handle);
        return;
    }

    DropProxy(*info, handle);
    if (info->proxies_.IsEmpty()) {
        RemoveInfo(*info);
    }
}

void TerrainWorldSubsystem::DropProxy(TerrainInfo& info, ObjectHandle proxy) noexcept {
    // 그 proxy가 가진 칸을 모두 뺀다. 해제 hook 때 World는 component를 이미 파괴 대기로 두어
    // TerrainComponents가 비므로 칸 표의 proxy로 찾는다.
    auto erased = info.components_.EraseIf(
        [&](const uint64, const TerrainInfo::ComponentEntry& value) noexcept {
            return value.proxy == proxy;
        });
    if (erased && erased.Value() != 0) {
        info.RecomputeBounds();
    }

    (void)proxies_.Erase(proxy);
    for (usize index = 0; index < info.proxies_.Size(); ++index) {
        if (info.proxies_[index] == proxy) {
            (void)info.proxies_.TryRemoveAt(index);
            break;
        }
    }

    if (info.owner_ == proxy) {
        info.owner_ = ObjectHandle{};
    }

    for (usize index = 0; index < info.regions_.Size(); ++index) {
        if (info.regions_[index].proxy == proxy) {
            (void)info.regions_.TryRemoveAt(index);
            break;
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    for (usize index = 0; index < info.modifiedProxies_.Size(); ++index) {
        if (info.modifiedProxies_[index] == proxy) {
            (void)info.modifiedProxies_.TryRemoveAt(index);
            break;
        }
    }
#endif
}

bool TerrainWorldSubsystem::PurgeGone(TerrainInfo& info) noexcept {
    World& world = *world_;
    bool purged = false;
    for (usize index = 0; index < info.proxies_.Size();) {
        const ObjectHandle proxy = info.proxies_[index];
        if (!TerrainWorldIsGone(world, proxy)) {
            ++index;
            continue;
        }

        // 이 Actor는 정리 hook을 받지 못했다(World API 밖 파괴는 빌릴 수 없다 —
        // EngineRuntime 7.4절).
        Log::Warning(terrain::LogTerrain,
                     "Terrain actor (slot {Slot}) was destroyed outside the World API and was "
                     "removed from the terrain index",
                     proxy.slot);
        DropProxy(info, proxy);
        purged = true;
    }

    auto erased = info.components_.EraseIf(
        [&](const uint64, const TerrainInfo::ComponentEntry& value) noexcept {
            if (!TerrainWorldIsGone(world, value.component)) {
                return false;
            }

            Log::Warning(terrain::LogTerrain,
                         "Terrain component (slot {Slot}) was destroyed outside the World API and "
                         "was removed from the terrain index",
                         value.component.slot);
            if (ProxyEntry* entry = proxies_.Find(value.proxy);
                entry != nullptr && entry->components != 0) {
                --entry->components;
            }

            return true;
        });
    if (erased && erased.Value() != 0) {
        info.RecomputeBounds();
        purged = true;
    }

    return purged;
}

void TerrainWorldSubsystem::RegisterComponent(TerrainComponent& component) noexcept {
    const ObjectHandle owner = component.GetOwner();
    const ProxyEntry* entry = proxies_.Find(owner);
    if (entry == nullptr) {
        return;
    }

    if (TerrainInfo* info = FindMutableInfo(entry->guid)) {
        AddComponent(*info, owner, component.Handle(), component.sectionBase);
    }
}

void TerrainWorldSubsystem::UnregisterComponent(TerrainComponent& component) noexcept {
    const ProxyEntry* entry = proxies_.Find(component.GetOwner());
    if (entry == nullptr) {
        return;
    }

    if (TerrainInfo* info = FindMutableInfo(entry->guid)) {
        RemoveComponent(*info, component.Handle(), component.sectionBase);
    }
}

void TerrainWorldSubsystem::RefreshLodGroupKey(TerrainProxy& proxy) noexcept {
    const ObjectHandle handle = proxy.Handle();
    const ProxyEntry* entry = proxies_.Find(handle);
    if (entry == nullptr) {
        return;
    }

    TerrainInfo* info = FindMutableInfo(entry->guid);
    if (info != nullptr && info->owner_ == handle) {
        info->lodGroupKey_ = proxy.lodGroupKey;
    }
}

void TerrainWorldSubsystem::AddComponent(TerrainInfo& info, ObjectHandle proxy,
                                         ObjectHandle component, IntVec2 sectionBase) noexcept {
    World& world = *world_;
    const int32 size = info.componentSizeQuads_;
    if (size <= 0 || sectionBase.x % size != 0 || sectionBase.y % size != 0) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component '{Name}' (slot {Slot}) was not added to the terrain index: "
                   "its section base ({X}, {Y}) is not a multiple of the component size {Size}",
                   TerrainWorldObjectName(world, component).View(), component.slot, sectionBase.x,
                   sectionBase.y, size);
        return;
    }

    const IntVec2 key{sectionBase.x / size, sectionBase.y / size};
    const uint64 packed = TerrainInfo::PackKey(key);
    const TerrainInfo::ComponentEntry* existing = info.components_.Find(packed);
    // 칸을 가진 component가 해제 hook 없이 사라졌으면 비운다(찾은 항목은 지워졌을 수 있다).
    if (existing != nullptr && existing->component != component &&
        TerrainWorldIsGone(world, existing->component)) {
        (void)PurgeGone(info);
        existing = info.components_.Find(packed);
    }

    if (existing != nullptr) {
        if (existing->component == component) {
            return;
        }

        // UE는 맵 검사 Warning과 "Delete Duplicate"다. 먼저 온 것을 지킨다.
        Log::Error(terrain::LogTerrain,
                   "Terrain component '{Name}' (slot {Slot}) overlaps '{Other}' (slot "
                   "{OtherSlot}) at section ({X}, {Y}) and was not added to the terrain index",
                   TerrainWorldObjectName(world, component).View(), component.slot,
                   TerrainWorldObjectName(world, existing->component).View(),
                   existing->component.slot, sectionBase.x, sectionBase.y);
        return;
    }

    if (auto inserted =
            info.components_.Insert(packed, TerrainInfo::ComponentEntry{component, proxy});
        !inserted) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component '{Name}' (slot {Slot}) was not added to the terrain index: "
                   "{Error}",
                   TerrainWorldObjectName(world, component).View(), component.slot,
                   ErrorCodeName(inserted.Error()));
        return;
    }

    if (ProxyEntry* entry = proxies_.Find(proxy)) {
        ++entry->components;
    }

    if (!info.hasBounds_) {
        info.boundsMin_ = key;
        info.boundsMax_ = key;
        info.hasBounds_ = true;
        return;
    }

    info.boundsMin_.x = key.x < info.boundsMin_.x ? key.x : info.boundsMin_.x;
    info.boundsMin_.y = key.y < info.boundsMin_.y ? key.y : info.boundsMin_.y;
    info.boundsMax_.x = key.x > info.boundsMax_.x ? key.x : info.boundsMax_.x;
    info.boundsMax_.y = key.y > info.boundsMax_.y ? key.y : info.boundsMax_.y;
}

void TerrainWorldSubsystem::RemoveComponent(TerrainInfo& info, ObjectHandle component,
                                            IntVec2 sectionBase) noexcept {
    const int32 size = info.componentSizeQuads_;
    ObjectHandle proxy{};
    bool removed = false;
    if (size > 0 && sectionBase.x % size == 0 && sectionBase.y % size == 0) {
        const uint64 packed =
            TerrainInfo::PackKey(IntVec2{sectionBase.x / size, sectionBase.y / size});
        const TerrainInfo::ComponentEntry* found = info.components_.Find(packed);
        if (found != nullptr && found->component == component) {
            proxy = found->proxy;
            removed = info.components_.Erase(packed);
        }
    }

    if (!removed) {
        // sectionBase가 넣은 뒤 바뀌었을 수 있다. 칸을 갖지 않은 component(겹침·배수 아님으로
        // 거부)면 지울 것이 없다.
        auto erased = info.components_.EraseIf(
            [&](const uint64, const TerrainInfo::ComponentEntry& value) noexcept {
                if (value.component != component) {
                    return false;
                }

                proxy = value.proxy;
                return true;
            });
        removed = erased && erased.Value() != 0;
    }

    if (!removed) {
        return;
    }

    if (ProxyEntry* entry = proxies_.Find(proxy); entry != nullptr && entry->components != 0) {
        --entry->components;
    }

    // 칸을 빼면 범위를 다시 구한다(UE와 같다).
    info.RecomputeBounds();
}

#if ROCKS_WITH_EDITOR_DATA
void TerrainWorldSubsystem::SyncRegion(TerrainInfo& info, Terrain* borrowedOwner,
                                       ObjectHandle owner, TerrainRegion* borrowedRegion,
                                       ObjectHandle region) noexcept {
    World& world = *world_;
    auto report = [&](const Result<TerrainRegionSync>& synced) noexcept {
        if (!synced) {
            Log::Error(terrain::LogTerrain,
                       "Terrain region '{Region}' (slot {RegionSlot}) could not be synchronized "
                       "with terrain '{Terrain}' (slot {TerrainSlot}): {Error}",
                       TerrainWorldObjectName(world, region).View(), region.slot,
                       TerrainWorldObjectName(world, owner).View(), owner.slot,
                       ErrorCodeName(synced.Error()));
            return;
        }

        // UE DisplaySynchronizedPropertiesMapcheckWarning — 저장해야 쿠킹이 맞는다.
        if (synced.Value().copiedFields != 0) {
            Log::Warning(terrain::LogTerrain,
                         "Terrain region '{Region}' (slot {RegionSlot}) had {Count} shared "
                         "properties out of sync with terrain '{Terrain}' (slot {TerrainSlot}); "
                         "they were updated, save the level",
                         TerrainWorldObjectName(world, region).View(), region.slot,
                         synced.Value().copiedFields, TerrainWorldObjectName(world, owner).View(),
                         owner.slot);
        }

        // 값이 바뀌었으면 다시 저장할 목록에 넣는다(UE MarkObjectDirty(bInForceResave) — 레벨을
        // 수정됨으로 두는 것은 에디터 TN2d).
        if (synced.Value().copiedFields == 0 && !synced.Value().moved) {
            return;
        }

        for (const ObjectHandle listed : info.modifiedProxies_) {
            if (listed == region) {
                return;
            }
        }

        if (auto added = info.modifiedProxies_.TryPushBack(region); !added) {
            Log::Error(terrain::LogTerrain,
                       "Terrain region '{Region}' (slot {RegionSlot}) was synchronized with its "
                       "terrain but could not be listed for saving: {Error}",
                       TerrainWorldObjectName(world, region).View(), region.slot,
                       ErrorCodeName(added.Error()));
        }
    };

    if (borrowedOwner != nullptr) {
        auto visited = world.With<TerrainRegion>(region, [&](TerrainRegion& value) noexcept {
            report(SyncTerrainRegionWithOwner(world, *borrowedOwner, value));
        });
        if (!visited) {
            report(Result<TerrainRegionSync>::Failure(visited.Error()));
        }

        return;
    }

    auto visited = world.With<Terrain>(owner, [&](Terrain& value) noexcept {
        report(SyncTerrainRegionWithOwner(world, value, *borrowedRegion));
    });
    if (!visited) {
        report(Result<TerrainRegionSync>::Failure(visited.Error()));
    }
}
#endif

} // namespace rocks
