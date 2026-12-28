#include <IgnisCore/Volume/BakeVolumeField.h>

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Volume/DeringBakeVolumeSample.h>

namespace rocks::ignis {

namespace BakeVolumeField_cpp {

constexpr uint32 CornerCount = 8;

IntVec3 CellsOf(const BakeVolumeGrid& grid, uint32 step) noexcept {
    return grid.topBricks *
           (BakeVolumeBrickCells(BakeVolumeCoarsestStep) / BakeVolumeBrickCells(step));
}

void AddScaled(VolumeLightmapSample& sum, const VolumeLightmapSample& value,
               float weight) noexcept {
    for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
        sum.shCoefficients[index] += value.shCoefficients[index] * weight;
    }

    sum.skyBentNormal += value.skyBentNormal * weight;
    sum.directionalLightShadowing += value.directionalLightShadowing * weight;
}

} // namespace BakeVolumeField_cpp

usize BakeVolumeField::CellIndex(uint32 step, const IntVec3& cell) const noexcept {
    const IntVec3 cells = BakeVolumeField_cpp::CellsOf(grid_, step);
    const int32 size = BakeVolumeBrickCells(step);
    return static_cast<usize>(cell.x / size) +
           static_cast<usize>(cells.x) *
               (static_cast<usize>(cell.y / size) +
                static_cast<usize>(cells.y) * static_cast<usize>(cell.z / size));
}

ErrorCode BakeVolumeField::Prepare(const BakeVolumeTree& tree,
                                   Span<const uint32> selected) noexcept {
    grid_ = tree.grid;
    for (uint32 step = 0; step < BakeVolumeStepCount; ++step) {
        const IntVec3 cells = BakeVolumeField_cpp::CellsOf(grid_, step);
        const usize count =
            static_cast<usize>(cells.x) * static_cast<usize>(cells.y) * static_cast<usize>(cells.z);
        if (!cells_[step].TryResize(count)) {
            return ErrorCode::OutOfMemory;
        }

        for (uint32& cell : cells_[step]) {
            cell = NoBrick;
        }
    }

    const usize points = selected.Size() * BakeVolumeBrickPoints;
    if (!bricks_.TryReserve(selected.Size()) || !hasChildren_.TryResize(selected.Size()) ||
        !samples_.TryResize(points) || !isValid_.TryResize(points)) {
        return ErrorCode::OutOfMemory;
    }

    for (const uint32 index : selected) {
        const BakeVolumeBrick& brick = tree.bricks[index];
        cells_[brick.step][CellIndex(brick.step, brick.cell)] = static_cast<uint32>(bricks_.Size());
        (void)bricks_.TryPushBack(brick);
    }

    for (const BakeVolumeBrick& brick : tree.bricks) {
        if (brick.step == BakeVolumeCoarsestStep) {
            continue;
        }

        if (const uint32 parent = Find(brick.step + 1, brick.cell); parent != NoBrick) {
            hasChildren_[parent] = 1;
        }
    }

    return ErrorCode::None;
}

void BakeVolumeField::SetPoints(uint32 firstBrick,
                                Span<const BakeVolumeAccumulator> points) noexcept {
    const usize first = IndexOf(firstBrick, 0);
    for (usize point = 0; point < points.Size(); ++point) {
        if (points[point].IsInvalid()) {
            continue;
        }

        VolumeLightmapSample& sample = samples_[first + point];
        sample = points[point].Resolve();
        DeringBakeVolumeSample(sample);
        isValid_[first + point] = 1;
    }
}

void BakeVolumeField::Remove(uint32 brick) noexcept {
    cells_[bricks_[brick].step][CellIndex(bricks_[brick].step, bricks_[brick].cell)] = NoBrick;
}

uint32 BakeVolumeField::Find(uint32 step, const IntVec3& cell) const noexcept {
    return cells_[step][CellIndex(step, cell)];
}

uint32 BakeVolumeField::FindFinest(const IntVec3& cell) const noexcept {
    uint32 brick = NoBrick;
    for (uint32 step = 0; step < BakeVolumeStepCount && brick == NoBrick; ++step) {
        brick = Find(step, cell);
    }

    return brick;
}

VolumeLightmapSample BakeVolumeField::SampleAt(uint32 step,
                                               const IntVec3& position) const noexcept {
    using namespace BakeVolumeField_cpp;
    // 이 단계의 마지막 표본 자리다. 그 너머는 가장자리 값이다.
    const IntVec3 cells = grid_.IndexCells();
    const int32 margin = BakeVolumeBrickCells(step);
    const IntVec3 at(math::Clamp(position.x, 0, cells.x * BakeVolumeBrickSize - margin),
                     math::Clamp(position.y, 0, cells.y * BakeVolumeBrickSize - margin),
                     math::Clamp(position.z, 0, cells.z * BakeVolumeBrickSize - margin));
    const IntVec3 cell = at / BakeVolumeBrickSize;
    uint32 found = step;
    uint32 brick = Find(found, cell);
    while (brick == NoBrick && found < BakeVolumeCoarsestStep) {
        brick = Find(++found, cell);
    }

    const int32 spacing = BakeVolumeBrickCells(found);
    const IntVec3 low = at / spacing * spacing;
    if (low == at) {
        return Sample(brick, bricks_[brick].PointOf(at));
    }

    VolumeLightmapSample sum;
    sum.directionalLightShadowing = 0.0f;
    const IntVec3 offset = at - low;
    const auto weightOf = [spacing](int32 distance, bool isHigh) noexcept {
        const float share = static_cast<float>(distance) / static_cast<float>(spacing);
        return isHigh ? share : 1.0f - share;
    };
    for (uint32 corner = 0; corner < CornerCount; ++corner) {
        const bool isHighX = (corner & 1u) != 0;
        const bool isHighY = (corner & 2u) != 0;
        const bool isHighZ = (corner & 4u) != 0;
        const float weight =
            weightOf(offset.x, isHighX) * weightOf(offset.y, isHighY) * weightOf(offset.z, isHighZ);
        if (weight > 0.0f) {
            const IntVec3 vertex =
                low + IntVec3(isHighX ? spacing : 0, isHighY ? spacing : 0, isHighZ ? spacing : 0);
            AddScaled(sum, SampleAt(found, vertex), weight);
        }
    }

    return sum;
}

} // namespace rocks::ignis
