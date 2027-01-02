// 자료 표의 시험이다(Docs/Design/Foliage 21.8절).
#include "../../PlantGraphTools/Tests/PlantSkeletonTestSupport.h"

#include <Core/Move.h>
#include <PlantGraphEditor/Private/Table/PlantTable.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Body/PlantFoliage.h>
#include <PlantGraphTools/Bones/PlantBones.h>
#include <PlantGraphTools/Seeds/PlantSeeds.h>

namespace rocks::test::plant_table_file {

namespace {

using namespace rocks::plant;
using plant_skeleton::TestAllocator;

PlantValue SmallPlant() noexcept {
    PlantSkeleton skeleton(TestAllocator());
    plant_skeleton::BuildSmallPlant(skeleton);
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    auto value = PlantValue::FromSkeleton(TestAllocator(), Move(skeleton), fault);
    CHECK(value);
    return value ? Move(value.Value()) : PlantValue();
}

// 잎 셋과 본 셋이 있는 작은 나무다.
PlantValue LeafyPlant() noexcept {
    PlantBody body(TestAllocator());
    plant_skeleton::BuildSmallPlant(body.skeleton);
    CHECK(body.origins.TryResize(body.skeleton.points.Size()));
    for (uint32 point = 0; point < body.origins.Size(); ++point) {
        body.origins[point].point = point;
    }

    CHECK(body.baseRadii.TryResize(body.skeleton.branches.Size()));
    for (uint32 branch = 0; branch < body.baseRadii.Size(); ++branch) {
        body.baseRadii[branch] = static_cast<float>(branch) + 0.5f;
    }

    PlantSkeletonFault fault = PlantSkeletonFault::None;
    auto value = PlantValue::FromBody(TestAllocator(), Move(body), fault);
    if (!value) {
        CHECK(false);
        return {};
    }

    PlantFoliage foliage(TestAllocator());
    SoftObjectRef<StaticMesh> mesh(TestAllocator());
    CHECK(foliage.meshes.TryPushBack(Move(mesh)));
    for (uint32 index = 0; index < 3; ++index) {
        PlantLeaf leaf;
        leaf.position = Vec3(static_cast<float>(index), 0.0f, 10.0f);
        leaf.scale = 1.0f + static_cast<float>(index);
        leaf.branch = index;
        CHECK(foliage.leaves.TryPushBack(leaf));
    }

    auto leafy = value.Value().WithFoliage(TestAllocator(), Move(foliage));
    if (!leafy) {
        CHECK(false);
        return {};
    }

    PlantBones bones(TestAllocator());
    constexpr uint32 Parents[] = {PlantBone::None, 0, 1};
    for (uint32 index = 0; index < 3; ++index) {
        PlantBone bone;
        bone.parent = Parents[index];
        bone.branch = index == 0 ? PlantBone::None : index - 1;
        bone.position = Vec3(0.0f, static_cast<float>(index), 0.0f);
        CHECK(bones.bones.TryPushBack(bone));
    }

    auto boned = leafy.Value().WithBones(TestAllocator(), Move(bones));
    return boned ? Move(boned.Value()) : PlantValue();
}

bool CellIs(const PlantTable& table, uint32 row, usize column, StringView expected) noexcept {
    StringBuilder text(TestAllocator());
    return table.AppendCell(row, column, text) && text.View() == expected;
}

template <usize Count>
bool OrderIs(const PlantTable& table, const uint32 (&expected)[Count]) noexcept {
    bool isSame = table.RowCount() == Count;
    for (uint32 at = 0; isSame && at < table.RowCount(); ++at) {
        isSame = table.RowAt(at) == expected[at];
    }

    return isSame;
}

} // namespace

// 뼈대에는 점과 가지의 표만 있고, 자라지 않은 뼈대에는 성장의 열이 없다.
TEST(PlantTable_ReadsASkeleton) {
    PlantTable table(TestAllocator());
    CHECK(table.Columns().IsEmpty() && table.RowCount() == 0);
    REQUIRE(table.Show(SmallPlant()));
    CHECK(table.Kind() == PlantTableKind::Points && table.RowCount() == 8);
    CHECK(table.Columns().Size() == 7);
    CHECK(!table.Has(PlantTableKind::Leaves) && !table.Has(PlantTableKind::Seeds));
    CHECK(CellIs(table, 5, 0, "5") && CellIs(table, 5, 1, "100.0") && CellIs(table, 5, 4, "1.00"));

    // 없는 표는 고를 수 없다.
    REQUIRE(table.SetKind(PlantTableKind::Leaves));
    CHECK(table.Kind() == PlantTableKind::Points);
    REQUIRE(table.SetKind(PlantTableKind::Branches));
    CHECK(table.RowCount() == 4);
    // 줄기에는 부모가 없고 다른 가지에는 나이가 없다.
    CHECK(CellIs(table, 0, 1, "") && CellIs(table, 3, 1, "1"));
    CHECK(CellIs(table, 3, 2, "3") && CellIs(table, 0, 3, "4") && CellIs(table, 0, 4, "300.0"));
    CHECK(!table.Value(1, 6).HasValue());
    // 옆 가지의 굵기는 부모의 점이 아니라 자기 첫 점의 것이다.
    CHECK(CellIs(table, 1, 5, "2.00"));
}

// 같은 값은 번호 차례이고 빈칸은 어느 쪽으로 늘어놓아도 끝이다.
TEST(PlantTable_SortsWithEmptyCellsLast) {
    PlantTable table(TestAllocator());
    REQUIRE(table.Show(SmallPlant()) && table.SetKind(PlantTableKind::Branches));
    CHECK(OrderIs(table, {0, 1, 2, 3}));
    REQUIRE(table.SetOrder({.column = 1, .isDescending = false}));
    CHECK(OrderIs(table, {1, 2, 3, 0}));
    REQUIRE(table.SetOrder({.column = 1, .isDescending = true}));
    CHECK(OrderIs(table, {3, 1, 2, 0}));
    uint32 rows[] = {0, 1, 3};
    REQUIRE(table.SortRows(rows));
    CHECK(rows[0] == 3 && rows[1] == 1 && rows[2] == 0);
    REQUIRE(table.SetOrder({.column = 0, .isDescending = true}));
    CHECK(OrderIs(table, {3, 2, 1, 0}));

    // 다시 계산해도 종류와 정렬은 남고, 없어진 종류는 있는 첫 종류로 바뀐다.
    REQUIRE(table.Show(SmallPlant()));
    CHECK(table.Kind() == PlantTableKind::Branches && OrderIs(table, {3, 2, 1, 0}));
    PlantSeeds seeds(TestAllocator());
    CHECK(seeds.points.TryPushBack(
        PlantSeedPoint{.position = Vec3(5.0f, 0.0f, 0.0f), .radius = 1.25f}));
    auto value = PlantValue::FromSeeds(TestAllocator(), Move(seeds));
    REQUIRE(value && table.Show(value.Value()));
    CHECK(table.Kind() == PlantTableKind::Seeds && table.GetOrder() == PlantTable::Order{});
    CHECK(CellIs(table, 0, 1, "5.0") && CellIs(table, 0, 4, "1.25"));
    table.Clear();
    CHECK(table.RowCount() == 0 && !table.Has(PlantTableKind::Seeds));
}

// 잎과 본은 가리키는 줄의 번호를 보인다.
TEST(PlantTable_ReadsLeavesAndBones) {
    PlantTable table(TestAllocator());
    REQUIRE(table.Show(LeafyPlant()) && table.SetKind(PlantTableKind::Leaves));
    REQUIRE(table.RowCount() == 3);
    CHECK(CellIs(table, 2, 1, "0") && CellIs(table, 2, 2, "2.0") && CellIs(table, 2, 5, "3.00"));
    CHECK(CellIs(table, 2, 6, "2"));
    REQUIRE(table.SetKind(PlantTableKind::Bones));
    REQUIRE(table.RowCount() == 3);
    CHECK(CellIs(table, 0, 1, "") && CellIs(table, 0, 2, "") && CellIs(table, 2, 1, "1"));
    CHECK(CellIs(table, 2, 5, "2.0"));
    // 몸통의 가지는 지은 밑동의 굵기다.
    REQUIRE(table.SetKind(PlantTableKind::Branches));
    CHECK(CellIs(table, 3, 5, "3.50"));
}

TEST(PlantTable_CopiesRowsAndMarksThem) {
    PlantTable table(TestAllocator());
    REQUIRE(table.Show(SmallPlant()) && table.SetKind(PlantTableKind::Branches));
    const uint32 rows[] = {3, 0};
    StringBuilder text(TestAllocator());
    REQUIRE(table.AppendRows(rows, text));
    CHECK(text.View().StartsWith("Row\tParent\tGeneration\tPoints\tLength\tRadius\tAge\n3\t1\t3"));
    usize lines = 0;
    usize tabs = 0;
    for (const char letter : text.View()) {
        lines += letter == '\n' ? 1 : 0;
        tabs += letter == '\t' ? 1 : 0;
    }

    CHECK(lines == 3 && tabs == 18);

    // 가지는 선, 점은 점으로 밝히고, 한도에서 멈춘다.
    Array<PlantTableMark> marks(TestAllocator());
    REQUIRE(table.AppendMarks(0, 100, marks));
    REQUIRE(marks.Size() == 3);
    CHECK(marks[0].start == Vec3(0.0f, 0.0f, 0.0f) && marks[2].end == Vec3(0.0f, 0.0f, 300.0f));
    REQUIRE(table.AppendMarks(1, 4, marks));
    CHECK(marks.Size() == 4);
    marks.Clear();
    REQUIRE(table.SetKind(PlantTableKind::Points) && table.AppendMarks(7, 4, marks));
    REQUIRE(marks.Size() == 1);
    CHECK(marks[0].start == marks[0].end && marks[0].end == Vec3(50.0f, 50.0f, 100.0f));
}

} // namespace rocks::test::plant_table_file
