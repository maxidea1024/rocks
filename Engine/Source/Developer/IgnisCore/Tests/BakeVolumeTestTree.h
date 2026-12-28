#pragma once

#include <Core/Math/RandomStream.h>
#include <IgnisCore/Volume/BakeVolumeField.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test {

// 후처리 시험에 쓰는 손으로 만든 나무다.
class BakeVolumeTestTree {
public:
    BakeVolumeTestTree(const IntVec3& topBricks, Allocator& allocator) noexcept
        : tree_(allocator), all_(allocator) {
        tree_.grid.topBricks = topBricks;
        tree_.grid.cellSize = 25.0;
        tree_.grid.first = BakeVolumeGridPoint{-12, 2, 1};
        tree_.grid.minimum = BakeVolumeWorldPoint(tree_.grid.first, tree_.grid.cellSize);
        AddStep(BakeVolumeCoarsestStep, [](const IntVec3&) noexcept { return true; });
    }

    // 단계 step의 자리 가운데 isWanted(칸)인 벽돌을 더한다. 거친 단계부터 부른다.
    template <class Predicate>
    void AddStep(uint32 step, const Predicate& isWanted) noexcept {
        const IntVec3 cells = tree_.grid.IndexCells();
        const int32 stride = BakeVolumeBrickCells(step);
        for (int32 z = 0; z < cells.z; z += stride) {
            for (int32 y = 0; y < cells.y; y += stride) {
                for (int32 x = 0; x < cells.x; x += stride) {
                    BakeVolumeBrick brick;
                    brick.cell = IntVec3(x, y, z);
                    brick.step = step;
                    if (isWanted(brick.cell)) {
                        CHECK((all_.TryPushBack(static_cast<uint32>(tree_.bricks.Size())) &&
                               tree_.bricks.TryPushBack(brick)));
                    }
                }
            }
        }
    }

    void Add(uint32 step, const IntVec3& cell) noexcept {
        AddStep(step, [&](const IntVec3& at) noexcept { return at == cell; });
    }

    // 단계 1과 0을 무작위로 더한다. 단계 0은 단계 1 안에만 있다.
    void AddRandom(RandomStream& random) noexcept {
        AddStep(1, [&](const IntVec3&) noexcept { return random.NextUInt32Below(3) == 0; });
        const usize parents = tree_.bricks.Size();
        AddStep(0, [&](const IntVec3& cell) noexcept {
            const int32 size = BakeVolumeBrickCells(1);
            for (usize index = 0; index < parents; ++index) {
                const BakeVolumeBrick& parent = tree_.bricks[index];
                if (parent.step == 1 && parent.cell == cell / size * size) {
                    return random.NextUInt32Below(4) == 0;
                }
            }

            return false;
        });
    }

    BakeVolumeTree& Tree() noexcept {
        return tree_;
    }

    // 벽돌이 모두 있는 표본이다. 값은 아직 무효다.
    bool Prepare(BakeVolumeField& field) const noexcept {
        return field.Prepare(tree_, all_.View()) == ErrorCode::None;
    }

private:
    BakeVolumeTree tree_;
    Array<uint32> all_;
};

} // namespace rocks::ignis::test
