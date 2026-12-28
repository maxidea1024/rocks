// 지형 편집 선택 시험이다(Docs/Design/Terrain 7.8.6절): component 집합, 타일을 걸친 mask 읽기·쓰기,
// 음수 정점, 이웃과 겹치는 줄, 번호, 할당 실패, 색인에서 빠진 component. 칸을 통째로 맞바꾸기는
// 8.9.6절이다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ObjectHandle.h>
#include <Platform/PlatformMath.h>
#include <Terrain/World/TerrainSelection.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_selection_tests_file {

namespace {

constexpr int32 Quads = 4;
constexpr uint64 MaxAttempts = 32;

ObjectHandle Component(uint32 slot) noexcept {
    return ObjectHandle{1, slot, 1};
}

float ValueAt(const TerrainSelection& selection, int32 x, int32 y) noexcept {
    float value[1] = {-1.0f};
    const IntVec2 vertex{x, y};
    return selection.ReadRegion(vertex, vertex, value) ? value[0] : -1.0f;
}

Result<void> WriteOne(TerrainSelection& selection, int32 x, int32 y, float value) noexcept {
    const float values[] = {value};
    const IntVec2 vertex{x, y};
    return selection.WriteRegion(vertex, vertex, values);
}

constexpr usize TileValues = static_cast<usize>(Quads) * static_cast<usize>(Quads);

// 칸 하나를 채울 값이다. 첫 정점은 0이다.
bool MakeTile(float scale, Array<float>& out) noexcept {
    out.Clear();
    for (usize index = 0; index < TileValues; ++index) {
        if (!out.TryPushBack(scale * static_cast<float>(index) / static_cast<float>(TileValues))) {
            return false;
        }
    }

    return true;
}

bool IsSameTile(const Array<float>& left, const Array<float>& right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

} // namespace

TEST(TerrainSelection_Components) {
    SystemAllocator allocator;
    TerrainSelection selection(allocator);
    selection.Reset(Quads);
    const uint64 start = selection.Revision();
    const ObjectHandle pair[] = {Component(7), Component(3), Component(7)};
    REQUIRE(selection.SetComponents(pair));
    CHECK(selection.ComponentCount() == 2 && selection.IsComponentSelected(Component(3)));
    CHECK(selection.Revision() == start + 1);

    // 같은 집합은 번호를 올리지 않는다.
    const ObjectHandle same[] = {Component(3), Component(7)};
    REQUIRE(selection.SetComponents(same));
    REQUIRE(selection.AddComponents(same));
    CHECK(selection.Revision() == start + 1);

    const ObjectHandle more[] = {Component(5)};
    REQUIRE(selection.AddComponents(more));
    Array<ObjectHandle> ordered(allocator);
    REQUIRE(selection.SelectedComponents(ordered));
    REQUIRE(ordered.Size() == 3);
    CHECK(ordered[0] == Component(3) && ordered[1] == Component(5) && ordered[2] == Component(7));
    CHECK(selection.Revision() == start + 2);

    const ObjectHandle withNull[] = {Component(9), ObjectHandle{}};
    CHECK(selection.AddComponents(withNull).Error() == ErrorCode::InvalidArgument);
    CHECK(selection.SetComponents(withNull).Error() == ErrorCode::InvalidArgument);
    CHECK(selection.ComponentCount() == 3 && selection.Revision() == start + 2);

    const ObjectHandle absent[] = {Component(9)};
    selection.RemoveComponents(absent);
    CHECK(selection.Revision() == start + 2);
    selection.RemoveComponents(same);
    CHECK(selection.ComponentCount() == 1 && selection.Revision() == start + 3);
    selection.ClearComponents();
    selection.ClearComponents();
    CHECK(selection.ComponentCount() == 0 && selection.Revision() == start + 4);
}

TEST(TerrainSelection_RegionAcrossTiles) {
    SystemAllocator allocator;
    TerrainSelection selection(allocator);
    selection.Reset(Quads);

    // 음수 타일부터 양수 타일까지 네 타일에 걸친다.
    constexpr int32 Low = -2;
    constexpr int32 Side = 5;
    float values[Side * Side];
    for (int32 index = 0; index < Side * Side; ++index) {
        values[index] = static_cast<float>(index + 1) / static_cast<float>(Side * Side);
    }

    const IntVec2 min{Low, Low};
    const IntVec2 max{Low + Side - 1, Low + Side - 1};
    REQUIRE(selection.WriteRegion(min, max, values));
    float read[Side * Side] = {};
    REQUIRE(selection.ReadRegion(min, max, read));
    bool same = true;
    for (int32 index = 0; index < Side * Side; ++index) {
        same = same && read[index] == values[index];
    }

    CHECK(same);
    CHECK(ValueAt(selection, Low - 1, Low) == 0.0f && ValueAt(selection, 3, 0) == 0.0f);
    CHECK(ValueAt(selection, -1, 0) == values[2 * Side + 1]);

    // 넓게 읽으면 쓰지 않은 타일은 0이다.
    constexpr int32 Wide = 3 * Quads;
    float wide[Wide] = {};
    REQUIRE(selection.ReadRegion(IntVec2{-Quads, 0}, IntVec2{2 * Quads - 1, 0}, wide));
    CHECK(wide[0] == 0.0f && wide[2] == values[2 * Side] && wide[Wide - 1] == 0.0f);
}

TEST(TerrainSelection_RegionOfComponents) {
    SystemAllocator allocator;
    TerrainSelection selection(allocator);
    selection.Reset(Quads);
    CHECK(!selection.HasAnyRegion() && !selection.HasRegion(IntVec2{0, 0}));

    // component (0, 0)의 마지막 줄이자 (1, 0)의 첫 줄이다.
    REQUIRE(WriteOne(selection, Quads, 2, 1.0f));
    CHECK(selection.HasRegion(IntVec2{0, 0}) && selection.HasRegion(IntVec2{1, 0}));
    CHECK(!selection.HasRegion(IntVec2{0, 1}) && !selection.HasRegion(IntVec2{2, 0}));
    const uint64 first = selection.RegionRevision(IntVec2{0, 0});
    CHECK(first == selection.Revision() && selection.RegionRevision(IntVec2{1, 0}) == first);
    CHECK(selection.RegionRevision(IntVec2{0, 1}) == 0);

    REQUIRE(WriteOne(selection, Quads, 2, 0.0f));
    CHECK(!selection.HasAnyRegion() && !selection.HasRegion(IntVec2{0, 0}));
    CHECK(selection.RegionRevision(IntVec2{0, 0}) > first);

    // 모서리 정점은 component 넷이 함께 그린다.
    REQUIRE(WriteOne(selection, 0, 0, 0.5f));
    CHECK(selection.HasRegion(IntVec2{0, 0}) && selection.HasRegion(IntVec2{-1, 0}));
    CHECK(selection.HasRegion(IntVec2{0, -1}) && selection.HasRegion(IntVec2{-1, -1}));
    CHECK(!selection.HasRegion(IntVec2{1, 0}));

    const uint64 before = selection.Revision();
    REQUIRE(WriteOne(selection, 0, 0, 0.5f));
    REQUIRE(WriteOne(selection, 40, 40, 0.0f));
    CHECK(selection.Revision() == before);
    selection.ClearRegion();
    CHECK(!selection.HasAnyRegion() && ValueAt(selection, 0, 0) == 0.0f);
    CHECK(selection.Revision() == before + 1);
    CHECK(selection.RegionRevision(IntVec2{0, 0}) == before + 1);
    selection.ClearRegion();
    CHECK(selection.Revision() == before + 1);
}

TEST(TerrainSelection_RejectsBadRegions) {
    SystemAllocator allocator;
    TerrainSelection selection(allocator);
    CHECK(WriteOne(selection, 0, 0, 1.0f).Error() == ErrorCode::NotReady);
    selection.Reset(Quads);
    const uint64 start = selection.Revision();
    const float two[] = {1.0f, 1.0f};
    CHECK(selection.WriteRegion(IntVec2{1, 0}, IntVec2{0, 0}, two).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(selection.WriteRegion(IntVec2{0, 0}, IntVec2{2, 0}, two).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(WriteOne(selection, 0, 0, 1.5f).Error() == ErrorCode::InvalidArgument);
    CHECK(WriteOne(selection, 0, 0, -0.5f).Error() == ErrorCode::InvalidArgument);
    CHECK(WriteOne(selection, 0, 0, platform::PlatformMath::QuietNaN<float>()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(selection.Revision() == start && !selection.HasAnyRegion());

    // int32 끝의 정점도 넘치지 않는다.
    constexpr int32 Last = NumericLimits<int32>::Max();
    REQUIRE(WriteOne(selection, Last, -Last, 1.0f));
    CHECK(ValueAt(selection, Last, -Last) == 1.0f);
}

TEST(TerrainSelection_Tiles) {
    SystemAllocator allocator;
    TerrainSelection selection(allocator);
    CHECK(selection.ComponentSizeQuads() == 0);
    selection.Reset(Quads);
    CHECK(selection.ComponentSizeQuads() == Quads);
    CHECK(selection.TileAt(IntVec2(0, Quads - 1)) == IntVec2(0, 0));
    CHECK(selection.TileAt(IntVec2(Quads, 2 * Quads)) == IntVec2(1, 2));
    CHECK(selection.TileAt(IntVec2(-1, -Quads)) == IntVec2(-1, -1));
    CHECK(selection.TileAt(IntVec2(-Quads - 1, 0)) == IntVec2(-2, 0));
    Array<IntVec2> tiles(allocator);
    REQUIRE(tiles.TryPushBack(IntVec2(9, 9)));
    REQUIRE(selection.RegionTiles(tiles));
    CHECK(tiles.IsEmpty());

    REQUIRE(WriteOne(selection, Quads, 0, 0.5f));
    REQUIRE(WriteOne(selection, -1, 0, 0.5f));
    REQUIRE(WriteOne(selection, 0, -1, 0.5f));
    REQUIRE(WriteOne(selection, 3, 2, 0.25f));
    // 다시 0이 된 칸은 없는 것과 같다.
    REQUIRE(WriteOne(selection, 0, 3 * Quads, 1.0f));
    REQUIRE(WriteOne(selection, 0, 3 * Quads, 0.0f));
    REQUIRE(selection.RegionTiles(tiles));
    REQUIRE(tiles.Size() == 4);
    CHECK(tiles[0] == IntVec2(0, -1) && tiles[1] == IntVec2(-1, 0));
    CHECK(tiles[2] == IntVec2(0, 0) && tiles[3] == IntVec2(1, 0));

    Array<float> values(allocator);
    REQUIRE(selection.CopyTile(IntVec2(0, 0), values));
    REQUIRE(values.Size() == TileValues);
    for (usize index = 0; index < TileValues; ++index) {
        CHECK(values[index] == (index == 2 * Quads + 3 ? 0.25f : 0.0f));
    }

    REQUIRE(selection.CopyTile(IntVec2(0, 3), values));
    CHECK(values.IsEmpty());
    REQUIRE(selection.CopyTile(IntVec2(5, 5), values));
    CHECK(values.IsEmpty());
}

TEST(TerrainSelection_SwapTile) {
    SystemAllocator allocator;
    TerrainSelection selection(allocator);
    Array<float> held(allocator);
    CHECK(selection.SwapTile(IntVec2(0, 0), held).Error() == ErrorCode::NotReady);
    selection.Reset(Quads);
    Array<float> first(allocator);
    Array<float> second(allocator);
    REQUIRE(MakeTile(1.0f, first) && MakeTile(0.5f, second));
    const IntVec2 key(-1, 2);
    REQUIRE(held.TryAppend(first.View()));

    // 0인 칸에 넣으면 쥔 쪽이 빈다.
    const uint64 start = selection.Revision();
    REQUIRE(selection.SwapTile(key, held));
    CHECK(held.IsEmpty());
    CHECK(selection.Revision() > start && selection.HasAnyRegion());
    CHECK(ValueAt(selection, -Quads + 1, 2 * Quads) == first[1]);
    CHECK(ValueAt(selection, -1, 3 * Quads - 1) == first[TileValues - 1]);
    CHECK(ValueAt(selection, 0, 2 * Quads) == 0.0f);

    // 두 번 바꾸면 처음과 같다.
    REQUIRE(held.TryAppend(second.View()));
    REQUIRE(selection.SwapTile(key, held));
    CHECK(IsSameTile(held, first));
    REQUIRE(selection.SwapTile(key, held));
    CHECK(IsSameTile(held, second));
    Array<float> now(allocator);
    REQUIRE(selection.CopyTile(key, now));
    CHECK(IsSameTile(now, first));

    // 빈 배열은 모두 0이다. 모두 0인 값도 같다.
    held.Clear();
    REQUIRE(selection.SwapTile(key, held));
    CHECK(IsSameTile(held, first) && !selection.HasAnyRegion());
    held.Clear();
    REQUIRE(held.TryResize(TileValues));
    REQUIRE(selection.SwapTile(key, held));
    CHECK(held.IsEmpty() && !selection.HasAnyRegion());
    const uint64 idle = selection.Revision();
    REQUIRE(selection.SwapTile(IntVec2(7, 7), held));
    CHECK(held.IsEmpty() && selection.Revision() == idle);

    // 틀린 값은 둘 다 그대로 둔다.
    REQUIRE(MakeTile(1.0f, held));
    REQUIRE(selection.SwapTile(key, held));
    const uint64 kept = selection.Revision();
    REQUIRE(held.TryPushBack(0.5f));
    CHECK(selection.SwapTile(key, held).Error() == ErrorCode::InvalidArgument);
    REQUIRE(MakeTile(1.0f, held));
    for (const float bad : {1.5f, -0.5f, platform::PlatformMath::QuietNaN<float>()}) {
        held[3] = bad;
        CHECK(selection.SwapTile(key, held).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(held.Size() == TileValues && selection.Revision() == kept);
    REQUIRE(selection.CopyTile(key, now));
    CHECK(IsSameTile(now, first));
}

// 실패하면 선택도 쥔 값도 그대로다.
TEST(TerrainSelection_SwapTileAllocationFailures) {
    SystemAllocator allocator;
    NFailAllocator failing(allocator);
    Array<float> first(allocator);
    Array<float> second(allocator);
    REQUIRE(MakeTile(1.0f, first) && MakeTile(0.5f, second));
    for (const bool isFilled : {false, true}) {
        bool swapped = false;
        for (uint64 attempt = 1; attempt < MaxAttempts && !swapped; ++attempt) {
            TerrainSelection selection(failing);
            selection.Reset(Quads);
            Array<float> held(failing);
            if (isFilled) {
                REQUIRE(held.TryAppend(first.View()));
                REQUIRE(selection.SwapTile(IntVec2(0, 0), held));
            }

            REQUIRE(held.TryAppend(second.View()));
            const uint64 start = selection.Revision();
            failing.FailOnAttempt(attempt);
            const Result<void> result = selection.SwapTile(IntVec2(0, 0), held);
            failing.DisableFailure();
            swapped = result.IsOk();
            Array<float> now(allocator);
            REQUIRE(selection.CopyTile(IntVec2(0, 0), now));
            if (swapped) {
                CHECK(IsSameTile(now, second));
                CHECK(isFilled ? IsSameTile(held, first) : held.IsEmpty());
                continue;
            }

            CHECK(result.Error() == ErrorCode::OutOfMemory);
            CHECK(isFilled ? IsSameTile(now, first) : now.IsEmpty());
            CHECK(IsSameTile(held, second) && selection.Revision() == start);
        }

        CHECK(swapped);
    }
}

TEST(TerrainSelection_AllocationFailures) {
    SystemAllocator allocator;
    NFailAllocator failing(allocator);
    float values[2 * Quads];
    for (float& value : values) {
        value = 1.0f;
    }

    const ObjectHandle components[] = {Component(1), Component(2)};
    bool wrote = false;
    bool selected = false;
    for (uint64 attempt = 1; attempt < MaxAttempts && !(wrote && selected); ++attempt) {
        TerrainSelection selection(failing);
        selection.Reset(Quads);
        const uint64 start = selection.Revision();
        failing.FailOnAttempt(attempt);
        const Result<void> region =
            selection.WriteRegion(IntVec2{0, 0}, IntVec2{2 * Quads - 1, 0}, values);
        failing.DisableFailure();
        wrote = region.IsOk();
        CHECK(wrote || (region.Error() == ErrorCode::OutOfMemory && !selection.HasAnyRegion() &&
                        selection.Revision() == start));

        const uint64 beforeSelect = selection.Revision();
        failing.FailOnAttempt(attempt);
        const Result<void> set = selection.SetComponents(components);
        failing.DisableFailure();
        selected = set.IsOk();
        CHECK(selected ||
              (set.Error() == ErrorCode::OutOfMemory && selection.ComponentCount() == 0 &&
               selection.Revision() == beforeSelect));
    }

    CHECK(wrote && selected);
}

} // namespace rocks::test::terrain_selection_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
