// 지형 World subsystem과 등록 색인(Docs/Design/Terrain 2.7절 TN2c1 — UE
// ULandscapeInfo::RegisterActor· UnregisterActor·RegisterActorComponent·UnregisterActorComponent,
// L/Private/Landscape.cpp:6570–7130, FixupSharedData :5629–5700).
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Patches/TerrainPatchComponent.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"
#include "TerrainObjectGone.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Algorithms.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/Object.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::TerrainWorldSubsystem)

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
    if (auto started = grass_.Initialize(world); !started) {
        return started;
    }

    if (auto started = polyte_.Initialize(); !started) {
        grass_.Deinitialize(world);
        return started;
    }

    world_ = &world;
    return Result<void>::Success();
}

void TerrainWorldSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    const RenderTerrainScene* scene = world.GetRenderTerrainScene();
    if (scene == nullptr || scene->ConnectionSerial() == 0) {
        grass_.Idle();
        polyte_.Idle();
        return;
    }

    RefreshLodConsole(world);
    // 게임 시간이 멈추거나 느려져도 화면의 grass는 실제 시간으로 유지한다.
    grass_.Tick(world, *this, context.unscaledDeltaSeconds);
    polyte_.Tick(world, *this, renderInputSerial_);
}

void TerrainWorldSubsystem::RefreshLodConsole(World& world) noexcept {
    const TerrainLodConsoleValues console = TerrainLodConsoleValues::Current();
    if (console == lodConsole_) {
        return;
    }

    lodConsole_ = console;
    // 색인에 들지 못한 지형(크기가 다르거나 GUID 없음)도 그려지므로 Actor를 모두 본다.
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        auto resent = world.With<TerrainProxy>(
            actor, [](TerrainProxy& proxy) noexcept { return proxy.ResendRenderValues(); });
        if (!resent && resent.Error() == ErrorCode::OutOfMemory) {
            Log::Error(terrain::LogTerrain,
                       "Terrain actor (slot {Slot}) kept its previous LOD render values after a "
                       "console variable changed: {Error}",
                       actor.slot, ErrorCodeName(resent.Error()));
        }
    });
}

void TerrainWorldSubsystem::Deinitialize(World& world) noexcept {
    polyte_.Deinitialize();
    grass_.Deinitialize(world);
    infos_.Clear();
    proxies_.Clear();
    lodGroups_.Clear();
#if ROCKS_WITH_EDITOR_DATA
    splineMeshActors_.Clear();
    patches_.Clear();
    patchesWantingLayer_.Clear();
    brushes_.Clear();
#endif
    world_ = nullptr;
}

const TerrainInfo* TerrainWorldSubsystem::FindInfo(const Guid& guid) const noexcept {
    const usize at = TerrainWorldLowerBound(infos_, guid);
    if (at < infos_.Size() && infos_[at]->TerrainGuid() == guid) {
        return infos_[at].Get();
    }

    return nullptr;
}

#if ROCKS_WITH_EDITOR_DATA
TerrainSelection* TerrainWorldSubsystem::FindSelection(const Guid& guid) noexcept {
    const usize at = TerrainWorldLowerBound(infos_, guid);
    const bool found = at < infos_.Size() && infos_[at]->TerrainGuid() == guid;
    return found ? &infos_[at]->selection_ : nullptr;
}
#endif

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
#if ROCKS_WITH_EDITOR_DATA
    info->serial_ = ++lastInfoSerial_;
#endif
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
#if ROCKS_WITH_EDITOR_DATA
        info.selection_.Reset(proxy.componentSizeQuads);
#endif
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
        if (!info.owner_.IsNull() && terrain::IsObjectGone(world, info.owner_)) {
            (void)PurgeGone(info);
        }

        if (info.owner_.IsNull()) {
            info.owner_ = handle;
            // 키는 주인 값이다(region이 먼저 와 다른 값을 정했을 수 있다 — 복사가 region도 맞춘다).
            info.lodGroupKey_ = proxy.lodGroupKey;
            becameOwner = true;
#if ROCKS_WITH_EDITOR_DATA
            RebuildLayers(info, &proxy);
#endif
        } else {
            // UE와 같다: 먼저 온 주인을 지키고, 이 Actor의 component는 칸 테이블에 넣는다.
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
#if ROCKS_WITH_EDITOR_DATA
            (void)world.With<TerrainComponent>(component,
                                               [this, &info](TerrainComponent& value) noexcept {
                                                   TakeSavedPendingMerge(info, value);
                                               });
#endif
        }
    }

    // 충돌 component도 같은 규칙으로 충돌 칸 테이블에 넣는다(4.6절 1).
    if (auto listed = proxy.TerrainCollisionComponents(components); !listed) {
        Log::Error(terrain::LogTerrain,
                   "The collision components of terrain actor '{Name}' (slot {Slot}) were not "
                   "added to the terrain index: {Error}",
                   TerrainWorldObjectName(world, handle).View(), handle.slot,
                   ErrorCodeName(listed.Error()));
    }

    for (const ObjectHandle component : components) {
        struct CollisionPlacement {
            bool registered = false;
            IntVec2 sectionBase{};
        };

        auto placement = world.With<TerrainCollisionComponent>(
            component, [](TerrainCollisionComponent& value) noexcept {
                return CollisionPlacement{value.IsRegistered(), value.sectionBase};
            });
        if (!placement) {
            Log::Error(terrain::LogTerrain,
                       "Terrain collision component (slot {Slot}) of terrain actor '{Name}' (slot "
                       "{ActorSlot}) was not added to the terrain index: {Error}",
                       component.slot, TerrainWorldObjectName(world, handle).View(), handle.slot,
                       ErrorCodeName(placement.Error()));
            continue;
        }

        if (placement.Value().registered) {
            AddCollisionComponent(info, handle, component, placement.Value().sectionBase);
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    // 주인과 region이 둘 다 등록되는 순간 region을 맞춘다(편집 World만 — UE FixupSharedData·
    // FixupProxiesTransform). 주인이 늦게 오면 그때까지 등록된 region 모두다.
    if (world.Kind() == WorldKind::Editor) {
        // spline component는 지형보다 먼저 등록되어 스스로 요청하지 못했다(놓기, 복제, 붙여넣기,
        // 삭제의 undo — 8.12.3절).
        if (becameOwner && !TerrainSplinesComponent::Find(world, handle).IsNull()) {
            (void)RequestSplineUpdate(guid);
        }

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
#if ROCKS_WITH_EDITOR_DATA
    // 남은 예약을 component에 되돌린다. 파괴된 component는 빌릴 수 없고 예약도 함께 사라진다.
    if (info.fullMerge_ != TerrainMergeKind::None || info.mergeRequests_.Count() != 0) {
        info.components_.ForEach(
            [&](const uint64, const TerrainInfo::ComponentEntry& value) noexcept {
                if (value.proxy == proxy) {
                    (void)world_->With<TerrainComponent>(
                        value.component, [this, &info](TerrainComponent& component) noexcept {
                            KeepPendingMerge(info, component);
                        });
                }
            });
    }
#endif

    // 그 proxy가 가진 칸을 모두 뺀다. 해제 hook 때 World는 component를 이미 파괴 대기로 두어
    // TerrainComponents가 비므로 칸 테이블의 proxy로 찾는다.
    auto erased = info.components_.EraseIf(
        [&](const uint64, const TerrainInfo::ComponentEntry& value) noexcept {
            if (value.proxy != proxy) {
                return false;
            }

            (void)info.componentKeys_.Erase(value.component);
#if ROCKS_WITH_EDITOR_DATA
            (void)info.mergeRequests_.Erase(value.component);
            (void)info.editRevisions_.Erase(value.component);
            (void)info.renderComponents_.Erase(value.component);
            (void)info.renderWeights_.Erase(value.component);
            info.selection_.RemoveComponents(Span<const ObjectHandle>(&value.component, 1));
#endif
            return true;
        });
    if (erased && erased.Value() != 0) {
        info.RecomputeBounds();
        info.ComponentsChanged();
    }

    (void)info.collisionComponents_.EraseIf(
        [&](const uint64, const TerrainInfo::ComponentEntry& value) noexcept {
            if (value.proxy != proxy) {
                return false;
            }

            (void)info.collisionKeys_.Erase(value.component);
            return true;
        });

    ++renderInputSerial_;
#if ROCKS_WITH_EDITOR_DATA
    ++grassInputSerial_;
#endif

    (void)proxies_.Erase(proxy);
    for (usize index = 0; index < info.proxies_.Size(); ++index) {
        if (info.proxies_[index] == proxy) {
            (void)info.proxies_.TryRemoveAt(index);
            break;
        }
    }

    if (info.owner_ == proxy) {
        info.owner_ = ObjectHandle{};
#if ROCKS_WITH_EDITOR_DATA
        RebuildLayers(info, nullptr);
#endif
    }

    for (usize index = 0; index < info.regions_.Size(); ++index) {
        if (info.regions_[index].proxy == proxy) {
            (void)info.regions_.TryRemoveAt(index);
            break;
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    for (usize index = 0; index < info.renderProxies_.Size(); ++index) {
        if (info.renderProxies_[index] == proxy) {
            (void)info.renderProxies_.TryRemoveAt(index);
            break;
        }
    }

    for (usize index = 0; index < info.modifiedProxies_.Size(); ++index) {
        if (info.modifiedProxies_[index] == proxy) {
            (void)info.modifiedProxies_.TryRemoveAt(index);
            break;
        }
    }
#endif
}

bool TerrainWorldSubsystem::PruneGone(const Guid& terrainGuid) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    return info != nullptr && PurgeGone(*info);
}

bool TerrainWorldSubsystem::PurgeGone(TerrainInfo& info) noexcept {
    World& world = *world_;
    bool purged = false;
    for (usize index = 0; index < info.proxies_.Size();) {
        const ObjectHandle proxy = info.proxies_[index];
        if (!terrain::IsObjectGone(world, proxy)) {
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
            if (!terrain::IsObjectGone(world, value.component)) {
                return false;
            }

            Log::Warning(terrain::LogTerrain,
                         "Terrain component (slot {Slot}) was destroyed outside the World API and "
                         "was removed from the terrain index",
                         value.component.slot);
            (void)info.componentKeys_.Erase(value.component);
#if ROCKS_WITH_EDITOR_DATA
            (void)info.mergeRequests_.Erase(value.component);
            (void)info.editRevisions_.Erase(value.component);
            (void)info.renderComponents_.Erase(value.component);
            (void)info.renderWeights_.Erase(value.component);
            info.selection_.RemoveComponents(Span<const ObjectHandle>(&value.component, 1));
            // 남은 component의 배치를 다시 정한다(빠진 자리의 텍스처를 놓는다).
            if (info.IsRegistered(value.proxy)) {
                ReserveRenderData(info, value.proxy);
            }
#endif
            if (ProxyEntry* entry = proxies_.Find(value.proxy);
                entry != nullptr && entry->components != 0) {
                --entry->components;
            }

            return true;
        });
    if (erased && erased.Value() != 0) {
        info.RecomputeBounds();
        info.ComponentsChanged();
        purged = true;
        ++renderInputSerial_;
#if ROCKS_WITH_EDITOR_DATA
        ++grassInputSerial_;
#endif
    }

    auto erasedCollision = info.collisionComponents_.EraseIf(
        [&](const uint64, const TerrainInfo::ComponentEntry& value) noexcept {
            if (!terrain::IsObjectGone(world, value.component)) {
                return false;
            }

            Log::Warning(terrain::LogTerrain,
                         "Terrain collision component (slot {Slot}) was destroyed outside the "
                         "World API and was removed from the terrain index",
                         value.component.slot);
            (void)info.collisionKeys_.Erase(value.component);
            return true;
        });
    if (erasedCollision && erasedCollision.Value() != 0) {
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
#if ROCKS_WITH_EDITOR_DATA
        TakeSavedPendingMerge(*info, component);
#endif
    }
}

void TerrainWorldSubsystem::UnregisterComponent(TerrainComponent& component) noexcept {
    const ProxyEntry* entry = proxies_.Find(component.GetOwner());
    if (entry == nullptr) {
        return;
    }

    if (TerrainInfo* info = FindMutableInfo(entry->guid)) {
#if ROCKS_WITH_EDITOR_DATA
        KeepPendingMerge(*info, component);
#endif
        RemoveComponent(*info, component.Handle());
    }
}

void TerrainWorldSubsystem::RegisterCollisionComponent(
    TerrainCollisionComponent& component) noexcept {
    const ObjectHandle owner = component.GetOwner();
    const ProxyEntry* entry = proxies_.Find(owner);
    if (entry == nullptr) {
        return;
    }

    if (TerrainInfo* info = FindMutableInfo(entry->guid)) {
        AddCollisionComponent(*info, owner, component.Handle(), component.sectionBase);
    }
}

void TerrainWorldSubsystem::UnregisterCollisionComponent(
    TerrainCollisionComponent& component) noexcept {
    const ProxyEntry* entry = proxies_.Find(component.GetOwner());
    if (entry == nullptr) {
        return;
    }

    if (TerrainInfo* info = FindMutableInfo(entry->guid)) {
        RemoveCollisionComponent(*info, component.Handle());
    }
}

void TerrainWorldSubsystem::RefreshOwnerSettings(TerrainProxy& proxy) noexcept {
    const ObjectHandle handle = proxy.Handle();
    const ProxyEntry* entry = proxies_.Find(handle);
    if (entry == nullptr) {
        return;
    }

    TerrainInfo* info = FindMutableInfo(entry->guid);
    if (info == nullptr || info->owner_ != handle) {
        return;
    }

    info->lodGroupKey_ = proxy.lodGroupKey;
#if ROCKS_WITH_EDITOR_DATA
    RebuildLayers(*info, &proxy);
#endif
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
        terrain::IsObjectGone(world, existing->component)) {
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

    // 같은 component가 다른 칸에 이미 있다(등록 뒤 sectionBase가 바뀌고 다시 등록됐다). 칸 테이블과
    // 역 테이블이 어긋나지 않게 넣지 않는다.
    if (const uint64* previous = info.componentKeys_.Find(component)) {
        const IntVec2 previousKey = TerrainInfo::UnpackKey(*previous);
        Log::Error(terrain::LogTerrain,
                   "Terrain component '{Name}' (slot {Slot}) is already in the terrain index at "
                   "component ({PreviousX}, {PreviousY}) and was not added again at ({X}, {Y})",
                   TerrainWorldObjectName(world, component).View(), component.slot, previousKey.x,
                   previousKey.y, key.x, key.y);
        return;
    }

    Result<void> added = Result<void>::Success();
    if (auto inserted =
            info.components_.Insert(packed, TerrainInfo::ComponentEntry{component, proxy});
        !inserted) {
        added = Result<void>::Failure(inserted.Error());
    } else if (auto keyed = info.componentKeys_.Insert(component, packed); !keyed) {
        (void)info.components_.Erase(packed);
        added = Result<void>::Failure(keyed.Error());
    }

    if (!added) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component '{Name}' (slot {Slot}) was not added to the terrain index: "
                   "{Error}",
                   TerrainWorldObjectName(world, component).View(), component.slot,
                   ErrorCodeName(added.Error()));
        return;
    }

    if (ProxyEntry* entry = proxies_.Find(proxy)) {
        ++entry->components;
    }

    info.ComponentsChanged();
    info.components_.Find(packed)->renderRevision = ++renderInputSerial_;
    grass_.NoteComponent(info.TerrainGuid(), key);
#if ROCKS_WITH_EDITOR_DATA
    NoteMerged(info, component);
    // 새 component는 그 proxy의 heightmap 배치에 자리가 있어야 한다.
    ReserveRenderData(info, proxy);
#endif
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

void TerrainWorldSubsystem::ComponentGrassChanged(const TerrainComponent& component) noexcept {
    const ProxyEntry* entry = proxies_.Find(component.GetOwner());
    const TerrainInfo* info = entry == nullptr ? nullptr : FindInfo(entry->guid);
    if (info == nullptr) {
        return;
    }

    if (const Optional<IntVec2> key = info->ComponentKey(component.Handle()); key.HasValue()) {
        grass_.NoteComponent(entry->guid, *key);
    }
}

void TerrainWorldSubsystem::ComponentRenderStateChanged(
    const TerrainComponent& component) noexcept {
    const ProxyEntry* entry = proxies_.Find(component.GetOwner());
    TerrainInfo* info = entry == nullptr ? nullptr : FindMutableInfo(entry->guid);
    const uint64* key = info == nullptr ? nullptr : info->componentKeys_.Find(component.Handle());
    if (TerrainInfo::ComponentEntry* found =
            key == nullptr ? nullptr : info->components_.Find(*key)) {
        found->renderRevision = ++renderInputSerial_;
    }
}

void TerrainWorldSubsystem::ComponentCustomPrimitiveDataChanged(
    const TerrainComponent& component) noexcept {
    polyte_.CustomPrimitiveDataChanged(component.PolyteMesh());
}

void TerrainWorldSubsystem::ProxyMaterialParameterChanged(
    ObjectHandle proxy, const TerrainMaterialParameterValue& value, bool canApply,
    uint64 previousRevision, uint64 revision) noexcept {
    if (canApply && world_ != nullptr) {
        polyte_.ApplyMaterialParameter(*world_, proxy, value, previousRevision, revision);
    } else {
        ++renderInputSerial_;
    }
}

void TerrainWorldSubsystem::RemoveComponent(TerrainInfo& info, ObjectHandle component) noexcept {
    // 넣을 때의 칸 키로 찾는다(sectionBase가 그 뒤 바뀌었어도). 칸을 갖지 않은 component(겹침·배수
    // 아님으로 거부)면 지울 것이 없다.
    const uint64* packed = info.componentKeys_.Find(component);
    if (packed == nullptr) {
        return;
    }

    const uint64 key = *packed;
    (void)info.componentKeys_.Erase(component);
    const TerrainInfo::ComponentEntry* found = info.components_.Find(key);
    if (found == nullptr || found->component != component) {
        return;
    }

    const ObjectHandle proxy = found->proxy;
    (void)info.components_.Erase(key);

    if (ProxyEntry* entry = proxies_.Find(proxy); entry != nullptr && entry->components != 0) {
        --entry->components;
    }

    ++renderInputSerial_;

#if ROCKS_WITH_EDITOR_DATA
    (void)info.mergeRequests_.Erase(component);
    (void)info.editRevisions_.Erase(component);
    (void)info.renderComponents_.Erase(component);
    (void)info.renderWeights_.Erase(component);
    info.selection_.RemoveComponents(Span<const ObjectHandle>(&component, 1));
    ++grassInputSerial_;
    // 남은 component의 배치를 다시 만든다(빈 텍스처와 자리를 돌려준다).
    ReserveRenderData(info, proxy);
#endif

    // 칸을 빼면 범위를 다시 구한다(UE와 같다).
    info.RecomputeBounds();
    info.ComponentsChanged();
}

void TerrainWorldSubsystem::AddCollisionComponent(TerrainInfo& info, ObjectHandle proxy,
                                                  ObjectHandle component,
                                                  IntVec2 sectionBase) noexcept {
    World& world = *world_;
    const int32 size = info.componentSizeQuads_;
    if (size <= 0 || sectionBase.x % size != 0 || sectionBase.y % size != 0) {
        Log::Error(terrain::LogTerrain,
                   "Terrain collision component '{Name}' (slot {Slot}) was not added to the "
                   "terrain index: its section base ({X}, {Y}) is not a multiple of the component "
                   "size {Size}",
                   TerrainWorldObjectName(world, component).View(), component.slot, sectionBase.x,
                   sectionBase.y, size);
        return;
    }

    const IntVec2 key{sectionBase.x / size, sectionBase.y / size};
    const uint64 packed = TerrainInfo::PackKey(key);
    const TerrainInfo::ComponentEntry* existing = info.collisionComponents_.Find(packed);
    // 칸을 가진 충돌 component가 해제 hook 없이 사라졌으면 비운다.
    if (existing != nullptr && existing->component != component &&
        terrain::IsObjectGone(world, existing->component)) {
        (void)PurgeGone(info);
        existing = info.collisionComponents_.Find(packed);
    }

    // 칸을 가진 짝이 파괴 대기면(정리 전 — 다음 Tick에 등록 해제) 새 짝이 칸을 넘겨받는다(UE
    // DestroyComponent는 즉시 등록을 해제한다 — 4.6절 1). 옛 짝의 해제는 칸이 자기 것일 때만
    // 칸을 비운다.
    if (existing != nullptr && existing->component != component) {
        auto state = world.GetComponentState(existing->component);
        if (state && state.Value() == ComponentState::PendingDestroy) {
            (void)info.collisionComponents_.Erase(packed);
            existing = nullptr;
        }
    }

    if (existing != nullptr) {
        if (existing->component == component) {
            return;
        }

        // 렌더 칸 테이블과 같다: 먼저 온 것을 지킨다.
        Log::Error(terrain::LogTerrain,
                   "Terrain collision component '{Name}' (slot {Slot}) overlaps '{Other}' (slot "
                   "{OtherSlot}) at section ({X}, {Y}) and was not added to the terrain index",
                   TerrainWorldObjectName(world, component).View(), component.slot,
                   TerrainWorldObjectName(world, existing->component).View(),
                   existing->component.slot, sectionBase.x, sectionBase.y);
        return;
    }

    if (const uint64* previous = info.collisionKeys_.Find(component)) {
        const IntVec2 previousKey = TerrainInfo::UnpackKey(*previous);
        Log::Error(terrain::LogTerrain,
                   "Terrain collision component '{Name}' (slot {Slot}) is already in the terrain "
                   "index at component ({PreviousX}, {PreviousY}) and was not added again at ({X}, "
                   "{Y})",
                   TerrainWorldObjectName(world, component).View(), component.slot, previousKey.x,
                   previousKey.y, key.x, key.y);
        return;
    }

    Result<void> added = Result<void>::Success();
    if (auto inserted =
            info.collisionComponents_.Insert(packed, TerrainInfo::ComponentEntry{component, proxy});
        !inserted) {
        added = Result<void>::Failure(inserted.Error());
    } else if (auto keyed = info.collisionKeys_.Insert(component, packed); !keyed) {
        (void)info.collisionComponents_.Erase(packed);
        added = Result<void>::Failure(keyed.Error());
    }

    if (!added) {
        Log::Error(terrain::LogTerrain,
                   "Terrain collision component '{Name}' (slot {Slot}) was not added to the "
                   "terrain index: {Error}",
                   TerrainWorldObjectName(world, component).View(), component.slot,
                   ErrorCodeName(added.Error()));
    }
}

void TerrainWorldSubsystem::RemoveCollisionComponent(TerrainInfo& info,
                                                     ObjectHandle component) noexcept {
    const uint64* packed = info.collisionKeys_.Find(component);
    if (packed == nullptr) {
        return;
    }

    const uint64 key = *packed;
    (void)info.collisionKeys_.Erase(component);
    const TerrainInfo::ComponentEntry* found = info.collisionComponents_.Find(key);
    if (found != nullptr && found->component == component) {
        (void)info.collisionComponents_.Erase(key);
    }
}

#if ROCKS_WITH_EDITOR_DATA
TerrainMergeKind
TerrainWorldSubsystem::PendingMergeOf(const TerrainComponent& component) const noexcept {
    const ProxyEntry* entry = proxies_.Find(component.GetOwner());
    const TerrainInfo* info = entry != nullptr ? FindInfo(entry->guid) : nullptr;
    if (info == nullptr || info->componentKeys_.Find(component.Handle()) == nullptr) {
        return TerrainMergeKind::None;
    }

    const TerrainMergeKind* own = info->mergeRequests_.Find(component.Handle());
    return own != nullptr ? info->fullMerge_ | *own : info->fullMerge_;
}

void TerrainWorldSubsystem::TakeSavedPendingMerge(TerrainInfo& info,
                                                  TerrainComponent& component) noexcept {
    TerrainComponentEditData* data = component.EditData();
    if (data == nullptr || data->merged.pending == TerrainMergeKind::None ||
        info.componentKeys_.Find(component.Handle()) == nullptr) {
        return;
    }

    if (auto requested = RequestMerge(info.TerrainGuid(), component.Handle(), data->merged.pending);
        !requested) {
        Log::Error(terrain::LogTerrain,
                   "Terrain component at section ({X}, {Y}) was saved with an unfinished merge "
                   "that could not be requested again: {Error}",
                   component.sectionBase.x, component.sectionBase.y,
                   ErrorCodeName(requested.Error()));
        return;
    }

    data->merged.pending = TerrainMergeKind::None;
    ++restoredMergeSerial_;
    // 병합한 결과가 저장되게 한다.
    if (auto noted = NoteProxyModified(info.TerrainGuid(), component.GetOwner()); !noted) {
        Log::Warning(terrain::LogTerrain,
                     "Terrain component at section ({X}, {Y}) finishes a saved merge, but its "
                     "actor could not be marked for saving: {Error}",
                     component.sectionBase.x, component.sectionBase.y,
                     ErrorCodeName(noted.Error()));
    }
}

void TerrainWorldSubsystem::KeepPendingMerge(const TerrainInfo& info,
                                             TerrainComponent& component) noexcept {
    TerrainComponentEditData* data = component.EditData();
    if (data == nullptr || info.componentKeys_.Find(component.Handle()) == nullptr) {
        return;
    }

    if (const TerrainMergeKind* own = info.mergeRequests_.Find(component.Handle())) {
        data->merged.pending = data->merged.pending | *own;
    }

    data->merged.pending = data->merged.pending | info.fullMerge_;
}

Result<void> TerrainWorldSubsystem::RequestMerge(const Guid& terrainGuid, ObjectHandle component,
                                                 TerrainMergeKind kind) noexcept {
    if (!IsValidTerrainMergeKind(kind)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 칸 테이블에 있는 component만 예약한다(빠진 component의 예약은 처리할 곳이 없다). World API 밖
    // 파괴로 사라진 component는 정리하고 거부한다(AddComponent와 같은 규칙).
    if (info->componentKeys_.Find(component) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (terrain::IsObjectGone(*world_, component)) {
        (void)PurgeGone(*info);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 예약이 실패해도 편집 소스는 이미 바뀌었다.
    info->NoteEdited(component);
    if (TerrainMergeKind* existing = info->mergeRequests_.Find(component)) {
        *existing = *existing | kind;
        return Result<void>::Success();
    }

    if (auto inserted = info->mergeRequests_.Insert(component, kind); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    return Result<void>::Success();
}

Result<void> TerrainWorldSubsystem::RequestFullMerge(const Guid& terrainGuid,
                                                     TerrainMergeKind kind) noexcept {
    if (!IsValidTerrainMergeKind(kind)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    info->NoteAllEdited();
    info->fullMerge_ = info->fullMerge_ | kind;
    return Result<void>::Success();
}

Result<void> TerrainWorldSubsystem::TakeMergeRequests(const Guid& terrainGuid,
                                                      TerrainMergeBatch& out) noexcept {
    out.full = TerrainMergeKind::None;
    out.components.Clear();
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 칸 키 행 우선 순서로 담는다(테이블 순서는 정해져 있지 않다 — 결과가 결정적이도록).
    struct Keyed {
        IntVec2 key{};
        TerrainMergeRequest request{};
    };

    Array<Keyed> keyed(TerrainAllocator());
    if (auto reserved = keyed.TryReserve(info->mergeRequests_.Count()); !reserved) {
        return reserved;
    }

    info->components_.ForEach(
        [&](const uint64 packed, const TerrainInfo::ComponentEntry& value) noexcept {
            if (const TerrainMergeKind* kind = info->mergeRequests_.Find(value.component)) {
                (void)keyed.TryPushBack(Keyed{TerrainInfo::UnpackKey(packed),
                                              TerrainMergeRequest{value.component, *kind}});
            }
        });
    // 예약은 칸 테이블의 component에만 있다(칸을 빼는 모든 길이 예약도 지운다). 짝이 없는 예약은
    // 계약 위반이라 버리기 전에 알린다.
    if (keyed.Size() != info->mergeRequests_.Count()) {
        Log::Error(terrain::LogTerrain,
                   "{Count} terrain merge requests had no component in the terrain index and were "
                   "dropped",
                   info->mergeRequests_.Count() - keyed.Size());
    }

    algo::Sort(keyed.View(), [](const Keyed& left, const Keyed& right) noexcept {
        return left.key.y != right.key.y ? left.key.y < right.key.y : left.key.x < right.key.x;
    });
    if (auto reserved = out.components.TryReserve(keyed.Size()); !reserved) {
        return reserved;
    }

    for (const Keyed& entry : keyed) {
        (void)out.components.TryPushBack(entry.request);
    }

    out.full = info->fullMerge_;
    if (!out.IsEmpty()) {
        // 바꾼 것이 없는 병합도 끝난 것을 알려야 한다: 병합을 기다리던 Polyte 묶음이 다시 본다.
        ++renderInputSerial_;
    }

    info->fullMerge_ = TerrainMergeKind::None;
    info->mergeRequests_.Clear();
    return Result<void>::Success();
}

bool TerrainWorldSubsystem::HasMergeRequests(const Guid& terrainGuid) const noexcept {
    const TerrainInfo* info = FindInfo(terrainGuid);
    return info != nullptr &&
           (info->fullMerge_ != TerrainMergeKind::None || info->mergeRequests_.Count() != 0);
}

bool TerrainWorldSubsystem::HasMergeRequests(const Guid& terrainGuid,
                                             TerrainMergeKind kinds) const noexcept {
    const TerrainInfo* info = FindInfo(terrainGuid);
    if (info == nullptr) {
        return false;
    }

    bool isFound = HasTerrainMergeKind(info->fullMerge_, kinds);
    info->mergeRequests_.ForEach([&](const ObjectHandle&, TerrainMergeKind kind) noexcept {
        isFound = isFound || HasTerrainMergeKind(kind, kinds);
    });
    return isFound;
}

Result<void> TerrainWorldSubsystem::ClearModifiedProxies(const Guid& terrainGuid) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    info->modifiedProxies_.Clear();
    return Result<void>::Success();
}

Result<void> TerrainWorldSubsystem::NoteProxyModified(const Guid& terrainGuid,
                                                      ObjectHandle proxy) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr || !info->proxies_.Contains(proxy)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return info->modifiedProxies_.Contains(proxy) ? Result<void>::Success()
                                                  : info->modifiedProxies_.TryPushBack(proxy);
}

Result<void> TerrainWorldSubsystem::RequestSplineUpdate(const Guid& terrainGuid) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ++splineRequestSerial_;
    info->splineRequest_ = splineRequestSerial_;
    info->splineMeshRequest_ = splineRequestSerial_;
    return Result<void>::Success();
}

void TerrainWorldSubsystem::RequestAllSplineUpdates() noexcept {
    for (usize index = 0; index < InfoCount(); ++index) {
        (void)RequestSplineUpdate(InfoAt(index).TerrainGuid());
    }
}

uint64 TerrainWorldSubsystem::SplineRequest(const Guid& terrainGuid) const noexcept {
    const TerrainInfo* info = FindInfo(terrainGuid);
    return info != nullptr ? info->splineRequest_ : 0;
}

void TerrainWorldSubsystem::FinishSplineUpdate(const Guid& terrainGuid) noexcept {
    if (TerrainInfo* info = FindMutableInfo(terrainGuid)) {
        info->splineRequest_ = 0;
    }
}

Result<void> TerrainWorldSubsystem::RequestSplineMeshUpdate(const Guid& terrainGuid) noexcept {
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ++splineRequestSerial_;
    info->splineMeshRequest_ = splineRequestSerial_;
    return Result<void>::Success();
}

void TerrainWorldSubsystem::RequestAllSplineMeshUpdates() noexcept {
    for (usize index = 0; index < InfoCount(); ++index) {
        (void)RequestSplineMeshUpdate(InfoAt(index).TerrainGuid());
    }
}

uint64 TerrainWorldSubsystem::SplineMeshRequest(const Guid& terrainGuid) const noexcept {
    const TerrainInfo* info = FindInfo(terrainGuid);
    return info != nullptr ? info->splineMeshRequest_ : 0;
}

void TerrainWorldSubsystem::FinishSplineMeshUpdate(const Guid& terrainGuid) noexcept {
    if (TerrainInfo* info = FindMutableInfo(terrainGuid)) {
        info->splineMeshRequest_ = 0;
    }
}

void TerrainWorldSubsystem::RegisterSplineMeshes(const TerrainSplineMeshesActor& actor) noexcept {
    const ObjectHandle handle = actor.Handle();
    if (world_ == nullptr || splineMeshActors_.Contains(handle)) {
        return;
    }

    if (auto added = splineMeshActors_.TryPushBack(handle); !added) {
        Log::Error(terrain::LogTerrain,
                   "The terrain spline meshes of actor '{Name}' (slot {Slot}) will not be updated: "
                   "{Error}",
                   TerrainWorldObjectName(*world_, handle).View(), handle.slot,
                   ErrorCodeName(added.Error()));
    }
}

void TerrainWorldSubsystem::UnregisterSplineMeshes(const TerrainSplineMeshesActor& actor) noexcept {
    for (usize index = splineMeshActors_.Size(); index > 0; --index) {
        if (splineMeshActors_[index - 1] == actor.Handle()) {
            (void)splineMeshActors_.TryRemoveAt(index - 1, 1);
        }
    }
}

void TerrainWorldSubsystem::RegisterPatch(const TerrainPatchComponent& patch) noexcept {
    const ObjectHandle handle = patch.Handle();
    if (world_ == nullptr || patches_.Contains(handle) ||
        world_->IsTransientActor(patch.GetOwner())) {
        return;
    }

    if (auto added = patches_.TryPushBack(handle); !added) {
        Log::Error(terrain::LogTerrain,
                   "The terrain patch '{Name}' (slot {Slot}) will not change the terrain: {Error}",
                   TerrainWorldObjectName(*world_, handle).View(), handle.slot,
                   ErrorCodeName(added.Error()));
        return;
    }

    NotePatchChanged();
}

void TerrainWorldSubsystem::UnregisterPatch(const TerrainPatchComponent& patch) noexcept {
    for (usize index = patches_.Size(); index > 0; --index) {
        if (patches_[index - 1] == patch.Handle()) {
            (void)patches_.TryRemoveAt(index - 1, 1);
            NotePatchChanged();
        }
    }
}

void TerrainWorldSubsystem::RegisterBrush(const TerrainBrush& brush) noexcept {
    const ObjectHandle handle = brush.Handle();
    if (world_ == nullptr || brushes_.Contains(handle) || world_->IsTransientActor(handle)) {
        return;
    }

    if (auto added = brushes_.TryPushBack(handle); !added) {
        Log::Error(terrain::LogTerrain,
                   "The terrain brush '{Name}' (slot {Slot}) will not change the terrain: {Error}",
                   TerrainWorldObjectName(*world_, handle).View(), handle.slot,
                   ErrorCodeName(added.Error()));
        return;
    }

    NoteBrushChanged();
}

void TerrainWorldSubsystem::UnregisterBrush(const TerrainBrush& brush) noexcept {
    for (usize index = brushes_.Size(); index > 0; --index) {
        if (brushes_[index - 1] == brush.Handle()) {
            (void)brushes_.TryRemoveAt(index - 1, 1);
            NoteBrushChanged();
        }
    }
}

void TerrainWorldSubsystem::NotePatchWantsLayer(const TerrainPatchComponent& patch) noexcept {
    if (patchesWantingLayer_.Contains(patch.Handle())) {
        return;
    }

    if (auto added = patchesWantingLayer_.TryPushBack(patch.Handle()); !added) {
        Log::Error(terrain::LogTerrain,
                   "The terrain patch '{Name}' will not get an edit layer in its new terrain: "
                   "{Error}",
                   TerrainWorldObjectName(*world_, patch.Handle()).View(),
                   ErrorCodeName(added.Error()));
    }
}

void TerrainWorldSubsystem::RebuildLayers(TerrainInfo& info, const TerrainProxy* owner) noexcept {
    const Array<TerrainInfoLayer> previous = Move(info.layers_);
    info.layers_ = Array<TerrainInfoLayer>(TerrainAllocator());
    if (owner != nullptr) {
        FillLayers(info, *owner);
    }

    bool isSame = previous.Size() == info.layers_.Size();
    for (usize index = 0; isSame && index < previous.Size(); ++index) {
        isSame = previous[index] == info.layers_[index];
    }

    info.layersRevision_ += isSame ? 0 : 1;
}

void TerrainWorldSubsystem::FillLayers(TerrainInfo& info, const TerrainProxy& owner) noexcept {
    // 구멍 layer 이름이 pool에 없으면 그 이름의 칠 layer도 없다(NotFound만 — 다른 실패는 Error).
    Name holeName{};
    const NamePool* pool = world_->Objects().Names();
    if (pool == nullptr && !owner.targetLayers.IsEmpty()) {
        Log::Error(terrain::LogTerrain,
                   "The terrain hole layer slot of terrain '{Terrain}' (slot {Slot}) was not "
                   "filled: the world has no name pool",
                   TerrainWorldObjectName(*world_, owner.Handle()).View(), owner.Handle().slot);
    }

    if (pool != nullptr) {
        auto found = pool->TryFind(EngineTerrainHoleLayerName);
        if (found) {
            holeName = found.Value();
        } else if (found.Error() != ErrorCode::NotFound) {
            Log::Error(terrain::LogTerrain,
                       "The terrain hole layer name could not be looked up while listing the "
                       "paint layers of terrain '{Terrain}' (slot {Slot}): {Error}",
                       TerrainWorldObjectName(*world_, owner.Handle()).View(), owner.Handle().slot,
                       ErrorCodeName(found.Error()));
        }
    }

    Result<void> listed = Result<void>::Success();
    owner.targetLayers.ForEach(
        [&](const Name& name, const TerrainTargetLayerSettings& settings) noexcept {
            if (!listed) {
                return;
            }

            TerrainInfoLayer layer{name, settings.layerInfo.asset};
            if (layer.layerInfo == AssetId{} && holeName != Name{} && name == holeName) {
                layer.layerInfo = EngineTerrainHoleLayerId;
            }

            listed = info.layers_.TryPushBack(layer);
        });
    if (!listed) {
        info.layers_.Clear();
        Log::Error(terrain::LogTerrain,
                   "The paint layer list of terrain '{Terrain}' (slot {Slot}) could not be built "
                   "and is empty: {Error}",
                   TerrainWorldObjectName(*world_, owner.Handle()).View(), owner.Handle().slot,
                   ErrorCodeName(listed.Error()));
    }
}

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
