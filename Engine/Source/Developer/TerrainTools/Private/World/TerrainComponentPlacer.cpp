// 지형에 component를 놓기와 region 만들기(Docs/Design/Terrain 9.8.2절, 9.8.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainComponentPlacer.h"
#include "TerrainComponentSetup.h"

#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainActorSpawn.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainComponentAdd.h>
#include <TerrainTools/Edit/TerrainComponentPrepare.h>
#include <TerrainTools/Edit/TerrainSpawnPrepare.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainRegionGrid.h>
#include <World/Actor.h>
#include <World/EntityRef.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// component 하나는 그리는 것과 충돌 짝, 둘이다.
constexpr usize PartsPerComponent = 2;
// 표시 이름의 칸 부분이 들 자리다. 넘으면 할당한다.
constexpr usize RegionSuffixBytes = 48;

// 등록 전에 component 하나를 채우는 준비 단계다.
class PlacerTilePrepare final : public TerrainComponentPrepare {
public:
    ObjectHandle proxy;
    TerrainComponentPlacement placement;
    TerrainNewComponent* source = nullptr;
    TerrainComponentPlacer::Progress* progress = nullptr;

    Result<void> Prepare(World& world, ObjectHandle component) noexcept override {
        *progress = {StringView("create a component"), source->key};
        return TerrainFillComponent(world, proxy, component, placement, *source);
    }
};

// 등록 전에 충돌 짝 하나를 채우는 준비 단계다.
class PlacerCollisionPrepare final : public TerrainComponentPrepare {
public:
    TerrainComponentPlacement placement;
    TerrainNewComponent* source = nullptr;
    TerrainComponentPlacer::Progress* progress = nullptr;

    Result<void> Prepare(World& world, ObjectHandle component) noexcept override {
        *progress = {StringView("create a collision component"), source->key};
        return TerrainFillCollision(world, component, placement, *source);
    }
};

// 등록 전의 region Actor를 주인의 값과 component로 채운다.
class PlacerRegionPrepare final : public TerrainSpawnPrepare {
public:
    ObjectHandle owner;
    ObjectHandle level;
    IntVec2 cell;
    IntVec2 sectionBase;
    // 이 region에 넣을 component들이다.
    Array<TerrainNewComponent*> sources{TerrainAllocator()};
    TerrainComponentPlacer::Progress* progress = nullptr;

    Result<void> Prepare(World& world, ObjectHandle actor) noexcept override {
        *progress = {StringView("set up a region"), sources[0]->key};
        if (auto set = SetRegion(world, actor); !set) {
            return set;
        }

        progress->what = StringView("add the components of a region");
        for (TerrainNewComponent* source : sources) {
            progress->key = source->key;
            const TerrainComponentPlacement placement =
                TerrainComponentPlacement::Of(sizing_, source->key, sectionBase);
            if (auto added = TerrainAddProxyComponent(world, actor, placement, *source); !added) {
                return added;
            }
        }

        progress->what = StringView("finish spawning a region");
        return Result<void>::Success();
    }

private:
    Result<void> SetRegion(World& world, ObjectHandle actor) noexcept {
        auto reference = world.MakeEntityRef(TerrainAllocator(), owner, level);
        if (!reference) {
            return Result<void>::Failure(reference.Error());
        }

        return world.With<TerrainRegion>(actor, [&](TerrainRegion& region) noexcept {
            return world.With<Terrain>(owner, [&](Terrain& source) noexcept -> Result<void> {
                if (auto assigned = AssignTerrainSharedProperties(world, source, region);
                    !assigned) {
                    return assigned;
                }

                sizing_.subsectionSizeQuads = source.subsectionSizeQuads;
                sizing_.numSubsections = source.numSubsections;
                region.terrainGuid = source.terrainGuid;
                region.componentSizeQuads = source.componentSizeQuads;
                region.subsectionSizeQuads = source.subsectionSizeQuads;
                region.numSubsections = source.numSubsections;
                region.sectionBase = sectionBase;
                if (auto assigned = region.terrain.Assign(reference.Value()); !assigned) {
                    return assigned;
                }

                if (auto set = region.SetRuntimeGrid(source.RuntimeGrid()); !set) {
                    return set;
                }

                if (auto set = region.SetWorldLayers(source.WorldLayers()); !set) {
                    return set;
                }

                if (auto set = region.SetSpatiallyLoaded(source.newRegionsSpatiallyLoaded); !set) {
                    return set;
                }

                return SetLabel(source, region);
            });
        });
    }

    // "<지형 이름>_Region_X<칸 x>_Y<칸 y>"다. 너무 길면 지형 이름을 뺀다.
    Result<void> SetLabel(const Terrain& source, TerrainRegion& region) const noexcept {
        StringBuilder<RegionSuffixBytes> suffix(TerrainAllocator());
        if (auto made = suffix.TryAppendFormat("Region_X{}_Y{}", cell.x, cell.y); !made) {
            return made;
        }

        const StringView base = source.Label();
        if (base.IsEmpty() ||
            base.ByteCount() + 1 + suffix.View().ByteCount() > Actor::MaxLabelBytes) {
            return region.SetLabel(suffix.View());
        }

        StringBuilder<Actor::MaxLabelBytes> label(TerrainAllocator());
        if (auto made = label.TryAppendFormat("{}_{}", base, suffix.View()); !made) {
            return made;
        }

        return region.SetLabel(label.View());
    }

    TerrainSizing sizing_;
};

// 이 지형의 region을 sectionBase로 찾는 테이블을 만든다. 둘 이상이면 색인에서 앞선 것을 쓰고,
// 파괴를 기다리는 region은 뺀다.
Result<void> PlacerListRegions(World& world, const TerrainInfo& info,
                               HashMap<uint64, ObjectHandle>& out) noexcept {
    for (usize index = 0; index < info.RegionCount(); ++index) {
        const ObjectHandle region = info.RegionAt(index);
        if (world.IsPendingDestroy(region)) {
            continue;
        }

        auto base = world.With<TerrainProxy>(
            region, [](TerrainProxy& proxy) noexcept { return proxy.sectionBase; });
        if (!base) {
            return Result<void>::Failure(base.Error());
        }

        const uint64 key = TerrainComponentKeys::Pack(base.Value());
        if (out.Find(key) != nullptr) {
            continue;
        }

        if (auto added = out.Insert(key, region); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace

bool TerrainComponentPlacer::EntryLess(const Entry& left, const Entry& right) noexcept {
    if (left.cell.y != right.cell.y) {
        return left.cell.y < right.cell.y;
    }

    return left.cell.x != right.cell.x ? left.cell.x < right.cell.x : left.index < right.index;
}

const TerrainInfo* TerrainComponentPlacer::Info() const noexcept {
    return subsystem_->FindInfo(terrainGuid_);
}

Result<void> TerrainComponentPlacer::Place(int32 gridSize, Span<TerrainNewComponent> components,
                                           Regions regions) noexcept {
    progress_ = Progress{};
    const TerrainInfo* info = Info();
    if (info == nullptr || info->Owner().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    progress_.what = StringView("sort the components into regions");
    Array<Target> targets(TerrainAllocator());
    if (auto reserved = targets.TryReserve(components.Size()); !reserved) {
        return reserved;
    }

    const TerrainRegionGrid grid{gridSize};
    if (!grid.HasRegions()) {
        auto base = world_->With<Terrain>(
            info->Owner(), [](Terrain& owner) noexcept { return owner.sectionBase; });
        if (!base) {
            return Result<void>::Failure(base.Error());
        }

        for (TerrainNewComponent& component : components) {
            (void)targets.TryPushBack(Target{info->Owner(), base.Value(), &component});
        }

        return AddTo(targets.View());
    }

    Array<Entry> entries(TerrainAllocator());
    if (auto reserved = entries.TryReserve(components.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < components.Size(); ++index) {
        (void)entries.TryPushBack(Entry{grid.CellOf(components[index].key), index});
    }

    HashMap<uint64, ObjectHandle> existing(TerrainAllocator());
    if (regions == Regions::Reuse) {
        if (auto listed = PlacerListRegions(*world_, *info, existing); !listed) {
            return listed;
        }
    }

    algo::Sort(entries.View(), &TerrainComponentPlacer::EntryLess);
    Array<Span<const Entry>> spawns(TerrainAllocator());
    usize first = 0;
    while (first < entries.Size()) {
        usize end = first + 1;
        while (end < entries.Size() && entries[end].cell == entries[first].cell) {
            ++end;
        }

        const Span<const Entry> run = entries.View().Slice(first, end - first);
        first = end;
        const IntVec2 base = grid.SectionBaseOf(run[0].cell, info->ComponentSizeQuads());
        if (const ObjectHandle* region = existing.Find(TerrainComponentKeys::Pack(base))) {
            for (const Entry& entry : run) {
                (void)targets.TryPushBack(Target{*region, base, &components[entry.index]});
            }
        } else if (auto listed = spawns.TryPushBack(run); !listed) {
            return listed;
        }
    }

    if (auto added = AddTo(targets.View()); !added) {
        return added;
    }

    return SpawnRegions(gridSize, components, spawns.View());
}

Result<void> TerrainComponentPlacer::AddTo(Span<const Target> targets) noexcept {
    if (targets.IsEmpty()) {
        return Result<void>::Success();
    }

    progress_ = {StringView("list the new components"), targets[0].source->key};
    const TerrainInfo& info = *Info();
    TerrainSizing sizing;
    sizing.subsectionSizeQuads = info.SubsectionSizeQuads();
    sizing.numSubsections = info.NumSubsections();
    Array<PlacerTilePrepare> tiles(TerrainAllocator());
    Array<PlacerCollisionPrepare> collisions(TerrainAllocator());
    Array<TerrainComponentAdd> adds(TerrainAllocator());
    Array<ObjectHandle> added(TerrainAllocator());
    const usize addCount = targets.Size() * PartsPerComponent;
    if (auto reserved = tiles.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = collisions.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = adds.TryReserve(addCount); !reserved) {
        return reserved;
    }

    if (auto resized = added.TryResize(addCount); !resized) {
        return resized;
    }

    // 자리를 미리 잡았으므로 준비 단계의 주소는 바뀌지 않는다.
    for (const Target& target : targets) {
        PlacerTilePrepare tile;
        tile.proxy = target.proxy;
        tile.placement =
            TerrainComponentPlacement::Of(sizing, target.source->key, target.proxySectionBase);
        tile.source = target.source;
        tile.progress = &progress_;
        PlacerCollisionPrepare collision;
        collision.placement = tile.placement;
        collision.source = target.source;
        collision.progress = &progress_;
        (void)tiles.TryPushBack(Move(tile));
        (void)collisions.TryPushBack(Move(collision));
        (void)adds.TryPushBack(
            TerrainComponentAdd{target.proxy, ObjectTypeIdOf<TerrainComponent>(), &tiles.Last()});
        (void)adds.TryPushBack(TerrainComponentAdd{
            target.proxy, ObjectTypeIdOf<TerrainCollisionComponent>(), &collisions.Last()});
    }

    progress_.what = StringView("create a component");
    if (auto made = sink_->AddComponents(*world_, adds.View(), added.View()); !made) {
        return made;
    }

    for (usize index = 0; index < targets.Size(); ++index) {
        targets[index].source->component = added[index * PartsPerComponent];
    }

    // 등록 hook은 거부를 로그로만 남기고 만들기는 성공한다.
    for (usize index = 0; index < targets.Size(); ++index) {
        const TerrainNewComponent& source = *targets[index].source;
        if (info.FindComponent(source.key) != source.component ||
            info.FindCollisionComponent(source.key) != added[index * PartsPerComponent + 1]) {
            progress_ = {StringView("put a component into the terrain index, which did not accept "
                                    "it"),
                         source.key};
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainComponentPlacer::SpawnRegions(int32 gridSize,
                                                  Span<TerrainNewComponent> components,
                                                  Span<const Span<const Entry>> runs) noexcept {
    if (runs.IsEmpty()) {
        return Result<void>::Success();
    }

    const TerrainInfo& info = *Info();
    const TerrainRegionGrid grid{gridSize};
    progress_ = {StringView("find the level of the terrain"), components[runs[0][0].index].key};
    auto level = world_->GetActorLevel(info.Owner());
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    // 등록 때 주인에 맞추는 식(SyncTerrainRegionWithOwner)과 같아야 옮긴 것으로 치지 않는다.
    struct OwnerPlace {
        IntVec2 sectionBase;
        ObjectHandle root;
    };

    progress_.what = StringView("read the place of the terrain owner");
    auto place = world_->With<Terrain>(info.Owner(), [](Terrain& owner) noexcept {
        return OwnerPlace{owner.sectionBase, owner.SceneRootHandle()};
    });
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    auto root =
        world_->With<SceneComponent>(place.Value().root, [](SceneComponent& scene) noexcept {
            return scene.RelativeTransform();
        });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    progress_.what = StringView("list the new regions");
    Array<PlacerRegionPrepare> prepares(TerrainAllocator());
    Array<SpawnParams> params(TerrainAllocator());
    Array<TerrainActorSpawn> spawns(TerrainAllocator());
    Array<ObjectHandle> spawned(TerrainAllocator());
    if (auto reserved = prepares.TryReserve(runs.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = params.TryReserve(runs.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = spawns.TryReserve(runs.Size()); !reserved) {
        return reserved;
    }

    if (auto resized = spawned.TryResize(runs.Size()); !resized) {
        return resized;
    }

    // 자리를 미리 잡았으므로 준비 단계와 인자의 주소는 바뀌지 않는다.
    for (const Span<const Entry>& run : runs) {
        PlacerRegionPrepare prepare;
        prepare.owner = info.Owner();
        prepare.level = level.Value();
        prepare.cell = run[0].cell;
        prepare.sectionBase = grid.SectionBaseOf(prepare.cell, info.ComponentSizeQuads());
        prepare.progress = &progress_;
        if (auto reserved = prepare.sources.TryReserve(run.Size()); !reserved) {
            return reserved;
        }

        for (const Entry& entry : run) {
            (void)prepare.sources.TryPushBack(&components[entry.index]);
        }

        const Vec3d offset(static_cast<double>(prepare.sectionBase.x - place.Value().sectionBase.x),
                           static_cast<double>(prepare.sectionBase.y - place.Value().sectionBase.y),
                           0.0);
        SpawnParams spawn =
            SpawnParams::At(Transform(root.Value().rotation, root.Value().TransformPoint(offset),
                                      root.Value().scale),
                            level.Value());
        spawn.replacesRootTransform = true;
        (void)params.TryPushBack(spawn);
        (void)prepares.TryPushBack(Move(prepare));
        (void)spawns.TryPushBack(
            TerrainActorSpawn{ObjectTypeIdOf<TerrainRegion>(), &params.Last(), &prepares.Last()});
    }

    progress_.what = StringView("spawn a region");
    if (auto made = sink_->SpawnActors(*world_, spawns.View(), spawned.View()); !made) {
        for (const PlacerRegionPrepare& prepare : prepares) {
            for (TerrainNewComponent* source : prepare.sources) {
                source->component = ObjectHandle{};
            }
        }

        return made;
    }

    for (usize index = 0; index < prepares.Size(); ++index) {
        const ObjectHandle region = spawned[index];
        progress_ = {StringView("put a region into the terrain index, which did not accept it"),
                     prepares[index].sources[0]->key};
        if (!info.IsRegistered(region)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const TerrainNewComponent* source : prepares[index].sources) {
            if (info.ComponentProxy(source->key) != region ||
                info.FindCollisionComponent(source->key).IsNull()) {
                progress_.key = source->key;
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

Result<int32> TerrainReadGridSize(World& world, const TerrainInfo& info) noexcept {
    return world.With<Terrain>(info.Owner(),
                               [](Terrain& owner) noexcept { return owner.gridSizeInComponents; });
}

Result<void> TerrainDestroyEmptyRegions(World& world, const TerrainInfo& info,
                                        Span<const ObjectHandle> candidates,
                                        TerrainChangeSink& sink) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    HashSet<ObjectHandle> used(TerrainAllocator());
    for (const ObjectHandle component : components) {
        if (auto added = used.Add(info.ComponentProxy(*info.ComponentKey(component))); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    HashSet<ObjectHandle> wanted(TerrainAllocator());
    for (const ObjectHandle candidate : candidates) {
        if (auto added = wanted.Add(candidate); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    Array<ObjectHandle> empty(TerrainAllocator());
    for (usize index = 0; index < info.RegionCount(); ++index) {
        const ObjectHandle region = info.RegionAt(index);
        if (used.Contains(region) || !wanted.Contains(region) || world.IsPendingDestroy(region)) {
            continue;
        }

        if (auto added = empty.TryPushBack(region); !added) {
            return added;
        }
    }

    return empty.IsEmpty() ? Result<void>::Success() : sink.DestroyActors(world, empty.View());
}

Result<void> TerrainDestroyActors(World& world, const TerrainInfo& info,
                                  TerrainChangeSink& sink) noexcept {
    Array<ObjectHandle> actors(TerrainAllocator());
    if (auto reserved = actors.TryReserve(info.RegionCount() + 1); !reserved) {
        return reserved;
    }

    if (!info.Owner().IsNull() && !world.IsPendingDestroy(info.Owner())) {
        (void)actors.TryPushBack(info.Owner());
    }

    for (usize index = 0; index < info.RegionCount(); ++index) {
        if (!world.IsPendingDestroy(info.RegionAt(index))) {
            (void)actors.TryPushBack(info.RegionAt(index));
        }
    }

    return actors.IsEmpty() ? Result<void>::Success() : sink.DestroyActors(world, actors.View());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
