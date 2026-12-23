#include <LevelAssets/StreamingCellLimits.h>
#include <TestSupport/Test.h>
#include <World/WorldSettingsValues.h>
#include <WorldStreamingEditor/StreamingCellPlacement.h>
#include <math.h>

// 격자 안 셀 자리 시험이다(Docs/Design/WorldStreaming 3.3절·5.5절 WS2): 단계 경계값, 1/4 넘침
// 규칙의 양쪽, 음수 좌표, 원점 이동, 2D·3D, 단계 상한, 잘못된 입력. 셀 크기 100이면 넘침 한도는
// 25다.
using namespace rocks;

namespace streaming_cell_placement_tests_file {

namespace {

constexpr int32 CellSize = 100;

StreamingGrid GridOf(bool is2D) noexcept {
    StreamingGrid grid;
    grid.cellSize = CellSize;
    grid.is2D = is2D;
    return grid;
}

Box<double> BoxAt(const Vec3d& low, const Vec3d& size) noexcept {
    return Box<double>(low, low + size);
}

bool PlacedAt(const StreamingGrid& grid, const Box<double>& bounds, uint32 level, int64 x, int64 y,
              int64 z) noexcept {
    const auto placed = PlaceInStreamingGrid(grid, bounds);
    return placed && placed.Value() == StreamingCellPlacement{static_cast<uint8>(level), x, y, z};
}

bool Refused(const StreamingGrid& grid, const Box<double>& bounds) noexcept {
    const auto placed = PlaceInStreamingGrid(grid, bounds);
    return !placed && placed.Error() == ErrorCode::InvalidArgument;
}

} // namespace

TEST(StreamingCellPlacement_LevelFollowsSize) {
    const StreamingGrid grid = GridOf(true);
    // 점과 셀 크기 그대로인 상자는 단계 0이다.
    CHECK(PlacedAt(grid, BoxAt(Vec3d(10, 20, 0), Vec3d(0, 0, 0)), 0, 0, 0, 0));
    CHECK(PlacedAt(grid, BoxAt(Vec3d(50, 50, 0), Vec3d(100, 100, 0)), 0, 1, 1, 0));
    // 셀 경계 위의 점은 다음 칸이다.
    CHECK(PlacedAt(grid, BoxAt(Vec3d(100, 0, 0), Vec3d(0, 0, 0)), 0, 1, 0, 0));
    // 조금 큰 상자가 칸 가운데면 넘치는 길이가 짧아 단계 0에 남는다.
    CHECK(PlacedAt(grid, BoxAt(Vec3d(-1, 0, 0), Vec3d(102, 10, 0)), 0, 0, 0, 0));
    // 두 배 크기는 단계 1이다(단계 0에서 양쪽으로 50 넘친다).
    CHECK(PlacedAt(grid, BoxAt(Vec3d(-50, 0, 0), Vec3d(200, 10, 0)), 1, 0, 0, 0));
    // 가장 긴 축이 단계를 정한다.
    CHECK(PlacedAt(grid, BoxAt(Vec3d(0, 0, 0), Vec3d(10, 800, 0)), 3, 0, 0, 0));
}

TEST(StreamingCellPlacement_QuarterOverhang) {
    const StreamingGrid grid = GridOf(true);
    // 24 넘침은 아래 단계, 한도와 같은 25는 위 단계다.
    CHECK(PlacedAt(grid, BoxAt(Vec3d(-24, 0, 0), Vec3d(148, 10, 0)), 0, 0, 0, 0));
    CHECK(PlacedAt(grid, BoxAt(Vec3d(-25, 0, 0), Vec3d(150, 10, 0)), 1, 0, 0, 0));
    // 한쪽으로만 치우쳐도 가장 긴 넘침을 본다(중심 40 — 왼쪽 30, 오른쪽 10).
    CHECK(PlacedAt(grid, BoxAt(Vec3d(-30, 0, 0), Vec3d(140, 10, 0)), 1, 0, 0, 0));
    // 다른 축의 넘침도 본다.
    CHECK(PlacedAt(grid, BoxAt(Vec3d(0, 68, 0), Vec3d(102, 60, 0)), 1, 0, 0, 0));
    // 한도는 단계와 무관하게 cellSize / 4다(단계 2를 1로 내리는 자리).
    CHECK(PlacedAt(grid, BoxAt(Vec3d(-24, 0, 0), Vec3d(248, 10, 0)), 1, 0, 0, 0));
    CHECK(PlacedAt(grid, BoxAt(Vec3d(-25, 0, 0), Vec3d(250, 10, 0)), 2, 0, 0, 0));
}

TEST(StreamingCellPlacement_NegativeAndOrigin) {
    StreamingGrid grid = GridOf(true);
    CHECK(PlacedAt(grid, BoxAt(Vec3d(-1, -100, 0), Vec3d(0, 0, 0)), 0, -1, -1, 0));
    CHECK(PlacedAt(grid, BoxAt(Vec3d(-101, -201, 0), Vec3d(0, 0, 0)), 0, -2, -3, 0));

    grid.origin = Vec3d(30, -30, 1000);
    CHECK(PlacedAt(grid, BoxAt(Vec3d(29, -31, 0), Vec3d(0, 0, 0)), 0, -1, -1, 0));
    CHECK(PlacedAt(grid, BoxAt(Vec3d(30, -30, 0), Vec3d(0, 0, 0)), 0, 0, 0, 0));
    const Box<double> cell = StreamingCellBounds(grid, StreamingCellPlacement{1, 1, -1, 0});
    CHECK(cell.min == Vec3d(230, -230, -HalfWorldMax));
    CHECK(cell.max == Vec3d(430, -30, HalfWorldMax));
}

TEST(StreamingCellPlacement_HeightOnlyIn3D) {
    const Box<double> tall = BoxAt(Vec3d(10, 10, 250), Vec3d(10, 10, 400));
    CHECK(PlacedAt(GridOf(true), tall, 0, 0, 0, 0));
    // 3D: 길이 400 → 단계 2, 단계 1 칸(400–600)에서 위아래로 150과 50 넘친다.
    StreamingGrid grid = GridOf(false);
    CHECK(PlacedAt(grid, tall, 2, 0, 0, 1));
    const Box<double> cell = StreamingCellBounds(grid, StreamingCellPlacement{2, 0, 0, 1});
    CHECK(cell.min == Vec3d(0, 0, 400));
    CHECK(cell.max == Vec3d(400, 400, 800));

    grid.origin = Vec3d(0, 0, 50);
    CHECK(PlacedAt(grid, BoxAt(Vec3d(0, 0, 49), Vec3d(0, 0, 0)), 0, 0, 0, -1));
}

TEST(StreamingCellPlacement_RefusesBadInput) {
    StreamingGrid grid = GridOf(true);
    grid.cellSize = 1;
    // 단계 상한: 2^40은 단계 40, 그보다 훨씬 큰 것은 거절한다.
    const double largest = static_cast<double>(uint64{1} << MaxStreamingCellLevel);
    CHECK(PlacedAt(grid, BoxAt(Vec3d(0, 0, 0), Vec3d(largest, 0, 0)), MaxStreamingCellLevel, 0, 0,
                   0));
    CHECK(Refused(grid, BoxAt(Vec3d(0, 0, 0), Vec3d(largest * 2, 0, 0))));
    CHECK(Refused(grid, BoxAt(Vec3d(0, 0, 0), Vec3d(1.0e300, 0, 0))));
    // 칸 번호가 정확히 담기지 않는다.
    CHECK(Refused(grid, BoxAt(Vec3d(1.0e17, 0, 0), Vec3d(0, 0, 0))));

    CHECK(Refused(grid, Box<double>(Vec3d(1, 0, 0), Vec3d(0, 0, 0))));
    const double nan = static_cast<double>(NAN);
    CHECK(Refused(grid, Box<double>(Vec3d(nan, 0, 0), Vec3d(1, 1, 1))));
    grid.origin.x = nan;
    CHECK(Refused(grid, BoxAt(Vec3d(0, 0, 0), Vec3d(1, 1, 1))));
    grid.origin.x = 0;
    grid.cellSize = 0;
    CHECK(Refused(grid, BoxAt(Vec3d(0, 0, 0), Vec3d(1, 1, 1))));
}

} // namespace streaming_cell_placement_tests_file
