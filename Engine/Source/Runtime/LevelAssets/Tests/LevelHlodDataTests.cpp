#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/LevelHlodData.h>
#include <TestSupport/Test.h>

#include <math.h>

// 레벨 HLOD 자료의 표 규칙과 id 시험이다(Docs/Design/Hlod 2.4절).
using namespace rocks;
namespace level_hlod_data_tests_file {

namespace {

constexpr AssetId NearLayer{Guid{0x4c41, 1}};
constexpr AssetId FarLayer{Guid{0x4c41, 2}};
constexpr AssetId HlodLevel{Guid{0x4c56, 1}};
constexpr Guid FirstCell{0x4345, 1};
constexpr Guid SecondCell{0x4345, 2};
constexpr Guid HlodCell{0x4346, 1};
// 표의 모든 셀 뒤에 온다.
constexpr Guid UnknownCell{0x4347, 1};

// 바른 자료다: 단계 0의 셀 둘과 대신 하나, 단계 1의 셀 하나와 대신 하나.
struct HlodDataScene {
    HlodDataScene() noexcept : names(allocator), data(allocator) {
        ready = names.Initialize().IsOk() && AddGrid("Main:Hlod0", 0) && AddGrid("Main:Hlod1", 1) &&
                AddCell(FirstCell, 0) && AddCell(SecondCell, 0) && AddCell(HlodCell, 1) &&
                AddActor(NearLayer, SecondCell, 0) && AddActor(FarLayer, HlodCell, 1) &&
                data.hlodLevel.TryAssign(HlodLevel, "").IsOk();
        data.publishId = Guid{1, 1};
    }

    ~HlodDataScene() {
        CHECK(names.Shutdown().IsOk());
    }

    bool AddGrid(StringView name, uint8 stage) noexcept {
        auto grid = names.TryIntern(name);
        auto source = names.TryIntern("Main");
        if (!grid || !source) {
            return false;
        }

        HlodGridRecord record;
        record.grid.name = grid.Value();
        record.sourceGrid = source.Value();
        record.sourceLoadingRange = 25600;
        record.stage = stage;
        return data.grids.TryPushBack(record).IsOk();
    }

    bool AddCell(const Guid& cell, uint8 stage) noexcept {
        HlodCellRecord record(allocator);
        record.cell = cell;
        record.stage = stage;
        return data.cells.TryPushBack(Move(record)).IsOk();
    }

    // 격자 번호는 단계와 같다.
    bool AddActor(AssetId layer, const Guid& cell, uint8 stage) noexcept {
        HlodActorRecord record(allocator);
        record.entity = HlodActorEntityId(layer, cell);
        record.sourceCell = cell;
        record.stage = stage;
        record.grid = stage;
        record.boundsMax = Vec3d{100.0, 100.0, 100.0};
        return record.layer.TryAssign(layer, "").IsOk() &&
               data.actors.TryPushBack(Move(record)).IsOk();
    }

    SystemAllocator allocator;
    NamePool names;
    LevelHlodData data;
    bool ready = false;
};

// 바른 자료에 change를 주면 CorruptData인지다.
template <class Change>
bool IsCorruptAfter(Change change) noexcept {
    HlodDataScene scene;
    CHECK(scene.ready && scene.data.Validate().IsOk());
    change(scene);
    const auto checked = scene.data.Validate();
    return !checked && checked.Error() == ErrorCode::CorruptData;
}

} // namespace

TEST(LevelHlodData_IdsAreDerived) {
    const AssetId level{Guid{1, 2}};
    const AssetId other{Guid{1, 3}};
    CHECK(LevelHlodDataId(level) == LevelHlodDataId(level));
    CHECK(!(LevelHlodDataId(level) == LevelHlodDataId(other)));
    CHECK(!(LevelHlodDataId(level) == level));
    CHECK(HlodActorEntityId(NearLayer, FirstCell) == HlodActorEntityId(NearLayer, FirstCell));
    CHECK(HlodActorEntityId(NearLayer, FirstCell) != HlodActorEntityId(NearLayer, SecondCell));
    CHECK(HlodActorEntityId(NearLayer, FirstCell) != HlodActorEntityId(FarLayer, FirstCell));
}

TEST(LevelHlodData_EmptyDataIsValid) {
    SystemAllocator allocator;
    LevelHlodData data(allocator);
    CHECK(data.Validate());
    // 구웠지만 대신이 하나도 없는 레벨이다.
    data.publishId = Guid{1, 1};
    CHECK(data.Validate());
}

TEST(LevelHlodData_HeaderRules) {
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { ++scene.data.formatVersion; }));
    // 확정하지 않은 자료는 비어 있어야 한다.
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.publishId = Guid{}; }));
    CHECK(IsCorruptAfter(
        [](HlodDataScene& scene) { CHECK(scene.data.hlodLevel.TryAssign(AssetId{}, "")); }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.actors.Clear(); }));
}

TEST(LevelHlodData_GridRules) {
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.grids[0].grid.cellSize = 0; }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.grids[0].grid.loadingRange = 0; }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.grids[0].sourceLoadingRange = 0; }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.grids[1].grid.name = Name{}; }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.grids[1].sourceGrid = Name{}; }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { CHECK(scene.AddGrid("Main:Late", 8)); }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.grids[1].grid.origin.y = NAN; }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) {
        scene.data.grids[1].grid.name = scene.data.grids[0].grid.name;
    }));
    // 단계 순이 아니다.
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { CHECK(scene.AddGrid("Main:Late", 0)); }));
}

TEST(LevelHlodData_CellRules) {
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.cells[0].cell = Guid{}; }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { CHECK(scene.AddCell(HlodCell, 1)); }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { CHECK(scene.AddCell(Guid{9, 9}, 0)); }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { CHECK(scene.AddCell(Guid{9, 9}, 8)); }));
    // 같은 단계 안의 차례가 뒤바뀌었다.
    CHECK(IsCorruptAfter([](HlodDataScene& scene) {
        scene.data.cells[0].cell = SecondCell;
        scene.data.cells[1].cell = FirstCell;
    }));
}

TEST(LevelHlodData_ActorRules) {
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.actors[0].entity = Guid{1, 1}; }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) {
        HlodActorRecord& actor = scene.data.actors[0];
        CHECK(actor.layer.TryAssign(AssetId{}, ""));
        actor.entity = HlodActorEntityId(AssetId{}, actor.sourceCell);
    }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.actors[0].grid = 2; }));
    // 다른 단계의 격자다.
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.actors[0].grid = 1; }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.actors[0].boundsMin.x = 101.0; }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) { scene.data.actors[0].boundsMax.z = NAN; }));
    CHECK(
        IsCorruptAfter([](HlodDataScene& scene) { scene.data.actors[0].boundsMax.y = INFINITY; }));
    // 같은 단계 안의 차례가 뒤바뀌었다.
    CHECK(IsCorruptAfter([](HlodDataScene& scene) {
        scene.data.actors.Clear();
        CHECK(scene.AddActor(NearLayer, SecondCell, 0) && scene.AddActor(NearLayer, FirstCell, 0));
    }));
    // 표에 없는 셀, 다른 단계의 셀, 겹친 기록이다.
    CHECK(IsCorruptAfter(
        [](HlodDataScene& scene) { CHECK(scene.AddActor(FarLayer, UnknownCell, 1)); }));
    CHECK(IsCorruptAfter([](HlodDataScene& scene) {
        scene.data.actors.Clear();
        CHECK(scene.AddActor(NearLayer, HlodCell, 0));
    }));
    CHECK(
        IsCorruptAfter([](HlodDataScene& scene) { CHECK(scene.AddActor(FarLayer, HlodCell, 1)); }));
}

} // namespace level_hlod_data_tests_file
