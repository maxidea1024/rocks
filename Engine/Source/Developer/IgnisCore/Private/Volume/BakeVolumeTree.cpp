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
        if (const ErrorCode error = refiner_.Prepare(); error != ErrorCode::None) {
            return error;
        }

        const double cellSize = scene_->settings.volumeLightmapDetailCellSize;
        const uint32 limit = BakeVolumeBrickLimit(*scene_);
        tree_->grid = GridOf(cellSize);
        tree_->growth =
            tree_->grid.cellSize > cellSize ? BakeVolumeGrowth::Index : BakeVolumeGrowth::None;
        for (;;) {
            if (const ErrorCode error = refiner_.Bin(tree_->grid); error != ErrorCode::None) {
                return error;
            }

            if (const ErrorCode error = RefineAll(1); error != ErrorCode::None) {
                return error;
            }

            if (refiner_.TopCount() + PartTotal() <= limit || refiner_.TopCount() == 1) {
                break;
            }

            tree_->grid = GridOf(tree_->grid.cellSize * 2.0);
            tree_->growth = BakeVolumeGrowth::Memory;
        }

        if (const ErrorCode error = RefineAll(0); error != ErrorCode::None) {
            return error;
        }

        return Join();
    }

private:
    BakeVolumeGrid GridOf(double cellSize) const noexcept {
        const BakeBox& range = refiner_.Range();
        return MakeBakeVolumeGrid(range.low, range.high, scene_->origin, cellSize);
    }

    ErrorCode RefineAll(uint32 finestStep) noexcept {
        const usize count = refiner_.TopCount();
        parts_.Clear();
        if (!parts_.TryReserve(count)) {
            return ErrorCode::OutOfMemory;
        }

        for (usize top = 0; top < count; ++top) {
            (void)parts_.TryEmplaceBack(*allocator_);
        }

        return splitter_->ForEach(count, [&](usize top) noexcept {
            return refiner_.Refine(top, finestStep, parts_[top]);
        });
    }

    usize PartTotal() const noexcept {
        usize total = 0;
        for (const Array<BakeVolumeBrick>& part : parts_) {
            total += part.Size();
        }

        return total;
    }

    ErrorCode Join() noexcept {
        if (!tree_->bricks.TryReserve(refiner_.TopCount() + PartTotal())) {
            return ErrorCode::OutOfMemory;
        }

        for (usize top = 0; top < refiner_.TopCount(); ++top) {
            (void)tree_->bricks.TryPushBack(
                BakeVolumeBrick{refiner_.TopCell(top), BakeVolumeCoarsestStep, 0});
            (void)tree_->bricks.TryAppend(parts_[top].View());
        }

        algo::Sort(tree_->bricks.View(), BakeVolumeBrickLess);
        return ErrorCode::None;
    }

    const BakeScene* scene_;
    BakeWorkSplitter* splitter_;
    Allocator* allocator_;
    BakeVolumeTree* tree_;
    BakeVolumeRefiner refiner_;
    // 가장 거친 벽돌마다의 결과다.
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
