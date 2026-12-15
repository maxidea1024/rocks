// 지형 높이 질의 시험(Docs/Design/Terrain 12.1절 "질의", 4.4절 TN1f 세부).
#include <Base/NumericLimits.h>
#include <Core/Math/IntersectionCast.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Query/TerrainHeightQuery.h>
#include <Terrain/TerrainComponentGrid.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_height_query_tests_file {

namespace {

constexpr int32 Size = 7;
constexpr int32 Side = Size + 1;
constexpr usize VertexCount = static_cast<usize>(Side) * Side;
constexpr usize QuadCount = static_cast<usize>(Size) * Size;
constexpr int32 MaxComponents = 16;
constexpr double Tolerance = 1e-9;
constexpr double Infinity = platform::PlatformMath::Infinity<double>();

uint32 QueryMix(uint32 value) noexcept {
    value ^= value >> 16;
    value *= 0x7FEB352Du;
    value ^= value >> 15;
    value *= 0x846CA68Bu;
    value ^= value >> 16;
    return value;
}

// 지형 정점 좌표마다 정해진 무작위 높이다(겹친 정점이 저절로 같다).
uint16 QueryHeight(int32 x, int32 y, uint32 seed) noexcept {
    constexpr uint32 Range = 4000;
    const uint32 mixed =
        QueryMix(static_cast<uint32>(x) * 0x9E3779B1u ^ QueryMix(static_cast<uint32>(y) + seed));
    return static_cast<uint16>(TerrainHeightCodec::DefaultHeight - Range / 2 + mixed % Range);
}

struct QueryTestRandom {
    uint32 state = 0x6A09E667u;

    uint32 Next() noexcept {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }

    // [low, high) 실수다.
    double Uniform(double low, double high) noexcept {
        constexpr double Scale = 1.0 / 4294967296.0;
        return low + (high - low) * static_cast<double>(Next()) * Scale;
    }
};

// component 묶음(칸 좌표)과 높이·구멍 배열이다.
struct QueryFixture {
    QueryFixture(Span<const IntVec2> cellList, uint32 seed) noexcept {
        count = cellList.Size() < MaxComponents ? cellList.Size() : MaxComponents;
        for (usize index = 0; index < count; ++index) {
            cells[index] = cellList[index];
            const IntVec2 base(cells[index].x * Size, cells[index].y * Size);
            for (int32 y = 0; y < Side; ++y) {
                for (int32 x = 0; x < Side; ++x) {
                    heights[index][static_cast<usize>(y * Side + x)] =
                        QueryHeight(base.x + x, base.y + y, seed);
                }
            }

            components[index].sectionBase = base;
            components[index].heights = Span<const uint16>(heights[index], VertexCount);
        }
    }

    // component마다 칸의 약 1/8을 구멍으로 둔다(짝수 번 component만).
    void AddHoles(QueryTestRandom& random) noexcept {
        for (usize index = 0; index < count; index += 2) {
            for (uint8& hole : holes[index]) {
                hole = random.Next() % 8 == 0 ? 1 : 0;
            }

            components[index].holes = Span<const uint8>(holes[index], QuadCount);
        }
    }

    Result<TerrainHeightQuery> Create() const noexcept {
        return TerrainHeightQuery::Create(
            Size, Span<const TerrainHeightQueryComponent>(components, count));
    }

    // 정점을 가진 component(닫힌 범위)가 있는가.
    bool Covers(double x, double y) const noexcept {
        for (usize index = 0; index < count; ++index) {
            const double baseX = cells[index].x * Size;
            const double baseY = cells[index].y * Size;
            if (x >= baseX && x <= baseX + Size && y >= baseY && y <= baseY + Size) {
                return true;
            }
        }

        return false;
    }

    IntVec2 cells[MaxComponents];
    uint16 heights[MaxComponents][VertexCount] = {};
    uint8 holes[MaxComponents][QuadCount] = {};
    TerrainHeightQueryComponent components[MaxComponents];
    usize count = 0;
};

double LocalHeight(uint16 height) noexcept {
    return static_cast<double>(TerrainHeightCodec::ToLocalHeight(height));
}

// 무게중심을 넓이 비로 구하는 참조 보간이다(구현의 풀어 쓴 식과 다른 길).
double ReferenceHeightAt(double x, double y, uint32 seed) noexcept {
    const int32 qx = static_cast<int32>(math::Floor(x));
    const int32 qy = static_cast<int32>(math::Floor(y));
    const double fx = x - qx;
    const double fy = y - qy;
    const double h0 = LocalHeight(QueryHeight(qx, qy, seed));
    const double h1 = LocalHeight(QueryHeight(qx + 1, qy, seed));
    const double h2 = LocalHeight(QueryHeight(qx, qy + 1, seed));
    const double h3 = LocalHeight(QueryHeight(qx + 1, qy + 1, seed));
    // 삼각형 (ax, ay)·(bx, by)·(cx, cy)에서 점의 무게.
    auto bary = [fx, fy](double ax, double ay, double bx, double by, double cx, double cy,
                         double& wa, double& wb, double& wc) noexcept {
        const double area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
        wb = ((fx - ax) * (cy - ay) - (cx - ax) * (fy - ay)) / area;
        wc = ((bx - ax) * (fy - ay) - (fx - ax) * (by - ay)) / area;
        wa = 1.0 - wb - wc;
    };

    double wa = 0.0;
    double wb = 0.0;
    double wc = 0.0;
    if (fx < fy) {
        bary(0.0, 0.0, 1.0, 1.0, 0.0, 1.0, wa, wb, wc);
        return h0 * wa + h3 * wb + h2 * wc;
    }

    bary(0.0, 0.0, 1.0, 0.0, 1.0, 1.0, wa, wb, wc);
    return h0 * wa + h1 * wb + h3 * wc;
}

struct ReferenceHit {
    bool hit = false;
    double t = 0.0;
    Vec3d normal;
    IntVec2 quad;
};

// 모든 component·칸·삼각형을 Core Raycast(Ray, Triangle)로 보는 무차별 참조다(scale 공간).
ReferenceHit ReferenceRayCast(const QueryFixture& fixture, const Vec3d& origin,
                              const Vec3d& direction, double maxDistance, const Vec3d& scale,
                              uint32 seed) noexcept {
    ReferenceHit best;
    const Vec3d scaledDirection = direction * scale;
    const double length = scaledDirection.Length();
    const Ray<double> ray(origin * scale, scaledDirection / length);
    for (usize index = 0; index < fixture.count; ++index) {
        const IntVec2 base(fixture.cells[index].x * Size, fixture.cells[index].y * Size);
        for (int32 qy = 0; qy < Size; ++qy) {
            for (int32 qx = 0; qx < Size; ++qx) {
                if (!fixture.components[index].holes.IsEmpty() &&
                    fixture.holes[index][static_cast<usize>(qy * Size + qx)] != 0) {
                    continue;
                }

                const int32 x = base.x + qx;
                const int32 y = base.y + qy;
                auto point = [&](int32 px, int32 py) noexcept {
                    return Vec3d(px, py, LocalHeight(QueryHeight(px, py, seed))) * scale;
                };

                const Triangle<double> triangles[2] = {
                    Triangle<double>(point(x, y), point(x + 1, y), point(x + 1, y + 1)),
                    Triangle<double>(point(x, y), point(x + 1, y + 1), point(x, y + 1))};
                for (const Triangle<double>& triangle : triangles) {
                    const RayHit<double> hit = Raycast(ray, triangle, maxDistance * length);
                    if (hit.IsHit() && (!best.hit || hit.distance / length < best.t)) {
                        best.hit = true;
                        best.t = hit.distance / length;
                        best.normal = hit.normal;
                        best.quad = IntVec2(x, y);
                    }
                }
            }
        }
    }

    return best;
}

bool Near(double left, double right, double tolerance) noexcept {
    return math::Abs(left - right) <= tolerance * math::Max(1.0, math::Abs(right));
}

bool NearVector(const Vec3d& left, const Vec3d& right, double tolerance) noexcept {
    return Near(left.x, right.x, tolerance) && Near(left.y, right.y, tolerance) &&
           Near(left.z, right.z, tolerance);
}

} // namespace

// 칸 색인: 행 우선 순서, 칸 찾기(음수 칸), 입력 오류.
TEST(Terrain_ComponentGrid) {
    const IntVec2 bases[] = {IntVec2(Size, 0), IntVec2(-Size, Size), IntVec2(0, 0),
                             IntVec2(0, -Size)};
    auto grid = TerrainComponentGrid::Create(Size, bases);
    REQUIRE(grid);
    REQUIRE(grid.Value().Size() == 4);
    const Span<const int32> order = grid.Value().RowMajorOrder();
    CHECK(order[0] == 3 && order[1] == 2 && order[2] == 0 && order[3] == 1);
    CHECK(grid.Value().Find(1, 0) == 0);
    CHECK(grid.Value().Find(-1, 1) == 1);
    CHECK(grid.Value().Find(0, -1) == 3);
    CHECK(grid.Value().Find(1, 1) == -1);
    CHECK(grid.Value().SectionBase(1) == IntVec2(-Size, Size));

    auto expectInvalid = [](const Result<TerrainComponentGrid>& created) {
        CHECK(!created && created.Error() == ErrorCode::InvalidArgument);
    };
    const IntVec2 notMultiple[] = {IntVec2(3, 0)};
    expectInvalid(TerrainComponentGrid::Create(Size, notMultiple));
    const IntVec2 duplicate[] = {IntVec2(0, 0), IntVec2(Size, 0), IntVec2(0, 0)};
    expectInvalid(TerrainComponentGrid::Create(Size, duplicate));
    const IntVec2 overflow[] = {IntVec2(NumericLimits<int32>::Max() / Size * Size, 0)};
    expectInvalid(TerrainComponentGrid::Create(Size, overflow));
    expectInvalid(TerrainComponentGrid::Create(8, Span<const IntVec2>()));
    TerrainComponentGrid empty;
    CHECK(empty.Find(0, 0) == -1);
}

// 정수 정점 높이: 덮인 정점은 모두 값(지형 오른쪽·아래 끝 선, 모서리만 닿는 이웃 포함), 빈 곳은
// 비움.
TEST(Terrain_HeightQuerySampleHeight) {
    constexpr uint32 Seed = 11;
    const IntVec2 cells[] = {IntVec2(-1, -1), IntVec2(0, 0), IntVec2(2, 0), IntVec2(1, 1)};
    QueryFixture fixture(cells, Seed);
    auto query = fixture.Create();
    REQUIRE(query);
    for (int32 y = -2 * Size - 1; y <= 3 * Size + 1; ++y) {
        for (int32 x = -2 * Size - 1; x <= 4 * Size + 1; ++x) {
            const Optional<float> height = query.Value().SampleHeight(x, y);
            CHECK(height.HasValue() == fixture.Covers(x, y));
            if (height) {
                CHECK(height.Value() == TerrainHeightCodec::ToLocalHeight(QueryHeight(x, y, Seed)));
            }
        }
    }
}

// 삼각형 보간: 참조 보간과 무작위 비교(대각선·칸 경계·끝 선 포함), 평면 재현, 대각선 쪽 고르기.
TEST(Terrain_HeightQueryInterpolation) {
    constexpr uint32 Seed = 23;
    constexpr int32 Samples = 20000;
    const IntVec2 cells[] = {IntVec2(-1, 0), IntVec2(0, 0), IntVec2(1, 1), IntVec2(0, -2)};
    QueryFixture fixture(cells, Seed);
    auto query = fixture.Create();
    REQUIRE(query);
    QueryTestRandom random;
    for (int32 sample = 0; sample < Samples; ++sample) {
        double x = random.Uniform(-2.0 * Size, 3.0 * Size);
        double y = random.Uniform(-3.0 * Size, 3.0 * Size);
        switch (sample % 4) {
        case 1:
            y = math::Floor(y) + (x - math::Floor(x)); // 대각선 위(fx = fy)
            break;
        case 2:
            x = math::Floor(x); // 칸 경계 열
            break;
        case 3:
            x = math::Floor(x);
            y = math::Floor(y); // 정점
            break;
        default:
            break;
        }

        const Optional<double> height = query.Value().SampleHeightAt(x, y);
        REQUIRE(height.HasValue() == fixture.Covers(x, y));
        if (height) {
            CHECK(Near(height.Value(), ReferenceHeightAt(x, y, Seed), Tolerance));
        }
    }

    // 지형 오른쪽 끝 선(x = 2 · Size — 칸 (1, 1)의 오른쪽)과 아래 끝 선은 그 선을 가진 component가
    // 답한다.
    CHECK(query.Value().SampleHeightAt(2.0 * Size, 1.5 * Size).HasValue());
    CHECK(query.Value().SampleHeightAt(1.5 * Size, 2.0 * Size).HasValue());
    CHECK(!query.Value().SampleHeightAt(2.0 * Size + 1e-9, 1.5 * Size).HasValue());

    // 평면 높이(h = 32768 + 3x + 5y)는 어디서나 그대로이고, 법선은 scale 공간 평면 법선이다.
    const IntVec2 planeCells[] = {IntVec2(0, 0)};
    QueryFixture plane(planeCells, Seed);
    for (int32 y = 0; y < Side; ++y) {
        for (int32 x = 0; x < Side; ++x) {
            plane.heights[0][static_cast<usize>(y * Side + x)] =
                static_cast<uint16>(TerrainHeightCodec::DefaultHeight + 3 * x + 5 * y);
        }
    }

    auto planeQuery = plane.Create();
    REQUIRE(planeQuery);
    const Vec3d scale(100.0, 50.0, 200.0);
    const Vec3d expectedNormal =
        Vec3d(-3.0 / 128.0 * scale.z / scale.x, -5.0 / 128.0 * scale.z / scale.y, 1.0)
            .TryNormalize()
            .Value();
    for (int32 sample = 0; sample < Samples / 10; ++sample) {
        const double x = random.Uniform(0.0, Size);
        const double y = random.Uniform(0.0, Size);
        const Optional<double> height = planeQuery.Value().SampleHeightAt(x, y);
        REQUIRE(height);
        CHECK(Near(height.Value(), (3.0 * x + 5.0 * y) / 128.0, Tolerance));
        const Optional<Vec3d> normal = planeQuery.Value().SampleNormalAt(x, y, scale);
        REQUIRE(normal);
        CHECK(NearVector(normal.Value(), expectedNormal, Tolerance));
    }

    // 대각선 쪽: P2만 높인 칸에서 fx < fy인 점만 값이 바뀐다.
    plane.heights[0][static_cast<usize>(1 * Side + 0)] += 128; // 정점 (0, 1)
    auto raised = plane.Create();
    REQUIRE(raised);
    CHECK(Near(raised.Value().SampleHeightAt(0.25, 0.75).Value(),
               (3.0 * 0.25 + 5.0 * 0.75) / 128.0 + (0.75 - 0.25), Tolerance));
    CHECK(Near(raised.Value().SampleHeightAt(0.75, 0.25).Value(), (3.0 * 0.75 + 5.0 * 0.25) / 128.0,
               Tolerance));
    // 위쪽 삼각형(P0·P3·P2)의 법선만 P2를 높인 만큼 기운다(x 성분이 아래 삼각형보다 크다).
    const Vec3d upper = raised.Value().SampleNormalAt(0.25, 0.75, Vec3d(1.0, 1.0, 1.0)).Value();
    const Vec3d lower = raised.Value().SampleNormalAt(0.75, 0.25, Vec3d(1.0, 1.0, 1.0)).Value();
    CHECK(upper.x > lower.x && upper.z > 0.0 && lower.z > 0.0);
}

// RayCast를 무차별 참조(Core Raycast로 모든 삼각형)와 무작위 비교한다: 구멍·빈 칸·음수 칸, 위에서
// 비스듬히·거의 수평·수직·아래에서 위로(양면), 짧은 maxDistance, 음수 scale.
TEST(Terrain_HeightQueryRayCastMatchesBruteForce) {
    constexpr uint32 Seed = 37;
    constexpr int32 Trials = 6;
    constexpr int32 RaysPerTrial = 600;
    QueryTestRandom random;
    for (int32 trial = 0; trial < Trials; ++trial) {
        IntVec2 cells[MaxComponents];
        usize count = 0;
        for (int32 y = -2; y < 2; ++y) {
            for (int32 x = -2; x < 2; ++x) {
                if (random.Next() % 3 != 0) {
                    cells[count] = IntVec2(x, y);
                    ++count;
                }
            }
        }

        QueryFixture fixture(Span<const IntVec2>(cells, count), Seed + static_cast<uint32>(trial));
        fixture.AddHoles(random);
        auto query = fixture.Create();
        REQUIRE(query);
        const uint32 seed = Seed + static_cast<uint32>(trial);
        const Vec3d scale(trial % 3 == 2 ? -100.0 : 100.0, trial % 2 == 0 ? 100.0 : 37.5,
                          trial % 4 == 3 ? -80.0 : 100.0);
        usize hits = 0;
        for (int32 ray = 0; ray < RaysPerTrial; ++ray) {
            const Vec3d target(random.Uniform(-2.5 * Size, 2.5 * Size),
                               random.Uniform(-2.5 * Size, 2.5 * Size),
                               random.Uniform(-20.0, 20.0));
            Vec3d direction;
            switch (ray % 4) {
            case 0: // 위에서 비스듬히
                direction = Vec3d(random.Uniform(-1.0, 1.0), random.Uniform(-1.0, 1.0), -1.0);
                break;
            case 1: // 거의 수평
                direction = Vec3d(random.Uniform(-1.0, 1.0), random.Uniform(-1.0, 1.0),
                                  random.Uniform(-0.02, 0.02));
                break;
            case 2: // 수직
                direction = Vec3d(0.0, 0.0, random.Next() % 2 == 0 ? -1.0 : 1.0);
                break;
            default: // 아래에서 위로
                direction = Vec3d(random.Uniform(-1.0, 1.0), random.Uniform(-1.0, 1.0), 1.0);
                break;
            }

            const double back = random.Uniform(5.0, 40.0);
            const Vec3d origin = target - direction * back;
            const double maxDistance =
                ray % 5 == 0 ? back * 0.5 : (ray % 7 == 0 ? Infinity : 4 * back);
            const ReferenceHit expected =
                ReferenceRayCast(fixture, origin, direction, maxDistance, scale, seed);
            const Optional<TerrainRayHit> actual =
                query.Value().RayCast(origin, direction, maxDistance, scale);
            REQUIRE(actual.HasValue() == expected.hit);
            if (!actual) {
                continue;
            }

            ++hits;
            CHECK(Near(actual->distance, expected.t, Tolerance));
            CHECK(actual->quad == expected.quad);
            CHECK(NearVector(actual->normal, expected.normal, 1e-7));
            CHECK(NearVector(actual->position, origin + direction * expected.t, 1e-7));
            const IntVec2 base =
                fixture.components[static_cast<usize>(actual->component)].sectionBase;
            CHECK(actual->quad.x >= base.x && actual->quad.x < base.x + Size);
            CHECK(actual->quad.y >= base.y && actual->quad.y < base.y + Size);
        }

        CHECK(hits > RaysPerTrial / 8);
    }
}

// 만든 경우: 네 component가 만나는 정점에 수직 ray, 구멍 지나기, 평평한 면에 평행한 ray(놓침),
// 아래에서 맞히면 법선이 아래, 짧은 maxDistance, 지형 밖에서 들어오는 ray, RefreshBounds.
TEST(Terrain_HeightQueryRayCastCases) {
    const IntVec2 cells[] = {IntVec2(-1, -1), IntVec2(0, -1), IntVec2(-1, 0), IntVec2(0, 0)};
    QueryFixture fixture(cells, 5);
    for (usize index = 0; index < fixture.count; ++index) {
        for (uint16& height : fixture.heights[index]) {
            height = TerrainHeightCodec::DefaultHeight; // 평평한 0 cm
        }
    }

    auto query = fixture.Create();
    REQUIRE(query);
    const Vec3d unit(1.0, 1.0, 1.0);
    auto down = query.Value().RayCast(Vec3d(0.0, 0.0, 10.0), Vec3d(0.0, 0.0, -1.0), 100.0, unit);
    REQUIRE(down);
    CHECK(Near(down->distance, 10.0, Tolerance));
    CHECK(down->normal == Vec3d(0.0, 0.0, 1.0));

    auto up = query.Value().RayCast(Vec3d(2.5, 1.5, -4.0), Vec3d(0.0, 0.0, 2.0), 100.0, unit);
    REQUIRE(up);
    CHECK(Near(up->distance, 2.0, Tolerance)); // 매개변수 t(방향 길이 2)
    CHECK(up->normal == Vec3d(0.0, 0.0, -1.0));
    CHECK(up->quad == IntVec2(2, 1));

    CHECK(!query.Value().RayCast(Vec3d(2.5, 1.5, 10.0), Vec3d(0.0, 0.0, -1.0), 9.0, unit));
    CHECK(!query.Value().RayCast(Vec3d(-20.0, 0.5, 0.0), Vec3d(1.0, 0.0, 0.0), Infinity, unit));

    // 지형 밖에서 비스듬히 들어온다.
    auto entering =
        query.Value().RayCast(Vec3d(-20.0, 0.5, 20.0), Vec3d(1.0, 0.0, -1.0), Infinity, unit);
    REQUIRE(entering);
    CHECK(Near(entering->position.x, 0.0, Tolerance));
    CHECK(entering->quad == IntVec2(0, 0) || entering->quad == IntVec2(-1, 0));

    // 구멍 칸 (0, 0)은 지나간다(평평한 지형이라 그 아래에 맞을 것이 없다). 옆 칸은 맞는다.
    fixture.holes[3][0] = 1;
    fixture.components[3].holes = Span<const uint8>(fixture.holes[3], QuadCount);
    auto holed = fixture.Create();
    REQUIRE(holed);
    CHECK(!holed.Value().RayCast(Vec3d(0.5, 0.5, 5.0), Vec3d(0.0, 0.0, -1.0), 100.0, unit));
    auto beside = holed.Value().RayCast(Vec3d(1.5, 0.5, 5.0), Vec3d(0.0, 0.0, -1.0), 100.0, unit);
    REQUIRE(beside);
    CHECK(beside->quad == IntVec2(1, 0));
    // 구멍 칸도 높이 보간 값은 있다(UE GetHeightAt과 같다).
    CHECK(holed.Value().SampleHeightAt(0.5, 0.5).HasValue());

    // 높이를 범위 밖으로 올리고 RefreshBounds를 부르면 새 높이에서 맞는다.
    for (uint16& height : fixture.heights[3]) {
        height = TerrainHeightCodec::FromLocalHeight(50.0f);
    }

    query.Value().RefreshBounds(3);
    auto raised = query.Value().RayCast(Vec3d(3.5, 3.5, 100.0), Vec3d(0.0, 0.0, -1.0), 200.0, unit);
    REQUIRE(raised);
    CHECK(Near(raised->distance, 50.0, Tolerance));
    CHECK(raised->component == 3);
}

// 입력 오류는 InvalidArgument다.
TEST(Terrain_HeightQueryRejectInvalidArguments) {
    const IntVec2 cells[] = {IntVec2(0, 0), IntVec2(1, 0)};
    QueryFixture fixture(cells, 3);
    auto expectInvalid = [](const Result<TerrainHeightQuery>& created) {
        CHECK(!created && created.Error() == ErrorCode::InvalidArgument);
    };

    TerrainHeightQueryComponent components[2] = {fixture.components[0], fixture.components[1]};
    expectInvalid(TerrainHeightQuery::Create(8, components));
    expectInvalid(TerrainHeightQuery::Create(15, components)); // 높이 길이가 다름
    components[1].heights = Span<const uint16>(fixture.heights[1], VertexCount - 1);
    expectInvalid(TerrainHeightQuery::Create(Size, components));
    components[1] = fixture.components[1];
    components[1].holes = Span<const uint8>(fixture.holes[1], QuadCount - 1);
    expectInvalid(TerrainHeightQuery::Create(Size, components));
    components[1] = fixture.components[1];
    components[1].sectionBase = IntVec2(3, 0);
    expectInvalid(TerrainHeightQuery::Create(Size, components));
    components[1].sectionBase = IntVec2(0, 0);
    expectInvalid(TerrainHeightQuery::Create(Size, components));
    components[1].sectionBase = IntVec2(NumericLimits<int32>::Max() / Size * Size, 0);
    expectInvalid(TerrainHeightQuery::Create(Size, components));

    auto empty = TerrainHeightQuery::Create(Size, Span<const TerrainHeightQueryComponent>());
    REQUIRE(empty);
    CHECK(!empty.Value().SampleHeightAt(0.0, 0.0));
    CHECK(!empty.Value().RayCast(Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 0.0, -1.0), 10.0,
                                 Vec3d(1.0, 1.0, 1.0)));
}

} // namespace rocks::test::terrain_height_query_tests_file
