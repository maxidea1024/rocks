#include "StreamingPartitionBuilder.h"

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/StreamingCellLimits.h>

namespace rocks::detail {

namespace {

constexpr uint32 PersistentCell = NumericLimits<uint32>::Max();
constexpr usize MaxIndexedEntries = NumericLimits<uint16>::Max();
constexpr usize CellNameBytes = 128;

// entity로 행 자리를 찾는 칸이다.
struct EntityOrder {
    Guid entity;
    uint32 order = 0;
};

int CompareValues(int64 left, int64 right) noexcept {
    return left == right ? 0 : (left < right ? -1 : 1);
}

int32 ClampToInt32(int64 value) noexcept {
    constexpr int64 Low = NumericLimits<int32>::Min();
    constexpr int64 High = NumericLimits<int32>::Max();
    return static_cast<int32>(value < Low ? Low : (value > High ? High : value));
}

} // namespace

StreamingPartitionBuilder::StreamingPartitionBuilder(const StreamingPartitionInput& input,
                                                     StreamingPartition& out) noexcept
    : input_(input), out_(out), order_(out.cells.GetAllocator()), facts_(out.cells.GetAllocator()),
      layerIndices_(out.cells.GetAllocator()), parents_(out.cells.GetAllocator()),
      clusterOf_(out.cells.GetAllocator()), clusters_(out.cells.GetAllocator()) {
}

Result<void> StreamingPartitionBuilder::Build() noexcept {
    if (auto checked = CheckInput(); !checked) {
        return checked;
    }

    if (auto sorted = SortRows(); !sorted) {
        return sorted;
    }

    if (auto resolved = ResolveMainGridName(); !resolved) {
        return resolved;
    }

    if (auto read = ReadRows(); !read) {
        return read;
    }

    if (auto joined = JoinReferences(); !joined) {
        return joined;
    }

    if (auto built = BuildClusters(); !built) {
        return built;
    }

    if (auto added = AddRegions(); !added) {
        return added;
    }

    return BuildCells();
}

Result<void> StreamingPartitionBuilder::CheckInput() noexcept {
    const WorldStreamingSettings& settings = input_.settings;
    const bool valid = input_.layerTypes.Size() == settings.layers.Size() &&
                       settings.layers.Size() <= MaxIndexedEntries &&
                       settings.GridCount() <= MaxIndexedEntries &&
                       input_.descriptors.Size() < PersistentCell &&
                       input_.regions.Size() < PersistentCell - input_.descriptors.Size();
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> StreamingPartitionBuilder::SortRows() noexcept {
    const Span<const StreamingActorDescriptor> rows = input_.descriptors;
    if (auto reserved = order_.TryReserve(rows.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < rows.Size(); ++index) {
        (void)order_.TryPushBack(static_cast<uint32>(index));
    }

    algo::Sort(order_.View(), [rows](uint32 left, uint32 right) noexcept {
        return StreamingDescriptorLess(rows[left], rows[right]);
    });

    for (uint32 order = 1; order < order_.Size(); ++order) {
        if (!StreamingDescriptorLess(Row(order - 1), Row(order))) {
            return Reject(StreamingPartitionIssueKind::DuplicateRow, order);
        }
    }

    return Result<void>::Success();
}

Result<void> StreamingPartitionBuilder::ResolveMainGridName() noexcept {
    mainName_ = input_.settings.mainGrid.name;
    if (!mainName_.IsNone()) {
        return Result<void>::Success();
    }

    auto name = input_.names.TryIntern(DefaultStreamingGridName);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    mainName_ = name.Value();
    return Result<void>::Success();
}

Result<void> StreamingPartitionBuilder::ReadRows() noexcept {
    if (auto reserved = facts_.TryReserve(order_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 order = 0; order < order_.Size(); ++order) {
        const StreamingActorDescriptor& row = Row(order);
        if (!Box<double>(row.boundsMin, row.boundsMax).IsValid()) {
            return Reject(StreamingPartitionIssueKind::InvalidBounds, order);
        }

        auto grid = FindGrid(order);
        if (!grid) {
            return Result<void>::Failure(grid.Error());
        }

        RowFacts facts;
        facts.grid = grid.Value();
        if (auto read = ReadLayers(order, facts.layers); !read) {
            return read;
        }

        (void)facts_.TryPushBack(facts);
    }

    return Result<void>::Success();
}

Result<uint16> StreamingPartitionBuilder::FindGrid(uint32 order) noexcept {
    const StringView text = Row(order).runtimeGrid.View();
    if (text.IsEmpty()) {
        return Result<uint16>::Success(0);
    }

    // 설정이 쓰지 않는 이름은 pool에 없을 수 있다(NotFound도 모르는 격자다).
    auto name = input_.names.TryFind(text);
    if (!name && name.Error() != ErrorCode::NotFound) {
        return Result<uint16>::Failure(name.Error());
    }

    if (name) {
        // Name의 None 표기("None")는 격자를 고르지 않은 것과 같다.
        if (name.Value().IsNone() || name.Value() == mainName_) {
            return Result<uint16>::Success(0);
        }

        const Array<StreamingGrid>& grids = input_.settings.additionalGrids;
        for (usize index = 0; index < grids.Size(); ++index) {
            if (grids[index].name == name.Value()) {
                return Result<uint16>::Success(static_cast<uint16>(index + 1));
            }
        }
    }

    for (const StreamingPartitionIssue& issue : out_.issues) {
        if (issue.kind == StreamingPartitionIssueKind::UnknownGrid &&
            NameTextEquals(input_.descriptors[issue.row].runtimeGrid.View(), text)) {
            return Result<uint16>::Success(0);
        }
    }

    if (auto added = AddIssue(StreamingPartitionIssueKind::UnknownGrid, order, AssetId{}); !added) {
        return Result<uint16>::Failure(added.Error());
    }

    return Result<uint16>::Success(0);
}

Result<void> StreamingPartitionBuilder::ReadLayers(uint32 order, LayerRange& out) noexcept {
    const Array<WorldLayerEntry>& entries = input_.settings.layers;
    out.first = layerIndices_.Size();
    for (const AssetId& layer : Row(order).worldLayers) {
        usize index = 0;
        while (index < entries.Size() && entries[index].layer.asset != layer) {
            ++index;
        }

        if (index < entries.Size()) {
            if (input_.layerTypes[index] != WorldLayerType::Runtime) {
                continue;
            }

            if (auto added = layerIndices_.TryPushBack(static_cast<uint16>(index)); !added) {
                return added;
            }

            continue;
        }

        bool reported = false;
        for (const StreamingPartitionIssue& issue : out_.issues) {
            reported = reported || (issue.kind == StreamingPartitionIssueKind::UnknownLayer &&
                                    issue.layer == layer);
        }

        if (!reported) {
            if (auto added = AddIssue(StreamingPartitionIssueKind::UnknownLayer, order, layer);
                !added) {
                return added;
            }
        }
    }

    // 행의 층은 중복이 없으므로 번호도 없다.
    out.count = layerIndices_.Size() - out.first;
    algo::Sort(layerIndices_.View().Slice(out.first, out.count));
    return Result<void>::Success();
}

Result<void> StreamingPartitionBuilder::JoinReferences() noexcept {
    Array<EntityOrder> entities(order_.GetAllocator());
    if (auto reserved = entities.TryReserve(order_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = parents_.TryReserve(order_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 order = 0; order < order_.Size(); ++order) {
        (void)entities.TryPushBack(EntityOrder{Row(order).entity, order});
        (void)parents_.TryPushBack(order);
    }

    algo::Sort(entities.View(), [](const EntityOrder& left, const EntityOrder& right) noexcept {
        return GuidLess(left.entity, right.entity);
    });

    for (uint32 order = 0; order < order_.Size(); ++order) {
        for (const Guid& target : Row(order).references) {
            usize at = algo::LowerBound(entities.View(), target,
                                        [](const EntityOrder& entry, const Guid& key) noexcept {
                                            return GuidLess(entry.entity, key);
                                        });
            // 종류가 다른 행이 같은 entity를 쓰면 어느 쪽인지 모르므로 모두 잇는다.
            for (; at < entities.Size() && entities[at].entity == target; ++at) {
                Join(order, entities[at].order);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> StreamingPartitionBuilder::BuildClusters() noexcept {
    if (auto reserved = clusterOf_.TryReserve(order_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 order = 0; order < order_.Size(); ++order) {
        const StreamingActorDescriptor& row = Row(order);
        const RowFacts& facts = facts_[order];
        const Box<double> bounds(row.boundsMin, row.boundsMax);
        // 뿌리가 묶음의 가장 앞 자리라, 뿌리를 만나면 새 묶음이다.
        const uint32 root = FindRoot(order);
        if (root == order) {
            Cluster cluster;
            cluster.first = order;
            cluster.grid = facts.grid;
            cluster.spatial = row.spatiallyLoaded;
            cluster.layers = facts.layers;
            cluster.bounds = bounds;
            (void)clusterOf_.TryPushBack(static_cast<uint32>(clusters_.Size()));
            if (auto added = clusters_.TryPushBack(cluster); !added) {
                return added;
            }

            continue;
        }

        const uint32 index = clusterOf_[root];
        (void)clusterOf_.TryPushBack(index);
        Cluster& cluster = clusters_[index];
        cluster.mixedSpatial = cluster.mixedSpatial || cluster.spatial != row.spatiallyLoaded;
        cluster.mixedLayers = cluster.mixedLayers || !SameLayers(cluster.layers, facts.layers);
        cluster.mixedGrids = cluster.mixedGrids || cluster.grid != facts.grid;
        cluster.bounds = cluster.bounds.Union(bounds);
    }

    for (Cluster& cluster : clusters_) {
        if (auto settled = SettleCluster(cluster); !settled) {
            return settled;
        }
    }

    return Result<void>::Success();
}

// 어긋난 값을 고치고(3.2절 2) 셀 자리를 정한다.
Result<void> StreamingPartitionBuilder::SettleCluster(Cluster& cluster) noexcept {
    if (cluster.mixedSpatial) {
        cluster.spatial = false;
        if (auto added = AddIssue(StreamingPartitionIssueKind::MixedSpatialLoading, cluster.first,
                                  AssetId{});
            !added) {
            return added;
        }
    }

    if (cluster.mixedLayers) {
        cluster.layers = LayerRange{};
        if (auto added =
                AddIssue(StreamingPartitionIssueKind::MixedLayers, cluster.first, AssetId{});
            !added) {
            return added;
        }
    }

    if (cluster.mixedGrids) {
        cluster.grid = 0;
        if (auto added =
                AddIssue(StreamingPartitionIssueKind::MixedGrids, cluster.first, AssetId{});
            !added) {
            return added;
        }
    }

    if (!cluster.spatial) {
        cluster.placement.hierarchyLevel = NonSpatialHierarchyLevel;
        return Result<void>::Success();
    }

    auto placed = PlaceInStreamingGrid(input_.settings.Grid(cluster.grid), cluster.bounds);
    if (!placed) {
        return Reject(StreamingPartitionIssueKind::ClusterOutOfRange, cluster.first);
    }

    cluster.placement = placed.Value();
    return Result<void>::Success();
}

// 공간 자료를 묶음 뒤에 입력 순서로 더한다(3.11절). 주 격자, 층 없음, 공간 로드다.
Result<void> StreamingPartitionBuilder::AddRegions() noexcept {
    const Span<const StreamingRegion> regions = input_.regions;
    if (auto reserved = clusters_.TryReserve(clusters_.Size() + regions.Size()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < regions.Size(); ++index) {
        const StreamingRegion& region = regions[index];
        if (!region.placement.IsValid() || !region.content.IsValid()) {
            return RejectRegion(StreamingPartitionIssueKind::InvalidRegion, index);
        }

        auto placed = PlaceInStreamingGrid(input_.settings.mainGrid, region.placement);
        if (!placed) {
            return RejectRegion(StreamingPartitionIssueKind::RegionOutOfRange, index);
        }

        Cluster cluster;
        cluster.bounds = region.content;
        cluster.placement = placed.Value();
        cluster.region = index;
        (void)clusters_.TryPushBack(cluster);
    }

    return Result<void>::Success();
}

Result<void> StreamingPartitionBuilder::BuildCells() noexcept {
    Array<uint32> sorted(order_.GetAllocator());
    if (auto reserved = sorted.TryReserve(clusters_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < clusters_.Size(); ++index) {
        Cluster& cluster = clusters_[index];
        if (!cluster.spatial && cluster.layers.count == 0 && !input_.persistentRowsInCells) {
            cluster.cell = PersistentCell;
            continue;
        }

        (void)sorted.TryPushBack(index);
    }

    algo::Sort(sorted.View(), [this](uint32 left, uint32 right) noexcept {
        const int compared = CompareCells(clusters_[left], clusters_[right]);
        return compared != 0 ? compared < 0 : left < right;
    });

    for (usize index = 0; index < sorted.Size(); ++index) {
        Cluster& cluster = clusters_[sorted[index]];
        if (index == 0 || CompareCells(clusters_[sorted[index - 1]], cluster) != 0) {
            if (auto started = StartCell(cluster); !started) {
                return started;
            }
        }

        cluster.cell = static_cast<uint32>(out_.cells.Size() - 1);
        StreamingCellPlan& cell = out_.cells[cluster.cell];
        cell.contentBounds = cell.contentBounds.Union(cluster.bounds);
        if (!cell.spatial) {
            cell.cellBounds = cell.contentBounds;
        }

        // 같은 셀 안에서 묶음 번호 순으로 오므로 자료 번호도 오름차순이다.
        if (cluster.region != NoRegion) {
            if (auto added = cell.regions.TryPushBack(cluster.region); !added) {
                return added;
            }
        }
    }

    for (uint32 order = 0; order < order_.Size(); ++order) {
        const uint32 cell = clusters_[clusterOf_[order]].cell;
        Array<uint32>& rows = cell == PersistentCell ? out_.persistentRows : out_.cells[cell].rows;
        if (auto added = rows.TryPushBack(order_[order]); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> StreamingPartitionBuilder::StartCell(const Cluster& cluster) noexcept {
    const WorldStreamingSettings& settings = input_.settings;
    const StreamingGrid& grid = settings.Grid(cluster.grid);
    StreamingCellPlan cell(out_.cells.GetAllocator());
    cell.grid = cluster.grid;
    cell.spatial = cluster.spatial;
    cell.placement = cluster.placement;
    cell.contentBounds = cluster.bounds;
    if (cluster.spatial) {
        cell.cellBounds = StreamingCellBounds(grid, cluster.placement);
    }

    if (auto copied = cell.layers.TryAppend(LayersOf(cluster.layers)); !copied) {
        return copied;
    }

    int64 priority = grid.priority;
    for (const uint16 layer : cell.layers) {
        priority += settings.layers[layer].priority;
    }

    cell.priority = ClampToInt32(priority);
    if (auto named = NameCell(cell); !named) {
        return named;
    }

    return out_.cells.TryPushBack(Move(cell));
}

Result<void> StreamingPartitionBuilder::NameCell(StreamingCellPlan& cell) noexcept {
    const StreamingGrid& grid = input_.settings.Grid(cell.grid);
    StringBuilder<CellNameBytes> name(out_.cells.GetAllocator());
    if (grid.name.IsNone()) {
        if (auto added = name.TryAppend(DefaultStreamingGridName); !added) {
            return added;
        }
    } else {
        auto lease = input_.names.Acquire(grid.name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto added = name.TryAppend(lease.Value().View()); !added) {
            return added;
        }
    }

    const StreamingCellPlacement& placement = cell.placement;
    auto placed = cell.spatial ? name.TryAppendFormat("_L{}_X{}_Y{}",
                                                      static_cast<uint32>(placement.hierarchyLevel),
                                                      placement.x, placement.y)
                               : name.TryAppend("_NonSpatial");
    if (!placed) {
        return placed;
    }

    if (cell.spatial && !grid.is2D) {
        if (auto added = name.TryAppendFormat("_Z{}", placement.z); !added) {
            return added;
        }
    }

    for (const uint16 layer : cell.layers) {
        if (auto added = name.TryAppendFormat("_{}", static_cast<uint32>(layer)); !added) {
            return added;
        }
    }

    return cell.name.TryAssign(name.View());
}

uint32 StreamingPartitionBuilder::FindRoot(uint32 order) noexcept {
    uint32 root = order;
    while (parents_[root] != root) {
        root = parents_[root];
    }

    while (parents_[order] != root) {
        const uint32 next = parents_[order];
        parents_[order] = root;
        order = next;
    }

    return root;
}

// 앞 자리가 뿌리로 남는다(묶음의 첫 행이 늘 뿌리다).
void StreamingPartitionBuilder::Join(uint32 left, uint32 right) noexcept {
    const uint32 leftRoot = FindRoot(left);
    const uint32 rightRoot = FindRoot(right);
    if (leftRoot < rightRoot) {
        parents_[rightRoot] = leftRoot;
    } else {
        parents_[leftRoot] = rightRoot;
    }
}

// 셀 열쇠 순서다(3.3절 3): 격자, 공간 셀 먼저, 단계, x, y, z, 층 번호 목록.
int StreamingPartitionBuilder::CompareCells(const Cluster& left,
                                            const Cluster& right) const noexcept {
    if (left.grid != right.grid) {
        return left.grid < right.grid ? -1 : 1;
    }

    if (left.spatial != right.spatial) {
        return left.spatial ? -1 : 1;
    }

    const StreamingCellPlacement& a = left.placement;
    const StreamingCellPlacement& b = right.placement;
    if (const int compared = CompareValues(a.hierarchyLevel, b.hierarchyLevel); compared != 0) {
        return compared;
    }

    if (const int compared = CompareValues(a.x, b.x); compared != 0) {
        return compared;
    }

    if (const int compared = CompareValues(a.y, b.y); compared != 0) {
        return compared;
    }

    if (const int compared = CompareValues(a.z, b.z); compared != 0) {
        return compared;
    }

    const Span<const uint16> leftLayers = LayersOf(left.layers);
    const Span<const uint16> rightLayers = LayersOf(right.layers);
    for (usize index = 0; index < leftLayers.Size() && index < rightLayers.Size(); ++index) {
        if (leftLayers[index] != rightLayers[index]) {
            return leftLayers[index] < rightLayers[index] ? -1 : 1;
        }
    }

    return CompareValues(static_cast<int64>(leftLayers.Size()),
                         static_cast<int64>(rightLayers.Size()));
}

Span<const uint16> StreamingPartitionBuilder::LayersOf(const LayerRange& range) const noexcept {
    return layerIndices_.View().Slice(range.first, range.count);
}

bool StreamingPartitionBuilder::SameLayers(const LayerRange& left,
                                           const LayerRange& right) const noexcept {
    if (left.count != right.count) {
        return false;
    }

    for (usize index = 0; index < left.count; ++index) {
        if (layerIndices_[left.first + index] != layerIndices_[right.first + index]) {
            return false;
        }
    }

    return true;
}

const StreamingActorDescriptor& StreamingPartitionBuilder::Row(uint32 order) const noexcept {
    return input_.descriptors[order_[order]];
}

Result<void> StreamingPartitionBuilder::AddIssue(StreamingPartitionIssueKind kind, uint32 order,
                                                 AssetId layer) noexcept {
    return out_.issues.TryPushBack(StreamingPartitionIssue{kind, order_[order], layer});
}

Result<void> StreamingPartitionBuilder::Reject(StreamingPartitionIssueKind kind,
                                               uint32 order) noexcept {
    if (auto added = AddIssue(kind, order, AssetId{}); !added) {
        return added;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> StreamingPartitionBuilder::RejectRegion(StreamingPartitionIssueKind kind,
                                                     uint32 region) noexcept {
    StreamingPartitionIssue issue;
    issue.kind = kind;
    issue.region = region;
    if (auto added = out_.issues.TryPushBack(issue); !added) {
        return added;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::detail
