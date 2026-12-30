// 지형과 region의 복제(Docs/Design/Terrain 19.5절 — UE ALandscape::PostEditImport).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainRegionLabel.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <World/Actor.generated.h>
#include <World/ActorDuplicateContext.h>
#include <World/EntityRef.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "TerrainRegionPlace.h"

namespace rocks {

namespace {

// region이 가리키는 주인이다. 없으면 null이다.
Result<ObjectHandle> RegionOwner(World& world, const TerrainRegion& region) noexcept {
    using OwnerResult = Result<ObjectHandle>;
    if (region.terrain.IsNull()) {
        return OwnerResult::Success(ObjectHandle{});
    }

    auto reference = region.terrain.ToRef(TerrainAllocator());
    if (!reference) {
        return OwnerResult::Failure(reference.Error());
    }

    auto level = world.GetActorLevel(region.Handle());
    if (!level) {
        return OwnerResult::Failure(level.Error());
    }

    return OwnerResult::Success(world.Resolve(reference.Value(), level.Value()));
}

// data가 가리키는 edit layer의 GUID를 새 값으로 바꾸고, 이웃 지형에서 온 값을 버린다.
Result<void> SeparateEditData(ActorDuplicateContext& context, ObjectHandle proxy,
                              TerrainComponentEditData& data) noexcept {
    for (TerrainEditLayerData& layer : data.layers) {
        auto fresh = context.FreshGuid(proxy, layer.layerGuid);
        if (!fresh) {
            return Result<void>::Failure(fresh.Error());
        }

        layer.layerGuid = fresh.Value();
    }

    for (TerrainBrushStageData& stage : data.merged.brushStages) {
        auto fresh = context.FreshGuid(proxy, stage.layer);
        if (!fresh) {
            return Result<void>::Failure(fresh.Error());
        }

        stage.layer = fresh.Value();
    }

    algo::Sort(data.merged.brushStages.View(), &TerrainBrushStageData::Less);

    // 옮긴 사본의 이웃은 원래 지형의 이웃이 아니다. 로드하지 않은 이웃의 줄은 저절로 지워지지
    // 않으므로 여기서 비우고, 경계의 법선을 다시 셈하게 한다.
    for (TerrainNeighborEdge& edge : data.neighborEdges.directions) {
        if (edge.IsEmpty()) {
            continue;
        }

        edge.Clear();
        data.merged.pending = data.merged.pending | TerrainMergeKind::Heightmap;
    }

    return Result<void>::Success();
}

// region을 새 주인에 맞는 자리에 둔다. 둘을 따로 옮기면 마지막 자리의 반올림이 달라, 등록이 다시
// 맞추고 레벨을 바뀐 것으로 본다.
Result<void> PlaceWithOwner(World& world, const TerrainRegion& region,
                            ObjectHandle owner) noexcept {
    ObjectHandle ownerRoot{};
    IntVec2 ownerBase{};
    if (auto read = world.With<Terrain>(owner,
                                        [&](Terrain& terrain) noexcept {
                                            ownerRoot = terrain.RootComponent();
                                            ownerBase = terrain.sectionBase;
                                        });
        !read) {
        return read;
    }

    auto place = world.With<SceneComponent>(
        ownerRoot, [](SceneComponent& root) noexcept { return root.RelativeTransform(); });
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    return world.With<SceneComponent>(region.RootComponent(), [&](SceneComponent& root) noexcept {
        return root.SetRelativeTransform(
            TerrainRegionPlace(place.Value(), ownerBase, region.sectionBase));
    });
}

// region의 이름이 도구가 지은 것이면 새 주인의 이름으로 지어 out에 쓴다. 아니면 out을 비워 둔다.
Result<void> MakeDuplicateRegionLabel(World& world, const ActorDuplicateContext& context,
                                      const TerrainRegion& region, ObjectHandle owner,
                                      String& out) noexcept {
    auto gridSize = world.With<Terrain>(
        owner, [](Terrain& terrain) noexcept { return terrain.gridSizeInComponents; });
    if (!gridSize) {
        return Result<void>::Failure(gridSize.Error());
    }

    // 도구는 칸의 모서리에만 region을 놓는다.
    const int64 side = static_cast<int64>(gridSize.Value()) * region.componentSizeQuads;
    if (side <= 0 || region.sectionBase.x % side != 0 || region.sectionBase.y % side != 0) {
        return Result<void>::Success();
    }

    const IntVec2 cell(static_cast<int32>(region.sectionBase.x / side),
                       static_cast<int32>(region.sectionBase.y / side));
    String expected(TerrainAllocator());
    auto read = world.With<Actor>(context.SourceOf(owner), [&](Actor& source) noexcept {
        return TerrainRegionLabel::Make(source.Label(), cell, expected);
    });
    if (!read) {
        return read;
    }

    auto isGenerated =
        world.With<Actor>(context.SourceOf(region.Handle()), [&expected](Actor& source) noexcept {
            return source.Label() == expected.View();
        });
    if (!isGenerated) {
        return Result<void>::Failure(isGenerated.Error());
    }

    if (!isGenerated.Value()) {
        return Result<void>::Success();
    }

    return world.With<Actor>(owner, [&](Actor& copy) noexcept {
        return TerrainRegionLabel::Make(copy.Label(), cell, out);
    });
}

} // namespace

Result<void> TerrainProxy::OnDuplicated(ActorDuplicateContext& context) noexcept {
    if (auto done = Actor::OnDuplicated(context); !done) {
        return done;
    }

    auto fresh = context.FreshGuid(Handle(), terrainGuid);
    if (!fresh) {
        return Result<void>::Failure(fresh.Error());
    }

    terrainGuid = fresh.Value();

    // 메시의 이름이 옛 GUID를 담아 찾을 수 없다. 저장할 때 다시 만든다.
    polyteGroups.Clear();

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = TerrainComponents(components); !listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        auto separated =
            GetWorld().With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                TerrainComponentEditData* const data = value.EditData();
                return data != nullptr ? SeparateEditData(context, Handle(), *data)
                                       : Result<void>::Success();
            });
        if (!separated) {
            return separated;
        }
    }

    return Result<void>::Success();
}

Result<void> Terrain::AppendDuplicateParts(Array<ObjectHandle>& out) const noexcept {
    if (!HasWorld()) {
        return Result<void>::Success();
    }

    // 색인은 크기가 어긋난 region을 빼고, 같은 GUID를 가진 다른 지형의 것은 더한다. World에서 이
    // 지형을 가리키는 것을 찾는다.
    World& world = GetWorld();
    ErrorCode error = ErrorCode::None;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (error != ErrorCode::None || world.IsPendingDestroy(actor)) {
            return;
        }

        ObjectHandle owner{};
        auto read = world.With<TerrainRegion>(actor, [&](TerrainRegion& region) noexcept {
            auto found = RegionOwner(world, region);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            owner = found.Value();
            return Result<void>::Success();
        });
        if (!read) {
            // 지형의 region이 아닌 Actor다.
            error = read.Error() == ErrorCode::TypeMismatch ? ErrorCode::None : read.Error();
            return;
        }

        if (owner == Handle()) {
            if (auto pushed = out.TryPushBack(actor); !pushed) {
                error = pushed.Error();
            }
        }
    });
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

Result<void> Terrain::OnDuplicated(ActorDuplicateContext& context) noexcept {
    if (auto done = TerrainProxy::OnDuplicated(context); !done) {
        return done;
    }

    for (const ObjectHandle layer : editLayers.View()) {
        auto renamed = GetWorld().With<TerrainEditLayer>(
            layer, [&](TerrainEditLayer& value) noexcept -> Result<void> {
                auto fresh = context.FreshGuid(Handle(), value.guid);
                if (!fresh) {
                    return Result<void>::Failure(fresh.Error());
                }

                value.guid = fresh.Value();
                return Result<void>::Success();
            });
        if (!renamed) {
            return renamed;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainRegion::OnDuplicated(ActorDuplicateContext& context) noexcept {
    if (auto done = TerrainProxy::OnDuplicated(context); !done) {
        return done;
    }

    auto owner = RegionOwner(GetWorld(), *this);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    // 주인 없이 복제되지 않지만, 주인이 region을 알리는 규칙이 바뀌어도 이름만은 그대로 둔다.
    if (context.SourceOf(owner.Value()).IsNull()) {
        return Result<void>::Success();
    }

    if (auto placed = PlaceWithOwner(GetWorld(), *this, owner.Value()); !placed) {
        return placed;
    }

    String label(TerrainAllocator());
    if (auto made = MakeDuplicateRegionLabel(GetWorld(), context, *this, owner.Value(), label);
        !made) {
        return made;
    }

    return label.IsEmpty() ? Result<void>::Success() : SetLabel(label.View());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
