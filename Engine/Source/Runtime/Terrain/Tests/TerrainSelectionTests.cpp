// 지형 편집 선택 시험이다(Docs/Design/Terrain 7.8.6절): component 집합, 타일을 걸친 mask 읽기·쓰기,
// 음수 정점, 이웃과 겹치는 줄, 번호, 할당 실패, 색인에서 빠진 component.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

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
