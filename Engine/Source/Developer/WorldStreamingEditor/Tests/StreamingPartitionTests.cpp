#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/StreamingCellLimits.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <WorldStreamingEditor/StreamingPartition.h>

// 셀 나누기 시험이다(Docs/Design/WorldStreaming 3.2·3.3·3.5절·5.5절 WS2): 묶음(무향·사슬·자기
// 참조·없는 대상), 어긋남 셋의 고침과 알림, 격자·층 고르기, 층 조합마다 다른 셀, 주 본문, 이름과
// 정렬 값, 행 순서 무관, 공간 자료, 오류와 할당 실패.
using namespace rocks;

namespace streaming_partition_tests_file {

namespace {

constexpr uint64 NightLayer = 1;
constexpr uint64 RainLayer = 2;
constexpr uint64 NotesLayer = 3;
constexpr uint64 ForeignLayer = 9;
// fixture가 넣는 층의 번호다.
constexpr uint16 NightIndex = 0;
constexpr uint16 RainIndex = 2;
constexpr uint64 ActorClass = 77;
constexpr uint64 MaxAllocationFailures = 400;

Guid EntityId(uint64 id) noexcept {
    return Guid{0x454e54ull, id};
}

AssetId LayerId(uint64 id) noexcept {
    return AssetId{Guid{0x4c4159ull, id}};
}

struct PartitionFixture {
    PartitionFixture() noexcept
        : names(allocator), settings(allocator), layerTypes(allocator), rows(allocator),
          regions(allocator), plan(allocator) {
        if (!names.Initialize()) {
            return;
        }

        StreamingGrid detail;
        detail.name = NameOf("Detail");
        detail.cellSize = 1000;
        detail.priority = 5;
        settings.mainGrid.cellSize = 10000;
        ready = settings.additionalGrids.TryPushBack(detail).IsOk() &&
                AddLayer(NightLayer, WorldLayerType::Runtime, 10) &&
                AddLayer(NotesLayer, WorldLayerType::Editor, 100) &&
                AddLayer(RainLayer, WorldLayerType::Runtime, -3);
    }

    ~PartitionFixture() {
        CHECK(names.Shutdown().IsOk());
    }

    Name NameOf(StringView text) noexcept {
        auto made = names.TryIntern(text);
        CHECK(made);
        return made ? made.Value() : Name{};
    }

    bool AddLayer(uint64 id, WorldLayerType type, int32 priority) noexcept {
        WorldLayerEntry entry(allocator);
        entry.layer.asset = LayerId(id);
        entry.priority = priority;
        return settings.layers.TryPushBack(Move(entry)).IsOk() &&
               layerTypes.TryPushBack(type).IsOk();
    }

    // x에 있는 100cm 상자 행이다.
    StreamingActorDescriptor* Add(uint64 id, double x) noexcept {
        StreamingActorDescriptor row(allocator);
        row.entity = EntityId(id);
        row.type = Guid{0, ActorClass};
        row.boundsMin = Vec3d(x, 0, 0);
        row.boundsMax = Vec3d(x + 100, 100, 100);
        auto added = rows.TryEmplaceBack(Move(row));
        CHECK(added);
        return added ? added.Value() : nullptr;
    }

    // x에 있는 100cm 상자의 공간 자료다. 내용 상자는 사방으로 spill만큼 넓다.
    bool AddRegion(double x, double spill) noexcept {
        StreamingRegion region;
        region.placement = Box<double>(Vec3d(x, 0, 0), Vec3d(x + 100, 100, 100));
        region.content = Box<double>(Vec3d(x - spill, -spill, -spill),
                                     Vec3d(x + 100 + spill, 100 + spill, 100 + spill));
        return regions.TryPushBack(region).IsOk();
    }

    // region 자료가 든 셀이다. 정확히 한 셀에 드는 것도 본다.
    const StreamingCellPlan* CellOfRegion(uint32 region) const noexcept {
        const StreamingCellPlan* found = nullptr;
        for (const StreamingCellPlan& cell : plan.cells) {
            if (CountOf(cell.regions, region) != 0) {
                CHECK(CountOf(cell.regions, region) == 1 && found == nullptr);
                found = &cell;
            }
        }

        return found;
    }

    bool Refer(uint64 from, uint64 to) noexcept {
        for (StreamingActorDescriptor& row : rows) {
            if (row.entity == EntityId(from)) {
                return row.references.TryPushBack(EntityId(to)).IsOk();
            }
        }

        return false;
    }

    template <usize Count>
    bool SetLayers(uint64 id, const uint64 (&layers)[Count]) noexcept {
        for (StreamingActorDescriptor& row : rows) {
            if (row.entity == EntityId(id)) {
                row.worldLayers.Clear();
                for (const uint64 layer : layers) {
                    if (!row.worldLayers.TryPushBack(LayerId(layer))) {
                        return false;
                    }
                }

                return true;
            }
        }

        return false;
    }

    bool SetGrid(uint64 id, StringView grid) noexcept {
        for (StreamingActorDescriptor& row : rows) {
            if (row.entity == EntityId(id)) {
                return row.runtimeGrid.TryAssign(grid).IsOk();
            }
        }

        return false;
    }

    StreamingPartitionInput Input() noexcept {
        return StreamingPartitionInput{settings, names, layerTypes.View(), rows.View(),
                                       regions.View()};
    }

    Result<void> Build() noexcept {
        return BuildStreamingPartition(Input(), plan);
    }

    // id 행이 든 셀이다(주 본문이면 nullptr). 모든 행이 정확히 한 번 드는 것도 본다.
    const StreamingCellPlan* CellOf(uint64 id) noexcept {
        const StreamingCellPlan* found = nullptr;
        for (const StreamingCellPlan& cell : plan.cells) {
            for (const uint32 row : cell.rows) {
                if (rows[row].entity == EntityId(id)) {
                    CHECK(found == nullptr);
                    found = &cell;
                }
            }
        }

        return found;
    }

    bool InPersistent(uint64 id) const noexcept {
        for (const uint32 row : plan.persistentRows) {
            if (rows[row].entity == EntityId(id)) {
                return true;
            }
        }

        return false;
    }

    // 입력 행마다 주 본문과 셀을 통틀어 정확히 한 번 드는지다.
    bool EveryRowOnce() const noexcept {
        for (uint32 row = 0; row < rows.Size(); ++row) {
            uint32 found = CountOf(plan.persistentRows, row);
            for (const StreamingCellPlan& cell : plan.cells) {
                found += CountOf(cell.rows, row);
            }

            if (found != 1) {
                return false;
            }
        }

        return true;
    }

    static uint32 CountOf(const Array<uint32>& listed, uint32 row) noexcept {
        uint32 count = 0;
        for (const uint32 value : listed) {
            count += value == row ? 1 : 0;
        }

        return count;
    }

    uint32 IssueCount(StreamingPartitionIssueKind kind) const noexcept {
        uint32 count = 0;
        for (const StreamingPartitionIssue& issue : plan.issues) {
            count += issue.kind == kind ? 1 : 0;
        }

        return count;
    }

    // 마지막 issue가 kind이고 id 행을 가리키는지다.
    bool LastIssueIs(StreamingPartitionIssueKind kind, uint64 id) const noexcept {
        if (plan.issues.IsEmpty()) {
            return false;
        }

        const StreamingPartitionIssue& issue = plan.issues[plan.issues.Size() - 1];
        return issue.kind == kind && rows[issue.row].entity == EntityId(id);
    }

    SystemAllocator allocator;
    NamePool names;
    WorldStreamingSettings settings;
    Array<WorldLayerType> layerTypes;
    Array<StreamingActorDescriptor> rows;
    Array<StreamingRegion> regions;
    StreamingPartition plan;
    bool ready = false;
};

bool NoLayers(const StreamingCellPlan* cell) noexcept {
    return cell != nullptr && cell->layers.IsEmpty();
}

template <usize Count>
bool LayersAre(const StreamingCellPlan* cell, const uint16 (&expected)[Count]) noexcept {
    if (cell == nullptr || cell->layers.Size() != Count) {
        return false;
    }

    usize index = 0;
    for (const uint16 layer : expected) {
        if (cell->layers[index++] != layer) {
            return false;
        }
    }

    return true;
}

// 행 순서와 무관한 비교다: 셀 값이 같고 같은 entity가 같은 순서로 든다.
bool SamePlan(const PartitionFixture& left, const PartitionFixture& right) noexcept {
    const auto sameRows = [&left, &right](const Array<uint32>& a, const Array<uint32>& b) noexcept {
        if (a.Size() != b.Size()) {
            return false;
        }

        for (usize index = 0; index < a.Size(); ++index) {
            if (left.rows[a[index]].entity != right.rows[b[index]].entity) {
                return false;
            }
        }

        return true;
    };

    if (left.plan.cells.Size() != right.plan.cells.Size() ||
        left.plan.issues.Size() != right.plan.issues.Size() ||
        !sameRows(left.plan.persistentRows, right.plan.persistentRows)) {
        return false;
    }

    for (usize index = 0; index < left.plan.cells.Size(); ++index) {
        const StreamingCellPlan& a = left.plan.cells[index];
        const StreamingCellPlan& b = right.plan.cells[index];
        if (a.name.View() != b.name.View() || a.priority != b.priority ||
            !(a.placement == b.placement) || !(a.contentBounds.min == b.contentBounds.min) ||
            !(a.contentBounds.max == b.contentBounds.max) || !sameRows(a.rows, b.rows)) {
            return false;
        }
    }

    for (usize index = 0; index < left.plan.issues.Size(); ++index) {
        const StreamingPartitionIssue& a = left.plan.issues[index];
        const StreamingPartitionIssue& b = right.plan.issues[index];
        if (a.kind != b.kind || !(a.layer == b.layer) ||
            left.rows[a.row].entity != right.rows[b.row].entity) {
            return false;
        }
    }

    return true;
}

// 여러 규칙이 함께 걸리는 행들이다. order는 넣는 순서다(1–8의 순열).
template <usize Count>
bool FillMixed(PartitionFixture& f, const uint64 (&order)[Count]) noexcept {
    bool ok = f.ready;
    for (const uint64 id : order) {
        ok = ok && f.Add(id, static_cast<double>(id) * 9000.0) != nullptr;
    }

    // 1–5–3 사슬(3은 다른 격자), 2는 층 둘, 4는 공간 밖 층, 6은 모르는 격자, 7은 모르는 층,
    // 8은 주 본문이다.
    ok = ok && f.Refer(5, 1) && f.Refer(3, 5) && f.SetGrid(3, "Detail") &&
         f.SetLayers(2, {NightLayer, RainLayer}) && f.SetLayers(4, {RainLayer}) &&
         f.SetGrid(6, "Nowhere") && f.SetLayers(7, {ForeignLayer});
    for (StreamingActorDescriptor& row : f.rows) {
        if (row.entity == EntityId(4) || row.entity == EntityId(8)) {
            row.spatiallyLoaded = false;
        }
    }

    return ok;
}

} // namespace

TEST(StreamingPartition_EmptyLevelHasNoCells) {
    PartitionFixture f;
    CHECK(f.ready);
    CHECK(f.Build().IsOk());
    CHECK(f.plan.cells.IsEmpty());
    CHECK(f.plan.persistentRows.IsEmpty());
    CHECK(f.plan.issues.IsEmpty());
}

TEST(StreamingPartition_GroupsRowsByCell) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 5000) && f.Add(3, 15000) && f.Add(4, -200));
    CHECK(f.Build().IsOk());
    CHECK(f.plan.cells.Size() == 3);
    CHECK(f.EveryRowOnce());
    CHECK(f.CellOf(1) != nullptr && f.CellOf(1) == f.CellOf(2));
    CHECK(f.CellOf(3) != f.CellOf(1));
    // 셀은 칸 순이다.
    if (f.plan.cells.Size() == 3) {
        CHECK(f.plan.cells[0].name.View() == "Main_L0_X-1_Y0");
        CHECK(f.plan.cells[1].name.View() == "Main_L0_X0_Y0");
        CHECK(f.plan.cells[2].name.View() == "Main_L0_X1_Y0");
        const StreamingCellPlan& cell = f.plan.cells[1];
        CHECK(cell.spatial && cell.grid == 0 && cell.priority == 0);
        CHECK(cell.contentBounds.min == Vec3d(100, 0, 0));
        CHECK(cell.contentBounds.max == Vec3d(5100, 100, 100));
        CHECK(cell.cellBounds.min.x == 0 && cell.cellBounds.max.x == 10000);
        CHECK(cell.rows.Size() == 2 && f.rows[cell.rows[0]].entity == EntityId(1));
    }

    CHECK(f.plan.issues.IsEmpty());
}

TEST(StreamingPartition_ReferencesJoinRows) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 30100) && f.Add(3, 60100) && f.Add(4, 90100));
    // 3 → 2 → 1 사슬(방향은 무관), 4는 자기 참조와 없는 대상뿐이다.
    CHECK(f.Refer(3, 2) && f.Refer(2, 1) && f.Refer(4, 4) && f.Refer(4, 1000));
    CHECK(f.Build().IsOk());
    CHECK(f.EveryRowOnce());
    CHECK(f.CellOf(1) != nullptr);
    CHECK(f.CellOf(1) == f.CellOf(2) && f.CellOf(2) == f.CellOf(3));
    CHECK(f.CellOf(4) != nullptr && f.CellOf(4) != f.CellOf(1));
    // 묶음 전체 크기(60100)가 단계를 정한다.
    if (f.CellOf(1) != nullptr) {
        CHECK(f.CellOf(1)->placement.hierarchyLevel == 3);
        CHECK(f.CellOf(1)->contentBounds.max.x == 60200);
    }

    CHECK(f.plan.issues.IsEmpty());
}

TEST(StreamingPartition_PlacementRowsJoinLikeActors) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 30100));
    f.rows[1].kind = StreamingDescriptorKind::Placement;
    CHECK(f.Refer(2, 1));
    CHECK(f.Build().IsOk());
    CHECK(f.CellOf(1) != nullptr && f.CellOf(1) == f.CellOf(2));

    // 종류가 다르면 같은 entity여도 되고, 그것을 가리키는 행은 둘 다와 묶인다.
    PartitionFixture shared;
    CHECK(shared.ready && shared.Add(1, 100) && shared.Add(1, 30100) && shared.Add(3, 60100));
    shared.rows[1].kind = StreamingDescriptorKind::Placement;
    CHECK(shared.Refer(3, 1));
    CHECK(shared.Build().IsOk());
    CHECK(shared.plan.cells.Size() == 1 && shared.EveryRowOnce());
}

TEST(StreamingPartition_MixedSpatialLoadingBecomesPersistent) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 30100) && f.Add(3, 100));
    f.rows[1].spatiallyLoaded = false;
    CHECK(f.Refer(1, 2));
    CHECK(f.Build().IsOk());
    CHECK(f.InPersistent(1) && f.InPersistent(2));
    CHECK(f.CellOf(3) != nullptr);
    CHECK(f.EveryRowOnce());
    CHECK(f.plan.issues.Size() == 1);
    CHECK(f.LastIssueIs(StreamingPartitionIssueKind::MixedSpatialLoading, 1));
}

TEST(StreamingPartition_MixedLayersDropAllLayers) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 200));
    CHECK(f.SetLayers(1, {NightLayer}) && f.SetLayers(2, {NightLayer, RainLayer}));
    CHECK(f.Refer(2, 1));
    CHECK(f.Build().IsOk());
    CHECK(f.CellOf(1) == f.CellOf(2) && NoLayers(f.CellOf(1)));
    CHECK(f.plan.issues.Size() == 1);
    CHECK(f.LastIssueIs(StreamingPartitionIssueKind::MixedLayers, 1));

    // 편집용 층만 다른 것은 어긋남이 아니다.
    CHECK(f.SetLayers(2, {NightLayer, NotesLayer}));
    CHECK(f.Build().IsOk());
    CHECK(LayersAre(f.CellOf(1), {NightIndex}) && f.CellOf(1) == f.CellOf(2));
    CHECK(f.plan.issues.IsEmpty());
}

TEST(StreamingPartition_MixedGridsUseMainGrid) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 200));
    CHECK(f.SetGrid(1, "Detail") && f.Refer(2, 1));
    CHECK(f.Build().IsOk());
    CHECK(f.CellOf(1) == f.CellOf(2));
    CHECK(f.CellOf(1) != nullptr && f.CellOf(1)->grid == 0);
    CHECK(f.plan.issues.Size() == 1);
    CHECK(f.LastIssueIs(StreamingPartitionIssueKind::MixedGrids, 1));

    // 같은 격자면 그 격자에 남는다.
    CHECK(f.SetGrid(2, "Detail"));
    CHECK(f.Build().IsOk());
    CHECK(f.CellOf(1) != nullptr && f.CellOf(1)->grid == 1);
    CHECK(f.plan.issues.IsEmpty());
}

TEST(StreamingPartition_MixedEverythingReportsEach) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 200));
    CHECK(f.SetGrid(1, "Detail") && f.SetLayers(1, {RainLayer}) && f.Refer(1, 2));
    f.rows[0].spatiallyLoaded = false;
    CHECK(f.Build().IsOk());
    CHECK(f.InPersistent(1) && f.InPersistent(2) && f.plan.cells.IsEmpty());
    CHECK(f.IssueCount(StreamingPartitionIssueKind::MixedSpatialLoading) == 1);
    CHECK(f.IssueCount(StreamingPartitionIssueKind::MixedLayers) == 1);
    CHECK(f.IssueCount(StreamingPartitionIssueKind::MixedGrids) == 1);
}

TEST(StreamingPartition_PicksGridByName) {
    PartitionFixture f;
    CHECK(f.ready);
    for (uint64 id = 1; id <= 7; ++id) {
        CHECK(f.Add(id, 1500) != nullptr);
    }

    // 이름은 ASCII 대소문자를 가리지 않는다. 비운 주 격자의 이름은 Main이다.
    CHECK(f.SetGrid(2, "Detail") && f.SetGrid(3, "detail") && f.SetGrid(4, "Main") &&
          f.SetGrid(5, "Nowhere") && f.SetGrid(6, "NOWHERE") && f.SetGrid(7, "Elsewhere"));
    CHECK(f.Build().IsOk());
    CHECK(f.plan.cells.Size() == 2);
    CHECK(f.CellOf(2) != nullptr && f.CellOf(2) == f.CellOf(3) && f.CellOf(2)->grid == 1);
    if (f.CellOf(2) != nullptr) {
        CHECK(f.CellOf(2)->name.View() == "Detail_L0_X1_Y0");
        CHECK(f.CellOf(2)->priority == 5);
    }

    for (const uint64 id : {uint64{1}, uint64{4}, uint64{5}, uint64{6}, uint64{7}}) {
        CHECK(f.CellOf(id) != nullptr && f.CellOf(id)->grid == 0);
    }

    // 모르는 이름마다 한 번이다(대소문자만 다르면 같은 이름).
    CHECK(f.plan.issues.Size() == 2);
    CHECK(f.IssueCount(StreamingPartitionIssueKind::UnknownGrid) == 2);
    CHECK(f.LastIssueIs(StreamingPartitionIssueKind::UnknownGrid, 7));

    // 이름을 준 주 격자는 그 이름으로 고르고, Main은 모르는 이름이 된다.
    f.settings.mainGrid.name = f.NameOf("World");
    CHECK(f.SetGrid(5, "World") && f.SetGrid(6, "") && f.SetGrid(7, ""));
    CHECK(f.Build().IsOk());
    CHECK(f.CellOf(5) != nullptr && f.CellOf(5)->name.View() == "World_L0_X0_Y0");
    CHECK(f.plan.issues.Size() == 1);
    CHECK(f.LastIssueIs(StreamingPartitionIssueKind::UnknownGrid, 4));
}

TEST(StreamingPartition_LayerCombinationsMakeCells) {
    PartitionFixture f;
    CHECK(f.ready);
    for (uint64 id = 1; id <= 6; ++id) {
        CHECK(f.Add(id, 100) != nullptr);
    }

    CHECK(f.SetLayers(2, {NightLayer}) && f.SetLayers(3, {RainLayer}) &&
          f.SetLayers(4, {NightLayer, RainLayer}) && f.SetLayers(5, {NightLayer, RainLayer}) &&
          f.SetLayers(6, {NotesLayer}));
    CHECK(f.Build().IsOk());
    CHECK(f.EveryRowOnce());
    CHECK(f.plan.cells.Size() == 4);
    CHECK(NoLayers(f.CellOf(1)) && f.CellOf(1) == f.CellOf(6));
    CHECK(LayersAre(f.CellOf(2), {NightIndex}));
    CHECK(LayersAre(f.CellOf(3), {RainIndex}));
    CHECK(LayersAre(f.CellOf(4), {NightIndex, RainIndex}) && f.CellOf(4) == f.CellOf(5));
    if (f.CellOf(4) != nullptr && f.CellOf(3) != nullptr) {
        CHECK(f.CellOf(4)->name.View() == "Main_L0_X0_Y0_0_2");
        CHECK(f.CellOf(4)->priority == 7);
        CHECK(f.CellOf(3)->priority == -3);
    }

    CHECK(f.plan.issues.IsEmpty());
}

TEST(StreamingPartition_UnknownLayerIsDropped) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 200));
    CHECK(f.SetLayers(1, {RainLayer, ForeignLayer}) && f.SetLayers(2, {ForeignLayer}));
    CHECK(f.Build().IsOk());
    CHECK(LayersAre(f.CellOf(1), {RainIndex}) && NoLayers(f.CellOf(2)));
    CHECK(f.plan.issues.Size() == 1);
    CHECK(f.LastIssueIs(StreamingPartitionIssueKind::UnknownLayer, 1));
    if (!f.plan.issues.IsEmpty()) {
        CHECK(f.plan.issues[0].layer == LayerId(ForeignLayer));
    }
}

TEST(StreamingPartition_NonSpatialRows) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 200) && f.Add(3, 90000) && f.Add(4, 300));
    for (StreamingActorDescriptor& row : f.rows) {
        row.spatiallyLoaded = false;
    }

    // 층 없음(격자와 무관) → 주 본문, 층 있음 → 격자마다 공간 밖 셀 하나다.
    CHECK(f.SetGrid(1, "Detail") && f.SetLayers(2, {NightLayer}) && f.SetLayers(3, {NightLayer}) &&
          f.SetLayers(4, {NightLayer}) && f.SetGrid(4, "Detail"));
    CHECK(f.Build().IsOk());
    CHECK(f.EveryRowOnce());
    CHECK(f.InPersistent(1) && f.plan.persistentRows.Size() == 1);
    CHECK(f.plan.cells.Size() == 2);
    const StreamingCellPlan* cell = f.CellOf(2);
    CHECK(cell != nullptr && cell == f.CellOf(3) && f.CellOf(4) != cell);
    if (cell != nullptr) {
        CHECK(!cell->spatial);
        CHECK(cell->placement == (StreamingCellPlacement{NonSpatialHierarchyLevel, 0, 0, 0}));
        CHECK(cell->name.View() == "Main_NonSpatial_0");
        CHECK(cell->contentBounds.min.x == 200 && cell->contentBounds.max.x == 90100);
        CHECK(cell->cellBounds.min == cell->contentBounds.min);
        CHECK(cell->cellBounds.max == cell->contentBounds.max);
    }
}

TEST(StreamingPartition_HeightSplitsOnlyIn3D) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 100));
    f.rows[1].boundsMin.z = 25000;
    f.rows[1].boundsMax.z = 25100;
    CHECK(f.Build().IsOk());
    CHECK(f.plan.cells.Size() == 1);
    f.settings.mainGrid.is2D = false;
    CHECK(f.Build().IsOk());
    CHECK(f.plan.cells.Size() == 2);
    CHECK(f.CellOf(2) != nullptr && f.CellOf(2)->name.View() == "Main_L0_X0_Y0_Z2");
}

TEST(StreamingPartition_PrioritySaturates) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 100));
    f.settings.mainGrid.priority = NumericLimits<int32>::Max();
    CHECK(f.SetLayers(1, {NightLayer}));
    CHECK(f.Build().IsOk());
    CHECK(f.CellOf(1) != nullptr && f.CellOf(1)->priority == NumericLimits<int32>::Max());
    f.settings.mainGrid.priority = NumericLimits<int32>::Min();
    CHECK(f.SetLayers(1, {RainLayer}));
    CHECK(f.Build().IsOk());
    CHECK(f.CellOf(1) != nullptr && f.CellOf(1)->priority == NumericLimits<int32>::Min());
}

// 셀 표 순서(3.3절): 격자, 공간 셀 먼저, 단계, x, y, z, 층 목록이다.
TEST(StreamingPartition_CellsFollowKeyOrder) {
    PartitionFixture f;
    CHECK(f.ready);
    f.settings.additionalGrids[0].is2D = false;
    for (uint64 id = 1; id <= 12; ++id) {
        CHECK(f.Add(id, 100) != nullptr);
    }

    // 주 격자: 1–4는 층 목록만 다른 같은 칸, 5는 y, 6은 x, 7은 단계, 8은 공간 밖이다.
    CHECK(f.SetLayers(1, {RainLayer}) && f.SetLayers(2, {NightLayer, RainLayer}) &&
          f.SetLayers(3, {NightLayer}));
    f.rows[4].boundsMin.y = 10100;
    f.rows[4].boundsMax.y = 10200;
    f.rows[5].boundsMin.x = 10100;
    f.rows[5].boundsMax.x = 10200;
    f.rows[6].boundsMax.x = 20100;
    f.rows[7].spatiallyLoaded = false;
    CHECK(f.SetLayers(8, {NightLayer}));
    // Detail 격자(3D): 9와 10은 z, 11은 단계, 12는 공간 밖이다.
    CHECK(f.SetGrid(9, "Detail") && f.SetGrid(10, "Detail") && f.SetGrid(11, "Detail") &&
          f.SetGrid(12, "Detail") && f.SetLayers(12, {NightLayer}));
    f.rows[8].boundsMin.z = 1100;
    f.rows[8].boundsMax.z = 1200;
    f.rows[10].boundsMax.x = 2100;
    f.rows[11].spatiallyLoaded = false;
    CHECK(f.Build().IsOk());
    CHECK(f.EveryRowOnce());

    const StringView expected[] = {
        "Main_L0_X0_Y0",      "Main_L0_X0_Y0_0",    "Main_L0_X0_Y0_0_2",  "Main_L0_X0_Y0_2",
        "Main_L0_X0_Y1",      "Main_L0_X1_Y0",      "Main_L1_X0_Y0",      "Main_NonSpatial_0",
        "Detail_L0_X0_Y0_Z0", "Detail_L0_X0_Y0_Z1", "Detail_L1_X0_Y0_Z0", "Detail_NonSpatial_0"};
    constexpr usize ExpectedCells = sizeof(expected) / sizeof(expected[0]);
    CHECK(f.plan.cells.Size() == ExpectedCells);
    for (usize index = 0; index < ExpectedCells && index < f.plan.cells.Size(); ++index) {
        CHECK(f.plan.cells[index].name.View() == expected[index]);
    }
}

TEST(StreamingPartition_RowOrderDoesNotMatter) {
    PartitionFixture first;
    PartitionFixture second;
    PartitionFixture third;
    CHECK(FillMixed(first, {1, 2, 3, 4, 5, 6, 7, 8}));
    CHECK(FillMixed(second, {8, 7, 6, 5, 4, 3, 2, 1}));
    CHECK(FillMixed(third, {5, 2, 8, 1, 7, 3, 6, 4}));
    CHECK(first.Build().IsOk() && second.Build().IsOk() && third.Build().IsOk());
    CHECK(first.EveryRowOnce() && !first.plan.cells.IsEmpty());
    CHECK(first.plan.issues.Size() == 3);
    CHECK(SamePlan(first, second));
    CHECK(SamePlan(first, third));
    // 같은 out에 다시 해도 같다.
    CHECK(second.Build().IsOk());
    CHECK(SamePlan(first, second));
}

TEST(StreamingPartition_RegionsJoinActorCells) {
    PartitionFixture f;
    CHECK(f.ready && f.Add(1, 100) && f.Add(2, 100) && f.Add(3, 100));
    CHECK(f.SetLayers(2, {NightLayer}) && f.SetGrid(3, "Detail"));
    CHECK(f.AddRegion(300, 5000) && f.AddRegion(25000, 0) && f.AddRegion(500, 0));
    CHECK(f.Build().IsOk());
    CHECK(f.EveryRowOnce() && f.plan.issues.IsEmpty());
    // 같은 칸이라도 층이 있거나 다른 격자인 셀에는 들지 않는다.
    CHECK(f.plan.cells.Size() == 4);
    const StreamingCellPlan* cell = f.CellOf(1);
    CHECK(cell != nullptr && f.CellOfRegion(0) == cell && f.CellOfRegion(2) == cell);
    CHECK(cell != nullptr && cell->regions.Size() == 2 && cell->regions[0] == 0 &&
          cell->regions[1] == 2);
    CHECK(f.CellOf(2)->regions.IsEmpty() && f.CellOf(3)->regions.IsEmpty());
    // 내용 상자는 자료의 content까지 덮고, 칸 상자는 그대로다.
    CHECK(cell != nullptr && cell->contentBounds.min.x == -4700 &&
          cell->contentBounds.max.x == 5400);
    CHECK(cell != nullptr && cell->cellBounds.min.x == 0 && cell->cellBounds.max.x == 10000);

    // 자료만 든 셀이다. 정렬 값과 이름은 주 격자의 층 없는 셀과 같다.
    const StreamingCellPlan* alone = f.CellOfRegion(1);
    CHECK(alone != nullptr && alone->rows.IsEmpty() && alone->spatial && alone->grid == 0);
    CHECK(NoLayers(alone) && alone->priority == cell->priority);
    CHECK(alone != nullptr && alone->contentBounds.min.x == 25000 &&
          alone->contentBounds.max.x == 25100);
}

TEST(StreamingPartition_RegionsAloneMakeCells) {
    PartitionFixture f;
    CHECK(f.ready && f.AddRegion(100, 0) && f.AddRegion(-200, 0) && f.AddRegion(200, 0));
    CHECK(f.Build().IsOk());
    CHECK(f.plan.cells.Size() == 2 && f.plan.persistentRows.IsEmpty());
    CHECK(f.CellOfRegion(0) == f.CellOfRegion(2));
    CHECK(f.CellOfRegion(0) != f.CellOfRegion(1));
    // 자료를 넣는 순서가 달라도 같은 셀이다.
    PartitionFixture reversed;
    CHECK(reversed.ready && reversed.AddRegion(200, 0) && reversed.AddRegion(-200, 0) &&
          reversed.AddRegion(100, 0));
    CHECK(reversed.Build().IsOk() && SamePlan(f, reversed));
    CHECK(reversed.CellOfRegion(0) != nullptr);
    CHECK(reversed.CellOfRegion(0) == reversed.CellOfRegion(2));
    CHECK(reversed.CellOfRegion(0) != reversed.CellOfRegion(1));
}

TEST(StreamingPartition_RefusesBadRegions) {
    const auto lastIssueIs = [](const PartitionFixture& f, StreamingPartitionIssueKind kind,
                                uint32 region) noexcept {
        if (f.plan.issues.IsEmpty()) {
            return false;
        }

        const StreamingPartitionIssue& issue = f.plan.issues[f.plan.issues.Size() - 1];
        return issue.kind == kind && issue.region == region;
    };

    // 행이 없어도 자료 번호로 알린다.
    PartitionFixture placement;
    CHECK(placement.ready && placement.AddRegion(100, 0) && placement.AddRegion(100, 0));
    placement.regions[1].placement.max.x = 0;
    auto built = placement.Build();
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(lastIssueIs(placement, StreamingPartitionIssueKind::InvalidRegion, 1));

    PartitionFixture content;
    CHECK(content.ready && content.Add(1, 100) && content.AddRegion(100, 0));
    content.regions[0].content = Box<double>::Empty();
    built = content.Build();
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(lastIssueIs(content, StreamingPartitionIssueKind::InvalidRegion, 0));
    CHECK(content.plan.cells.IsEmpty() && content.plan.persistentRows.IsEmpty());

    PartitionFixture huge;
    CHECK(huge.ready && huge.AddRegion(100, 0) && huge.AddRegion(100, 0));
    huge.regions[1].placement.max.x = 1.0e30;
    built = huge.Build();
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(lastIssueIs(huge, StreamingPartitionIssueKind::RegionOutOfRange, 1));
}

TEST(StreamingPartition_RefusesBadRows) {
    PartitionFixture duplicate;
    CHECK(duplicate.ready && duplicate.Add(1, 100) && duplicate.Add(1, 200));
    auto built = duplicate.Build();
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(duplicate.LastIssueIs(StreamingPartitionIssueKind::DuplicateRow, 1));

    PartitionFixture invalid;
    CHECK(invalid.ready && invalid.Add(1, 100) && invalid.Add(2, 200));
    invalid.rows[1].boundsMax.x = 0;
    built = invalid.Build();
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(invalid.LastIssueIs(StreamingPartitionIssueKind::InvalidBounds, 2));

    PartitionFixture huge;
    CHECK(huge.ready && huge.Add(1, 100) && huge.Add(2, 100));
    huge.rows[1].boundsMax.x = 1.0e30;
    built = huge.Build();
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(huge.LastIssueIs(StreamingPartitionIssueKind::ClusterOutOfRange, 2));
    CHECK(huge.plan.cells.IsEmpty() && huge.plan.persistentRows.IsEmpty());

    PartitionFixture types;
    CHECK(types.ready && types.Add(1, 100));
    CHECK(types.layerTypes.TryResize(1).IsOk());
    built = types.Build();
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
}

TEST(StreamingPartition_AllocationFailureLeavesNoCells) {
    PartitionFixture f;
    CHECK(FillMixed(f, {1, 2, 3, 4, 5, 6, 7, 8}));
    CHECK(f.AddRegion(9000, 0) && f.AddRegion(-70000, 0));
    CHECK(f.Build().IsOk());
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAllocationFailures && !finished; ++attempt) {
        test::NFailAllocator failing(f.allocator);
        failing.FailOnAttempt(attempt);
        StreamingPartition plan(failing);
        const auto built = BuildStreamingPartition(f.Input(), plan);
        finished = built.IsOk();
        if (finished) {
            CHECK(plan.cells.Size() == f.plan.cells.Size());
        } else {
            CHECK(built.Error() == ErrorCode::OutOfMemory);
            CHECK(plan.cells.IsEmpty() && plan.persistentRows.IsEmpty());
        }
    }

    CHECK(finished);
}

} // namespace streaming_partition_tests_file
