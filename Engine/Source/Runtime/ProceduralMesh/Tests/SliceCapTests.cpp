#include "SectionTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <ProceduralMesh/MeshTangents.h>
#include <ProceduralMesh/SectionSlice.h>
#include <ProceduralMesh/SliceCap.h>
#include <TestSupport/Test.h>

// 자른 면 시험이다(Docs/Design/DynamicMesh 3.5·3.7절): 구멍, 섬, 떨어진 조각, 오목한 다각형, 열린
// 메시, 한 점에서 만나는 다각형, 뒤집은 면의 접선.
using namespace rocks;
namespace slice_cap_tests_file {
namespace {

using procedural_mesh_test::AppendBox;
using procedural_mesh_test::FrontsMatchNormals;
using procedural_mesh_test::SignedVolume;
using procedural_mesh_test::TriangleArea;

const Plane<double> Ground(Vec3d(0.0, 0.0, 1.0), 0.0);

// points를 차례로 잇는 닫힌 줄의 선을 z = 0에 더한다.
bool AppendRing(Span<const Vec2> points, Array<SectionSliceEdge>& edges) noexcept {
    for (usize index = 0; index < points.Size(); ++index) {
        const Vec2& from = points[index];
        const Vec2& to = points[(index + 1) % points.Size()];
        if (!edges.TryPushBack(
                SectionSliceEdge{Vec3(from.x, from.y, 0.0f), Vec3(to.x, to.y, 0.0f)})) {
            return false;
        }
    }

    return true;
}

// 가운데가 (x, y)인 정사각형 줄이다.
bool AppendSquare(float x, float y, float half, Array<SectionSliceEdge>& edges) noexcept {
    const Vec2 points[] = {Vec2(x - half, y - half), Vec2(x + half, y - half),
                           Vec2(x + half, y + half), Vec2(x - half, y + half)};
    return AppendRing(Span<const Vec2>(points), edges);
}

// 선의 차례를 섞고 하나 걸러 방향을 뒤집는다.
void ShuffleEdges(Array<SectionSliceEdge>& edges) noexcept {
    uint64 state = 7;
    for (usize index = edges.Size(); index-- > 1;) {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        const usize other = static_cast<usize>((state >> 33) % (index + 1));
        const SectionSliceEdge edge = edges[index];
        edges[index] = edges[other];
        edges[other] = index % 2 == 0 ? edge : SectionSliceEdge{edge.end, edge.start};
    }
}

struct Cap {
    explicit Cap(Allocator& allocator) noexcept : section(allocator) {
    }

    bool Run(const Array<SectionSliceEdge>& edges) noexcept {
        return AppendSliceCap(edges.View(), Ground, section, report).IsOk();
    }

    double Area() const noexcept {
        return TriangleArea(section, 0);
    }

    ProceduralMeshSection section;
    SliceCapReport report;
};

} // namespace

TEST(SliceCap_TubeMakesARing) {
    SystemAllocator allocator;
    ProceduralMeshSection tube(allocator);
    REQUIRE(AppendBox(Vec3(), Vec3(50.0f, 50.0f, 50.0f), false, tube));
    REQUIRE(AppendBox(Vec3(5.0f, 0.0f, 0.0f), Vec3(20.0f, 30.0f, 40.0f), true, tube));

    ProceduralMeshSection kept(allocator);
    Array<SectionSliceEdge> edges(allocator);
    REQUIRE(SliceSection(tube, Ground, kept, nullptr, edges));
    const usize firstIndex = kept.indices.Size();
    SliceCapReport report;
    REQUIRE(AppendSliceCap(edges.View(), Ground, kept, report));
    CHECK(report.polygons == 1);
    CHECK(report.holes == 1);
    CHECK(!report.IsIncomplete());
    CHECK(math::Abs(TriangleArea(kept, firstIndex) - (10000.0 - 2400.0)) < 0.1);
    CHECK(FrontsMatchNormals(kept, firstIndex));
    // 위쪽 절반: 100 x 100 x 50에서 40 x 60 x 40을 뺀다.
    CHECK(math::Abs(SignedVolume(kept) - (500000.0 - 96000.0)) < 1.0);
}

TEST(SliceCap_SeparatePiecesAndIslands) {
    SystemAllocator allocator;
    Array<SectionSliceEdge> edges(allocator);
    // 바깥, 구멍, 구멍 안의 섬, 섬의 구멍, 떨어진 조각이다.
    REQUIRE(AppendSquare(0.0f, 0.0f, 50.0f, edges));
    REQUIRE(AppendSquare(0.0f, 0.0f, 40.0f, edges));
    REQUIRE(AppendSquare(0.0f, 0.0f, 30.0f, edges));
    REQUIRE(AppendSquare(5.0f, 5.0f, 10.0f, edges));
    REQUIRE(AppendSquare(200.0f, 0.0f, 10.0f, edges));
    const double expected = 10000.0 - 6400.0 + 3600.0 - 400.0 + 400.0;

    Cap cap(allocator);
    REQUIRE(cap.Run(edges));
    CHECK(cap.report.polygons == 3);
    CHECK(cap.report.holes == 2);
    CHECK(!cap.report.IsIncomplete());
    CHECK(math::Abs(cap.Area() - expected) < 0.1);
    CHECK(FrontsMatchNormals(cap.section, 0));

    ShuffleEdges(edges);
    Cap shuffled(allocator);
    REQUIRE(shuffled.Run(edges));
    CHECK(shuffled.report.polygons == 3);
    CHECK(math::Abs(shuffled.Area() - expected) < 0.1);
    CHECK(FrontsMatchNormals(shuffled.section, 0));
}

TEST(SliceCap_ConcaveOutlineWithManyHoles) {
    SystemAllocator allocator;
    Array<SectionSliceEdge> edges(allocator);
    // ㄷ자 바깥에 구멍 여섯이 가로와 세로로 나란하다(다리가 다른 구멍의 다리와 만나는 경우).
    const Vec2 outline[] = {Vec2(0.0f, 0.0f),     Vec2(100.0f, 0.0f), Vec2(100.0f, 30.0f),
                            Vec2(30.0f, 30.0f),   Vec2(30.0f, 70.0f), Vec2(100.0f, 70.0f),
                            Vec2(100.0f, 100.0f), Vec2(0.0f, 100.0f)};
    REQUIRE(AppendRing(Span<const Vec2>(outline), edges));
    REQUIRE(AppendSquare(15.0f, 15.0f, 5.0f, edges));
    REQUIRE(AppendSquare(45.0f, 15.0f, 5.0f, edges));
    REQUIRE(AppendSquare(75.0f, 15.0f, 5.0f, edges));
    REQUIRE(AppendSquare(15.0f, 50.0f, 5.0f, edges));
    REQUIRE(AppendSquare(15.0f, 85.0f, 5.0f, edges));
    REQUIRE(AppendSquare(75.0f, 85.0f, 5.0f, edges));

    Cap cap(allocator);
    REQUIRE(cap.Run(edges));
    CHECK(cap.report.polygons == 1);
    CHECK(cap.report.holes == 6);
    CHECK(!cap.report.IsIncomplete());
    CHECK(math::Abs(cap.Area() - (10000.0 - 2800.0 - 600.0)) < 0.1);
    CHECK(FrontsMatchNormals(cap.section, 0));
}

TEST(SliceCap_OutlinesMeetingAtAPoint) {
    SystemAllocator allocator;
    Array<SectionSliceEdge> edges(allocator);
    // 두 정사각형이 꼭짓점 하나에서 만난다.
    REQUIRE(AppendSquare(0.0f, 0.0f, 10.0f, edges));
    REQUIRE(AppendSquare(20.0f, 20.0f, 10.0f, edges));
    ShuffleEdges(edges);
    Cap cap(allocator);
    REQUIRE(cap.Run(edges));
    CHECK(cap.report.polygons == 2);
    CHECK(!cap.report.IsIncomplete());
    CHECK(math::Abs(cap.Area() - 800.0) < 0.1);

    // 구멍의 꼭짓점이 바깥 변에 닿는다.
    Array<SectionSliceEdge> touching(allocator);
    REQUIRE(AppendSquare(0.0f, 0.0f, 10.0f, touching));
    const Vec2 diamond[] = {Vec2(10.0f, 0.0f), Vec2(5.0f, 5.0f), Vec2(0.0f, 0.0f),
                            Vec2(5.0f, -5.0f)};
    REQUIRE(AppendRing(Span<const Vec2>(diamond), touching));
    Cap touched(allocator);
    REQUIRE(touched.Run(touching));
    CHECK(!touched.report.IsIncomplete());
    CHECK(math::Abs(touched.Area() - 350.0) < 0.1);
}

TEST(SliceCap_JoinsNearEndpoints) {
    SystemAllocator allocator;
    // 이웃한 선의 끝점이 0.005 cm씩 어긋난 정사각형은 이어진다.
    Array<SectionSliceEdge> edges(allocator);
    REQUIRE(AppendSquare(0.0f, 0.0f, 10.0f, edges));
    for (SectionSliceEdge& edge : edges) {
        edge.start = edge.start + (edge.end - edge.start) * 0.00025f;
    }
    Cap joined(allocator);
    REQUIRE(joined.Run(edges));
    CHECK(joined.report.polygons == 1);
    CHECK(!joined.report.IsIncomplete());
    CHECK(joined.section.vertices.Size() == 4);
    CHECK(math::Abs(joined.Area() - 400.0) < 0.5);

    // 0.05 cm 벌어진 자리는 열린 것이다.
    edges[2].start.x -= 0.05f;
    Cap open(allocator);
    REQUIRE(open.Run(edges));
    CHECK(open.report.polygons == 0);
    CHECK(open.report.openChains == 1);
}

TEST(SliceCap_DropsStraightCorners) {
    SystemAllocator allocator;
    Array<SectionSliceEdge> edges(allocator);
    // 변마다 가운데에 점이 있는 정사각형이다. 첫 점도 변의 가운데다.
    const Vec2 points[] = {Vec2(0.0f, -10.0f), Vec2(10.0f, -10.0f), Vec2(10.0f, 0.0f),
                           Vec2(10.0f, 10.0f), Vec2(0.0f, 10.0f),   Vec2(-10.0f, 10.0f),
                           Vec2(-10.0f, 0.0f), Vec2(-10.0f, -10.0f)};
    REQUIRE(AppendRing(Span<const Vec2>(points), edges));
    Cap cap(allocator);
    REQUIRE(cap.Run(edges));
    CHECK(cap.section.vertices.Size() == 4);
    CHECK(cap.section.indices.Size() == 6);
    CHECK(math::Abs(cap.Area() - 400.0) < 0.1);
}

TEST(SliceCap_FineCircleKeepsItsArea) {
    SystemAllocator allocator;
    Array<SectionSliceEdge> edges(allocator);
    // 이웃한 선의 꺾임이 아주 작아도 모두 지워지지 않는다.
    constexpr usize SegmentCount = 2000;
    constexpr double Radius = 50.0;
    Array<Vec2> points(allocator);
    for (usize segment = 0; segment < SegmentCount; ++segment) {
        const double angle = 2.0 * math::Pi<double> * static_cast<double>(segment) /
                             static_cast<double>(SegmentCount);
        REQUIRE(points.TryPushBack(Vec2(static_cast<float>(Radius * math::Cos(angle)),
                                        static_cast<float>(Radius * math::Sin(angle)))));
    }
    REQUIRE(AppendRing(points.View(), edges));

    Cap cap(allocator);
    REQUIRE(cap.Run(edges));
    CHECK(cap.report.polygons == 1);
    CHECK(math::Abs(cap.Area() - math::Pi<double> * Radius * Radius) < 2.0);
}

TEST(SliceCap_OpenMeshCountsChains) {
    SystemAllocator allocator;
    ProceduralMeshSection box(allocator);
    REQUIRE(AppendBox(Vec3(), Vec3(50.0f, 50.0f, 50.0f), false, box));
    // +X 면(네 번째 면)의 삼각형 둘을 뺀다.
    REQUIRE(box.indices.TryRemoveAt(18, 6));
    ProceduralMeshSection kept(allocator);
    Array<SectionSliceEdge> edges(allocator);
    REQUIRE(SliceSection(box, Ground, kept, nullptr, edges));
    const usize vertexCount = kept.vertices.Size();
    SliceCapReport report;
    REQUIRE(AppendSliceCap(edges.View(), Ground, kept, report));
    CHECK(report.polygons == 0);
    CHECK(report.openChains == 1);
    CHECK(report.IsIncomplete());
    CHECK(kept.vertices.Size() == vertexCount);

    // 닫힌 줄에 달린 가시는 닫힌 부분을 망치지 않는다.
    Array<SectionSliceEdge> whisker(allocator);
    REQUIRE(
        whisker.TryPushBack(SectionSliceEdge{Vec3(30.0f, 10.0f, 0.0f), Vec3(10.0f, 10.0f, 0.0f)}));
    REQUIRE(AppendSquare(0.0f, 0.0f, 10.0f, whisker));
    Cap cap(allocator);
    REQUIRE(cap.Run(whisker));
    CHECK(cap.report.polygons == 1);
    CHECK(cap.report.openChains == 1);
    CHECK(math::Abs(cap.Area() - 400.0) < 0.1);
}

TEST(SliceCap_EmptyAndDegenerateEdges) {
    SystemAllocator allocator;
    Array<SectionSliceEdge> edges(allocator);
    Cap empty(allocator);
    REQUIRE(empty.Run(edges));
    CHECK(empty.report.polygons == 0);
    CHECK(!empty.report.IsIncomplete());

    // 갔다가 돌아오는 두 선은 서로 지우고, 길이가 없는 선은 보지 않는다.
    REQUIRE(edges.TryPushBack(SectionSliceEdge{Vec3(), Vec3(10.0f, 0.0f, 0.0f)}));
    REQUIRE(edges.TryPushBack(SectionSliceEdge{Vec3(10.0f, 0.0f, 0.0f), Vec3()}));
    REQUIRE(edges.TryPushBack(SectionSliceEdge{Vec3(5.0f, 5.0f, 0.0f), Vec3(5.0f, 5.0f, 0.0f)}));
    Cap degenerate(allocator);
    REQUIRE(degenerate.Run(edges));
    CHECK(degenerate.report.polygons == 0);
    CHECK(!degenerate.report.IsIncomplete());
    CHECK(degenerate.section.vertices.IsEmpty());
}

TEST(SliceCap_TangentsMatchTheUvs) {
    SystemAllocator allocator;
    ProceduralMeshSection box(allocator);
    REQUIRE(AppendBox(Vec3(), Vec3(50.0f, 50.0f, 50.0f), false, box));
    auto plane = Plane<double>::TryFromPointNormal(Vec3d(1.0, 2.0, 3.0), Vec3d(1.0, 2.0, 4.0));
    REQUIRE(plane);
    ProceduralMeshSection kept(allocator);
    ProceduralMeshSection other(allocator);
    Array<SectionSliceEdge> edges(allocator);
    REQUIRE(SliceSection(box, plane.Value(), kept, &other, edges));
    const usize firstVertex = kept.vertices.Size();
    const usize firstIndex = kept.indices.Size();
    const usize otherVertex = other.vertices.Size();
    const usize otherIndex = other.indices.Size();
    SliceCapReport report;
    REQUIRE(AppendSliceCap(edges.View(), plane.Value(), kept, report));
    REQUIRE(AppendFlippedCap(kept, firstVertex, firstIndex, other));
    CHECK(kept.vertices.Size() - firstVertex == other.vertices.Size() - otherVertex);
    CHECK(kept.vertices[firstVertex].normal.Equals(-other.vertices[otherVertex].normal, 1.0e-6f));
    CHECK(kept.vertices[firstVertex].color == Color(255, 255, 255, 255));

    // UV로 다시 계산한 접선과 같아야 한다.
    const auto matches = [&](const ProceduralMeshSection& section, usize vertex,
                             usize index) -> bool {
        Array<Vec3> positions(allocator);
        Array<Vec2> uvs(allocator);
        Array<uint32> indices(allocator);
        for (usize at = vertex; at < section.vertices.Size(); ++at) {
            if (!positions.TryPushBack(section.vertices[at].position) ||
                !uvs.TryPushBack(section.vertices[at].uv0)) {
                return false;
            }
        }
        for (usize at = index; at < section.indices.Size(); ++at) {
            if (!indices.TryPushBack(section.indices[at] - static_cast<uint32>(vertex))) {
                return false;
            }
        }

        Array<Vec3> normals(allocator);
        Array<ProceduralMeshTangent> tangents(allocator);
        if (positions.IsEmpty() || !CalculateMeshTangents(positions.View(), indices.View(),
                                                          uvs.View(), normals, tangents)) {
            return false;
        }
        for (usize at = 0; at < normals.Size(); ++at) {
            const ProceduralMeshVertex& expected = section.vertices[vertex + at];
            if (!normals[at].Equals(expected.normal, 1.0e-3f) ||
                !tangents[at].direction.Equals(expected.tangent.direction, 1.0e-3f) ||
                tangents[at].flipBitangent != expected.tangent.flipBitangent) {
                return false;
            }
        }

        return true;
    };
    CHECK(matches(kept, firstVertex, firstIndex));
    CHECK(matches(other, otherVertex, otherIndex));
}

TEST(SliceCap_RejectsBadInputAndKeepsTheSection) {
    SystemAllocator allocator;
    Array<SectionSliceEdge> edges(allocator);
    REQUIRE(AppendSquare(0.0f, 0.0f, 10.0f, edges));
    Cap cap(allocator);
    REQUIRE(cap.Run(edges));
    const usize vertexCount = cap.section.vertices.Size();

    SliceCapReport report;
    report.polygons = 9;
    CHECK(AppendSliceCap(edges.View(), Plane<double>(Vec3d(), 0.0), cap.section, report).Error() ==
          ErrorCode::InvalidArgument);
    edges[0].end.x = platform::PlatformMath::QuietNaN<float>();
    CHECK(AppendSliceCap(edges.View(), Ground, cap.section, report).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(report.polygons == 9);
    CHECK(cap.section.vertices.Size() == vertexCount);

    ProceduralMeshSection flipped(allocator);
    CHECK(AppendFlippedCap(cap.section, vertexCount + 1, 0, flipped).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(AppendFlippedCap(cap.section, 1, 0, flipped).Error() == ErrorCode::InvalidArgument);
    CHECK(AppendFlippedCap(cap.section, 0, 1, flipped).Error() == ErrorCode::InvalidArgument);
    CHECK(flipped.vertices.IsEmpty());

    // 같은 구간의 뒤에 뒤집은 면을 더해 양면으로 만든다.
    REQUIRE(AppendFlippedCap(cap.section, 0, 0, cap.section));
    CHECK(cap.section.vertices.Size() == vertexCount * 2);
    CHECK(FrontsMatchNormals(cap.section, 0));
}

} // namespace slice_cap_tests_file
