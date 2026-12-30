#include <IgnisCore/Volume/BakeVolumeSelection.h>

#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

namespace rocks::ignis {

namespace BakeVolumeSelection_cpp {

// 색인 칸마다의 표시다. 축 하나씩 넓히면 상자 모양으로 넓어진다.
class CellMask {
public:
    CellMask(const IntVec3& size, Allocator& allocator) noexcept
        : size_(size), cells_(allocator), line_(allocator) {
    }

    bool TryResize() noexcept {
        const usize longest = static_cast<usize>(math::Max(math::Max(size_.x, size_.y), size_.z));
        return cells_.TryResize(IndexOf(IntVec3(0, 0, size_.z))) && line_.TryResize(longest);
    }

    uint8& At(const IntVec3& cell) noexcept {
        return cells_[IndexOf(cell)];
    }

    void Widen(int32 distance) noexcept {
        for (int32 z = 0; z < size_.z; ++z) {
            for (int32 y = 0; y < size_.y; ++y) {
                WidenLine(IndexOf(IntVec3(0, y, z)), 1, size_.x, distance);
            }
        }

        const usize rowStride = static_cast<usize>(size_.x);
        for (int32 z = 0; z < size_.z; ++z) {
            for (int32 x = 0; x < size_.x; ++x) {
                WidenLine(IndexOf(IntVec3(x, 0, z)), rowStride, size_.y, distance);
            }
        }

        for (int32 y = 0; y < size_.y; ++y) {
            for (int32 x = 0; x < size_.x; ++x) {
                WidenLine(IndexOf(IntVec3(x, y, 0)), rowStride * static_cast<usize>(size_.y),
                          size_.z, distance);
            }
        }
    }

private:
    usize IndexOf(const IntVec3& cell) const noexcept {
        return static_cast<usize>(cell.x) +
               static_cast<usize>(size_.x) *
                   (static_cast<usize>(cell.y) +
                    static_cast<usize>(size_.y) * static_cast<usize>(cell.z));
    }

    void WidenLine(usize first, usize stride, int32 count, int32 distance) noexcept {
        const usize length = static_cast<usize>(count);
        for (usize index = 0; index < length; ++index) {
            line_[index] = cells_[first + index * stride];
        }

        // 앞쪽과 뒤쪽에서 가장 가까운 표시까지의 칸 수다.
        int32 before = distance + 1;
        int32 after = distance + 1;
        for (usize index = 0; index < length; ++index) {
            const usize back = length - 1 - index;
            before = line_[index] != 0 ? 0 : math::Min(before + 1, distance + 1);
            after = line_[back] != 0 ? 0 : math::Min(after + 1, distance + 1);
            cells_[first + index * stride] |= before <= distance ? 1 : 0;
            cells_[first + back * stride] |= after <= distance ? 1 : 0;
        }
    }

    IntVec3 size_;
    Array<uint8> cells_;
    Array<uint8> line_;
};

class HashWriter {
public:
    void Add(uint64 value) noexcept {
        uint8 bytes[sizeof(value)];
        for (usize index = 0; index < sizeof(bytes); ++index) {
            bytes[index] = static_cast<uint8>(value >> (index * 8));
        }

        hasher_.Update(Span<const uint8>(bytes));
    }

    void Add(double value) noexcept {
        Add(platform::BitCast<uint64>(value));
    }

    void Add(const IntVec3& value) noexcept {
        Add(static_cast<uint64>(value.x));
        Add(static_cast<uint64>(value.y));
        Add(static_cast<uint64>(value.z));
    }

    ContentHash Finish() noexcept {
        return hasher_.Finish();
    }

private:
    ContentHasher hasher_;
};

} // namespace BakeVolumeSelection_cpp

Result<Array<uint32>> SelectBakeVolumeBricks(const BakeVolumeTree& tree,
                                             Span<const uint32> bakedLevels,
                                             Allocator& allocator) noexcept {
    using namespace BakeVolumeSelection_cpp;
    using Selection = Result<Array<uint32>>;
    const auto isBaked = [&](const BakeVolumeBrick& brick) noexcept {
        return algo::BinarySearch(bakedLevels, brick.level) != algo::NotFound;
    };

    bool isWhole = true;
    for (const BakeVolumeBrick& brick : tree.bricks) {
        isWhole = isWhole && (brick.step != 0 || isBaked(brick));
    }

    CellMask mask(tree.grid.IndexCells(), allocator);
    if (!isWhole) {
        if (!mask.TryResize()) {
            return Selection::Failure(ErrorCode::OutOfMemory);
        }

        for (const BakeVolumeBrick& brick : tree.bricks) {
            if (brick.step == 0 && isBaked(brick)) {
                mask.At(brick.cell) = 1;
            }
        }

        mask.Widen(BakeVolumeNeighborCells);
    }

    Array<uint32> out(allocator);
    for (uint32 index = 0; index < tree.bricks.Size(); ++index) {
        const BakeVolumeBrick& brick = tree.bricks[index];
        const bool isSelected = isWhole || brick.step != 0 || mask.At(brick.cell) != 0;
        if (isSelected && !out.TryPushBack(index)) {
            return Selection::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Selection::Success(Move(out));
}

ContentHash HashBakeVolumeTree(const BakeVolumeTree& tree, Span<const uint32> selected) noexcept {
    using namespace BakeVolumeSelection_cpp;
    HashWriter writer;
    const BakeVolumeGrid& grid = tree.grid;
    writer.Add(static_cast<uint64>(grid.first.x));
    writer.Add(static_cast<uint64>(grid.first.y));
    writer.Add(static_cast<uint64>(grid.first.z));
    writer.Add(grid.minimum.x);
    writer.Add(grid.minimum.y);
    writer.Add(grid.minimum.z);
    writer.Add(grid.cellSize);
    writer.Add(grid.topBricks);
    writer.Add(uint64{tree.bricks.Size()});
    for (const BakeVolumeBrick& brick : tree.bricks) {
        writer.Add(brick.cell);
        writer.Add(uint64{brick.step} << 32 | brick.level);
    }

    for (const uint32 index : selected) {
        writer.Add(uint64{index});
    }

    return writer.Finish();
}

} // namespace rocks::ignis
