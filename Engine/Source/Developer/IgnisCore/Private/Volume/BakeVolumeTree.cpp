#include <IgnisCore/Volume/BakeVolumeTree.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Estimate/DeterministicBody.h>

#include "BakeVolumeBrickLess.h"
#include "BakeVolumeRefiner.h"

namespace rocks::ignis {

namespace BakeVolumeTree_cpp {

// 색인이 가리킬 수 있는 벽돌 수다(축마다 256).
constexpr uint32 MaximumBricks = 256u * 256u * 256u;
constexpr double BytesPerMiB = 1024.0 * 1024.0;
// 장면의 범위로 받는 좌표의 상한(cm)이다. 이 밖의 값은 깨진 자료다.
constexpr double MaximumCoordinate = 1.0e15;

bool IsUsableRange(const BakeBox& range) noexcept {
    // NaN은 비교가 거짓이다.
    return range.low.MaxAbsComponent() <= MaximumCoordinate &&
           range.high.MaxAbsComponent() <= MaximumCoordinate && range.low.x <= range.high.x &&
           range.low.y <= range.high.y && range.low.z <= range.high.z;
}

usize TopBrickCount(const BakeVolumeGrid& grid) noexcept {
    return static_cast<usize>(grid.topBricks.x) * static_cast<usize>(grid.topBricks.y) *
           static_cast<usize>(grid.topBricks.z);
}

bool HasOccluder(const BakeScene& scene) noexcept {
    for (const BakeInstance& instance : scene.instances) {
        if (HasBakeInstanceFlag(instance, BakeInstanceFlags::CastShadow)) {
            return true;
        }
    }

    return false;
}

class Builder {
public:
    Builder(const BakeScene& scene, BakeWorkSplitter& splitter, Allocator& allocator,
            BakeVolumeTree& tree) noexcept
        : scene_(&scene), splitter_(&splitter), allocator_(&allocator), tree_(&tree),
          refiner_(scene, allocator), parts_(allocator) {
    }

    ErrorCode Build() noexcept {
        if (const ErrorCode error = refiner_.Prepare(*splitter_); error != ErrorCode::None) {
            return error;
        }

        if (!IsUsableRange(refiner_.Range())) {
            return ErrorCode::InvalidArgument;
        }

        const double cellSize = scene_->settings.volumeLightmapDetailCellSize;
        const usize limit = BakeVolumeBrickLimit(*scene_);
        tree_->grid = GridOf(cellSize);
        tree_->growth =
            tree_->grid.cellSize > cellSize ? BakeVolumeGrowth::Index : BakeVolumeGrowth::None;
        for (;;) {
            const usize tops = TopBrickCount(tree_->grid);
            const bool isLast = tops == 1;
            if (tops <= limit || isLast) {
                if (const ErrorCode error = RefineCoarse(); error != ErrorCode::None) {
                    return error;
                }

                if (tops + refiner_.MiddleCount() <= limit || isLast) {
                    break;
                }
            }

            tree_->grid = GridOf(tree_->grid.cellSize * 2.0);
            tree_->growth = BakeVolumeGrowth::Memory;
        }

        if (const ErrorCode error = RefineFine(); error != ErrorCode::None) {
            return error;
        }

        return Join();
    }

private:
    BakeVolumeGrid GridOf(double cellSize) const noexcept {
        const BakeBox& range = refiner_.Range();
        return MakeBakeVolumeGrid(range.low, range.high, scene_->origin, cellSize);
    }

    ErrorCode RefineCoarse() noexcept {
        const ErrorCode error = refiner_.Bin(tree_->grid, *splitter_);
        return error == ErrorCode::None ? refiner_.RefineTops(*splitter_) : error;
    }

    ErrorCode RefineFine() noexcept {
        const usize count = refiner_.MiddleCount();
        if (!parts_.TryReserve(count)) {
            return ErrorCode::OutOfMemory;
        }

        for (usize middle = 0; middle < count; ++middle) {
            (void)parts_.TryEmplaceBack(*allocator_);
        }

        return splitter_->ForEach(
            count, [&](usize middle) noexcept { return refiner_.Refine(middle, parts_[middle]); });
    }

    usize PartTotal() const noexcept {
        usize total = 0;
        for (const Array<BakeVolumeBrick>& part : parts_) {
            total += part.Size();
        }

        return total;
    }

    ErrorCode Join() noexcept {
        if (!tree_->bricks.TryReserve(refiner_.TopCount() + refiner_.MiddleCount() + PartTotal())) {
            return ErrorCode::OutOfMemory;
        }

        for (usize top = 0; top < refiner_.TopCount(); ++top) {
            (void)tree_->bricks.TryPushBack(
                BakeVolumeBrick{refiner_.TopCell(top), BakeVolumeCoarsestStep, 0});
        }

        for (usize middle = 0; middle < refiner_.MiddleCount(); ++middle) {
            (void)tree_->bricks.TryPushBack(refiner_.MiddleAt(middle));
            (void)tree_->bricks.TryAppend(parts_[middle].View());
        }

        algo::Sort(tree_->bricks.View(), BakeVolumeBrickLess);
        return ErrorCode::None;
    }

    const BakeScene* scene_;
    BakeWorkSplitter* splitter_;
    Allocator* allocator_;
    BakeVolumeTree* tree_;
    BakeVolumeRefiner refiner_;
    // 단계 1 벽돌마다의 단계 0 벽돌이다.
    Array<Array<BakeVolumeBrick>> parts_;
};

} // namespace BakeVolumeTree_cpp

bool HasBakeVolumeSky(const BakeScene& scene) noexcept {
    return scene.sky.HasValue() && scene.sky.Value().castShadow &&
           scene.sky.Value().mobility == BakeLightMobility::Stationary;
}

uint32 BakeVolumeBrickBytes(const BakeScene& scene) noexcept {
    constexpr uint32 PaddedSize = BakeVolumeBrickSize + 1;
    constexpr uint32 PaddedTexels = PaddedSize * PaddedSize * PaddedSize;
    // ambient 4, SH 텍스처 여섯 장 24, directional 가림 1이고 하늘 가림은 있을 때만 4다.
    constexpr uint32 BaseTexelBytes = 4 + 6 * 4 + 1;
    constexpr uint32 SkyTexelBytes = 4;
    return PaddedTexels * (BaseTexelBytes + (HasBakeVolumeSky(scene) ? SkyTexelBytes : 0u));
}

uint32 BakeVolumeBrickLimit(const BakeScene& scene) noexcept {
    using namespace BakeVolumeTree_cpp;
    const double bytes = double{scene.settings.volumeLightmapMaximumBrickMemoryMiB} * BytesPerMiB;
    const double count = math::Floor(bytes / BakeVolumeBrickBytes(scene));
    return static_cast<uint32>(math::Clamp(count, 0.0, static_cast<double>(MaximumBricks)));
}

Result<BakeVolumeTree> BuildBakeVolumeTree(const BakeScene& scene, BakeWorkSplitter& splitter,
                                           Allocator& allocator) noexcept {
    using namespace BakeVolumeTree_cpp;
    BakeVolumeTree tree(allocator);
    if (!HasOccluder(scene)) {
        return Result<BakeVolumeTree>::Success(Move(tree));
    }

    ErrorCode error = ErrorCode::None;
    RunDeterministicBody([&]() noexcept {
        Builder builder(scene, splitter, allocator, tree);
        error = builder.Build();
    });
    return error == ErrorCode::None ? Result<BakeVolumeTree>::Success(Move(tree))
                                    : Result<BakeVolumeTree>::Failure(error);
}

} // namespace rocks::ignis
