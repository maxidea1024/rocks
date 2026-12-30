#include "LevelNavigationLayers.h"

#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <World/Level.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldStreamingEditor/StreamingPartition.h>

#include "LevelEmbeddedLevels.h"
#include "LevelEntityOrder.h"

namespace rocks::level_detail {

namespace level_navigation_layers {

bool IsEmbedded(Span<const LevelInstanceRow> embedded, const Guid& entity) noexcept {
    LevelInstanceRow key;
    key.entity = entity;
    const usize at = algo::LowerBound(embedded, key, &LevelInstanceRowLess);
    return at < embedded.Size() && embedded[at].entity == entity;
}

// rows에서 굽는 인스턴스의 행과 그것을 가리키는 참조를 뺀 사본을 out에 둔다.
Result<void> CopyWithoutInstances(Span<const StreamingActorDescriptor> rows,
                                  Span<const LevelInstanceRow> embedded,
                                  Array<StreamingActorDescriptor>& out) noexcept {
    if (auto copied = CopyStreamingDescriptors(rows, out); !copied) {
        return copied;
    }

    usize kept = 0;
    for (usize index = 0; index < out.Size(); ++index) {
        StreamingActorDescriptor& row = out[index];
        if (row.kind == StreamingDescriptorKind::Actor && IsEmbedded(embedded, row.entity)) {
            continue;
        }

        usize references = 0;
        for (const Guid& reference : row.references) {
            if (!IsEmbedded(embedded, reference)) {
                row.references[references] = reference;
                ++references;
            }
        }

        if (auto resized = row.references.TryResize(references); !resized) {
            return resized;
        }

        if (kept != index) {
            out[kept] = Move(row);
        }

        ++kept;
    }

    return kept == out.Size() ? Result<void>::Success() : out.TryRemoveAt(kept, out.Size() - kept);
}

// 저장하는 navmesh에 들지 않는 셀의 행을 모은다. actors는 Actor 행, placements는 배치 행의
// entity다.
Result<void> ListLeftOutRows(Allocator& allocator, World& world, ObjectHandle level,
                             Span<const WorldLayerType> layerTypes,
                             Span<const StreamingActorDescriptor> rows, Array<Guid>& actors,
                             Array<Guid>& placements) noexcept {
    NamePool* names = world.Objects().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return world.With<WorldSettings>(
        world.LevelWorldSettings(level), [&](WorldSettings& settings) noexcept -> Result<void> {
            if (!settings.streaming.enabled) {
                return Result<void>::Success();
            }

            Array<bool> baseLayers(allocator);
            if (auto listed = ListBaseNavigationLayers(settings.streaming, baseLayers); !listed) {
                return listed;
            }

            StreamingPartition partition(allocator);
            const StreamingPartitionInput input{settings.streaming, *names, layerTypes, rows};
            if (auto built = BuildStreamingPartition(input, partition); !built) {
                return built;
            }

            for (const StreamingCellPlan& cell : partition.cells) {
                if (IsBaseNavigationCell(cell.layers.View(), baseLayers.View())) {
                    continue;
                }

                for (const uint32 row : cell.rows) {
                    Array<Guid>& entities =
                        rows[row].kind == StreamingDescriptorKind::Placement ? placements : actors;
                    if (auto pushed = entities.TryPushBack(rows[row].entity); !pushed) {
                        return pushed;
                    }
                }
            }

            return Result<void>::Success();
        });
}

// level이 배치에서 펼친 Actor 가운데 placements에 든 것을 out에 더한다. placements는 정렬돼 있다.
Result<void> AddPlacedActors(Allocator& allocator, World& world, ObjectHandle level,
                             Span<const Guid> placements, Array<ObjectHandle>& out) noexcept {
    Array<ObjectHandle> spawned(allocator);
    auto listed = world.With<Level>(
        level, [&](Level& value) noexcept { return spawned.TryAppend(value.SpawnedActors()); });
    if (!listed) {
        return listed;
    }

    for (const ObjectHandle actor : spawned) {
        const LevelPlacementMember member = world.GetPlacementMember(actor);
        if (member.instance == Guid{} ||
            !level_entity_order::Contains(placements, member.instance)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(actor); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace level_navigation_layers

Result<void> ListBaseNavigationLayers(const WorldStreamingSettings& settings,
                                      Array<bool>& out) noexcept {
    out.Clear();
    for (const WorldLayerEntry& entry : settings.layers) {
        bool base = false;
#if ROCKS_WITH_EDITOR_DATA
        for (const SoftObjectRef<Object>& layer : settings.baseNavigationLayers) {
            base = base || layer.asset == entry.layer.asset;
        }
#else
        (void)entry;
#endif
        if (auto pushed = out.TryPushBack(base); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool IsBaseNavigationCell(Span<const uint16> cellLayers, Span<const bool> baseLayers) noexcept {
    bool base = cellLayers.IsEmpty();
    for (const uint16 layer : cellLayers) {
        base = base || baseLayers[layer];
    }

    return base;
}

bool HasLayeredRows(Span<const StreamingActorDescriptor> rows) noexcept {
    for (const StreamingActorDescriptor& row : rows) {
        if (!row.worldLayers.IsEmpty()) {
            return true;
        }
    }

    return false;
}

Result<void> FindLayeredNavigationActors(Allocator& allocator, World& world, ObjectHandle level,
                                         Span<const WorldLayerType> layerTypes,
                                         Span<const StreamingActorDescriptor> rows,
                                         Span<const LevelInstanceRow> embedded,
                                         Array<ObjectHandle>& out) noexcept {
    out.Clear();
    if (!HasLayeredRows(rows)) {
        return Result<void>::Success();
    }

    Array<StreamingActorDescriptor> partitioned(allocator);
    if (!embedded.IsEmpty()) {
        if (auto copied =
                level_navigation_layers::CopyWithoutInstances(rows, embedded, partitioned);
            !copied) {
            return copied;
        }

        rows = partitioned.View();
    }

    Array<Guid> actors(allocator);
    Array<Guid> placements(allocator);
    if (auto listed = level_navigation_layers::ListLeftOutRows(allocator, world, level, layerTypes,
                                                               rows, actors, placements);
        !listed) {
        return listed;
    }

    for (const Guid& entity : actors) {
        const ObjectHandle actor = world.FindActorByEntityId(entity);
        if (actor.IsNull()) {
            continue;
        }

        auto owner = world.GetActorLevel(actor);
        if (!owner || owner.Value() != level) {
            continue;
        }

        if (auto pushed = out.TryPushBack(actor); !pushed) {
            return pushed;
        }
    }

    if (placements.IsEmpty()) {
        return Result<void>::Success();
    }

    algo::Sort(placements.View(), &level_entity_order::Less);
    return level_navigation_layers::AddPlacedActors(allocator, world, level, placements.View(),
                                                    out);
}

} // namespace rocks::level_detail
