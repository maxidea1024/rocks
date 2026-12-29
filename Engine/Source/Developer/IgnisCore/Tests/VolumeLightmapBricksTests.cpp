// 구운 볼륨의 색인에서 되찾은 벽돌이 구운 벽돌과 같은지다(Docs/Design/Ignis 14.17.7절). 쿠킹은 이
// 순서로 거친 벽돌과 고운 벽돌을 가른다.
#include "BakeSerialSplitter.h"
#include "BakeVolumeTestTree.h"

#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Volume/FinishBakeVolume.h>
#include <StaticLighting/Volume/VolumeBrickAtlas.h>
#include <StaticLighting/Volume/VolumeLightmapBricks.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test {

namespace {

constexpr usize ColorBytes = 4;

usize IndexOf(const IntVec3& at, const IntVec3& size) noexcept {
    return static_cast<usize>((at.z * size.y + at.y) * size.x + at.x);
}

// baked에서 isMain(벽돌)인 것만 가진 주 Level의 볼륨을 게시처럼 만들고, 되찾은 벽돌과 견준다.
template <class Predicate>
void CheckBricks(const BakedVolume& baked, const Predicate& isMain) noexcept {
    SystemAllocator allocator;
    Array<BakeVolumeBrick> bricks(allocator);
    for (const BakeVolumeBrick& brick : baked.bricks) {
        if (isMain(brick)) {
            REQUIRE(bricks.TryPushBack(brick));
        }
    }

    const IntVec3 atlas = VolumeBrickAtlasSize(static_cast<uint32>(bricks.Size()));
    Array<uint8> indirection(allocator);
    Array<uint32> coarse(allocator);
    const usize cellCount = IndexOf(IntVec3(0, 0, baked.indexCells.z), baked.indexCells);
    REQUIRE((indirection.TryResize(cellCount * ColorBytes) && coarse.TryResize(cellCount)));
    uint32 coarseCount = 0;
    for (uint32 number = 0; number < bricks.Size(); ++number) {
        const BakeVolumeBrick& brick = bricks[number];
        const int32 cells = BakeVolumeBrickCells(brick.step);
        const IntVec3 slot = VolumeBrickAtlasSlot(atlas, number);
        coarseCount += brick.step > 0 ? 1 : 0;
        for (int32 z = 0; z < cells; ++z) {
            for (int32 y = 0; y < cells; ++y) {
                for (int32 x = 0; x < cells; ++x) {
                    const usize at = IndexOf(brick.cell + IntVec3(x, y, z), baked.indexCells);
                    const uint8 texel[] = {static_cast<uint8>(slot.x), static_cast<uint8>(slot.y),
                                           static_cast<uint8>(slot.z), static_cast<uint8>(cells)};
                    for (usize index = 0; index < ColorBytes; ++index) {
                        indirection[at * ColorBytes + index] = texel[index];
                    }

                    if (brick.step > 0) {
                        coarse[at] = number | static_cast<uint32>(cells)
                                                  << VolumeLightmapBricks::CellsShift;
                    }
                }
            }
        }
    }

    VolumeLightmapView view;
    view.indirectionDimensions = baked.indexCells;
    view.indirection = indirection.View();
    view.brickSize = BakeVolumeBrickSize;
    view.brickDataDimensions = atlas * BakedVolumeBrickSize;
    VolumeLightmapBricks found(allocator);
    REQUIRE(ListVolumeLightmapBricks(view, found));
    CHECK(found.coarseCount == coarseCount);
    CHECK(found.coarseIndirection == coarse);
    REQUIRE(found.fine.Size() == bricks.Size() - coarseCount);
    for (uint32 index = 0; index < found.fine.Size(); ++index) {
        CHECK(found.fine[index].cell == bricks[coarseCount + index].cell);
        CHECK(found.fine[index].number == coarseCount + index);
    }
}

} // namespace

TEST(VolumeLightmapBricks_MatchTheBakedTree) {
    SystemAllocator allocator;
    BakeSerialSplitter splitter;
    for (uint32 seed = 1; seed <= 8; ++seed) {
        RandomStream random(seed);
        BakeVolumeTestTree tree(IntVec3(2, 1, 2), allocator);
        tree.AddRandom(random);
        BakeVolumeField field(allocator);
        REQUIRE(tree.Prepare(field));
        // 표본이 모두 무효인 벽돌은 묻혀 빠지고, 값이 부모와 같은 벽돌은 거둔다.
        for (uint32 brick = 0; brick < field.Bricks().Size(); ++brick) {
            const uint32 kind = random.NextUInt32Below(4);
            for (uint32 point = 0; point < BakeVolumeBrickPoints && kind != 0; ++point) {
                const float value = kind == 1 ? 1.0f : random.NextFloatInRange(0.5f, 4.0f);
                VolumeLightmapSample sample;
                sample.shCoefficients[0] = Vec3(value, value, value);
                field.SetSample(brick, point, sample);
                field.SetValid(brick, point);
            }
        }

        auto baked = FinishBakeVolume(field, true, splitter);
        REQUIRE(baked);
        CHECK((baked.Value().buriedBricks > 0 && baked.Value().trimmedBricks > 0));
        CheckBricks(baked.Value(), [](const BakeVolumeBrick&) noexcept { return true; });
        // 단계 0의 일부가 다른 Level의 것이면 주 Level의 색인에는 그 부모가 남는다.
        CheckBricks(baked.Value(), [](const BakeVolumeBrick& brick) noexcept {
            return brick.step > 0 || (brick.cell.x + brick.cell.y) % 3 != 0;
        });
    }
}

} // namespace rocks::ignis::test
