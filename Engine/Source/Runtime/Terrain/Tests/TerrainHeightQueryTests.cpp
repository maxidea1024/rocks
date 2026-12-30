// 지형 높이 질의 시험(Docs/Design/Terrain 12.1절 "질의", 4.4절 TN1f 세부).
#include <Base/InitializerList.h>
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

// 지형 정점 (x, y)의 scale 공간 점이다.
Vec3d ScaledVertex(int32 x, int32 y, const Vec3d& scale, uint32 seed) noexcept {
    return Vec3d(x, y, LocalHeight(QueryHeight(x, y, seed))) * scale;
}

// Chaos GetHeightNormalAt 식의 참조 법선이다: fx < fy이면 cross(P3 − P0, P2 − P0), 아니면
// cross(P1 − P0, P3 − P0)를 정규화한다.
Vec3d ReferenceNormalAt(double x, double y, const Vec3d& scale, uint32 seed) noexcept {
    const int32 qx = static_cast<int32>(math::Floor(x));
    const int32 qy = static_cast<int32>(math::Floor(y));
    const Vec3d p0 = ScaledVertex(qx, qy, scale, seed);
    const Vec3d p1 = ScaledVertex(qx + 1, qy, scale, seed);
    const Vec3d p2 = ScaledVertex(qx, qy + 1, scale, seed);
    const Vec3d p3 = ScaledVertex(qx + 1, qy + 1, scale, seed);
    const Vec3d normal = x - qx < y - qy ? Cross(p3 - p0, p2 - p0) : Cross(p1 - p0, p3 - p0);
    return normal.TryNormalize().Value();
}

// 큰 component(CSQ 31)다. component마다 4×4 칸 블록이 8×8이고 마지막 블록은 3칸이라, 바깥 DDA가
// 블록 여러 개를 지나고 꽉 찬 블록 뒤에 덜 찬 블록이 온다.
constexpr int32 LargeSize = 31;
constexpr int32 LargeSide = LargeSize + 1;
constexpr usize LargeVertexCount = static_cast<usize>(LargeSide) * LargeSide;
constexpr usize LargeQuadCount = static_cast<usize>(LargeSize) * LargeSize;
constexpr int32 LargeComponentCount = 3;
constexpr int32 LargeHoledComponent = 1;

// L자로 놓은 큰 component 셋(칸 (1, 1)은 비었다)과 구멍 없는 같은 묶음이다. 구멍은 둘째
// component에만 둔다.
struct LargeQueryFixture {
    LargeQueryFixture(uint32 seed, QueryTestRandom& random) noexcept {
        const IntVec2 cells[LargeComponentCount] = {IntVec2(0, 0), IntVec2(1, 0), IntVec2(0, 1)};
        for (int32 index = 0; index < LargeComponentCount; ++index) {
            const IntVec2 base(cells[index].x * LargeSize, cells[index].y * LargeSize);
            for (int32 y = 0; y < LargeSide; ++y) {
                for (int32 x = 0; x < LargeSide; ++x) {
                    heights[index][static_cast<usize>(y * LargeSide + x)] =
                        QueryHeight(base.x + x, base.y + y, seed);
                }
            }

            solid[index].sectionBase = base;
            solid[index].heights = Span<const uint16>(heights[index], LargeVertexCount);
            holed[index] = solid[index];
        }

        for (uint8& hole : holes) {
            hole = random.Next() % 8 == 0 ? 1 : 0;
        }

        holed[LargeHoledComponent].holes = Span<const uint8>(holes, LargeQuadCount);
    }

    uint16 heights[LargeComponentCount][LargeVertexCount] = {};
    uint8 holes[LargeQuadCount] = {};
    TerrainHeightQueryComponent solid[LargeComponentCount];
    TerrainHeightQueryComponent holed[LargeComponentCount];
};

// Chaos처럼 허용 오차 1e-8로 이음매를 덮는 양면 삼각형 시험이다(Möller–Trumbore 꼴 — 구현이 옮긴
// Chaos 식과 다른 길로 같은 양을 구한다). dir은 단위 벡터, time은 거리다.
bool ToleranceRayTriangle(const Vec3d& start, const Vec3d& dir, double length, const Vec3d& a,
                          const Vec3d& b, const Vec3d& c, double& time) noexcept {
    constexpr double ParallelTolerance = 1e-8;
    constexpr double BaryTolerance = 1e-8;
    const Vec3d edge1 = b - a;
    const Vec3d edge2 = c - a;
    const Vec3d along = Cross(dir, edge2);
    const double determinant = Dot(edge1, along);
    if (math::Abs(determinant) < ParallelTolerance) {
        return false;
    }

    const Vec3d offset = start - a;
    const double u = Dot(offset, along) / determinant;
    const Vec3d across = Cross(offset, edge1);
    const double v = Dot(dir, across) / determinant;
    if (u < -BaryTolerance || v < -BaryTolerance || u + v > 1.0 + BaryTolerance) {
        return false;
    }

    const double hitTime = Dot(edge2, across) / determinant;
    if (hitTime < 0.0 || hitTime > length) {
        return false;
    }

    time = hitTime;
    return true;
}

// 모든 component·칸·삼각형을 허용 오차 시험으로 보는 무차별 참조다(크기 상관없음, t만).
ReferenceHit ToleranceReferenceRayCast(Span<const TerrainHeightQueryComponent> components,
                                       int32 size, const Vec3d& origin, const Vec3d& direction,
                                       double maxDistance, const Vec3d& scale,
                                       uint32 seed) noexcept {
    ReferenceHit best;
    const Vec3d scaledDirection = direction * scale;
    const double length = scaledDirection.Length();
    const Vec3d unit = scaledDirection / length;
    const Vec3d start = origin * scale;
    for (const TerrainHeightQueryComponent& component : components) {
        for (int32 qy = 0; qy < size; ++qy) {
            for (int32 qx = 0; qx < size; ++qx) {
                if (!component.holes.IsEmpty() &&
                    component.holes[static_cast<usize>(qy * size + qx)] != 0) {
                    continue;
                }

                const int32 x = component.sectionBase.x + qx;
                const int32 y = component.sectionBase.y + qy;
                const Vec3d p0 = ScaledVertex(x, y, scale, seed);
                const Vec3d p1 = ScaledVertex(x + 1, y, scale, seed);
                const Vec3d p2 = ScaledVertex(x, y + 1, scale, seed);
                const Vec3d p3 = ScaledVertex(x + 1, y + 1, scale, seed);
                const Vec3d triangles[2][3] = {{p0, p1, p3}, {p0, p3, p2}};
                for (const auto& triangle : triangles) {
                    double time = 0.0;
                    if (ToleranceRayTriangle(start, unit, maxDistance * length, triangle[0],
                                             triangle[1], triangle[2], time) &&
                        (!best.hit || time / length < best.t)) {
                        best.hit = true;
                        best.t = time / length;
                        best.quad = IntVec2(x, y);
                    }
                }
            }
        }
    }

    return best;
}

// normal이 칸 quad의 두 삼각형 가운데 하나의 scale 공간 단위 법선(ray 쪽으로 뒤집음)과 같은가.
bool MatchesQuadNormal(const Vec3d& normal, IntVec2 quad, const Vec3d& scaledDirection,
                       const Vec3d& scale, uint32 seed) noexcept {
    const Vec3d p0 = ScaledVertex(quad.x, quad.y, scale, seed);
    const Vec3d p1 = ScaledVertex(quad.x + 1, quad.y, scale, seed);
    const Vec3d p2 = ScaledVertex(quad.x, quad.y + 1, scale, seed);
    const Vec3d p3 = ScaledVertex(quad.x + 1, quad.y + 1, scale, seed);
    const Vec3d faces[2] = {Cross(p1 - p0, p3 - p0), Cross(p3 - p0, p2 - p0)};
    for (const Vec3d& face : faces) {
        Vec3d expected = face.TryNormalize().Value();
        if (Dot(expected, scaledDirection) > 0.0) {
            expected = -expected;
        }

        if (NearVector(normal, expected, 1e-7)) {
            return true;
        }
    }

    return false;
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
    // Solid면 구멍 칸도 막는다. 다른 칸의 답은 같다.
    for (const double x : {0.5, 1.5}) {
        const Vec3d above(x, 0.5, 5.0);
        const Vec3d down(0.0, 0.0, -1.0);
        const auto plain = query.Value().RayCast(above, down, 100.0, unit);
        const auto solid = holed.Value().RayCast(above, down, 100.0, unit, TerrainRayHoles::Solid);
        REQUIRE(plain && solid);
        CHECK(solid->quad == plain->quad && solid->component == plain->component);
        CHECK(solid->distance == plain->distance);
    }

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

// 법선을 무작위 지형에서 Chaos 식 참조와 비교한다(대각선 위 점 포함). 음수 scale도 본다: 법선 z의
// 부호는 scale.x · scale.y의 부호이고 scale.z와 상관없다(4.4절).
TEST(Terrain_HeightQueryNormalMatchesReference) {
    constexpr uint32 Seed = 41;
    constexpr int32 SamplesPerScale = 2000;
    const IntVec2 cells[] = {IntVec2(0, 0), IntVec2(1, 0)};
    QueryFixture fixture(cells, Seed);
    auto query = fixture.Create();
    REQUIRE(query);
    const Vec3d scales[] = {Vec3d(100.0, 100.0, 100.0), Vec3d(-100.0, 100.0, 100.0),
                            Vec3d(100.0, -50.0, 100.0), Vec3d(100.0, 100.0, -80.0),
                            Vec3d(-100.0, -37.5, -200.0)};
    QueryTestRandom random;
    for (const Vec3d& scale : scales) {
        const double upward = scale.x * scale.y > 0.0 ? 1.0 : -1.0;
        for (int32 sample = 0; sample < SamplesPerScale; ++sample) {
            const double x = random.Uniform(0.0, 2.0 * Size);
            double y = random.Uniform(0.0, Size);
            if (sample % 3 == 1) {
                y = math::Floor(y) + (x - math::Floor(x)); // 대각선 위(fx = fy)
            }

            const Optional<Vec3d> normal = query.Value().SampleNormalAt(x, y, scale);
            REQUIRE(normal);
            CHECK(NearVector(normal.Value(), ReferenceNormalAt(x, y, scale, Seed), Tolerance));
            CHECK(normal->z * upward > 0.0);
        }
    }
}

// 큰 component(CSQ 31)에서 RayCast를 허용 오차 무차별 참조와 비교한다: 지형을 가로지르는 긴
// ray(바깥 DDA가 블록 여러 개와 덜 찬 마지막 블록을 지난다 — 구멍 있음), xy에서 축에 평행하게 정수
// 선 위를 가는 ray, 정점을 정확히 지나는 대각선 ray(칸 경계를 x·y 동시에 넘는다). 선 위 ray는 구멍
// 없는 묶음에서 본다(구멍 칸과 아닌 칸의 경계선 위 맞음은 어느 칸을 보느냐에 달렸다). 같은 t의
// 삼각형이 여럿이면 어느 것이든 되므로 t·위치와, 맞은 칸이 위치를 덮는지, 법선이 그 칸 삼각형
// 하나의 것인지 본다.
TEST(Terrain_HeightQueryRayCastLargeComponents) {
    constexpr uint32 Seed = 53;
    constexpr int32 Rays = 1600;
    constexpr int32 RayKinds = 4;
    constexpr double Extent = 2.0 * LargeSize;
    constexpr double Outside = 3.0;
    constexpr double QuadSlack = 1e-7;
    QueryTestRandom random;
    LargeQueryFixture fixture(Seed, random);
    const Span<const TerrainHeightQueryComponent> holed(fixture.holed, LargeComponentCount);
    const Span<const TerrainHeightQueryComponent> solid(fixture.solid, LargeComponentCount);
    auto holedQuery = TerrainHeightQuery::Create(LargeSize, holed);
    auto solidQuery = TerrainHeightQuery::Create(LargeSize, solid);
    REQUIRE(holedQuery);
    REQUIRE(solidQuery);
    usize hits = 0;
    for (int32 ray = 0; ray < Rays; ++ray) {
        const Vec3d scale = ray % 3 == 0   ? Vec3d(100.0, 100.0, 100.0)
                            : ray % 3 == 1 ? Vec3d(-100.0, 37.5, 100.0)
                                           : Vec3d(100.0, 100.0, -80.0);
        const double forward = random.Next() % 2 == 0 ? 1.0 : -1.0;
        const double sideways = random.Next() % 2 == 0 ? 1.0 : -1.0;
        const double line = math::Floor(random.Uniform(0.0, Extent + 1.0));
        const double z = random.Uniform(-20.0, 20.0);
        Vec3d origin;
        Vec3d direction;
        switch (ray % RayKinds) {
        case 0: // 지형을 가로지르는 긴 거의 수평 ray
            origin =
                Vec3d(forward > 0.0 ? -Outside : Extent + Outside, random.Uniform(0.0, Extent), z);
            direction = Vec3d(forward, random.Uniform(-0.5, 0.5), random.Uniform(-0.05, 0.05));
            break;
        case 1: // y가 정수인 선 위를 x 방향으로
            origin = Vec3d(forward > 0.0 ? -Outside : Extent + Outside, line, z);
            direction = Vec3d(forward, 0.0, random.Uniform(-0.1, 0.1));
            break;
        case 2: // x가 정수인 선 위를 y 방향으로
            origin = Vec3d(line, forward > 0.0 ? -Outside : Extent + Outside, z);
            direction = Vec3d(0.0, forward, random.Uniform(-0.1, 0.1));
            break;
        default: // 정점에서 출발해 정점을 지나는 대각선
            origin = Vec3d(line, math::Floor(random.Uniform(0.0, Extent + 1.0)), 20.0);
            direction = Vec3d(forward, sideways, -random.Uniform(0.05, 0.5));
            break;
        }

        const double maxDistance = ray % 5 == 0 ? random.Uniform(1.0, 40.0) : Infinity;
        const Span<const TerrainHeightQueryComponent> components =
            ray % RayKinds == 0 ? holed : solid;
        const TerrainHeightQuery& query =
            ray % RayKinds == 0 ? holedQuery.Value() : solidQuery.Value();
        const ReferenceHit expected = ToleranceReferenceRayCast(
            components, LargeSize, origin, direction, maxDistance, scale, Seed);
        const Optional<TerrainRayHit> actual = query.RayCast(origin, direction, maxDistance, scale);
        REQUIRE(actual.HasValue() == expected.hit);
        if (!actual) {
            continue;
        }

        ++hits;
        CHECK(Near(actual->distance, expected.t, Tolerance));
        const Vec3d position = origin + direction * actual->distance;
        CHECK(NearVector(actual->position, position, 1e-7));
        CHECK(position.x >= actual->quad.x - QuadSlack &&
              position.x <= actual->quad.x + 1 + QuadSlack);
        CHECK(position.y >= actual->quad.y - QuadSlack &&
              position.y <= actual->quad.y + 1 + QuadSlack);
        CHECK(MatchesQuadNormal(actual->normal, actual->quad, direction * scale, scale, Seed));
        const IntVec2 base = components[static_cast<usize>(actual->component)].sectionBase;
        CHECK(actual->quad.x >= base.x && actual->quad.x < base.x + LargeSize);
        CHECK(actual->quad.y >= base.y && actual->quad.y < base.y + LargeSize);
    }

    CHECK(hits > Rays / 4);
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
