#include "SectionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SystemAllocator.h>
#include <ProceduralMesh/SliceCap.h>
#include <TestSupport/Test.h>

// 자른 면의 어려운 모양이다(Docs/Design/DynamicMesh 3.5·3.7절): 한 점에서 만나는 윤곽, 바깥 윤곽에
// 닿은 구멍, 겹친 다각형, 허용 거리보다 짧은 선. 넓이만 재면 서로 지워지는 잘못을 놓치므로 점마다
// 몇 번 덮였는지도 본다.
using namespace rocks;
namespace slice_cap_topology_tests_file {
namespace {

using procedural_mesh_test::FrontsMatchNormals;
using procedural_mesh_test::TriangleArea;

const Plane<double> Ground(Vec3d(0.0, 0.0, 1.0), 0.0);
constexpr float CellSize = 20.0f;

// 평면 위의 자리를 돌려 float로 옮긴다. 같은 점은 늘 같은 값이 된다.
class Placement {
public:
    explicit Placement(double angle) noexcept : cosine_(math::Cos(angle)), sine_(math::Sin(angle)) {
    }

    Vec3 operator()(const Vec2& point) const noexcept {
        const double x = point.x;
        const double y = point.y;
        return Vec3(static_cast<float>(x * cosine_ - y * sine_),
                    static_cast<float>(x * sine_ + y * cosine_), 0.0f);
    }

private:
    double cosine_;
    double sine_;
};

class SmallRandom {
public:
    explicit SmallRandom(uint64 seed) noexcept : state_(seed) {
    }

    usize Below(usize limit) noexcept {
        state_ = state_ * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<usize>((state_ >> 33) % limit);
    }

private:
    uint64 state_;
};

struct Shape {
    explicit Shape(Allocator& allocator) noexcept : edges(allocator) {
    }

    // points를 차례로 잇는 닫힌 줄이다. 구멍은 거꾸로 돈다.
    bool AddRing(Span<const Vec2> points, bool hole, const Placement& place) noexcept {
        for (usize index = 0; index < points.Size(); ++index) {
            const Vec3 from = place(points[index]);
            const Vec3 to = place(points[(index + 1) % points.Size()]);
            if (!edges.TryPushBack(hole ? SectionSliceEdge{to, from}
                                        : SectionSliceEdge{from, to})) {
                return false;
            }
        }

        return true;
    }

    bool AddSquare(float half, bool hole, const Vec2& center = Vec2()) noexcept {
        const Vec2 points[] = {center + Vec2(-half, -half), center + Vec2(half, -half),
                               center + Vec2(half, half), center + Vec2(-half, half)};
        return AddRing(Span<const Vec2>(points), hole, Placement(0.0));
    }

    void Shuffle(SmallRandom& random) noexcept {
        for (usize index = edges.Size(); index-- > 1;) {
            const usize other = random.Below(index + 1);
            const SectionSliceEdge edge = edges[index];
            edges[index] = edges[other];
            edges[other] = edge;
        }
    }

    void Reverse() noexcept {
        for (SectionSliceEdge& edge : edges) {
            edge = SectionSliceEdge{edge.end, edge.start};
        }
    }

    Array<SectionSliceEdge> edges;
};

struct Cap {
    explicit Cap(Allocator& allocator) noexcept : section(allocator) {
    }

    bool Run(const Shape& shape) noexcept {
        return AppendSliceCap(shape.edges.View(), Ground, section, report).IsOk();
    }

    double Area() const noexcept {
        return TriangleArea(section, 0);
    }

    // 넓이가 맞고, 버린 것이 없고, 앞면이 한쪽을 본다.
    bool Fills(double area) const noexcept {
        return !report.IsIncomplete() && math::Abs(Area() - area) < 0.5 &&
               FrontsMatchNormals(section, 0);
    }

    // point를 덮는 삼각형 수다.
    usize CoverCount(const Vec3& point) const noexcept {
        usize count = 0;
        for (usize first = 0; first < section.indices.Size(); first += 3) {
            const Vec3d a(section.vertices[section.indices[first]].position);
            const Vec3d b(section.vertices[section.indices[first + 1]].position);
            const Vec3d c(section.vertices[section.indices[first + 2]].position);
            const Vec3d at(point);
            const double ab = Cross(b - a, at - a).z;
            const double bc = Cross(c - b, at - b).z;
            const double ca = Cross(a - c, at - c).z;
            const bool inside =
                (ab > 0.0 && bc > 0.0 && ca > 0.0) || (ab < 0.0 && bc < 0.0 && ca < 0.0);
            count += inside ? 1 : 0;
        }

        return count;
    }

    ProceduralMeshSection section;
    SliceCapReport report;
};

// 정사각형 칸으로 만든 모양이다. 상자로 쌓은 지형을 자른 면과 같다.
class CellGrid {
public:
    static constexpr int32 Extent = 6;

    void Fill(int32 x, int32 y) noexcept {
        filled_[y][x] = true;
    }

    bool IsFilled(int32 x, int32 y) const noexcept {
        return x >= 0 && y >= 0 && x < Extent && y < Extent && filled_[y][x];
    }

    double Area() const noexcept {
        double area = 0.0;
        for (int32 y = 0; y < Extent; ++y) {
            for (int32 x = 0; x < Extent; ++x) {
                area += IsFilled(x, y) ? static_cast<double>(CellSize * CellSize) : 0.0;
            }
        }

        return area;
    }

    // culled면 맞닿은 벽을 뺀다.
    bool AddEdges(bool culled, const Placement& place, Shape& shape) const noexcept {
        for (int32 y = 0; y < Extent; ++y) {
            for (int32 x = 0; x < Extent; ++x) {
                if (IsFilled(x, y) && !AddCell(x, y, culled, place, shape)) {
                    return false;
                }
            }
        }

        return true;
    }

    // 찬 칸은 한 번, 빈 칸은 한 번도 덮지 않으면 true다.
    bool IsCoveredBy(const Cap& cap, const Placement& place) const noexcept {
        for (int32 y = -1; y <= Extent; ++y) {
            for (int32 x = -1; x <= Extent; ++x) {
                // 삼각형의 변이 지나지 않을 자리다.
                const Vec2 point((static_cast<float>(x) + 0.31f) * CellSize,
                                 (static_cast<float>(y) + 0.47f) * CellSize);
                if (cap.CoverCount(place(point)) != (IsFilled(x, y) ? 1u : 0u)) {
                    return false;
                }
            }
        }

        return true;
    }

private:
    bool AddCell(int32 x, int32 y, bool culled, const Placement& place,
                 Shape& shape) const noexcept {
        const int32 cornerX[] = {x, x + 1, x + 1, x};
        const int32 cornerY[] = {y, y, y + 1, y + 1};
        const bool hidden[] = {IsFilled(x, y - 1), IsFilled(x + 1, y), IsFilled(x, y + 1),
                               IsFilled(x - 1, y)};
        for (usize side = 0; side < 4; ++side) {
            if (culled && hidden[side]) {
                continue;
            }

            const usize next = (side + 1) % 4;
            const Vec2 from(static_cast<float>(cornerX[side]) * CellSize,
                            static_cast<float>(cornerY[side]) * CellSize);
            const Vec2 to(static_cast<float>(cornerX[next]) * CellSize,
                          static_cast<float>(cornerY[next]) * CellSize);
            if (!shape.edges.TryPushBack(SectionSliceEdge{place(from), place(to)})) {
                return false;
            }
        }

        return true;
    }

    bool filled_[Extent][Extent] = {};
};

constexpr double Angles[] = {0.0, 0.4, 1.0, 1.5707963267948966, 2.0, 3.1, 4.0, 5.0};

} // namespace

TEST(SliceCapTopology_CellsMeetingAtCorners) {
    SystemAllocator allocator;
    // 구멍이 바깥의 오목한 모서리에 한 점으로 닿는 모양들이다('#'이 찬 칸).
    const char* const shapes[][4] = {
        {"###", "#.#", ".#.", "..."},
        {"###", "#.#", "##.", "#.."},
        {"##.", "##.", "..#", "..."},
        {".#.", "#.#", ".#.", "..."},
    };
    for (const auto& rows : shapes) {
        CellGrid grid;
        for (int32 y = 0; y < 4; ++y) {
            for (int32 x = 0; x < 3; ++x) {
                if (rows[y][x] == '#') {
                    grid.Fill(x, y);
                }
            }
        }

        for (const double angle : Angles) {
            const Placement place(angle);
            Shape shape(allocator);
            REQUIRE(grid.AddEdges(true, place, shape));
            Cap cap(allocator);
            REQUIRE(cap.Run(shape));
            CHECK(cap.Fills(grid.Area()));
            CHECK(grid.IsCoveredBy(cap, place));

            // 뒤집힌 메시다. 모든 선이 거꾸로다.
            shape.Reverse();
            Cap reversed(allocator);
            REQUIRE(reversed.Run(shape));
            CHECK(reversed.Fills(grid.Area()));
            CHECK(grid.IsCoveredBy(reversed, place));
        }
    }
}

TEST(SliceCapTopology_RandomCells) {
    SystemAllocator allocator;
    SmallRandom random(20261227);
    for (usize attempt = 0; attempt < 200; ++attempt) {
        CellGrid grid;
        for (int32 y = 0; y < CellGrid::Extent; ++y) {
            for (int32 x = 0; x < CellGrid::Extent; ++x) {
                if (random.Below(10) < 6) {
                    grid.Fill(x, y);
                }
            }
        }

        const Placement place(Angles[attempt % 8]);
        for (const bool culled : {true, false}) {
            Shape shape(allocator);
            REQUIRE(grid.AddEdges(culled, place, shape));
            shape.Shuffle(random);
            Cap cap(allocator);
            REQUIRE(cap.Run(shape));
            CHECK(cap.Fills(grid.Area()));
            CHECK(grid.IsCoveredBy(cap, place));
        }
    }
}

TEST(SliceCapTopology_HoleAtAConcaveCorner) {
    SystemAllocator allocator;
    const Vec2 outline[] = {Vec2(-50.0f, -50.0f), Vec2(50.0f, -50.0f), Vec2(50.0f, 50.0f),
                            Vec2(0.0f, 50.0f),    Vec2(0.0f, 0.0f),    Vec2(-50.0f, 0.0f)};
    const Vec2 square[] = {Vec2(0.0f, 0.0f), Vec2(0.0f, -20.0f), Vec2(20.0f, -20.0f),
                           Vec2(20.0f, 0.0f)};
    const Vec2 triangle[] = {Vec2(0.0f, 0.0f), Vec2(5.0f, -20.0f), Vec2(20.0f, -5.0f)};
    for (const double angle : Angles) {
        const Placement place(angle);
        Shape withSquare(allocator);
        REQUIRE(withSquare.AddRing(Span<const Vec2>(outline), false, place));
        REQUIRE(withSquare.AddRing(Span<const Vec2>(square), true, place));
        Cap first(allocator);
        REQUIRE(first.Run(withSquare));
        CHECK(first.Fills(7100.0));
        CHECK(first.CoverCount(place(Vec2(9.0f, -11.0f))) == 0);
        CHECK(first.CoverCount(place(Vec2(31.0f, 17.0f))) == 1);

        Shape withTriangle(allocator);
        REQUIRE(withTriangle.AddRing(Span<const Vec2>(outline), false, place));
        REQUIRE(withTriangle.AddRing(Span<const Vec2>(triangle), true, place));
        Cap second(allocator);
        REQUIRE(second.Run(withTriangle));
        CHECK(second.Fills(7312.5));
        CHECK(second.CoverCount(place(Vec2(8.0f, -8.5f))) == 0);
    }
}

TEST(SliceCapTopology_HoleOnAWall) {
    SystemAllocator allocator;
    // ㄷ자의 세로 벽에 구멍의 가장 오른쪽 점이나 변이 닿는다. 다리를 놓을 자리가 벽 위의 한
    // 점뿐이다.
    const Vec2 outline[] = {Vec2(0.0f, 0.0f),     Vec2(100.0f, 0.0f), Vec2(100.0f, 30.0f),
                            Vec2(30.0f, 30.0f),   Vec2(30.0f, 70.0f), Vec2(100.0f, 70.0f),
                            Vec2(100.0f, 100.0f), Vec2(0.0f, 100.0f)};
    const Vec2 diamond[] = {Vec2(100.0f, 85.0f), Vec2(95.0f, 90.0f), Vec2(90.0f, 85.0f),
                            Vec2(95.0f, 80.0f)};
    const Vec2 flush[] = {Vec2(90.0f, 75.0f), Vec2(100.0f, 75.0f), Vec2(100.0f, 95.0f),
                          Vec2(90.0f, 95.0f)};
    for (const double angle : Angles) {
        const Placement place(angle);
        Shape withDiamond(allocator);
        REQUIRE(withDiamond.AddRing(Span<const Vec2>(outline), false, place));
        REQUIRE(withDiamond.AddRing(Span<const Vec2>(diamond), true, place));
        Cap first(allocator);
        REQUIRE(first.Run(withDiamond));
        CHECK(first.Fills(7150.0));
        CHECK(first.CoverCount(place(Vec2(95.3f, 85.2f))) == 0);

        Shape withFlush(allocator);
        REQUIRE(withFlush.AddRing(Span<const Vec2>(outline), false, place));
        REQUIRE(withFlush.AddRing(Span<const Vec2>(flush), true, place));
        Cap second(allocator);
        REQUIRE(second.Run(withFlush));
        CHECK(second.Fills(7000.0));
        CHECK(second.CoverCount(place(Vec2(95.3f, 85.2f))) == 0);
        CHECK(second.CoverCount(place(Vec2(43.0f, 85.2f))) == 1);
    }
}

TEST(SliceCapTopology_PointInTheMiddleOfAnEdge) {
    SystemAllocator allocator;
    // 한쪽 벽의 정점이 이웃한 벽의 변 중간에 있다. 두 선이 한 선에 맞닿아 닫힌다.
    for (const double angle : Angles) {
        const Placement place(angle);
        const Vec3 corner = place(Vec2(0.0f, 0.0f));
        const Vec3 right = place(Vec2(60.0f, 0.0f));
        const Vec3 top = place(Vec2(60.0f, 40.0f));
        const Vec3 left = place(Vec2(0.0f, 40.0f));
        const Vec3 middle = place(Vec2(20.0f, 0.0f));
        Shape shape(allocator);
        // 넓은 상자의 아래 변은 하나, 그 아래 두 상자의 윗변은 둘이다.
        for (const SectionSliceEdge& edge :
             {SectionSliceEdge{corner, right}, SectionSliceEdge{right, top},
              SectionSliceEdge{top, left}, SectionSliceEdge{left, corner},
              SectionSliceEdge{right, middle}, SectionSliceEdge{middle, corner},
              SectionSliceEdge{corner, place(Vec2(0.0f, -10.0f))},
              SectionSliceEdge{place(Vec2(0.0f, -10.0f)), place(Vec2(60.0f, -10.0f))},
              SectionSliceEdge{place(Vec2(60.0f, -10.0f)), right}}) {
            REQUIRE(shape.edges.TryPushBack(edge));
        }

        Cap cap(allocator);
        REQUIRE(cap.Run(shape));
        CHECK(cap.Fills(3000.0));
        CHECK(cap.CoverCount(place(Vec2(23.0f, 11.0f))) == 1);
        CHECK(cap.CoverCount(place(Vec2(23.0f, -4.0f))) == 1);
    }
}

TEST(SliceCapTopology_CoincidentOutlines) {
    SystemAllocator allocator;
    // 구멍을 꼭 맞게 채운 덩어리다. 벽이 겹치지만 면은 이어진다.
    Shape plugged(allocator);
    REQUIRE(plugged.AddSquare(50.0f, false));
    REQUIRE(plugged.AddSquare(20.0f, true));
    REQUIRE(plugged.AddSquare(20.0f, false));
    Cap whole(allocator);
    REQUIRE(whole.Run(plugged));
    CHECK(whole.Fills(10000.0));
    CHECK(whole.CoverCount(Vec3(3.0f, 7.0f, 0.0f)) == 1);

    // 같은 메시가 두 번 들어도 구멍은 하나고 면도 한 겹이다.
    Shape twice(allocator);
    for (usize copy = 0; copy < 2; ++copy) {
        REQUIRE(twice.AddSquare(50.0f, false));
        REQUIRE(twice.AddSquare(20.0f, true));
    }
    Cap single(allocator);
    REQUIRE(single.Run(twice));
    CHECK(single.Fills(8400.0));
    CHECK(single.report.polygons == 1);
    CHECK(single.report.holes == 1);

    // 안팎 면을 모두 만든 양면 상자다.
    Shape doubleSided(allocator);
    REQUIRE(doubleSided.AddSquare(20.0f, false));
    REQUIRE(doubleSided.AddSquare(20.0f, true));
    Cap filled(allocator);
    REQUIRE(filled.Run(doubleSided));
    CHECK(filled.Fills(1600.0));
}

// 변의 수가 홀수여도 두 벌의 줄이 서로 섞이지 않는다.
TEST(SliceCapTopology_RepeatedMeshes) {
    SystemAllocator allocator;
    SmallRandom random(11);
    for (uint32 corners = 3; corners <= 9; ++corners) {
        Array<Vec2> ring(allocator);
        for (uint32 corner = 0; corner < corners; ++corner) {
            const double angle = math::Pi<double> * 2.0 * corner / corners;
            REQUIRE(ring.TryPushBack(Vec2(static_cast<float>(math::Cos(angle) * 50.0),
                                          static_cast<float>(math::Sin(angle) * 50.0))));
        }

        const double area =
            0.5 * corners * 2500.0 * math::Sin(math::Pi<double> * 2.0 / corners) - 16.0;
        for (usize copies = 1; copies <= 4; ++copies) {
            Shape shape(allocator);
            for (usize copy = 0; copy < copies; ++copy) {
                REQUIRE(shape.AddRing(ring.View(), false, Placement(0.0)));
                REQUIRE(shape.AddSquare(2.0f, true));
            }

            for (uint32 order = 0; order < 4; ++order) {
                Cap cap(allocator);
                REQUIRE(cap.Run(shape));
                CHECK(cap.Fills(area));
                CHECK(cap.report.polygons == 1);
                CHECK(cap.report.holes == 1);
                CHECK(cap.CoverCount(Vec3(11.0f, 7.0f, 0.0f)) == 1);
                shape.Shuffle(random);
            }
        }
    }
}

// 서로 파고든 두 덩어리는 저마다 메운다. 어느 쪽도 상대의 구멍이 아니다.
TEST(SliceCapTopology_PartsPushedIntoEachOther) {
    SystemAllocator allocator;
    const Vec2 centers[] = {Vec2(52.0f, 3.0f),  Vec2(45.0f, 3.0f),  Vec2(41.0f, 3.0f),
                            Vec2(-45.0f, 3.0f), Vec2(48.0f, 47.0f), Vec2(3.0f, -52.0f)};
    for (const Vec2& center : centers) {
        for (const float half : {10.0f, 20.0f, 50.0f}) {
            Shape shape(allocator);
            REQUIRE(shape.AddSquare(50.0f, false));
            REQUIRE(shape.AddSquare(half, false, center));
            Cap cap(allocator);
            REQUIRE(cap.Run(shape));
            CHECK(cap.report.polygons == 2);
            CHECK(cap.report.holes == 0);
            CHECK(cap.Fills(10000.0 + 4.0 * half * half));
            CHECK(cap.CoverCount(Vec3(-31.0f, -23.0f, 0.0f)) >= 1);
        }
    }

    // ㄷ자의 두 팔을 가로지르는 막대다. 막대의 꼭짓점은 모두 ㄷ자 안에 있다.
    const Vec2 clamp[] = {Vec2(0.0f, 0.0f),    Vec2(100.0f, 0.0f), Vec2(100.0f, 100.0f),
                          Vec2(70.0f, 100.0f), Vec2(70.0f, 30.0f), Vec2(30.0f, 30.0f),
                          Vec2(30.0f, 100.0f), Vec2(0.0f, 100.0f)};
    const Vec2 bar[] = {Vec2(10.0f, 60.0f), Vec2(90.0f, 60.0f), Vec2(90.0f, 71.0f),
                        Vec2(10.0f, 71.0f)};
    Shape clamped(allocator);
    REQUIRE(clamped.AddRing(Span<const Vec2>(clamp), false, Placement(0.4)));
    REQUIRE(clamped.AddRing(Span<const Vec2>(bar), false, Placement(0.4)));
    Cap cap(allocator);
    REQUIRE(cap.Run(clamped));
    CHECK(cap.report.polygons == 2);
    CHECK(cap.Fills(10000.0 - 2800.0 + 880.0));
}

TEST(SliceCapTopology_EdgesShorterThanTheTolerance) {
    SystemAllocator allocator;
    // 허용 거리보다 작은 윤곽은 면도 경고도 만들지 않는다.
    Shape tiny(allocator);
    const Vec2 sliver[] = {Vec2(0.0f, 0.0f), Vec2(0.007f, 0.0f), Vec2(0.0f, 0.007f)};
    REQUIRE(tiny.AddRing(Span<const Vec2>(sliver), false, Placement(0.0)));
    Cap none(allocator);
    REQUIRE(none.Run(tiny));
    CHECK(none.report.polygons == 0);
    CHECK(!none.report.IsIncomplete());

    // 한 모서리를 아주 짧은 선 24개로 둥글린 정사각형이다.
    SmallRandom random(7);
    for (const double length : {0.02, 0.009, 0.004, 0.002}) {
        constexpr usize RoundEdges = 24;
        const double radius = length * static_cast<double>(RoundEdges) / (math::Pi<double> * 0.5);
        Array<Vec2> points(allocator);
        REQUIRE(points.TryPushBack(Vec2(-10.0f, -10.0f)));
        REQUIRE(points.TryPushBack(Vec2(10.0f, -10.0f)));
        for (usize step = 0; step <= RoundEdges; ++step) {
            const double angle = math::Pi<double> * 0.5 * static_cast<double>(step) /
                                 static_cast<double>(RoundEdges);
            REQUIRE(points.TryPushBack(
                Vec2(static_cast<float>(10.0 - radius + radius * math::Cos(angle)),
                     static_cast<float>(10.0 - radius + radius * math::Sin(angle)))));
        }
        REQUIRE(points.TryPushBack(Vec2(-10.0f, 10.0f)));

        Shape rounded(allocator);
        REQUIRE(rounded.AddRing(points.View(), false, Placement(0.0)));
        for (usize attempt = 0; attempt < 10; ++attempt) {
            Cap cap(allocator);
            REQUIRE(cap.Run(rounded));
            CHECK(cap.Fills(400.0));
            CHECK(cap.report.polygons == 1);
            rounded.Shuffle(random);
        }
    }
}

TEST(SliceCapTopology_GapsAndBarsKeepTheClosedPart) {
    SystemAllocator allocator;
    // 짧은 선 둘레의 벌어진 자리도 가장 가까운 끝끼리 잇는다.
    const Vec2 points[] = {Vec2(0.0f, 0.0f), Vec2(10.0f, 0.0f), Vec2(10.006f, 0.0f),
                           Vec2(10.006f, 10.0f), Vec2(0.0f, 10.0f)};
    Shape gap(allocator);
    REQUIRE(gap.AddRing(Span<const Vec2>(points), false, Placement(0.0)));
    gap.edges[1].start.x += 0.001f;
    SmallRandom random(11);
    for (usize attempt = 0; attempt < 10; ++attempt) {
        Cap cap(allocator);
        REQUIRE(cap.Run(gap));
        CHECK(cap.Fills(100.0));
        gap.Shuffle(random);
    }

    // 바깥 윤곽과 구멍을 잇는 한 겹의 벽이다. 벽만 버린다.
    Shape barred(allocator);
    REQUIRE(barred.AddSquare(50.0f, false));
    REQUIRE(barred.AddSquare(20.0f, true));
    REQUIRE(barred.edges.TryPushBack(
        SectionSliceEdge{Vec3(50.0f, 50.0f, 0.0f), Vec3(20.0f, 20.0f, 0.0f)}));
    for (usize attempt = 0; attempt < 10; ++attempt) {
        Cap cap(allocator);
        REQUIRE(cap.Run(barred));
        CHECK(cap.report.openChains == 1);
        CHECK(cap.report.holes == 1);
        CHECK(math::Abs(cap.Area() - 8400.0) < 0.5);
        barred.Shuffle(random);
    }
}

} // namespace slice_cap_topology_tests_file
