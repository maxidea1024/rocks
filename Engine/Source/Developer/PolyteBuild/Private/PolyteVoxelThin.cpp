#include "PolyteVoxelThin.h"

#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_voxel_thin {

constexpr uint32 KeepSeed = 0x7F4A7C15u;
constexpr uint32 MaxNeighbors = 26;

struct Entry {
    double coverage = 0.0;
    uint32 voxel = 0;

    // 덜 가리는 것이 먼저이고, 같으면 앞의 것이다.
    bool Before(const Entry& other) const noexcept {
        return coverage != other.coverage ? coverage < other.coverage : voxel < other.voxel;
    }
};

// 가장 덜 가리는 voxel을 꺼내는 heap이다. 가림이 바뀌면 새로 넣고, 옛 값은 꺼낼 때 버린다.
class CoverageHeap {
public:
    explicit CoverageHeap(Allocator& allocator) noexcept : items_(allocator) {
    }

    bool IsEmpty() const noexcept {
        return items_.IsEmpty();
    }

    Result<void> Push(const Entry& entry) noexcept {
        if (auto pushed = items_.TryPushBack(entry); !pushed) {
            return pushed;
        }

        usize at = items_.Size() - 1;
        while (at != 0 && items_[at].Before(items_[(at - 1) / 2])) {
            Swap(at, (at - 1) / 2);
            at = (at - 1) / 2;
        }

        return Result<void>::Success();
    }

    Entry Pop() noexcept {
        const Entry top = items_[0];
        items_[0] = items_.Last();
        (void)items_.TryPopBack();
        usize at = 0;
        while (at * 2 + 1 < items_.Size()) {
            usize child = at * 2 + 1;
            child += child + 1 < items_.Size() && items_[child + 1].Before(items_[child]) ? 1 : 0;
            if (!items_[child].Before(items_[at])) {
                break;
            }

            Swap(at, child);
            at = child;
        }

        return top;
    }

private:
    void Swap(usize a, usize b) noexcept {
        const Entry kept = items_[a];
        items_[a] = items_[b];
        items_[b] = kept;
    }

    Array<Entry> items_;
};

struct Neighbor {
    uint32 voxel = 0;
    // 이쪽에서 본 넓이다.
    double area = 0.0;
};

class Thinner {
public:
    Thinner(Array<Voxel>& voxels, Array<VoxelCell>& dropped, Allocator& allocator) noexcept
        : voxels_(voxels), dropped_(dropped), places_(allocator), heap_(allocator),
          removed_(allocator) {
    }

    Result<void> Run() noexcept {
        double total = 0.0;
        if (!places_.Reserve(voxels_.Size()) || !FillArray(removed_, voxels_.Size(), uint8{0})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 index = 0; index < voxels_.Size(); ++index) {
            total += voxels_[index].measure.coverage;
            if (auto placed = places_.Insert(voxels_[index].cell, index); !placed) {
                return Result<void>::Failure(placed.Error());
            }

            if (auto pushed = heap_.Push(Entry{voxels_[index].measure.coverage, index}); !pushed) {
                return pushed;
            }
        }

        const auto target = static_cast<usize>(math::Max(deterministic::RoundHalfEven(total), 1.0));
        usize left = voxels_.Size();
        while (left > target) {
            const Entry entry = heap_.Pop();
            if (removed_[entry.voxel] != 0 ||
                voxels_[entry.voxel].measure.coverage != entry.coverage) {
                continue;
            }

            removed_[entry.voxel] = 1;
            --left;
            if (!dropped_.TryPushBack(voxels_[entry.voxel].cell)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto shared = ShareOut(voxels_[entry.voxel]); !shared) {
                return shared;
            }
        }

        usize kept = 0;
        for (usize index = 0; index < voxels_.Size(); ++index) {
            if (removed_[index] == 0) {
                voxels_[kept++] = voxels_[index];
            }
        }

        return voxels_.TryResize(kept);
    }

private:
    // 뺀 voxel의 가림을 남은 이웃에 나눈다. 그쪽에서 보이는 넓이에 비례한다.
    Result<void> ShareOut(const Voxel& voxel) noexcept {
        Neighbor neighbors[MaxNeighbors];
        uint32 count = 0;
        double sum = 0.0;
        for (int32 z = -1; z <= 1; ++z) {
            for (int32 y = -1; y <= 1; ++y) {
                for (int32 x = -1; x <= 1; ++x) {
                    const uint32* place = places_.Find(
                        VoxelCell{voxel.cell.x + x, voxel.cell.y + y, voxel.cell.z + z});
                    if (place == nullptr || removed_[*place] != 0) {
                        continue;
                    }

                    const Vec3d offset(x, y, z);
                    Neighbor& neighbor = neighbors[count++];
                    neighbor.voxel = *place;
                    neighbor.area = voxel.measure.shape.ProjectedArea(offset / offset.Length());
                    sum += neighbor.area;
                }
            }
        }

        for (uint32 index = 0; index < count; ++index) {
            const double share = sum > 0.0 ? neighbors[index].area / sum : 1.0 / count;
            VoxelMeasure& target = voxels_[neighbors[index].voxel].measure;
            const double before = target.coverage;
            const double added = voxel.measure.coverage * share;
            if (!(added > 0.0)) {
                continue;
            }

            // 겹친 만큼은 두 번 세지 않는다.
            target.coverage = before + added - before * added;
            target.shape.AddScaled(voxel.measure.shape, share * (1.0 - 0.5 * before));
            if (VoxelRandom(voxel.cell, KeepSeed + index) * (before + added) < added) {
                target.point = voxel.measure.point;
                voxels_[neighbors[index].voxel].section = voxel.section;
            }

            if (auto pushed = heap_.Push(Entry{target.coverage, neighbors[index].voxel}); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Array<Voxel>& voxels_;
    Array<VoxelCell>& dropped_;
    HashMap<VoxelCell, uint32> places_;
    CoverageHeap heap_;
    Array<uint8> removed_;
};

} // namespace polyte_voxel_thin

} // namespace

Result<void> ThinVoxels(Array<Voxel>& voxels, Array<VoxelCell>& dropped) noexcept {
    return polyte_voxel_thin::Thinner(voxels, dropped, voxels.GetAllocator()).Run();
}

} // namespace rocks::polyte_build
