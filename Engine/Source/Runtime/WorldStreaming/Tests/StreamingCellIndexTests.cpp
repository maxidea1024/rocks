#include "StreamingCellTestSupport.h"

#include <Platform/PlatformMath.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/NFailAllocator.h>

// 셀 색인 시험이다(Docs/Design/WorldStreaming 4.1.2절 3·4.4.2절·5.5절 WS5): 셀 표 검사, 칸 밖으로
// 나간 내용, 단계와 격자, 넓은 셀, 음수 좌표, 전부 훑은 답과 같은 답, 할당 실패.
using namespace rocks;
using namespace rocks::streaming_cell_test;

namespace streaming_cell_index_tests_file {

namespace {

constexpr uint64 MaxAllocationFailures = 200;

StreamingVolume BallAt(double x, double y, double z, double radius) noexcept {
    StreamingVolume volume;
    volume.center = Vec3d(x, y, z);
    volume.radius = radius;
    return volume;
}

// 색인의 답이 grid의 공간 셀을 모두 훑은 답과 같고 겹침이 없는지다.
bool AgreesWithScan(const StreamingCellIndex& index, uint32 grid, const StreamingVolume& volume,
                    Allocator& allocator, uint32& hits) noexcept {
    Array<uint32> found(allocator);
    if (!index.FindCells(grid, volume, found)) {
        return false;
    }

    found.Sort();
    usize at = 0;
    for (uint32 cell = 0; cell < index.Cells().Size(); ++cell) {
        const StreamingCellInfo& info = index.Cells()[cell];
        if (!info.spatial || info.grid != grid ||
            !IntersectsStreamingVolume(volume, info.contentBounds)) {
            continue;
        }

        if (at >= found.Size() || found[at] != cell) {
            return false;
        }

        ++at;
    }

    hits += static_cast<uint32>(at);
    return at == found.Size();
}

} // namespace

// 셀 표가 설정과 맞지 않으면 CorruptData이고 색인이 빈다.
TEST(StreamingCellIndex_RejectsWrongTables) {
    enum class Fault {
        Grid,
        Layer,
        LayerOrder,
        LayerTwice,
        ContentBounds,
        CellBounds,
        Level,
        NonSpatialLevel,
        SameName
    };
    for (const Fault fault :
         {Fault::Grid, Fault::Layer, Fault::LayerOrder, Fault::LayerTwice, Fault::ContentBounds,
          Fault::CellBounds, Fault::Level, Fault::NonSpatialLevel, Fault::SameName}) {
        CellTable f;
        REQUIRE(f.ready);
        for (uint32 count = 0; count < 2; ++count) {
            REQUIRE(f.settings.layers.TryPushBack(WorldLayerEntry(f.allocator)));
        }

        (void)f.AddAt(0.0);
        StreamingCellInfo& cell = f.AddAt(500.0);
        const auto setLayers = [&](uint16 first, uint16 second) noexcept {
            CHECK(cell.layers.TryPushBack(first) && cell.layers.TryPushBack(second));
        };
        switch (fault) {
        case Fault::Grid:
            cell.grid = 2;
            break;
        case Fault::Layer:
            setLayers(0, 2);
            break;
        case Fault::LayerOrder:
            setLayers(1, 0);
            break;
        case Fault::LayerTwice:
            setLayers(1, 1);
            break;
        case Fault::ContentBounds:
            cell.contentBounds.max.x = platform::PlatformMath::Infinity<double>();
            break;
        case Fault::CellBounds:
            cell.cellBounds.min.y = cell.cellBounds.max.y + 1.0;
            break;
        case Fault::Level:
            cell.hierarchyLevel = static_cast<uint8>(MaxStreamingCellLevel + 1);
            break;
        case Fault::NonSpatialLevel:
            cell.spatial = false;
            break;
        case Fault::SameName:
            CHECK(cell.name.TryAssign("c"));
            break;
        }

        CHECK(f.Build().Error() == ErrorCode::CorruptData);
        CHECK(f.index.Cells().IsEmpty() && f.index.GridCount() == 0);
    }
}

// HLOD 셀은 설정의 격자 뒤에 이은 격자를 쓴다. 표가 어긋나면 CorruptData다(Docs/Design/Hlod 5.3절).
TEST(StreamingCellIndex_HlodCells) {
    enum class Fault {
        None,
        NormalGrid,
        HlodGrid,
        GridRange,
        NoSource,
        NormalSource,
        LaterSource,
        SourceOrder,
        SourceTwice,
        GridName,
        GridSize,
        GridRangeValue,
        GridOrigin
    };
    for (const Fault fault :
         {Fault::None, Fault::NormalGrid, Fault::HlodGrid, Fault::GridRange, Fault::NoSource,
          Fault::NormalSource, Fault::LaterSource, Fault::SourceOrder, Fault::SourceTwice,
          Fault::GridName, Fault::GridSize, Fault::GridRangeValue, Fault::GridOrigin}) {
        CellTable f;
        REQUIRE(f.ready);
        StreamingGrid grid;
        grid.name = f.NameOf("Main:Hlod0");
        grid.cellSize = 2 * CellSize;
        grid.loadingRange = 2 * LoadingRange;
        const uint32 hlodGrid = f.settings.GridCount();
        (void)f.AddAt(0.0);
        (void)f.AddAt(1000.0);
        StreamingCellInfo& cell = f.AddAt(0.0, 0.0, 0.0, 0, hlodGrid);
        cell.hlod = true;
        CHECK(cell.hlodSources.TryPushBack(HlodCellSource{Guid{1, 1}, 0}));
        CHECK(cell.hlodSources.TryPushBack(HlodCellSource{Guid{1, 2}, 1}));
        switch (fault) {
        case Fault::None:
            break;
        case Fault::NormalGrid:
            f.cells[1].grid = static_cast<uint16>(hlodGrid);
            break;
        case Fault::HlodGrid:
            cell.grid = MainGrid;
            break;
        case Fault::GridRange:
            cell.grid = static_cast<uint16>(hlodGrid + 1);
            break;
        case Fault::NoSource:
            cell.hlodSources.Clear();
            break;
        case Fault::NormalSource:
            CHECK(f.cells[1].hlodSources.TryPushBack(HlodCellSource{Guid{1, 3}, 0}));
            break;
        case Fault::LaterSource:
            cell.hlodSources[1].sourceCell = 2;
            break;
        case Fault::SourceOrder:
            cell.hlodSources[0].actor = Guid{1, 3};
            break;
        case Fault::SourceTwice:
            cell.hlodSources[0].actor = Guid{1, 2};
            break;
        case Fault::GridName:
            grid.name = Name{};
            break;
        case Fault::GridSize:
            grid.cellSize = 0;
            break;
        case Fault::GridRangeValue:
            grid.loadingRange = 0;
            break;
        case Fault::GridOrigin:
            grid.origin.z = platform::PlatformMath::Infinity<double>();
            break;
        }

        const auto built =
            f.index.Build(f.settings, f.main, Move(f.cells), Span<const StreamingGrid>(&grid, 1));
        if (fault != Fault::None) {
            CHECK(built.Error() == ErrorCode::CorruptData);
            CHECK(f.index.Cells().IsEmpty() && f.index.GridCount() == 0);
            continue;
        }

        REQUIRE(built);
        CHECK(f.index.GridCount() == hlodGrid + 1 && f.index.Grid(hlodGrid).name == grid.name);
        // 셀은 자기 격자에서만 찾는다.
        Array<uint32> found(f.allocator);
        REQUIRE(f.index.FindCells(hlodGrid, BallAt(0.0, 0.0, 0.0, 10.0), found));
        CHECK(found.Size() == 1 && found[0] == 2);
        found.Clear();
        REQUIRE(f.index.FindCells(MainGrid, BallAt(0.0, 0.0, 0.0, 10.0), found));
        CHECK(found.Size() == 1 && found[0] == 0);
    }
}

// 빈 표도 되고, 다시 만들면 앞의 것이 남지 않는다. 주 격자 이름이 찬다.
TEST(StreamingCellIndex_Rebuilds) {
    CellTable f;
    REQUIRE(f.ready && f.Build());
    CHECK(f.index.Cells().IsEmpty() && f.index.GridCount() == 2);
    CHECK(f.index.Grid(MainGrid).name == f.main);
    (void)f.AddAt(0.0);
    (void)f.AddNonSpatial();
    REQUIRE(f.Build());
    CHECK(f.index.Cells().Size() == 2 && f.index.NonSpatialCells().Size() == 1);
    CHECK(f.index.NonSpatialCells()[0] == 1);
    (void)f.AddAt(100.0);
    REQUIRE(f.Build());
    CHECK(f.index.Cells().Size() == 1 && f.index.NonSpatialCells().IsEmpty());
    Array<uint32> found(f.allocator);
    REQUIRE(f.index.FindCells(MainGrid, BallAt(0.0, 0.0, 0.0, 500.0), found));
    CHECK(found.Size() == 1 && found[0] == 0);
}

// 내용이 자기 칸 밖으로 나간 셀은 나간 쪽에서도 찾고, 여러 칸에 걸쳐도 한 번만 나온다.
TEST(StreamingCellIndex_ContentCrossesTiles) {
    CellTable f;
    REQUIRE(f.ready);
    (void)f.Add(Box<double>(Vec3d(900.0, 900.0, 0.0), Vec3d(2100.0, 1100.0, 10.0)));
    // 전부 훑는 길로 가지 않게 멀리 셀을 더 둔다.
    for (uint32 count = 0; count < 20; ++count) {
        (void)f.AddAt(50000.0 + 1000.0 * count, 50000.0);
    }

    REQUIRE(f.Build());
    const struct {
        double x;
        double y;
        double radius;
        bool hit;
    } balls[] = {{2150.0, 1050.0, 60.0, true},
                 {850.0, 850.0, 80.0, true},
                 {850.0, 850.0, 60.0, false},
                 {1500.0, 1000.0, 3000.0, true},
                 {2500.0, 1050.0, 300.0, false}};
    for (const auto& ball : balls) {
        Array<uint32> found(f.allocator);
        REQUIRE(f.index.FindCells(MainGrid, BallAt(ball.x, ball.y, 0.0, ball.radius), found));
        CHECK(found.Size() == (ball.hit ? 1u : 0u));
    }
}

// 격자는 서로 섞이지 않는다. 2D 격자는 높이를 보지 않고 3D 격자는 본다. force2D 범위는 3D
// 격자에서도 모든 높이의 셀을 찾는다.
TEST(StreamingCellIndex_GridsAndHeight) {
    CellTable f;
    REQUIRE(f.ready);
    (void)f.AddAt(0.0, 0.0, 90000.0);
    (void)f.AddAt(0.0, 0.0, 90000.0, 0, DetailGrid);
    (void)f.AddAt(0.0, 0.0, 0.0, 0, DetailGrid);
    REQUIRE(f.Build());
    StreamingVolume ball = BallAt(0.0, 0.0, 0.0, 500.0);
    Array<uint32> found(f.allocator);
    REQUIRE(f.index.FindCells(MainGrid, ball, found));
    CHECK(found.Size() == 1 && found[0] == 0);
    found.Clear();
    ball.ignoresHeight = false;
    REQUIRE(f.index.FindCells(DetailGrid, ball, found));
    CHECK(found.Size() == 1 && found[0] == 2);
    found.Clear();
    ball.ignoresHeight = true;
    REQUIRE(f.index.FindCells(DetailGrid, ball, found));
    CHECK(found.Size() == 2);
}

// 여러 단계·격자·음수 좌표·원점·넓은 셀·아주 큰 범위에서 색인의 답이 전부 훑은 답과 같다.
TEST(StreamingCellIndex_AgreesWithScan) {
    constexpr uint32 CellCount = 400;
    constexpr uint32 QueryCount = 300;
    constexpr double Extent = 30000.0;
    CellTable f;
    REQUIRE(f.ready);
    f.settings.mainGrid.origin = Vec3d(137.0, -61.0, 0.0);
    f.settings.additionalGrids[0].origin = Vec3d(-11.0, 5.0, 77.0);
    RandomStream random(20261222);
    const auto place = [&]() noexcept { return (random.NextDouble01() * 2.0 - 1.0) * Extent; };
    for (uint32 count = 0; count < CellCount; ++count) {
        const uint8 level = static_cast<uint8>(count % 4);
        const bool wide = count % 50 == 0;
        const double size = (wide ? 20.0 : 1.0) * CellSize * static_cast<double>(1u << level) *
                            random.NextDouble01() * 1.2;
        const Vec3d low(place(), place(), place());
        (void)f.Add(Box<double>(low, low + Vec3d(size, size * 0.5, size * 0.25)), level,
                    count % 3 == 0 ? DetailGrid : MainGrid);
    }

    REQUIRE(f.Build());
    uint32 hits = 0;
    for (uint32 query = 0; query < QueryCount; ++query) {
        const bool huge = query % 60 == 0;
        StreamingVolume ball = BallAt(place(), place(), place(),
                                      huge ? 1.0e12 : 50.0 + 20.0 * static_cast<double>(query));
        ball.angle = query % 5 == 0 ? 120.0 : 360.0;
        CHECK(AgreesWithScan(f.index, MainGrid, ball, f.allocator, hits));
        ball.ignoresHeight = query % 2 == 0;
        CHECK(AgreesWithScan(f.index, DetailGrid, ball, f.allocator, hits));
    }

    CHECK(hits > QueryCount);
}

// 할당이 실패하면 OutOfMemory이고 색인이 빈다.
TEST(StreamingCellIndex_AllocationFailures) {
    bool finished = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAllocationFailures && !finished; ++attempt) {
        CellTable f;
        REQUIRE(f.ready);
        for (uint32 count = 0; count < 5; ++count) {
            (void)f.AddAt(1000.0 * count);
        }

        (void)f.AddNonSpatial();
        test::NFailAllocator failing(f.allocator);
        StreamingCellIndex index(failing);
        failing.FailOnAttempt(attempt);
        const auto built = index.Build(f.settings, f.main, Move(f.cells));
        finished = built.IsOk();
        if (!finished) {
            ++failures;
            CHECK(built.Error() == ErrorCode::OutOfMemory);
            CHECK(index.Cells().IsEmpty() && index.GridCount() == 0);
        }
    }

    CHECK(finished && failures > 0);
}

// 발밑의 셀은 격자 칸이 아니라 내용 상자로 고른다. 겹치면 여럿이고, 다른 격자의 셀과 자리와 무관한
// 셀은 찾지 않는다. 2D 격자는 높이를 보지 않는다.
TEST(StreamingCellIndex_CellsUnderAPlace) {
    CellTable f;
    REQUIRE(f.ready);
    Array<uint32> found(f.allocator);
    REQUIRE(f.index.FindCellsUnder(Vec3d(), found));
    CHECK(found.IsEmpty()); // 만들기 전이다

    // 0번의 내용은 자기 칸(0–1000)을 넘어 1번의 것과 겹친다.
    StreamingCellInfo& building = f.Add(Box<double>(Vec3d(0.0, 0.0, 0.0), Vec3d(2500.0, 900, 50)));
    building.cellBounds = Box<double>(Vec3d(0.0, 0.0, -1.0e6), Vec3d(1000.0, 1000.0, 1.0e6));
    (void)f.Add(Box<double>(Vec3d(2000.0, 0.0, 0.0), Vec3d(3000.0, 900.0, 50.0)));
    (void)f.Add(Box<double>(Vec3d(0.0, 0.0, 0.0), Vec3d(5000.0, 900.0, 50.0)), 0, DetailGrid);
    (void)f.AddNonSpatial();
    REQUIRE(f.Build());
    struct Row {
        Vec3d place;
        bool first;
        bool second;
    };

    const Row rows[] = {{Vec3d(500.0, 100.0, 90.0), true, false},
                        {Vec3d(1500.0, 100.0, 90.0), true, false},
                        {Vec3d(2250.0, 100.0, 90.0), true, true},
                        {Vec3d(2800.0, 100.0, 90.0), false, true},
                        {Vec3d(2250.0, 100.0, 80'000.0), true, true},
                        {Vec3d(2250.0, 100.0, -80'000.0), true, true},
                        {Vec3d(3000.0, 900.0, 0.0), false, true},
                        {Vec3d(3001.0, 100.0, 0.0), false, false},
                        {Vec3d(500.0, 950.0, 0.0), false, false},
                        {Vec3d(1.0e15, -1.0e15, 1.0e15), false, false}};
    for (const Row& row : rows) {
        found.Clear();
        REQUIRE(found.TryPushBack(77)); // 앞의 것 뒤에 더한다
        REQUIRE(f.index.FindCellsUnder(row.place, found));
        CHECK(found[0] == 77);
        CHECK(found.Contains(0) == row.first);
        CHECK(found.Contains(1) == row.second);
        CHECK(found.Size() == 1u + (row.first ? 1u : 0u) + (row.second ? 1u : 0u));
    }
}

// 3D 격자의 바닥이다. 원점은 대개 바닥보다 위에 있고, 아래층에 선 것은 위층의 셀을 보지 않는다.
TEST(StreamingCellIndex_FloorsUnderAPlace) {
    CellTable f;
    REQUIRE(f.ready);
    f.settings.mainGrid.is2D = false;
    constexpr double Limit = StreamingCellIndex::MaxHeightAboveCell;
    (void)f.Add(Box<double>(Vec3d(0.0, 0.0, 0.0), Vec3d(900.0, 900.0, 100.0)));
    (void)f.Add(Box<double>(Vec3d(0.0, 0.0, 3000.0), Vec3d(900.0, 900.0, 3100.0)));
    REQUIRE(f.Build());
    struct Row {
        double height;
        bool lower;
        bool upper;
    };

    const Row rows[] = {{-1.0, false, false},         {0.0, true, false},
                        {190.0, true, false}, // 상자 위 90 cm
                        {100.0 + Limit, true, false}, {101.0 + Limit, false, false},
                        {2999.0, false, false},       {3000.0, false, true},
                        {3190.0, false, true},        {3101.0 + Limit, false, false}};
    for (const Row& row : rows) {
        Array<uint32> found(f.allocator);
        REQUIRE(f.index.FindCellsUnder(Vec3d(450.0, 450.0, row.height), found));
        CHECK(found.Contains(0) == row.lower);
        CHECK(found.Contains(1) == row.upper);
        CHECK(found.Size() == (row.lower ? 1u : 0u) + (row.upper ? 1u : 0u));
    }
}

TEST(StreamingCellIndex_FailedPlacesAddNothing) {
    CellTable f;
    REQUIRE(f.ready);
    constexpr uint32 Stacked = 200;
    for (uint32 count = 0; count < Stacked; ++count) {
        (void)f.AddAt(0.0);
    }

    REQUIRE(f.Build());
    bool isDone = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAllocationFailures && !isDone; ++attempt) {
        test::NFailAllocator failing(f.allocator);
        Array<uint32> found(failing);
        REQUIRE(found.TryPushBack(77));
        failing.FailOnAttempt(attempt);
        const auto made = f.index.FindCellsUnder(Vec3d(50.0, 50.0, 0.0), found);
        isDone = made.IsOk();
        failures += isDone ? 0 : 1;
        CHECK((isDone || made.Error() == ErrorCode::OutOfMemory));
        CHECK((found[0] == 77 && found.Size() == (isDone ? 1 + Stacked : 1)));
    }

    // 앞의 실패는 하나도 더하기 전이고, 뒤의 것은 몇 개를 더한 뒤다.
    CHECK(isDone && failures > 1);
}

} // namespace streaming_cell_index_tests_file
