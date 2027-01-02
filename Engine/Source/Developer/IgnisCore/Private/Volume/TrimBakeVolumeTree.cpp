#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeOpenPoints.h>
#include <IgnisCore/Estimate/BakeSequence.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>

#include "BakeVolumeBrickLess.h"
#include "BakeVolumeRefiner.h"

namespace rocks::ignis {

namespace TrimBakeVolumeTree_cpp {

constexpr usize NoBrick = NumericLimits<usize>::Max();
// 위(+z)와 아래(−z) 반구다.
constexpr uint32 HemisphereCount = 2;
// 벽돌 하나가 한 차례에 묻는 점의 수와, 한 조각이 맡는 벽돌 수다. 한 차례가 백엔드의 묶음 하나다.
constexpr uint32 PointsPerRound = 4;
constexpr usize BricksPerPiece = BakeMaxProbeBatch / (PointsPerRound * HemisphereCount);
// 표본점을 묻는 순서의 걸음이다. 홀수라 64점을 한 번씩 지나고, 이웃한 차례의 점이 멀다. 열린 벽돌은
// 대개 첫 차례에서 끝난다.
constexpr uint32 PointStride = 37;

class Trimmer {
public:
    Trimmer(BakeVolumeTree& tree, const BakeScene& scene, BakeBackend& backend,
            BakeWorkSplitter& splitter, const CancelToken& cancel) noexcept
        : tree_(&tree), scene_(&scene), backend_(&backend), splitter_(&splitter), cancel_(&cancel),
          allocator_(&tree.bricks.GetAllocator()), removed_(*allocator_) {
    }

    ErrorCode Trim() noexcept {
        if (const ErrorCode error = RemoveBuried(0); error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error = RemoveBuried(1); error != ErrorCode::None) {
            return error;
        }

        const usize limit = BakeVolumeBrickLimit(*scene_);
        return tree_->bricks.Size() > limit ? RemoveFarthest(tree_->bricks.Size() - limit)
                                            : ErrorCode::None;
    }

private:
    // 벽돌의 번호다. 없으면 NoBrick이다.
    usize Find(const IntVec3& cell, uint32 step) const noexcept {
        const BakeVolumeBrick key{cell, step, 0};
        const usize at = algo::LowerBound(tree_->bricks.View(), key, BakeVolumeBrickLess);
        const bool isFound = at < tree_->bricks.Size() && tree_->bricks[at].step == step &&
                             tree_->bricks[at].cell == cell;
        return isFound ? at : NoBrick;
    }

    // step 단계에서 자식이 없는 벽돌의 번호를 candidates에 담는다.
    ErrorCode ListChildless(uint32 step, Array<usize>& candidates) const noexcept {
        Array<uint8> hasChild(*allocator_);
        if (!hasChild.TryResize(tree_->bricks.Size())) {
            return ErrorCode::OutOfMemory;
        }

        const int32 cells = BakeVolumeBrickCells(step);
        for (const BakeVolumeBrick& brick : tree_->bricks) {
            if (brick.step + 1 != step) {
                continue;
            }

            const IntVec3 parent(brick.cell.x / cells * cells, brick.cell.y / cells * cells,
                                 brick.cell.z / cells * cells);
            if (const usize at = Find(parent, step); at != NoBrick) {
                hasChild[at] = 1;
            }
        }

        for (usize index = 0; index < tree_->bricks.Size(); ++index) {
            if (tree_->bricks[index].step == step && hasChild[index] == 0 &&
                !candidates.TryPushBack(index)) {
                return ErrorCode::OutOfMemory;
            }
        }

        return ErrorCode::None;
    }

    ErrorCode RemoveBuried(uint32 step) noexcept {
        Array<usize> candidates(*allocator_);
        if (const ErrorCode error = ListChildless(step, candidates); error != ErrorCode::None) {
            return error;
        }

        removed_.Clear();
        if (!removed_.TryResize(tree_->bricks.Size())) {
            return ErrorCode::OutOfMemory;
        }

        const usize pieces = (candidates.Size() + BricksPerPiece - 1) / BricksPerPiece;
        const ErrorCode error = splitter_->ForEach(pieces, [&](usize piece) noexcept {
            const usize first = piece * BricksPerPiece;
            return MarkBuried(candidates.View().Slice(
                first, math::Min(BricksPerPiece, candidates.Size() - first)));
        });
        if (error != ErrorCode::None) {
            return error;
        }

        tree_->buriedBricks += RemoveMarked();
        return ErrorCode::None;
    }

    // 표본점을 몇 개씩 묻는다. 열린 점이 하나라도 나온 벽돌은 더 묻지 않는다.
    ErrorCode MarkBuried(Span<const usize> candidates) noexcept {
        usize pending[BricksPerPiece];
        usize pendingCount = candidates.Size();
        for (usize index = 0; index < pendingCount; ++index) {
            pending[index] = candidates[index];
        }

        BakeBuriedProbe probes[BakeMaxProbeBatch];
        uint8 isBuried[BakeMaxProbeBatch];
        constexpr usize ProbesPerBrick = PointsPerRound * HemisphereCount;
        for (uint32 round = 0; round < BakeVolumeBrickPoints / PointsPerRound && pendingCount > 0;
             ++round) {
            for (usize index = 0; index < pendingCount; ++index) {
                AddProbes(tree_->bricks[pending[index]], round, probes + index * ProbesPerBrick);
            }

            const usize count = pendingCount * ProbesPerBrick;
            auto asked = backend_->FindBuriedPoints(Span<const BakeBuriedProbe>(probes, count),
                                                    Span<uint8>(isBuried, count), *cancel_);
            if (!asked) {
                return asked.Error();
            }

            usize kept = 0;
            for (usize index = 0; index < pendingCount; ++index) {
                if (AreAllBuried(isBuried + index * ProbesPerBrick)) {
                    pending[kept] = pending[index];
                    ++kept;
                }
            }

            pendingCount = kept;
        }

        for (usize index = 0; index < pendingCount; ++index) {
            removed_[pending[index]] = 1;
        }

        return ErrorCode::None;
    }

    void AddProbes(const BakeVolumeBrick& brick, uint32 round,
                   BakeBuriedProbe* probes) const noexcept {
        for (uint32 index = 0; index < PointsPerRound; ++index) {
            const uint32 point =
                (round * PointsPerRound + index) * PointStride % BakeVolumeBrickPoints;
            const IntVec3 sample = brick.SampleAt(point);
            const Vec3 position(tree_->grid.PointAt(sample));
            for (uint32 hemisphere = 0; hemisphere < HemisphereCount; ++hemisphere) {
                const Vec3 normal = hemisphere == 0 ? Vec3::UnitZ() : -Vec3::UnitZ();
                BakeBuriedProbe& probe = probes[index * HemisphereCount + hemisphere];
                probe.start = BakePathStart{.position = position,
                                            .geometricNormal = normal,
                                            .shadingNormal = normal,
                                            .component = BakeNoComponent};
                probe.seed = BakeOpenPointSeed(BakeVolumePointSeed(scene_->settings.seed,
                                                                   tree_->grid.GridPointAt(sample),
                                                                   hemisphere),
                                               0);
            }
        }
    }

    // 점마다 두 반구가 모두 묻혔는지다.
    static bool AreAllBuried(const uint8* answers) noexcept {
        for (uint32 index = 0; index < PointsPerRound * HemisphereCount; ++index) {
            if (answers[index] == 0) {
                return false;
            }
        }

        return true;
    }

    // 단계 0 벽돌을 기하에서 먼 것부터 count개 뺀다.
    ErrorCode RemoveFarthest(usize count) noexcept {
        Array<double> distances(*allocator_);
        Array<usize> order(*allocator_);
        if (const ErrorCode error = Measure(distances); error != ErrorCode::None) {
            return error;
        }

        for (usize index = 0; index < tree_->bricks.Size(); ++index) {
            if (tree_->bricks[index].step == 0 && !order.TryPushBack(index)) {
                return ErrorCode::OutOfMemory;
            }
        }

        algo::Sort(order.View(), [&](usize left, usize right) noexcept {
            if (distances[left] != distances[right]) {
                return distances[left] > distances[right];
            }

            // 같은 거리를 번호로 고르면 볼륨의 한쪽이 통째로 빈다.
            const uint32 leftHash = HashOf(tree_->bricks[left].cell);
            const uint32 rightHash = HashOf(tree_->bricks[right].cell);
            return leftHash != rightHash ? leftHash > rightHash : left < right;
        });

        removed_.Clear();
        if (!removed_.TryResize(tree_->bricks.Size())) {
            return ErrorCode::OutOfMemory;
        }

        for (usize index = 0; index < math::Min(count, order.Size()); ++index) {
            removed_[order[index]] = 1;
        }

        tree_->droppedBricks += RemoveMarked();
        return ErrorCode::None;
    }

    // 벽돌마다의 거리다. 단계 0이 아닌 칸은 쓰지 않는다.
    ErrorCode Measure(Array<double>& distances) noexcept {
        BakeVolumeRefiner refiner(*scene_, *allocator_);
        if (const ErrorCode error = refiner.Prepare(*splitter_); error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error = refiner.Bin(tree_->grid, *splitter_);
            error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error = refiner.RefineTops(*splitter_); error != ErrorCode::None) {
            return error;
        }

        if (!distances.TryResize(tree_->bricks.Size())) {
            return ErrorCode::OutOfMemory;
        }

        return splitter_->ForEach(refiner.MiddleCount(), [&](usize middle) noexcept {
            Array<BakeVolumeDistance> part(*allocator_);
            if (const ErrorCode error = refiner.Measure(middle, part); error != ErrorCode::None) {
                return error;
            }

            // 묻혀서 뺀 벽돌은 나무에 없다.
            for (const BakeVolumeDistance& measured : part) {
                if (const usize at = Find(measured.cell, 0); at != NoBrick) {
                    distances[at] = measured.distance;
                }
            }

            return ErrorCode::None;
        });
    }

    static uint32 HashOf(const IntVec3& cell) noexcept {
        const uint32 xy =
            bake_sequence::HashCombine(static_cast<uint32>(cell.x), static_cast<uint32>(cell.y));
        return bake_sequence::HashCombine(xy, static_cast<uint32>(cell.z));
    }

    // removed_로 고른 벽돌을 빼고 그 수를 돌려준다.
    uint32 RemoveMarked() noexcept {
        usize kept = 0;
        for (usize index = 0; index < tree_->bricks.Size(); ++index) {
            if (removed_[index] == 0) {
                tree_->bricks[kept] = tree_->bricks[index];
                ++kept;
            }
        }

        const usize count = tree_->bricks.Size() - kept;
        (void)tree_->bricks.TryResize(kept);
        return static_cast<uint32>(count);
    }

    BakeVolumeTree* tree_;
    const BakeScene* scene_;
    BakeBackend* backend_;
    BakeWorkSplitter* splitter_;
    const CancelToken* cancel_;
    Allocator* allocator_;
    // 벽돌마다 뺄지다.
    Array<uint8> removed_;
};

} // namespace TrimBakeVolumeTree_cpp

Result<void> TrimBakeVolumeTree(BakeVolumeTree& tree, const BakeScene& scene, BakeBackend& backend,
                                BakeWorkSplitter& splitter, const CancelToken& cancel) noexcept {
    using namespace TrimBakeVolumeTree_cpp;
    ErrorCode error = ErrorCode::None;
    RunDeterministicBody([&]() noexcept {
        Trimmer trimmer(tree, scene, backend, splitter, cancel);
        error = trimmer.Trim();
    });
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks::ignis
