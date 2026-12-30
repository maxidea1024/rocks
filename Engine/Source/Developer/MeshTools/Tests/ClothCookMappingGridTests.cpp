#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothMath.h>
#include <Cloth/ClothUeAlgo.h>
#include "../Private/Clothing/ClothTriangleGrid.h"

// 천 매핑 삼각형 격자 시험이다(Docs/Design/ClothSimulation 8.12절 — CX2c). 격자의 최근접 삼각형과
// 상자 겹침 후보가 전수(CX2a의 탐색을 옮긴 시험 쪽 사본)와 같은지를 결정적 무작위 메시로 본다:
// 삼각형 1·7·150·3000개, 평면·입체, 퇴화·아주 작은 삼각형, 큰 좌표(1e5 cm), 격자 밖 가까운·먼 점,
// 같은 거리가 많은 격자 정점 위 점, 다른 고리에 걸친 0 아닌 동률, 칸 항목 예산을 넘는 큰 삼각형.
// 영향 다섯 전수 갈래의 먼 삼각형 건너뛰기(CX2c2)는 건너뛴 삼각형의 거리 ≥ bound와 전수 heap
// 배치가 같은지를 본다.
using namespace rocks;
namespace cloth_cook_mapping_grid_tests_file {

namespace {

// 무작위 좌표 범위(cm)와 먼 점의 거리다.
constexpr float GridTestExtent = 100.0f;
constexpr float GridTestFar = 10000.0f;
// 큰 좌표 메시의 평행 이동이다.
constexpr float GridTestLargeOffset = 100000.0f;
// 작은 삼각형의 변 배율이다(변 길이 5e-5 cm 이하 — 외적 제곱이 1e-8보다 훨씬 작다).
constexpr float GridTestTinyScale = 1.0e-5f;

// 결정적 선형 합동 생성기다(시험 입력만 — 값의 뜻은 없다).
struct GridTestRandom {
    uint64 state = 0x9E3779B97F4A7C15ull;

    float Next(float low, float high) noexcept {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        const double unit = static_cast<double>(state >> 11) / static_cast<double>(1ull << 53);
        return low + static_cast<float>(unit) * (high - low);
    }
};

struct GridTestMesh {
    explicit GridTestMesh(Allocator& allocator) noexcept
        : positions(allocator), indices(allocator) {
    }

    Array<Vec3> positions;
    Array<uint32> indices;
};

// 무작위 벡터다(planar면 z = 0). 성분을 x·y·z 차례로 뽑는다(인자 평가 순서에 기대지 않는다).
Vec3 GridTestNextVector(GridTestRandom& random, float low, float high, bool planar) noexcept {
    const float x = random.Next(low, high);
    const float y = random.Next(low, high);
    const float z = planar ? 0.0f : random.Next(low, high);
    return Vec3(x, y, z);
}

// 서로 떨어진 삼각형 count개다(planar면 z = offset). 모든 좌표에 offset을 더한다.
void GridTestSoup(GridTestMesh& mesh, GridTestRandom& random, uint32 count, bool planar,
                  float offset) noexcept {
    for (uint32 triangle = 0; triangle < count; ++triangle) {
        const Vec3 start = GridTestNextVector(random, 0.0f, GridTestExtent, planar);
        const Vec3 base(start.x + offset, start.y + offset, start.z + offset);
        const Vec3 edge = GridTestNextVector(random, -5.0f, 5.0f, planar);
        // 일곱째마다 퇴화(한 줄 위 세 점), 열한째마다 아주 작은 삼각형(외적 제곱 < 1e-8 — 면
        // 법선 0이라 변 평면 안쪽은 어디서든 거리 0)이다.
        const bool degenerate = triangle % 7 == 6;
        const float scale = triangle % 11 == 10 ? GridTestTinyScale : 1.0f;
        const Vec3 second(base.x + edge.x * scale, base.y + edge.y * scale,
                          base.z + edge.z * scale);
        Vec3 other(base.x + edge.x * 2.0f * scale, base.y + edge.y * 2.0f * scale,
                   base.z + edge.z * 2.0f * scale);
        if (!degenerate) {
            other.x = base.x + random.Next(-5.0f, 5.0f) * scale;
            other.y = base.y + random.Next(-5.0f, 5.0f) * scale;
            other.z = planar ? base.z : base.z + random.Next(-5.0f, 5.0f) * scale;
        }

        const uint32 first = static_cast<uint32>(mesh.positions.Size());
        (void)mesh.positions.TryPushBack(base);
        (void)mesh.positions.TryPushBack(second);
        (void)mesh.positions.TryPushBack(other);
        for (uint32 corner = 0; corner < 3; ++corner) {
            (void)mesh.indices.TryPushBack(first + corner);
        }
    }
}

// side × side 평면 격자(간격 spacing)다 — 격자 정점 위 점은 이웃 삼각형 여럿과 거리 0이 같다.
void GridTestSheet(GridTestMesh& mesh, uint32 side, float spacing) noexcept {
    for (uint32 y = 0; y < side; ++y) {
        for (uint32 x = 0; x < side; ++x) {
            (void)mesh.positions.TryPushBack(Vec3(x * spacing, y * spacing, 0.0f));
        }
    }

    for (uint32 y = 0; y + 1 < side; ++y) {
        for (uint32 x = 0; x + 1 < side; ++x) {
            const uint32 corner = y * side + x;
            const uint32 triangle[] = {corner,     corner + 1,        corner + side,
                                       corner + 1, corner + side + 1, corner + side};
            for (const uint32 index : triangle) {
                (void)mesh.indices.TryPushBack(index);
            }
        }
    }
}

// CX2a의 전수 최근접(번호 오름차순, float 거리²가 엄격히 작을 때 바꿈 — 거리는 격자를 거치지 않고
// UE 최근접점 함수로 직접 계산한다)이다.
usize GridTestBruteClosest(const GridTestMesh& mesh, const Vec3d& point) noexcept {
    float minimum = NumericLimits<float>::Max();
    usize closest = 0;
    for (usize triangle = 0; triangle < mesh.indices.Size() / 3; ++triangle) {
        const Vec3d a = cloth_math::ToDouble(mesh.positions[mesh.indices[triangle * 3]]);
        const Vec3d b = cloth_math::ToDouble(mesh.positions[mesh.indices[triangle * 3 + 1]]);
        const Vec3d c = cloth_math::ToDouble(mesh.positions[mesh.indices[triangle * 3 + 2]]);
        const Vec3d onTriangle = cloth_math::ClosestPointOnTriangleToPoint(point, a, b, c);
        const float distance =
            static_cast<float>(cloth_math::SizeSquared(cloth_math::Sub(onTriangle, point)));
        if (distance < minimum) {
            minimum = distance;
            closest = triangle * 3;
        }
    }

    return closest;
}

double GridTestMin3(double a, double b, double c) noexcept {
    const double ab = a < b ? a : b;
    return ab < c ? ab : c;
}

double GridTestMax3(double a, double b, double c) noexcept {
    const double ab = a > b ? a : b;
    return ab > c ? ab : c;
}

// CX2a의 전수 상자 겹침(경계 포함 double AABB, 번호 오름차순)이다.
void GridTestBruteOverlaps(const GridTestMesh& mesh, const Vec3d& boxMin, const Vec3d& boxMax,
                           Array<int32>& out) noexcept {
    out.Clear();
    for (usize triangle = 0; triangle < mesh.indices.Size() / 3; ++triangle) {
        const Vec3& a = mesh.positions[mesh.indices[triangle * 3]];
        const Vec3& b = mesh.positions[mesh.indices[triangle * 3 + 1]];
        const Vec3& c = mesh.positions[mesh.indices[triangle * 3 + 2]];
        const Vec3d low(GridTestMin3(a.x, b.x, c.x), GridTestMin3(a.y, b.y, c.y),
                        GridTestMin3(a.z, b.z, c.z));
        const Vec3d high(GridTestMax3(a.x, b.x, c.x), GridTestMax3(a.y, b.y, c.y),
                         GridTestMax3(a.z, b.z, c.z));
        const bool apart = high.x < boxMin.x || low.x > boxMax.x || high.y < boxMin.y ||
                           low.y > boxMax.y || high.z < boxMin.z || low.z > boxMax.z;
        if (!apart) {
            (void)out.TryPushBack(static_cast<int32>(triangle));
        }
    }
}

// 질의 점들이다: 무작위(격자 안팎 — 원천 크기의 1–2배 밖까지), 원천 정점 위, 먼 점. offset은 메시의
// 평행 이동이다.
void GridTestPoints(const GridTestMesh& mesh, GridTestRandom& random, double offset,
                    Array<Vec3d>& points) {
    for (uint32 index = 0; index < 200; ++index) {
        const Vec3 point = GridTestNextVector(random, -50.0f, 150.0f, false);
        (void)points.TryPushBack(Vec3d(point.x + offset, point.y + offset, point.z + offset));
    }

    for (uint32 index = 0; index < 100; ++index) {
        const Vec3 point = GridTestNextVector(random, -200.0f, 300.0f, false);
        (void)points.TryPushBack(Vec3d(point.x + offset, point.y + offset, point.z + offset));
    }

    for (usize index = 0; index < mesh.positions.Size(); index += 3) {
        const Vec3& position = mesh.positions[index];
        (void)points.TryPushBack(Vec3d(position.x, position.y, position.z));
    }

    (void)points.TryPushBack(
        Vec3d(GridTestFar + offset, -GridTestFar + offset, GridTestFar + offset));
    (void)points.TryPushBack(Vec3d(-GridTestFar + offset, offset, offset));
    (void)points.TryPushBack(Vec3d(50.0 + offset, 50.0 + offset, GridTestFar + offset));
}

// 메시 하나에서 최근접·겹침이 전수와 같은지다(다른 첫 점은 실패 표시로 남긴다).
bool GridTestMatches(GridTestMesh& mesh, GridTestRandom& random, Allocator& allocator,
                     double offset = 0.0) noexcept {
    ClothTriangleGrid grid(allocator);
    if (!grid.Build(mesh.positions.View(), mesh.indices.View())) {
        return false;
    }

    Array<Vec3d> points(allocator);
    GridTestPoints(mesh, random, offset, points);
    bool same = true;
    for (const Vec3d& point : points) {
        const usize expected = GridTestBruteClosest(mesh, point);
        const usize actual = grid.ClosestTriangle(point);
        CHECK(actual == expected);
        same = same && actual == expected;
    }

    Array<int32> expected(allocator);
    Array<int32> actual(allocator);
    for (const Vec3d& point : points) {
        const double half = random.Next(0.0f, 1.0f) < 0.5f ? 1.0e-4 : random.Next(0.0f, 30.0f);
        const Vec3d boxMin(point.x - half, point.y - half, point.z - half);
        const Vec3d boxMax(point.x + half, point.y + half, point.z + half);
        GridTestBruteOverlaps(mesh, boxMin, boxMax, expected);
        if (!grid.GatherOverlaps(boxMin, boxMax, actual)) {
            return false;
        }

        bool equal = expected.Size() == actual.Size();
        for (usize index = 0; equal && index < expected.Size(); ++index) {
            equal = expected[index] == actual[index];
        }

        CHECK(equal);
        same = same && equal;
    }

    return same;
}

// 영향 다섯 heap 칸 수와 칸 하나다(매핑의 ClothMappingNearTriangle과 같은 꼴).
constexpr usize GridTestHeapSlots = 5;

struct GridTestHeapEntry {
    usize triangle = 0;
    float distance = 0.0f;
};

// 매핑과 같은 float 거리다(double 최근접점 거리를 float로).
float GridTestDistance(const GridTestMesh& mesh, const Vec3d& point, usize triangle) noexcept {
    const Vec3d a = cloth_math::ToDouble(mesh.positions[mesh.indices[triangle * 3]]);
    const Vec3d b = cloth_math::ToDouble(mesh.positions[mesh.indices[triangle * 3 + 1]]);
    const Vec3d c = cloth_math::ToDouble(mesh.positions[mesh.indices[triangle * 3 + 2]]);
    const Vec3d onTriangle = cloth_math::ClosestPointOnTriangleToPoint(point, a, b, c);
    return static_cast<float>(cloth_math::Size(cloth_math::Sub(onTriangle, point)));
}

// UE GetNBestTrianglesBaseIndices<5>의 전수 갈래다(앞 다섯으로 채워 Heapify, 그 뒤 root보다
// 엄격히 작으면 root를 바꾸고 Heapify). grid가 있으면 NextPossiblyCloser로 건너뛰고, 건너뛴
// 삼각형이 모두 그때 bound 이상인지 본다(아니면 skipOk 거짓).
void GridTestHeap(const GridTestMesh& mesh, const Vec3d& point, const ClothTriangleGrid* grid,
                  GridTestHeapEntry (&heap)[GridTestHeapSlots], bool& skipOk,
                  usize& skippedCount) noexcept {
    const auto farther = [](const GridTestHeapEntry& left,
                            const GridTestHeapEntry& right) noexcept {
        return left.distance > right.distance;
    };
    const usize count = mesh.indices.Size() / 3;
    usize position = 0;
    for (; position < GridTestHeapSlots; ++position) {
        heap[position].triangle = position;
        heap[position].distance = GridTestDistance(mesh, point, position);
    }

    cloth_ue_algo::Heapify(heap, GridTestHeapSlots, farther);
    for (; position < count; ++position) {
        if (grid != nullptr) {
            const float bound = heap[0].distance;
            const usize next = grid->NextPossiblyCloser(point, position, bound);
            for (usize skipped = position; skipped < next && skipped < count; ++skipped) {
                skipOk = skipOk && GridTestDistance(mesh, point, skipped) >= bound;
                ++skippedCount;
            }

            position = next;
            if (position >= count) {
                break;
            }
        }

        const float distance = GridTestDistance(mesh, point, position);
        if (distance < heap[0].distance) {
            heap[0].triangle = position;
            heap[0].distance = distance;
            cloth_ue_algo::Heapify(heap, GridTestHeapSlots, farther);
        }
    }
}

// 메시 하나의 질의 점마다 건너뛰기 heap = 전수 heap(칸마다 번호·거리)이고 건너뛴 삼각형이 모두
// bound 이상인지다. 건너뛴 삼각형이 하나라도 있었는지를 skippedAny에 쓴다.
bool GridTestSkipMatches(const GridTestMesh& mesh, GridTestRandom& random, Allocator& allocator,
                         bool& skippedAny, double offset = 0.0) noexcept {
    ClothTriangleGrid grid(allocator);
    if (!grid.Build(mesh.positions.View(), mesh.indices.View())) {
        return false;
    }

    Array<Vec3d> points(allocator);
    GridTestPoints(mesh, random, offset, points);
    bool same = true;
    for (const Vec3d& point : points) {
        GridTestHeapEntry expected[GridTestHeapSlots];
        GridTestHeapEntry actual[GridTestHeapSlots];
        bool skipOk = true;
        usize skippedCount = 0;
        GridTestHeap(mesh, point, nullptr, expected, skipOk, skippedCount);
        GridTestHeap(mesh, point, &grid, actual, skipOk, skippedCount);
        bool equal = skipOk;
        for (usize slot = 0; slot < GridTestHeapSlots; ++slot) {
            equal = equal && expected[slot].triangle == actual[slot].triangle &&
                    expected[slot].distance == actual[slot].distance;
        }

        CHECK(equal);
        same = same && equal;
        skippedAny = skippedAny || skippedCount > 0;
    }

    return same;
}

// 메시의 삼각형 차례를 결정적으로 섞는다(번호 순서가 공간과 상관없는 메시).
void GridTestShuffleTriangles(GridTestMesh& mesh, GridTestRandom& random) noexcept {
    const usize count = mesh.indices.Size() / 3;
    for (usize triangle = count; triangle > 1; --triangle) {
        const usize other =
            static_cast<usize>(random.Next(0.0f, 1.0f) * static_cast<float>(triangle)) % triangle;
        for (usize corner = 0; corner < 3; ++corner) {
            const uint32 kept = mesh.indices[(triangle - 1) * 3 + corner];
            mesh.indices[(triangle - 1) * 3 + corner] = mesh.indices[other * 3 + corner];
            mesh.indices[other * 3 + corner] = kept;
        }
    }
}

} // namespace

// 삼각형 1·7·150·3000개의 입체·평면 무작위 메시(퇴화·아주 작은 삼각형 포함)에서 격자 = 전수.
TEST(ClothCookMappingGrid_SoupsMatchBruteForce) {
    SystemAllocator allocator;
    GridTestRandom random;
    const uint32 counts[] = {1, 7, 150, 3000};
    for (const uint32 count : counts) {
        for (const bool planar : {false, true}) {
            GridTestMesh mesh(allocator);
            GridTestSoup(mesh, random, count, planar, 0.0f);
            CHECK(GridTestMatches(mesh, random, allocator));
        }
    }
}

// 큰 좌표(1e5 cm 평행 이동 — 넓힘 ε도 커진다)에서도 격자 = 전수.
TEST(ClothCookMappingGrid_LargeCoordinatesMatchBruteForce) {
    SystemAllocator allocator;
    GridTestRandom random;
    for (const bool planar : {false, true}) {
        GridTestMesh mesh(allocator);
        GridTestSoup(mesh, random, 600, planar, GridTestLargeOffset);
        CHECK(GridTestMatches(mesh, random, allocator, GridTestLargeOffset));
    }
}

// 다른 고리에 걸친 0 아닌 동률: 질의 점에서 +x와 +y로 같은 거리(정수 좌표라 거리²가 비트 단위로
// 같다)에 x·y를 맞바꾼 삼각형 둘을 둔다. 이 배치의 칸 나눔(61×5×1, 칸 한 변 약 16.4)에서 +y
// 삼각형은 고리 1, +x 삼각형은 고리 2에서 닿는다 — 낮은 번호를 +x에 두어, 고리 1에서 번호 1을
// 먼저 찾고 고리 2에서 같은 거리의 번호 0으로 바꿔야 한다(멈춤이 동률을 남겨야 한다). 채움
// 삼각형은 더 멀리 있다. 격자 밖 점(같은 배치를 z로 띄움)도 본다.
TEST(ClothCookMappingGrid_TieAcrossRings) {
    SystemAllocator allocator;
    GridTestRandom random;
    GridTestMesh mesh(allocator);
    const Vec3 near[] = {Vec3(530.0f, 19.0f, 0.0f), Vec3(530.0f, 21.0f, 0.0f),
                         Vec3(531.0f, 20.0f, 0.0f), Vec3(499.0f, 50.0f, 0.0f),
                         Vec3(501.0f, 50.0f, 0.0f), Vec3(500.0f, 51.0f, 0.0f)};
    for (usize index = 0; index < 6; ++index) {
        (void)mesh.positions.TryPushBack(near[index]);
        (void)mesh.indices.TryPushBack(static_cast<uint32>(index));
    }

    for (uint32 triangle = 0; triangle < 300; ++triangle) {
        const float x = random.Next(0.0f, 1000.0f);
        const float y = random.Next(80.0f, 100.0f);
        const uint32 first = static_cast<uint32>(mesh.positions.Size());
        (void)mesh.positions.TryPushBack(Vec3(x, y, 0.0f));
        (void)mesh.positions.TryPushBack(Vec3(x + 1.0f, y, 0.0f));
        (void)mesh.positions.TryPushBack(Vec3(x, y + 1.0f, 0.0f));
        for (uint32 corner = 0; corner < 3; ++corner) {
            (void)mesh.indices.TryPushBack(first + corner);
        }
    }

    ClothTriangleGrid grid(allocator);
    REQUIRE(grid.Build(mesh.positions.View(), mesh.indices.View()));
    REQUIRE(grid.CellCount(0) == 61 && grid.CellCount(1) == 5 && grid.CellCount(2) == 1);
    const Vec3d point(500.0, 20.0, 0.0);
    REQUIRE(grid.DistanceSquared(point, 0) == 900.0f && grid.DistanceSquared(point, 1) == 900.0f);
    CHECK(grid.ClosestTriangle(point) == 0 && GridTestBruteClosest(mesh, point) == 0);
    const Vec3d above(500.0, 20.0, 40.0);
    CHECK(grid.ClosestTriangle(above) == 0 && GridTestBruteClosest(mesh, above) == 0);
    CHECK(GridTestMatches(mesh, random, allocator));
}

// 칸 항목 예산(삼각형마다 64)을 넘는 메시: 삼각형 200개가 모두 평면 대부분을 덮어 칸을 굵게
// 다시 나눈다. 처음 칸 나눔은 축마다 (길이 / 한 변)의 내림 + 1이라, 어느 축도 칸 상한(1024)에
// 걸리지 않는 이 데이터에서는 칸 수가 삼각형 수보다 많다 — 칸 수가 삼각형 수보다 적으면 다시 나눈
// 것이다. 결과는 그대로 전수와 같다.
TEST(ClothCookMappingGrid_CoarsensOverBudget) {
    constexpr uint32 triangleCount = 200;
    SystemAllocator allocator;
    GridTestRandom random;
    GridTestMesh mesh(allocator);
    for (uint32 triangle = 0; triangle < triangleCount; ++triangle) {
        const float shift = static_cast<float>(triangle) * 0.25f;
        const uint32 first = static_cast<uint32>(mesh.positions.Size());
        (void)mesh.positions.TryPushBack(Vec3(shift, 0.0f, 0.0f));
        (void)mesh.positions.TryPushBack(Vec3(100.0f, shift, 0.0f));
        (void)mesh.positions.TryPushBack(Vec3(50.0f - shift * 0.5f, 100.0f, 0.0f));
        for (uint32 corner = 0; corner < 3; ++corner) {
            (void)mesh.indices.TryPushBack(first + corner);
        }
    }

    ClothTriangleGrid grid(allocator);
    REQUIRE(grid.Build(mesh.positions.View(), mesh.indices.View()));
    CHECK(grid.CellCount(0) * grid.CellCount(1) * grid.CellCount(2) < triangleCount);
    CHECK(grid.EntryCount() <= triangleCount * ClothTriangleGrid::EntriesPerTriangle);
    CHECK(GridTestMatches(mesh, random, allocator));
}

// 평면 격자(삼각형 2 × 39²): 격자 정점 위 점은 이웃 여섯과 거리 0이 같아 가장 낮은 번호를 고른다.
TEST(ClothCookMappingGrid_SheetTiesMatchBruteForce) {
    SystemAllocator allocator;
    GridTestRandom random;
    GridTestMesh mesh(allocator);
    GridTestSheet(mesh, 40, 2.5f);
    CHECK(GridTestMatches(mesh, random, allocator));

    ClothTriangleGrid grid(allocator);
    REQUIRE(grid.Build(mesh.positions.View(), mesh.indices.View()));
    // 정점 (1, 1)(번호 41)을 쓰는 삼각형 가운데 가장 낮은 번호는 0번 칸의 둘째 삼각형(번호 1)이다.
    CHECK(grid.ClosestTriangle(Vec3d(2.5, 2.5, 0.0)) == 3);
}

// 면 법선이 0인 삼각형은 멀리 있어도 거리 0이라 이긴다(UE ClosestPointOnTriangleToPoint가 점
// 자신을 돌려준다 — 격자가 칸 거리로 걸러 내지 않는다).
TEST(ClothCookMappingGrid_ZeroNormalTriangleWinsFromFar) {
    SystemAllocator allocator;
    GridTestMesh mesh(allocator);
    const Vec3 corners[] = {
        Vec3(0.0f, 0.0f, 0.0f),       Vec3(1.0f, 0.0f, 0.0f),       Vec3(0.0f, 1.0f, 0.0f),
        Vec3(1000.0f, 0.0f, 0.0f),    Vec3(1001.0f, 0.0f, 0.0f),    Vec3(1002.0f, 0.0f, 0.0f),
        Vec3(500.0f, 500.0f, 500.0f), Vec3(501.0f, 500.0f, 500.0f), Vec3(500.0f, 501.0f, 500.0f)};
    for (usize index = 0; index < 9; ++index) {
        (void)mesh.positions.TryPushBack(corners[index]);
        (void)mesh.indices.TryPushBack(static_cast<uint32>(index));
    }

    ClothTriangleGrid grid(allocator);
    REQUIRE(grid.Build(mesh.positions.View(), mesh.indices.View()));
    CHECK(grid.DistanceSquared(Vec3d(0.25, 0.25, 1.0), 1) == 0.0f);
    CHECK(grid.ClosestTriangle(Vec3d(0.25, 0.25, 1.0)) == 3);
    CHECK(grid.ClosestTriangle(Vec3d(500.25, 500.25, 500.0)) == 3);
}

// 삼각형이 없으면 최근접 0·겹침 없음이다.
TEST(ClothCookMappingGrid_EmptyMesh) {
    SystemAllocator allocator;
    ClothTriangleGrid grid(allocator);
    REQUIRE(grid.Build(Span<const Vec3>(), Span<const uint32>()));
    CHECK(grid.ClosestTriangle(Vec3d(1.0, 2.0, 3.0)) == 0);
    Array<int32> out(allocator);
    REQUIRE(grid.GatherOverlaps(Vec3d(-1.0, -1.0, -1.0), Vec3d(1.0, 1.0, 1.0), out));
    CHECK(out.IsEmpty());
}

// 먼 삼각형 건너뛰기(CX2c2): 무작위 메시(퇴화·아주 작은 삼각형 포함 — 늘 보는 목록), 평면·입체,
// 큰 좌표, 번호 순 평면 격자와 차례를 섞은 격자에서 건너뛴 삼각형은 모두 bound 이상이고 heap
// 배치가 전수와 같다. 메시마다 실제로 건너뛴 삼각형이 있다.
TEST(ClothCookMappingGrid_SkipFarTrianglesKeepsHeap) {
    SystemAllocator allocator;
    GridTestRandom random;
    const uint32 counts[] = {150, 3000};
    for (const uint32 count : counts) {
        for (const bool planar : {false, true}) {
            GridTestMesh mesh(allocator);
            GridTestSoup(mesh, random, count, planar, 0.0f);
            bool skipped = false;
            CHECK(GridTestSkipMatches(mesh, random, allocator, skipped));
            CHECK(skipped);
        }
    }

    GridTestMesh large(allocator);
    GridTestSoup(large, random, 600, false, GridTestLargeOffset);
    bool largeSkipped = false;
    CHECK(GridTestSkipMatches(large, random, allocator, largeSkipped, GridTestLargeOffset));
    CHECK(largeSkipped);

    GridTestMesh sheet(allocator);
    GridTestSheet(sheet, 40, 2.5f);
    bool sheetSkipped = false;
    CHECK(GridTestSkipMatches(sheet, random, allocator, sheetSkipped));
    CHECK(sheetSkipped);

    GridTestShuffleTriangles(sheet, random);
    bool shuffledSkipped = false;
    CHECK(GridTestSkipMatches(sheet, random, allocator, shuffledSkipped));
    CHECK(shuffledSkipped);
}

// 묶음 건너뛰기(64개): 묶음 0은 먼 삼각형(그 가운데 40번은 일직선 — 늘 보는 목록), 묶음 1은 점
// 가까이, 마지막 부분 묶음(128·129번)은 멀다. 늘 보는 삼각형이 든 묶음은 통째로 넘지 않고, 그
// 삼각형을 보통으로 바꾸면 묶음 0을 넘는다. 묶음 중간에서 시작해도 맞고, 끝 묶음이 멀면 삼각형
// 수다. 원천보다 아주 먼 점은 건너뛰지 않는다.
TEST(ClothCookMappingGrid_SkipBlocks) {
    constexpr usize blockSize = ClothTriangleGrid::TrianglesPerBlock;
    constexpr usize collinear = 40;
    constexpr usize triangleCount = blockSize * 2 + 2;
    SystemAllocator allocator;
    for (const bool withCollinear : {true, false}) {
        GridTestMesh mesh(allocator);
        for (usize triangle = 0; triangle < triangleCount; ++triangle) {
            const bool near = triangle >= blockSize && triangle < blockSize * 2;
            const float x = near ? static_cast<float>(triangle - blockSize)
                                 : 1000.0f + static_cast<float>(triangle);
            const uint32 first = static_cast<uint32>(mesh.positions.Size());
            (void)mesh.positions.TryPushBack(Vec3(x, 0.0f, 0.0f));
            (void)mesh.positions.TryPushBack(Vec3(x + 1.0f, 0.0f, 0.0f));
            const bool line = withCollinear && triangle == collinear;
            (void)mesh.positions.TryPushBack(line ? Vec3(x + 2.0f, 0.0f, 0.0f)
                                                  : Vec3(x, 1.0f, 0.0f));
            for (uint32 corner = 0; corner < 3; ++corner) {
                (void)mesh.indices.TryPushBack(first + corner);
            }
        }

        ClothTriangleGrid grid(allocator);
        REQUIRE(grid.Build(mesh.positions.View(), mesh.indices.View()));
        // 점은 가까운 묶음 위 1 cm(거리 1)다. bound 2면 가까운 삼각형은 본다.
        const Vec3d point(0.25, 0.25, 1.0);
        CHECK(grid.NextPossiblyCloser(point, 0, 2.0f) == (withCollinear ? collinear : blockSize));
        CHECK(grid.NextPossiblyCloser(point, collinear + 1, 2.0f) == blockSize);
        CHECK(grid.NextPossiblyCloser(point, 10, 2.0f) == (withCollinear ? collinear : blockSize));
        CHECK(grid.NextPossiblyCloser(point, blockSize * 2, 2.0f) == triangleCount);
        // 가까운 삼각형도 bound 0.5 이상이라 모두 건너뛴다(늘 보는 삼각형만 남는다).
        CHECK(grid.NextPossiblyCloser(point, 0, 0.5f) ==
              (withCollinear ? collinear : triangleCount));
        // 원천 좌표 크기(약 1e3)의 1e6배보다 먼 점은 건너뛰지 않는다.
        CHECK(grid.NextPossiblyCloser(Vec3d(1.0e10, 0.0, 0.0), 3, 1.0f) == 3);
    }
}

// bound가 0 이하면 더 작은 거리가 없어 끝(삼각형 수)이다. 늘 보는(법선 0) 삼각형은 멀어도
// 건너뛰지 않는다.
TEST(ClothCookMappingGrid_SkipBoundaries) {
    SystemAllocator allocator;
    GridTestMesh mesh(allocator);
    const Vec3 corners[] = {
        Vec3(0.0f, 0.0f, 0.0f),       Vec3(1.0f, 0.0f, 0.0f),       Vec3(0.0f, 1.0f, 0.0f),
        Vec3(1000.0f, 0.0f, 0.0f),    Vec3(1001.0f, 0.0f, 0.0f),    Vec3(1002.0f, 0.0f, 0.0f),
        Vec3(500.0f, 500.0f, 500.0f), Vec3(501.0f, 500.0f, 500.0f), Vec3(500.0f, 501.0f, 500.0f)};
    for (usize index = 0; index < 9; ++index) {
        (void)mesh.positions.TryPushBack(corners[index]);
        (void)mesh.indices.TryPushBack(static_cast<uint32>(index));
    }

    ClothTriangleGrid grid(allocator);
    REQUIRE(grid.Build(mesh.positions.View(), mesh.indices.View()));
    const Vec3d point(0.25, 0.25, 1.0);
    CHECK(grid.NextPossiblyCloser(point, 0, 0.0f) == 3);
    // 0번은 거리 1이라 bound 0.5에서 건너뛰고(bound 1은 여유 안이라 본다), 1번(법선 0 — 거리 0)은
    // 멀어도 본다.
    CHECK(grid.NextPossiblyCloser(point, 0, 1.0f) == 0);
    CHECK(grid.NextPossiblyCloser(point, 0, 0.5f) == 1);
    // 2번은 거리 약 865라 bound 2에서 건너뛴다.
    CHECK(grid.NextPossiblyCloser(point, 2, 2.0f) == 3);
    CHECK(grid.NextPossiblyCloser(point, 2, 1000.0f) == 2);
}

} // namespace cloth_cook_mapping_grid_tests_file
