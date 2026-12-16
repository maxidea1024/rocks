#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include "../Private/ClothConvexHull.h"
#include "../Private/ClothExactOrient.h"
#include "../Private/ClothHullSparseSet.h"

// CX5d1 정확한 방향 판정·hull·면 묶음 시험이다(Docs/Design/ClothSimulation 11.5.11절).
using namespace rocks;

namespace cloth_convex_hull_tests_file {

namespace {

// 정확히 같은 평면(z = x + y, 정수 좌표)이지만 double 단순 식은 −2048을 내는 점이다.
const Vec3 HullCoplanar[] = {
    Vec3(7122251.0f, 991710.0f, 8113961.0f), Vec3(2077053.0f, 3745329.0f, 5822382.0f),
    Vec3(1037873.0f, 6655195.0f, 7693068.0f), Vec3(831971.0f, 3709138.0f, 4541109.0f)};
// 4541109의 float 간격이다.
constexpr float HullCoplanarUlp = 0.5f;

const Vec3 HullCube[] = {Vec3(-1.0f, -1.0f, -1.0f),  Vec3(1.0f, -1.0f, -1.0f),
                         Vec3(-1.0f, 1.0f, -1.0f),   Vec3(1.0f, 1.0f, -1.0f),
                         Vec3(-1.0f, -1.0f, 1.0f),   Vec3(1.0f, -1.0f, 1.0f),
                         Vec3(-1.0f, 1.0f, 1.0f),    Vec3(1.0f, 1.0f, 1.0f),
                         Vec3(0.25f, -0.5f, 0.125f), Vec3(1.0f, 0.25f, 0.5f)};
constexpr usize HullCubeCorners = 8;
// 사면체(0, 1, 4, 2)와 그 밖의 점 3이다. 기대 값은 UE TConvexHull3::Solve를 손으로 따라간 것이다
// (ConvexHull3.cpp — 극점 0·1·4·2, 첫 삼각형 넷, 점 3은 삼각형 1이 갖고 지평선은 삼각형 1·3,
// 새 삼각형 넷, DeleteTriangles가 끝 삼각형 7·6을 1·3 칸으로 옮긴다).
const Vec3 HullGoldenPoints[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(4.0f, 0.0f, 0.0f),
                                 Vec3(0.0f, 3.0f, 0.0f), Vec3(0.0f, 0.0f, 2.0f),
                                 Vec3(3.0f, 3.0f, 3.0f)};
const int32 HullGoldenTriangles[] = {1, 4, 2, 3, 1, 0, 0, 1, 2, 3, 4, 1, 3, 0, 2, 3, 2, 4};
const int32 HullGoldenNeighbors[] = {3, 5, 2, 3, 2, 4, 1, 0, 4, 5, 0, 1, 1, 2, 5, 4, 0, 3};
constexpr usize HullCloudCount = 200;
constexpr uint32 HullCloudSeed = 12345u;

// double로 넓힌 단순 Shewchuk 식이다(정확한 판정이 필요한 입력인지 확인한다).
double HullNaiveOrient(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) noexcept {
    const double adx = static_cast<double>(a.x) - static_cast<double>(d.x);
    const double bdx = static_cast<double>(b.x) - static_cast<double>(d.x);
    const double cdx = static_cast<double>(c.x) - static_cast<double>(d.x);
    const double ady = static_cast<double>(a.y) - static_cast<double>(d.y);
    const double bdy = static_cast<double>(b.y) - static_cast<double>(d.y);
    const double cdy = static_cast<double>(c.y) - static_cast<double>(d.y);
    const double adz = static_cast<double>(a.z) - static_cast<double>(d.z);
    const double bdz = static_cast<double>(b.z) - static_cast<double>(d.z);
    const double cdz = static_cast<double>(c.z) - static_cast<double>(d.z);
    return adz * (bdx * cdy - cdx * bdy) + bdz * (cdx * ady - adx * cdy) +
           cdz * (adx * bdy - bdx * ady);
}

// 결정적 의사 난수 점 구름(−50 … 50)이다.
bool HullCloud(Array<Vec3>& points, uint32 seed, usize count) noexcept {
    uint32 state = seed;
    for (usize index = 0; index < count; ++index) {
        float coordinates[3] = {};
        for (float& coordinate : coordinates) {
            state = state * 1664525u + 1013904223u;
            coordinate = static_cast<float>(state >> 8) * (100.0f / 16777216.0f) - 50.0f;
        }

        if (!points.TryPushBack(Vec3(coordinates[0], coordinates[1], coordinates[2]))) {
            return false;
        }
    }

    return true;
}

int32 HullVertex(const cloth_convex::ClothConvexHull& hull, usize triangle, usize corner) noexcept {
    return hull.triangles[triangle * 3 + corner];
}

// 닫힌 hull인지 본다: 이웃이 서로 가리키고, 어떤 점도 삼각형 바깥(정확 판정)에 없고, V − E + F = 2.
bool HullClosed(const cloth_convex::ClothConvexHull& hull, Span<const Vec3> points) noexcept {
    const usize count = hull.triangles.Size() / 3;
    if (count < 4 || hull.neighbors.Size() != hull.triangles.Size()) {
        return false;
    }

    for (usize triangle = 0; triangle < count; ++triangle) {
        for (usize edge = 0; edge < 3; ++edge) {
            const int32 first = HullVertex(hull, triangle, edge);
            const int32 second = HullVertex(hull, triangle, (edge + 1) % 3);
            const int32 neighbor = hull.neighbors[triangle * 3 + edge];
            if (neighbor < 0 || static_cast<usize>(neighbor) >= count) {
                return false;
            }

            bool reversed = false;
            for (usize corner = 0; corner < 3; ++corner) {
                if (HullVertex(hull, static_cast<usize>(neighbor), corner) == second &&
                    HullVertex(hull, static_cast<usize>(neighbor), (corner + 1) % 3) == first &&
                    hull.neighbors[static_cast<usize>(neighbor) * 3 + corner] ==
                        static_cast<int32>(triangle)) {
                    reversed = true;
                }
            }

            if (!reversed) {
                return false;
            }
        }

        for (const Vec3& point : points) {
            if (cloth_convex::ClothOrient3Sign(
                    points[static_cast<usize>(HullVertex(hull, triangle, 0))],
                    points[static_cast<usize>(HullVertex(hull, triangle, 1))],
                    points[static_cast<usize>(HullVertex(hull, triangle, 2))], point) > 0) {
                return false;
            }
        }
    }

    usize vertexCount = 0;
    for (usize index = 0; index < points.Size(); ++index) {
        if (hull.triangles.Contains(static_cast<int32>(index))) {
            ++vertexCount;
        }
    }

    const usize edgeCount = count * 3 / 2;
    return vertexCount + count == edgeCount + 2;
}

} // namespace

TEST(ClothConvexHull_OrientSign) {
    const Vec3 a(0.0f, 0.0f, 0.0f);
    const Vec3 b(1.0f, 0.0f, 0.0f);
    const Vec3 c(0.0f, 1.0f, 0.0f);
    CHECK(cloth_convex::ClothOrient3Sign(a, b, c, Vec3(0.0f, 0.0f, 1.0f)) == -1);
    CHECK(cloth_convex::ClothOrient3Sign(a, b, c, Vec3(0.0f, 0.0f, -1.0f)) == 1);
    CHECK(cloth_convex::ClothOrient3Sign(b, a, c, Vec3(0.0f, 0.0f, 1.0f)) == 1);
    CHECK(cloth_convex::ClothOrient3Sign(a, b, c, Vec3(3.0f, -7.0f, 0.0f)) == 0);
}

TEST(ClothConvexHull_OrientExact) {
    const Vec3& a = HullCoplanar[0];
    const Vec3& b = HullCoplanar[1];
    const Vec3& c = HullCoplanar[2];
    const Vec3& d = HullCoplanar[3];
    // 단순 double 식은 0이 아닌 값을 낸다(정확한 판정이 필요한 입력).
    REQUIRE(HullNaiveOrient(a, b, c, d) != 0.0);
    CHECK(cloth_convex::ClothOrient3Sign(a, b, c, d) == 0);
    CHECK(cloth_convex::ClothOrient3Sign(b, a, c, d) == 0);

    // 한 ulp 비키면 부호가 생기고 방향이 반대면 부호도 반대다.
    const int32 up = cloth_convex::ClothOrient3Sign(a, b, c, Vec3(d.x, d.y, d.z + HullCoplanarUlp));
    const int32 down =
        cloth_convex::ClothOrient3Sign(a, b, c, Vec3(d.x, d.y, d.z - HullCoplanarUlp));
    CHECK(up != 0);
    CHECK(down == -up);
    CHECK(cloth_convex::ClothOrient3Sign(b, a, c, Vec3(d.x, d.y, d.z + HullCoplanarUlp)) == -up);
}

TEST(ClothConvexHull_SparseSet) {
    SystemAllocator allocator;
    cloth_convex::ClothHullSparseSet set(allocator);
    CHECK(set.First() == -1);
    REQUIRE(set.Add(5));
    REQUIRE(set.Add(7));
    REQUIRE(set.Add(9));
    CHECK(set.SlotCount() == 3);
    CHECK(set.First() == 5);

    // 뺀 칸을 다시 쓴다.
    CHECK(set.Remove(7));
    CHECK(!set.Remove(7));
    REQUIRE(set.Add(11));
    CHECK(set.SlotValue(1) == 11);

    // 빈 칸 목록은 LIFO다: 0, 1 차례로 빼면 1부터 쓴다.
    CHECK(set.Remove(5));
    CHECK(set.Remove(11));
    REQUIRE(set.Add(3));
    CHECK(set.SlotValue(1) == 3);
    CHECK(set.SlotValue(0) == -1);
    CHECK(set.First() == 3);

    // 이미 있는 값 넣기는 칸을 바꾸지 않는다(빈 칸이 있으면 그대로).
    REQUIRE(set.Add(9));
    CHECK(set.SlotCount() == 3);
    REQUIRE(set.Add(4));
    CHECK(set.SlotValue(0) == 4);

    // 빈 칸이 없으면 배열이 늘고 그 칸이 빈 칸이 된다.
    REQUIRE(set.Add(9));
    CHECK(set.SlotCount() == 4);
    CHECK(set.SlotValue(3) == -1);
    REQUIRE(set.Add(20));
    CHECK(set.SlotValue(3) == 20);
    CHECK(set.SlotCount() == 4);
    CHECK(set.Contains(20));
    CHECK(!set.Contains(7));
}

TEST(ClothConvexHull_Degenerate) {
    SystemAllocator allocator;
    cloth_convex::ClothConvexHull hull(allocator);
    const Vec3 single[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(1.0f, 2.0f, 3.0f)};
    auto solved = cloth_convex::SolveClothConvexHull(Span<const Vec3>(single), hull);
    REQUIRE(solved);
    CHECK(!solved.Value());
    CHECK(hull.dimension == 0);

    const Vec3 line[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f), Vec3(2.0f, 2.0f, 2.0f),
                         Vec3(3.0f, 3.0f, 3.0f)};
    solved = cloth_convex::SolveClothConvexHull(Span<const Vec3>(line), hull);
    REQUIRE(solved);
    CHECK(!solved.Value());
    CHECK(hull.dimension == 1);

    const Vec3 plane[] = {Vec3(0.0f, 0.0f, 2.0f), Vec3(4.0f, 0.0f, 2.0f), Vec3(0.0f, 3.0f, 2.0f),
                          Vec3(4.0f, 3.0f, 2.0f), Vec3(1.0f, 1.0f, 2.0f)};
    solved = cloth_convex::SolveClothConvexHull(Span<const Vec3>(plane), hull);
    REQUIRE(solved);
    CHECK(!solved.Value());
    CHECK(hull.dimension == 2);
    CHECK(hull.triangles.IsEmpty());

    // 근사 식 결과와 상관없이 정확히 같은 평면인 넷은 차원 2다.
    solved = cloth_convex::SolveClothConvexHull(Span<const Vec3>(HullCoplanar), hull);
    REQUIRE(solved);
    CHECK(!solved.Value());
    CHECK(hull.dimension == 2);
}

TEST(ClothConvexHull_Cube) {
    SystemAllocator allocator;
    cloth_convex::ClothConvexHull hull(allocator);
    // 꼭짓점 8개와 안쪽 점 하나다.
    const Span<const Vec3> corners(HullCube, HullCubeCorners + 1);
    auto solved = cloth_convex::SolveClothConvexHull(corners, hull);
    REQUIRE(solved);
    REQUIRE(solved.Value());
    CHECK(hull.dimension == 3);
    CHECK(hull.triangles.Size() == 12 * 3);
    CHECK(HullClosed(hull, corners));
    CHECK(!hull.triangles.Contains(static_cast<int32>(HullCubeCorners)));

    Array<Array<int32>> faces(allocator);
    Array<Vec3> normals(allocator);
    REQUIRE(cloth_convex::GetClothConvexHullFaces(hull, corners, faces, normals));
    REQUIRE(faces.Size() == 6);
    REQUIRE(normals.Size() == 6);
    for (usize face = 0; face < faces.Size(); ++face) {
        CHECK(faces[face].Size() == 4);
        // 법선은 축 하나이고 면 정점은 모두 그 축 좌표가 같다.
        const Vec3& normal = normals[face];
        const float length = normal.x * normal.x + normal.y * normal.y + normal.z * normal.z;
        CHECK(length == 1.0f);
        const float plane = Dot(normal, corners[static_cast<usize>(faces[face][0])]);
        for (const int32 vertex : faces[face]) {
            CHECK(Dot(normal, corners[static_cast<usize>(vertex)]) == plane);
        }
    }

    // 면 위 점을 더해도 면 테두리는 꼭짓점 넷이다.
    const Span<const Vec3> withFacePoint(HullCube, HullCubeCorners + 2);
    solved = cloth_convex::SolveClothConvexHull(withFacePoint, hull);
    REQUIRE(solved);
    REQUIRE(solved.Value());
    CHECK(HullClosed(hull, withFacePoint));
    faces.Clear();
    normals.Clear();
    REQUIRE(cloth_convex::GetClothConvexHullFaces(hull, withFacePoint, faces, normals));
    REQUIRE(faces.Size() == 6);
    for (usize face = 0; face < faces.Size(); ++face) {
        CHECK(faces[face].Size() == 4);
        CHECK(!faces[face].Contains(static_cast<int32>(HullCubeCorners + 1)));
    }
}

// UE 차례 대조: 삼각형·이웃 차례가 UE 손 추적과 같고, 면은 삼각형마다 (v1, v2, v0)이다.
TEST(ClothConvexHull_Golden) {
    SystemAllocator allocator;
    const Span<const Vec3> points(HullGoldenPoints);
    cloth_convex::ClothConvexHull hull(allocator);
    auto solved = cloth_convex::SolveClothConvexHull(points, hull);
    REQUIRE(solved);
    REQUIRE(solved.Value());
    CHECK(hull.dimension == 3);
    const usize valueCount = sizeof(HullGoldenTriangles) / sizeof(HullGoldenTriangles[0]);
    REQUIRE(hull.triangles.Size() == valueCount);
    REQUIRE(hull.neighbors.Size() == valueCount);
    for (usize index = 0; index < valueCount; ++index) {
        CHECK(hull.triangles[index] == HullGoldenTriangles[index]);
        CHECK(hull.neighbors[index] == HullGoldenNeighbors[index]);
    }

    CHECK(HullClosed(hull, points));
    Array<Array<int32>> faces(allocator);
    Array<Vec3> normals(allocator);
    REQUIRE(cloth_convex::GetClothConvexHullFaces(hull, points, faces, normals));
    REQUIRE(faces.Size() == valueCount / 3);
    for (usize face = 0; face < faces.Size(); ++face) {
        REQUIRE(faces[face].Size() == 3);
        CHECK(faces[face][0] == HullGoldenTriangles[face * 3 + 1]);
        CHECK(faces[face][1] == HullGoldenTriangles[face * 3 + 2]);
        CHECK(faces[face][2] == HullGoldenTriangles[face * 3]);
    }
}

TEST(ClothConvexHull_Cloud) {
    SystemAllocator allocator;
    Array<Vec3> points(allocator);
    REQUIRE(HullCloud(points, HullCloudSeed, HullCloudCount));
    const Span<const Vec3> view(points.Data(), points.Size());

    cloth_convex::ClothConvexHull hull(allocator);
    auto solved = cloth_convex::SolveClothConvexHull(view, hull);
    REQUIRE(solved);
    REQUIRE(solved.Value());
    CHECK(HullClosed(hull, view));

    // 같은 입력은 같은 출력이다(차례까지).
    cloth_convex::ClothConvexHull again(allocator);
    solved = cloth_convex::SolveClothConvexHull(view, again);
    REQUIRE(solved);
    REQUIRE(again.triangles.Size() == hull.triangles.Size());
    for (usize index = 0; index < hull.triangles.Size(); ++index) {
        CHECK(again.triangles[index] == hull.triangles[index]);
        CHECK(again.neighbors[index] == hull.neighbors[index]);
    }

    // 일반 위치 점이라 면은 삼각형마다 하나이고 테두리는 (v1, v2, v0)이다(WalkBorder 차례).
    Array<Array<int32>> faces(allocator);
    Array<Vec3> normals(allocator);
    REQUIRE(cloth_convex::GetClothConvexHullFaces(hull, view, faces, normals));
    REQUIRE(faces.Size() == hull.triangles.Size() / 3);
    for (usize face = 0; face < faces.Size(); ++face) {
        REQUIRE(faces[face].Size() == 3);
        CHECK(faces[face][0] == HullVertex(hull, face, 1));
        CHECK(faces[face][1] == HullVertex(hull, face, 2));
        CHECK(faces[face][2] == HullVertex(hull, face, 0));
    }
}

} // namespace cloth_convex_hull_tests_file
