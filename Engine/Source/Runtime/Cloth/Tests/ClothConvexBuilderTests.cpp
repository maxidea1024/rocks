#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include "../Private/ClothConvexBuilder.h"

// CX5d2 Chaos 면 만들기 시험이다(Docs/Design/ClothSimulation 11.5.11절).
using namespace rocks;

namespace cloth_convex_builder_tests_file {

namespace {

const Vec3 BuilderCube[] = {Vec3(0.0f, 0.0f, 0.0f),   Vec3(20.0f, 0.0f, 0.0f),
                            Vec3(0.0f, 20.0f, 0.0f),  Vec3(20.0f, 20.0f, 0.0f),
                            Vec3(0.0f, 0.0f, 10.0f),  Vec3(20.0f, 0.0f, 10.0f),
                            Vec3(0.0f, 20.0f, 10.0f), Vec3(20.0f, 20.0f, 10.0f)};
constexpr usize BuilderCubeCount = 8;
constexpr float BuilderInflation = 0.1f;

// 면이 볼록하고 법선 기준 반시계이며(이웃 두 변의 외적·n > 0), 모든 점이 평면 안쪽(≤ 0)이고 면
// 정점은 평면 위인지 본다.
bool BuilderFaceValid(const cloth_convex::ClothConvexFaces& faces, usize face) noexcept {
    const cloth_convex::ClothConvexPlane& plane = faces.planes[face];
    const Array<int32>& vertices = faces.faces[face];
    const usize count = vertices.Size();
    if (count < 3) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        const Vec3& a = faces.vertices[static_cast<usize>(vertices[index])];
        const Vec3& b = faces.vertices[static_cast<usize>(vertices[(index + 1) % count])];
        const Vec3& c = faces.vertices[static_cast<usize>(vertices[(index + 2) % count])];
        if (!(Dot(Cross(b - a, c - b), plane.normal) > 0.0f)) {
            return false;
        }

        if (Dot(a - plane.point, plane.normal) != 0.0f) {
            return false;
        }
    }

    for (const Vec3& point : faces.vertices) {
        if (Dot(point - plane.point, plane.normal) > 0.0f) {
            return false;
        }
    }

    return true;
}

bool BuilderHasVertex(const cloth_convex::ClothConvexFaces& faces, const Vec3& point) noexcept {
    for (const Vec3& vertex : faces.vertices) {
        if (vertex == point) {
            return true;
        }
    }

    return false;
}

template <usize Count>
bool BuilderFace(cloth_convex::ClothConvexFaces& faces, const Vec3& point, const Vec3& normal,
                 const int32 (&indices)[Count]) noexcept {
    cloth_convex::ClothConvexPlane plane;
    plane.point = point;
    plane.normal = normal;
    if (!faces.planes.TryPushBack(plane)) {
        return false;
    }

    auto face = faces.faces.TryEmplaceBack(faces.faces.GetAllocator());
    if (!face) {
        return false;
    }

    for (const int32 index : indices) {
        if (!face.Value()->TryPushBack(index)) {
            return false;
        }
    }

    return true;
}

template <usize Count>
bool BuilderVertices(cloth_convex::ClothConvexFaces& faces, const Vec3 (&points)[Count]) noexcept {
    for (const Vec3& point : points) {
        if (!faces.vertices.TryPushBack(point)) {
            return false;
        }
    }

    return true;
}

template <usize Count>
bool BuilderSame(const Array<int32>& face, const int32 (&expected)[Count]) noexcept {
    if (face.Size() != Count) {
        return false;
    }

    usize index = 0;
    for (const int32 value : expected) {
        if (face[index++] != value) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(ClothConvexBuilder_Cube) {
    SystemAllocator allocator;
    cloth_convex::ClothConvexFaces faces(allocator);
    REQUIRE(cloth_convex::MakeClothConvexFaces(Span<const Vec3>(BuilderCube), faces));
    CHECK(faces.vertices.Size() == BuilderCubeCount);
    REQUIRE(faces.planes.Size() == 6);
    REQUIRE(faces.faces.Size() == 6);
    for (usize face = 0; face < faces.faces.Size(); ++face) {
        CHECK(faces.faces[face].Size() == 4);
        CHECK(BuilderFaceValid(faces, face));
        const Vec3& normal = faces.planes[face].normal;
        CHECK(Dot(normal, normal) == 1.0f);
    }

    for (const Vec3& corner : BuilderCube) {
        CHECK(BuilderHasVertex(faces, corner));
    }
}

TEST(ClothConvexBuilder_TrianglePrism) {
    SystemAllocator allocator;
    cloth_convex::ClothConvexFaces faces(allocator);
    const Vec3 triangle[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                             Vec3(0.0f, 10.0f, 0.0f)};
    REQUIRE(cloth_convex::MakeClothConvexFaces(Span<const Vec3>(triangle), faces));
    // 법선 (b − a) × (c − a) = +Z 쪽 0.1 두께 프리즘: 삼각형 둘·사각형 셋.
    CHECK(faces.vertices.Size() == 6);
    REQUIRE(faces.faces.Size() == 5);
    usize triangles = 0;
    for (usize face = 0; face < faces.faces.Size(); ++face) {
        CHECK(BuilderFaceValid(faces, face));
        if (faces.faces[face].Size() == 3) {
            ++triangles;
        }
    }

    CHECK(triangles == 2);
    for (const Vec3& point : triangle) {
        CHECK(BuilderHasVertex(faces, point));
        CHECK(BuilderHasVertex(faces, Vec3(point.x, point.y, point.z + BuilderInflation)));
    }
}

TEST(ClothConvexBuilder_PlanarPrism) {
    SystemAllocator allocator;
    cloth_convex::ClothConvexFaces faces(allocator);
    // 평면 점 넷(점 3이 평면에서 1e-4 안)은 프리즘이다. 법선은 (b − a) × (c − a) = −Z다.
    const Vec3 square[] = {Vec3(0.0f, 0.0f, 5.0f), Vec3(0.0f, 10.0f, 5.0f), Vec3(10.0f, 0.0f, 5.0f),
                           Vec3(10.0f, 10.0f, 5.00005f)};
    REQUIRE(cloth_convex::MakeClothConvexFaces(Span<const Vec3>(square), faces));
    CHECK(faces.vertices.Size() == 8);
    CHECK(faces.faces.Size() == 6);
    CHECK(BuilderHasVertex(faces, Vec3(0.0f, 0.0f, 5.0f - BuilderInflation)));

    // 무효 삼각형·점 둘은 빈 결과다.
    const Vec3 line[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f), Vec3(2.0f, 2.0f, 2.0f)};
    REQUIRE(cloth_convex::MakeClothConvexFaces(Span<const Vec3>(line), faces));
    CHECK(faces.vertices.IsEmpty());
    CHECK(faces.faces.IsEmpty());
    REQUIRE(cloth_convex::MakeClothConvexFaces(Span<const Vec3>(line, 2), faces));
    CHECK(faces.vertices.IsEmpty());
    CHECK(faces.planes.IsEmpty());
}

TEST(ClothConvexBuilder_MergeNearlyCoplanar) {
    SystemAllocator allocator;
    cloth_convex::ClothConvexFaces faces(allocator);
    // 윗면 가운데를 0.05 올린 점: 윗면 삼각형 넷이 법선 문턱·거리 1 안이라 한 면으로 합쳐지고,
    // 가운데 점은 안쪽이라 빠진다.
    Array<Vec3> points(allocator);
    REQUIRE(points.TryAppend(Span<const Vec3>(BuilderCube)));
    REQUIRE(points.TryPushBack(Vec3(10.0f, 10.0f, 10.05f)));
    REQUIRE(
        cloth_convex::MakeClothConvexFaces(Span<const Vec3>(points.Data(), points.Size()), faces));
    CHECK(faces.faces.Size() == 6);
    CHECK(faces.vertices.Size() == BuilderCubeCount);
    CHECK(!BuilderHasVertex(faces, Vec3(10.0f, 10.0f, 10.05f)));

    // 변 가운데를 0.001 밖으로 민 점: 두 면이 합쳐진 뒤 꺾이지 않는 정점이라 빠진다.
    points.Clear();
    REQUIRE(points.TryAppend(Span<const Vec3>(BuilderCube)));
    REQUIRE(points.TryPushBack(Vec3(10.0f, -0.001f, 0.0f)));
    REQUIRE(
        cloth_convex::MakeClothConvexFaces(Span<const Vec3>(points.Data(), points.Size()), faces));
    CHECK(faces.faces.Size() == 6);
    CHECK(faces.vertices.Size() == BuilderCubeCount);
    CHECK(!BuilderHasVertex(faces, Vec3(10.0f, -0.001f, 0.0f)));
    for (const Array<int32>& face : faces.faces) {
        CHECK(face.Size() == 4);
    }
}

TEST(ClothConvexBuilder_SortTies) {
    SystemAllocator allocator;
    cloth_convex::ClothConvexFaces faces(allocator);
    // 정점 4는 정점 0과 같은 자리라 점수가 같다. UE introsort(8개 이하 선택 정렬)는 [4, 0, 1, 2,
    // 3]을 내고(안정 정렬이면 [0, 4, 1, 2, 3]), 가장 먼 정점 2부터 감싸면 [2, 3, 4, 0, 1]이다.
    REQUIRE(BuilderVertices(faces, {Vec3(1.0f, 1.0f, 0.0f), Vec3(-1.0f, 1.0f, 0.0f),
                                    Vec3(-1.0f, -1.0f, 0.0f), Vec3(1.0f, -1.0f, 0.0f),
                                    Vec3(1.0f, 1.0f, 0.0f)}));
    REQUIRE(BuilderFace(faces, Vec3(1.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), {0, 1, 2, 3, 4}));
    REQUIRE(cloth_convex::MergeClothConvexFaces(faces, 1.0f));
    REQUIRE(faces.faces.Size() == 1);
    CHECK(BuilderSame(faces.faces[0], {2, 3, 4, 0, 1}));
}

TEST(ClothConvexBuilder_Colinear) {
    SystemAllocator allocator;
    // 변 가운데 정점 1은 지워지고 번호가 당겨진다.
    cloth_convex::ClothConvexFaces faces(allocator);
    REQUIRE(BuilderVertices(faces, {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                                    Vec3(2.0f, 0.0f, 0.0f), Vec3(2.0f, 2.0f, 0.0f),
                                    Vec3(0.0f, 2.0f, 0.0f), Vec3(1.0f, 0.0f, -1.0f)}));
    REQUIRE(BuilderFace(faces, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), {0, 1, 2, 3, 4}));
    REQUIRE(cloth_convex::MergeClothConvexColinearEdges(faces, 1.0e-6f));
    REQUIRE(faces.faces.Size() == 1);
    CHECK(BuilderSame(faces.faces[0], {0, 1, 2, 3}));
    // 어느 면도 쓰지 않는 정점 5도 지워진다.
    CHECK(faces.vertices.Size() == 4);
    CHECK(faces.vertices[1] == Vec3(2.0f, 0.0f, 0.0f));

    // 다른 면에서 꺾이는 정점은 남는다.
    cloth_convex::ClothConvexFaces kept(allocator);
    REQUIRE(BuilderVertices(kept, {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                                   Vec3(2.0f, 0.0f, 0.0f), Vec3(2.0f, 2.0f, 0.0f),
                                   Vec3(0.0f, 2.0f, 0.0f), Vec3(1.0f, 0.0f, -1.0f)}));
    REQUIRE(BuilderFace(kept, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), {0, 1, 2, 3, 4}));
    REQUIRE(BuilderFace(kept, Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f), {1, 2, 5}));
    REQUIRE(cloth_convex::MergeClothConvexColinearEdges(kept, 1.0e-6f));
    REQUIRE(kept.faces.Size() == 2);
    CHECK(BuilderSame(kept.faces[0], {0, 1, 2, 3, 4}));
    CHECK(BuilderSame(kept.faces[1], {1, 2, 5}));
    CHECK(kept.vertices.Size() == 6);

    // 모두 한 직선인 면은 가운데 정점이 빠져 평면과 함께 지워진다. 양 끝은 되돌아 꺾이므로(cos −1)
    // 점 배열에 남는다.
    cloth_convex::ClothConvexFaces line(allocator);
    REQUIRE(BuilderVertices(
        line, {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(2.0f, 0.0f, 0.0f)}));
    REQUIRE(BuilderFace(line, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), {0, 1, 2}));
    REQUIRE(cloth_convex::MergeClothConvexColinearEdges(line, 1.0e-6f));
    CHECK(line.faces.IsEmpty());
    CHECK(line.planes.IsEmpty());
    REQUIRE(line.vertices.Size() == 2);
    CHECK(line.vertices[1] == Vec3(2.0f, 0.0f, 0.0f));
}

} // namespace cloth_convex_builder_tests_file
