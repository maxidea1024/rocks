#include <Core/Math/IntersectionDistance.h>
#include <Core/Math/MathUtility.h>
#include <WorldStreaming/StreamingCellSelection.h>

namespace rocks {

namespace {

StreamingCellTarget SourceTargetOf(StreamingSourceTargetState state) noexcept {
    return state == StreamingSourceTargetState::Loaded ? StreamingCellTarget::Loaded
                                                       : StreamingCellTarget::Activated;
}

StreamingCellTarget LowerOf(StreamingCellTarget left, StreamingCellTarget right) noexcept {
    return left < right ? left : right;
}

// 소스의 위치와 무관하게 바라는 셀이다.
StreamingCellDemand AlwaysWanted(StreamingCellTarget target) noexcept {
    StreamingCellDemand demand;
    demand.target = target;
    demand.sourcePriority = StreamingSourcePriority::Normal;
    demand.spatialOrder = 0.0;
    return demand;
}

// 셀 정렬에 쓰는 소스의 앞쪽이다. 속도가 있으면 움직이는 쪽으로 기운다.
Vec3d SortAxis(const StreamingSource& source, const StreamingVolume& volume) noexcept {
    if (source.velocity == Vec3d{}) {
        return volume.axis;
    }

    auto moving = (volume.axis + source.velocity).TryNormalize();
    return moving ? moving.Value() : Vec3d{};
}

// UE
// UWorldPartitionRuntimeCellData::AppendStreamingSourceInfo(WorldPartitionRuntimeCellData.cpp:57)의
// 정렬 값이다.
double SpatialOrder(const StreamingVolume& volume, const Vec3d& axis,
                    const Box<double>& bounds) noexcept {
    auto closest = TryClosestPoint(bounds, volume.center);
    if (!closest) {
        return 1.0;
    }

    const Vec3d toSource = volume.center - closest.Value();
    const double distanceSquared = toSource.LengthSquared();
    if (distanceSquared <= 0.0) {
        // 소스가 셀 안이다.
        return 0.0;
    }

    const double cosine = Dot(axis, toSource) * math::InvSqrt(distanceSquared);
    const double distance =
        math::Clamp(distanceSquared / (volume.radius * volume.radius), 0.0, 1.0);
    return distance * math::Clamp(cosine * 0.5 + 0.5, 0.0, 1.0);
}

// 범위의 가운데에서 셀 내용까지의 거리를 반지름으로 나눈 값이다.
double DistanceRatio(const StreamingVolume& volume, const Box<double>& bounds) noexcept {
    auto closest = TryClosestPoint(bounds, volume.center);
    if (!closest) {
        return NoStreamingRatio;
    }

    Vec3d toSource = volume.center - closest.Value();
    if (volume.ignoresHeight) {
        toSource.z = 0.0;
    }

    return math::Sqrt(toSource.LengthSquared()) / volume.radius;
}

} // namespace

StreamingCellSelection::StreamingCellSelection(Allocator& allocator) noexcept
    : demands_(allocator), order_(allocator), found_(allocator) {
}

void StreamingCellSelection::Clear() noexcept {
    demands_.Clear();
    order_.Clear();
    found_.Clear();
}

Result<void> StreamingCellSelection::Select(const StreamingCellIndex& index,
                                            Span<const StreamingSource> sources,
                                            Span<const StreamingCellTarget> layerTargets) noexcept {
    Clear();
    if (layerTargets.Size() != index.Cells().Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto selected = Run(index, sources, layerTargets);
    if (!selected) {
        Clear();
    }

    return selected;
}

Result<void>
StreamingCellSelection::SelectAll(const StreamingCellIndex& index,
                                  Span<const StreamingCellTarget> layerTargets) noexcept {
    Clear();
    if (layerTargets.Size() != index.Cells().Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto selected = demands_.TryResize(layerTargets.Size());
    if (selected) {
        for (usize cell = 0; cell < layerTargets.Size(); ++cell) {
            demands_[cell] = AlwaysWanted(layerTargets[cell]);
        }

        selected = SortOrder(index);
    }

    if (!selected) {
        Clear();
    }

    return selected;
}

Result<void> StreamingCellSelection::Run(const StreamingCellIndex& index,
                                         Span<const StreamingSource> sources,
                                         Span<const StreamingCellTarget> layerTargets) noexcept {
    if (auto sized = demands_.TryResize(index.Cells().Size()); !sized) {
        return sized;
    }

    for (const uint32 cell : index.NonSpatialCells()) {
        demands_[cell] = AlwaysWanted(layerTargets[cell]);
    }

    for (const StreamingSource& source : sources) {
        if (auto added = AddSource(index, source, layerTargets); !added) {
            return added;
        }
    }

    return SortOrder(index);
}

Result<void>
StreamingCellSelection::AddSource(const StreamingCellIndex& index, const StreamingSource& source,
                                  Span<const StreamingCellTarget> layerTargets) noexcept {
    const StreamingCellTarget wanted = SourceTargetOf(source.targetState);
    for (uint32 grid = 0; grid < index.GridCount(); ++grid) {
        if (!SelectsStreamingGrid(source, index.Grid(grid).name)) {
            continue;
        }

        for (uint32 shape = 0; shape < StreamingVolumeCount(source); ++shape) {
            const Optional<StreamingVolume> volume =
                MakeStreamingVolume(source, index.Grid(grid), shape);
            if (!volume) {
                continue;
            }

            found_.Clear();
            if (auto searched = index.FindCells(grid, volume.Value(), found_); !searched) {
                return searched;
            }

            const Vec3d axis = SortAxis(source, volume.Value());
            for (const uint32 cell : found_) {
                const StreamingCellTarget target = LowerOf(wanted, layerTargets[cell]);
                if (target == StreamingCellTarget::Unloaded) {
                    continue;
                }

                StreamingCellDemand& demand = demands_[cell];
                if (demand.target < target) {
                    demand.target = target;
                }

                const double ratio =
                    DistanceRatio(volume.Value(), index.Cells()[cell].contentBounds);
                demand.ratio = math::Min(demand.ratio, ratio);
                if (source.blockOnSlowLoading) {
                    demand.blockingRatio = math::Min(demand.blockingRatio, ratio);
                }

                demand.sourcePriority = math::Min(demand.sourcePriority, source.priority);
                demand.spatialOrder =
                    math::Min(demand.spatialOrder, SpatialOrder(volume.Value(), axis,
                                                                index.Cells()[cell].contentBounds));
            }
        }
    }

    return Result<void>::Success();
}

Result<void> StreamingCellSelection::SortOrder(const StreamingCellIndex& index) noexcept {
    for (uint32 cell = 0; cell < demands_.Size(); ++cell) {
        if (demands_[cell].target == StreamingCellTarget::Unloaded) {
            continue;
        }

        if (auto added = order_.TryPushBack(cell); !added) {
            return added;
        }
    }

    const Span<const StreamingCellInfo> cells = index.Cells();
    order_.Sort([this, cells](uint32 left, uint32 right) noexcept {
        const StreamingCellDemand& a = demands_[left];
        const StreamingCellDemand& b = demands_[right];
        if (a.target != b.target) {
            return b.target < a.target;
        }

        if (a.sourcePriority != b.sourcePriority) {
            return a.sourcePriority < b.sourcePriority;
        }

        if (cells[left].hierarchyLevel != cells[right].hierarchyLevel) {
            return cells[left].hierarchyLevel > cells[right].hierarchyLevel;
        }

        if (cells[left].priority != cells[right].priority) {
            return cells[left].priority < cells[right].priority;
        }

        return a.spatialOrder != b.spatialOrder ? a.spatialOrder < b.spatialOrder : left < right;
    });
    return Result<void>::Success();
}

} // namespace rocks
