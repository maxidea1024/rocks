// 바탕 볼륨의 색인에서 벽돌을 되찾는 시험이다(Docs/Design/Ignis 14.17.7절). 고운 벽돌에 모두 가린
// 거친 벽돌도 찾고, 자리가 뒤바뀌거나 망가진 색인은 손상이다. 구운 나무와 견주는 시험은 IgnisCore에
// 있다.
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <StaticLighting/Volume/VolumeBrickAtlas.h>
#include <StaticLighting/Volume/VolumeLightmapBricks.h>
#include <TestSupport/Test.h>

namespace rocks::test::volume_lightmap_bricks_tests_file {

namespace {

constexpr IntVec3 Cells(32, 16, 16);
constexpr int32 BrickSize = 4;
constexpr int32 TopCells = BrickSize * BrickSize;
constexpr usize TexelBytes = 4;

struct Brick {
    IntVec3 cell;
    int32 cells;
};

usize IndexOf(const IntVec3& at) noexcept {
    return static_cast<usize>((at.z * Cells.y + at.y) * Cells.x + at.x);
}

// 손으로 만든 볼륨의 색인이다. 벽돌은 거친 것부터, 같은 크기 안에서는 칸 z, y, x 순으로 더한다.
struct Index {
    explicit Index(Allocator& allocator) noexcept : bricks(allocator), bytes(allocator) {
        Add(TopCells, [](const IntVec3&) noexcept { return true; });
    }

    template <class Predicate>
    void Add(int32 cells, const Predicate& isWanted) noexcept {
        for (int32 z = 0; z < Cells.z; z += cells) {
            for (int32 y = 0; y < Cells.y; y += cells) {
                for (int32 x = 0; x < Cells.x; x += cells) {
                    if (isWanted(IntVec3(x, y, z))) {
                        CHECK(bricks.TryPushBack(Brick{IntVec3(x, y, z), cells}));
                    }
                }
            }
        }
    }

    // 벽돌을 덮어써 색인을 만든다.
    VolumeLightmapView Build() noexcept {
        const IntVec3 atlas = VolumeBrickAtlasSize(static_cast<uint32>(bricks.Size()));
        CHECK(bytes.TryResize(IndexOf(IntVec3(0, 0, Cells.z)) * TexelBytes));
        for (uint32 number = 0; number < bricks.Size(); ++number) {
            const Brick& brick = bricks[number];
            for (int32 z = 0; z < brick.cells; ++z) {
                for (int32 y = 0; y < brick.cells; ++y) {
                    for (int32 x = 0; x < brick.cells; ++x) {
                        Put(brick.cell + IntVec3(x, y, z), VolumeBrickAtlasSlot(atlas, number),
                            brick.cells);
                    }
                }
            }
        }

        VolumeLightmapView view;
        view.indirectionDimensions = Cells;
        view.indirection = bytes.View();
        view.brickSize = BrickSize;
        view.brickDataDimensions = atlas * (BrickSize + 1);
        return view;
    }

    void Put(const IntVec3& cell, const IntVec3& slot, int32 cells) noexcept {
        uint8* const texel = bytes.Data() + IndexOf(cell) * TexelBytes;
        texel[0] = static_cast<uint8>(slot.x);
        texel[1] = static_cast<uint8>(slot.y);
        texel[2] = static_cast<uint8>(slot.z);
        texel[3] = static_cast<uint8>(cells);
    }

    void Swap(const IntVec3& left, const IntVec3& right) noexcept {
        for (usize index = 0; index < TexelBytes; ++index) {
            uint8& first = bytes[IndexOf(left) * TexelBytes + index];
            uint8& second = bytes[IndexOf(right) * TexelBytes + index];
            const uint8 kept = first;
            first = second;
            second = kept;
        }
    }

    Array<Brick> bricks;
    Array<uint8> bytes;
};

bool IsInside(const IntVec3& cell, const IntVec3& low, int32 size) noexcept {
    return cell.x >= low.x && cell.y >= low.y && cell.z >= low.z && cell.x < low.x + size &&
           cell.y < low.y + size && cell.z < low.z + size;
}

// 되찾은 것이 index의 벽돌과 같은지다.
void CheckSame(const VolumeLightmapBricks& found, const Index& index) noexcept {
    SystemAllocator allocator;
    Array<uint32> coarse(allocator);
    REQUIRE(coarse.TryResize(found.coarseIndirection.Size()));
    usize count = 0;
    for (const Brick& brick : index.bricks) {
        if (brick.cells == 1) {
            const usize at = count - found.coarseCount;
            REQUIRE(at < found.fine.Size());
            CHECK((found.fine[at].cell == brick.cell && found.fine[at].number == count));
        }

        for (int32 z = 0; z < brick.cells && brick.cells > 1; ++z) {
            for (int32 y = 0; y < brick.cells; ++y) {
                for (int32 x = 0; x < brick.cells; ++x) {
                    coarse[IndexOf(brick.cell + IntVec3(x, y, z))] =
                        static_cast<uint32>(count) | static_cast<uint32>(brick.cells)
                                                         << VolumeLightmapBricks::CellsShift;
                }
            }
        }

        ++count;
    }

    CHECK(found.coarseCount + found.fine.Size() == count);
    CHECK(found.coarseIndirection == coarse);
}

ErrorCode List(const VolumeLightmapView& view) noexcept {
    SystemAllocator allocator;
    VolumeLightmapBricks found(allocator);
    // 앞의 내용은 성공해도 실패해도 남지 않는다.
    found.coarseCount = 99;
    CHECK(found.fine.TryPushBack(VolumeLightmapFineBrick{}));
    auto listed = ListVolumeLightmapBricks(view, found);
    CHECK((listed ||
           (found.coarseCount == 0 && found.coarseIndirection.IsEmpty() && found.fine.IsEmpty())));
    return listed.Error();
}

// 단계 1 벽돌 하나는 모두 고운 벽돌에 가리고, 하나는 일부만 가린 볼륨이다. 둘째 큰 토막은 비어
// 있다.
void AddMixed(Index& index) noexcept {
    index.Add(BrickSize, [](const IntVec3& cell) noexcept {
        return cell == IntVec3(4, 0, 0) || cell == IntVec3(0, 8, 4) || cell == IntVec3(12, 12, 12);
    });
    index.Add(1, [](const IntVec3& cell) noexcept {
        return IsInside(cell, IntVec3(4, 0, 0), BrickSize) || cell == IntVec3(0, 8, 4) ||
               cell == IntVec3(3, 11, 7);
    });
}

} // namespace

TEST(VolumeLightmapBricks_FindsHiddenCoarseBricks) {
    SystemAllocator allocator;
    // 큰 벽돌뿐인 볼륨, 단계 1이 큰 벽돌 하나를 모두 덮은 볼륨, 고운 벽돌이 단계 1을 모두 덮은
    // 볼륨, 모든 칸이 고운 벽돌인 볼륨이다.
    for (uint32 shape = 0; shape < 4; ++shape) {
        Index index(allocator);
        if (shape == 1) {
            index.Add(BrickSize, [](const IntVec3& cell) noexcept { return cell.x >= TopCells; });
        } else if (shape == 2) {
            AddMixed(index);
        } else if (shape == 3) {
            index.Add(BrickSize, [](const IntVec3&) noexcept { return true; });
            index.Add(1, [](const IntVec3&) noexcept { return true; });
        }

        const VolumeLightmapView view = index.Build();
        VolumeLightmapBricks found(allocator);
        REQUIRE(ListVolumeLightmapBricks(view, found));
        CheckSame(found, index);
        // 다시 불러도 앞 결과와 섞이지 않는다.
        REQUIRE(ListVolumeLightmapBricks(view, found));
        CheckSame(found, index);
    }
}

TEST(VolumeLightmapBricks_RefusesDamagedIndex) {
    enum class Damage : uint8 {
        None,
        FineOrder,
        CoarseOrder,
        MiddleOrder,
        CellCount,
        FineOutside,
        CoarseOutside,
        HalfTop,
        ShortBytes,
        IndexSize,
        AtlasSize,
        SmallAtlas,
        NoAtlas,
        HugeAtlas,
        SmallBrick,
        LargeBrick,
        NoBrick,
        NoCells,
        HugeIndex
    };
    for (uint32 step = 0; step <= static_cast<uint32>(Damage::HugeIndex); ++step) {
        SystemAllocator allocator;
        Index index(allocator);
        AddMixed(index);
        VolumeLightmapView view = index.Build();
        const auto damage = static_cast<Damage>(step);
        switch (damage) {
        case Damage::None:
            break;
        case Damage::FineOrder:
            // 두 고운 벽돌의 번호를 맞바꾼다.
            index.Swap(IntVec3(4, 0, 0), IntVec3(5, 0, 0));
            break;
        case Damage::CoarseOrder:
            index.Put(IntVec3(20, 0, 0), IntVec3(0, 0, 0), TopCells);
            break;
        case Damage::MiddleOrder:
            index.Put(IntVec3(13, 12, 12), IntVec3(2, 0, 0), BrickSize);
            break;
        case Damage::CellCount:
            index.bytes[IndexOf(IntVec3(20, 3, 3)) * TexelBytes + 3] = 2;
            break;
        case Damage::FineOutside:
            index.bytes[IndexOf(IntVec3(4, 0, 0)) * TexelBytes] = 255;
            break;
        case Damage::CoarseOutside:
            index.bytes[IndexOf(IntVec3(20, 0, 0)) * TexelBytes + 2] = 1;
            break;
        case Damage::HalfTop:
            // 단계 1 벽돌의 자리 한 칸만 큰 벽돌을 가리킨다.
            index.Put(IntVec3(13, 12, 12), IntVec3(0, 0, 0), TopCells);
            break;
        case Damage::ShortBytes:
            view.indirection = view.indirection.Left(view.indirection.Size() - TexelBytes);
            break;
        case Damage::IndexSize:
            // 칸 수는 같고 큰 벽돌로 나누어지지 않는다.
            view.indirectionDimensions = IntVec3(64, 8, 16);
            break;
        case Damage::AtlasSize:
            view.brickDataDimensions.x += 1;
            break;
        case Damage::SmallAtlas:
            view.brickDataDimensions.x -= BrickSize + 1;
            break;
        case Damage::NoAtlas:
            view.brickDataDimensions = IntVec3(0, 0, 0);
            break;
        case Damage::HugeAtlas:
            view.brickDataDimensions.x = 257 * (BrickSize + 1);
            break;
        case Damage::SmallBrick:
            view.brickSize = 1;
            break;
        case Damage::LargeBrick:
            view.brickSize = 16;
            break;
        case Damage::NoBrick:
            view.brickSize = 0;
            break;
        case Damage::NoCells:
            view.indirectionDimensions = IntVec3(0, 0, 0);
            view.indirection = {};
            break;
        case Damage::HugeIndex:
            // 칸 수와 큰 벽돌의 수가 모두 64 bit를 넘쳐 0이 된다.
            view.indirectionDimensions = IntVec3(1 << 30, 1 << 30, 1 << 16);
            view.indirection = {};
            break;
        }

        CHECK(List(view) == (damage == Damage::None ? ErrorCode::None : ErrorCode::CorruptData));
    }
}

} // namespace rocks::test::volume_lightmap_bricks_tests_file
