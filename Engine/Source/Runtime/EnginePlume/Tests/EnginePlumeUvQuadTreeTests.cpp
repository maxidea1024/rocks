#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>

#include "../Private/PlumeUvQuadTree.h"
#include "../Private/PlumeUvTriangleSearch.h"

// PU8g3c UV quadtree·찾기 시험이다(Docs/Design/Plume/09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md,
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md "UV"). 트리 모양(칸·깊이 한계·나누기 재분배·중복 넣기),
// 방문 차례·경계 닿음·멈춤, 만들기(퇴화·비유한 삼각형 건너뜀, 함수가 받는 값은 삼각형 번호 —
// PUD349), 점·box 찾기(tolerance, 겹친 UV, 분리축, 폭 0 box — PUD349)를 본다.
namespace engine_plume_uv_quad_tree_tests_file {

using namespace rocks;
using plume_hand_test::Need;

using Box = Box2<double>;

constexpr int32 Unit = 1;
// 시험 트리의 칸 1(나누기를 쉽게 부르는 값)이다.
constexpr int32 TinyCapacity = 1;

Box Square(double x, double y, double size) noexcept {
    return Box(Vec2d(x, y), Vec2d(x + size, y + size));
}

// box에 닿는 원소를 방문 차례대로 모은다.
Array<int32> Visit(const PlumeUvQuadTree& tree, const Box& box, Allocator& allocator) noexcept {
    Array<int32> seen(allocator);
    tree.VisitElements(box, [&](int32 triangle) noexcept {
        Need(seen.TryPushBack(triangle).IsOk(), "visit record failed");
        return true;
    });
    return seen;
}

bool Same(Span<const int32> values, std::initializer_list<int32> expected) noexcept {
    if (values.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const int32 value : expected) {
        if (values[index++] != value) {
            return false;
        }
    }

    return true;
}

// 삼각형마다 세 UV를 차례로 둔 accessor다(index triangle·3 + corner).
struct UvList {
    Span<const Vec2d> uvs;

    Vec2d operator()(int32 triangle, int32 corner) const noexcept {
        return uvs[static_cast<usize>(triangle * 3 + corner)];
    }

    int32 Triangles() const noexcept {
        return static_cast<int32>(uvs.Size() / 3);
    }
};

// 노드 node의 자식 quad 노드 번호다.
usize Child(const PlumeUvQuadTree& tree, usize node, int32 quad) noexcept {
    const int32 child = tree.NodeChild(node, quad);
    Need(child != PlumeUvQuadTree::NoChild, "quad tree node has no children");
    return static_cast<usize>(child);
}

// 칸: 잎은 칸 수(8)까지 받고, 하나 더 넣으면 나눠 넷 자식에 다시 나눈다(뿌리 내용 빔). 뿌리는 첫
// 넣기가 만든다. 유효하지 않은 box는 InvalidArgument이고 트리 그대로다.
TEST(EnginePlumeUvQuadTree_Capacity) {
    SystemAllocator allocator;
    PlumeUvQuadTree tree(allocator);
    CHECK(tree.NodeCount() == 0);
    const double corners[4][2] = {{0.1, 0.1}, {0.6, 0.1}, {0.1, 0.6}, {0.6, 0.6}};
    int32 triangle = 0;
    for (const auto& corner : corners) {
        for (int32 copy = 0; copy < 2; ++copy) {
            REQUIRE(tree.Insert(triangle++, Square(corner[0] + 0.1 * copy, corner[1], 0.05)));
        }
    }

    CHECK(tree.NodeCount() == 1);
    CHECK(tree.NodeContents(0).Size() == static_cast<usize>(PlumeUvQuadTree::DefaultNodeCapacity));
    CHECK(tree.NodeChild(0, PlumeUvQuadTree::TopLeft) == PlumeUvQuadTree::NoChild);

    REQUIRE(tree.Insert(triangle++, Square(0.7, 0.7, 0.05)));
    CHECK(tree.NodeCount() == 5);
    CHECK(tree.NodeContents(0).IsEmpty());
    CHECK(Same(tree.NodeContents(Child(tree, 0, PlumeUvQuadTree::BottomLeft)), {0, 1}));
    CHECK(Same(tree.NodeContents(Child(tree, 0, PlumeUvQuadTree::BottomRight)), {2, 3}));
    CHECK(Same(tree.NodeContents(Child(tree, 0, PlumeUvQuadTree::TopLeft)), {4, 5}));
    CHECK(Same(tree.NodeContents(Child(tree, 0, PlumeUvQuadTree::TopRight)), {6, 7, 8}));
    // 자식 영역은 UE Split의 넷이다.
    CHECK(tree.NodeCoverage(Child(tree, 0, PlumeUvQuadTree::TopLeft)) ==
          Box(Vec2d(0.0, 0.5), Vec2d(0.5, 1.0)));
    CHECK(tree.NodeCoverage(Child(tree, 0, PlumeUvQuadTree::BottomRight)) ==
          Box(Vec2d(0.5, 0.0), Vec2d(1.0, 0.5)));

    const usize elements = tree.ElementCount();
    auto rejected = tree.Insert(triangle, Box(Vec2d(0.5, 0.5), Vec2d(0.4, 0.6)));
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(tree.ElementCount() == elements);
    tree.Clear();
    CHECK(tree.NodeCount() == 0);
    CHECK(Visit(tree, Square(0.0, 0.0, 1.0), allocator).IsEmpty());
}

// 깊이 한계: 같은 자리 원소는 나눌 수 있는 동안 나뉘다 깊이 상한의 잎에 쌓인다(끝없는 나누기
// 없음). 상한 0이면 뿌리에만 쌓인다.
TEST(EnginePlumeUvQuadTree_DepthLimit) {
    SystemAllocator allocator;
    constexpr int32 Depth = 2;
    PlumeUvQuadTree tree(allocator, TinyCapacity, Depth);
    for (int32 triangle = 0; triangle < 3; ++triangle) {
        REQUIRE(tree.Insert(triangle, Square(0.01, 0.01, 0.01)));
    }

    // 뿌리 → BottomLeft(깊이 1) → BottomLeft(깊이 2)에 셋.
    CHECK(tree.NodeCount() == 9);
    const usize deepest =
        Child(tree, Child(tree, 0, PlumeUvQuadTree::BottomLeft), PlumeUvQuadTree::BottomLeft);
    CHECK(Same(tree.NodeContents(deepest), {0, 1, 2}));
    CHECK(tree.NodeChild(deepest, PlumeUvQuadTree::BottomLeft) == PlumeUvQuadTree::NoChild);

    PlumeUvQuadTree flat(allocator, TinyCapacity, 0);
    for (int32 triangle = 0; triangle < 3; ++triangle) {
        REQUIRE(flat.Insert(triangle, Square(0.01, 0.01, 0.01)));
    }

    CHECK(flat.NodeCount() == 1);
    CHECK(Same(flat.NodeContents(0), {0, 1, 2}));
}

// 나누기 재분배와 넣기의 중복 기준: 닿는 자식 하나면 그 자식, 여럿이면 넓이 비율이 0.25보다 크면
// 노드에 남고 0.25 이하(같음 포함)면 닿는 자식 모두에 중복된다. 재분배는 노드와 겹친 넓이를 본다.
TEST(EnginePlumeUvQuadTree_Redistribute) {
    SystemAllocator allocator;
    PlumeUvQuadTree tree(allocator, TinyCapacity, PlumeUvQuadTree::DefaultMaxDepth);
    // 넓이 0.36(> 0.25 — 남음)인 원소를 먼저 넣고, 둘째 넣기가 나누기를 부른다.
    REQUIRE(tree.Insert(0, Box(Vec2d(0.2, 0.2), Vec2d(0.8, 0.8))));
    REQUIRE(tree.Insert(1, Square(0.1, 0.1, 0.05)));
    CHECK(Same(tree.NodeContents(0), {0}));
    CHECK(Same(tree.NodeContents(Child(tree, 0, PlumeUvQuadTree::BottomLeft)), {1}));

    // 넓이 정확히 0.25는 남지 않고 네 자식에 중복된다.
    REQUIRE(tree.Insert(2, Box(Vec2d(0.25, 0.25), Vec2d(0.75, 0.75))));
    CHECK(Same(tree.NodeContents(0), {0}));
    for (const int32 quad :
         {PlumeUvQuadTree::TopLeft, PlumeUvQuadTree::TopRight, PlumeUvQuadTree::BottomRight}) {
        CHECK(Same(tree.NodeContents(Child(tree, 0, quad)), {2}));
    }

    // BottomLeft 잎은 칸이 찼으므로 나뉘어 1이 그 BottomLeft로 내려간다. 2는 BottomLeft 중심
    // (0.25, 0.25)에 닿아 네 자식에 걸치고, 그 노드 넓이(0.25)에 대한 비율이 1이라 노드에 남는다.
    const usize bottomLeft = Child(tree, 0, PlumeUvQuadTree::BottomLeft);
    CHECK(Same(tree.NodeContents(bottomLeft), {2}));
    CHECK(Same(tree.NodeContents(Child(tree, bottomLeft, PlumeUvQuadTree::BottomLeft)), {1}));
    CHECK(tree.NodeContents(Child(tree, bottomLeft, PlumeUvQuadTree::TopRight)).IsEmpty());

    // 재분배는 노드와 겹친 넓이를 본다: 뿌리 영역 밖으로 크게 넘친 box도 겹친 넓이가 작으면
    // 중복된다.
    PlumeUvQuadTree outside(allocator, TinyCapacity, PlumeUvQuadTree::DefaultMaxDepth);
    REQUIRE(outside.Insert(0, Box(Vec2d(0.4, -5.0), Vec2d(0.6, 0.4))));
    REQUIRE(outside.Insert(1, Square(0.8, 0.8, 0.05)));
    CHECK(outside.NodeContents(0).IsEmpty());
    CHECK(Same(outside.NodeContents(Child(outside, 0, PlumeUvQuadTree::BottomLeft)), {0}));
    CHECK(Same(outside.NodeContents(Child(outside, 0, PlumeUvQuadTree::BottomRight)), {0}));
}

// 방문 차례: 노드 내용(넣은 차례) 먼저, 이어 BottomLeft·BottomRight·TopLeft·TopRight. 방문 함수는
// 삼각형 번호를 받는다. 경계에 닿기만 해도 방문하고(중심선 위 점은 양쪽 자식), 거짓을 돌려주면
// 바로 멈춘다.
TEST(EnginePlumeUvQuadTree_VisitOrder) {
    SystemAllocator allocator;
    PlumeUvQuadTree tree(allocator, TinyCapacity, PlumeUvQuadTree::DefaultMaxDepth);
    // 끝을 바로 적는다(Square(0.7, 0.7, 0.1)의 0.7 + 0.1은 double로 0.8보다 작아 아래 경계
    // 점 (0.8, 0.8)에 닿지 않는다).
    REQUIRE(tree.Insert(10, Box(Vec2d(0.7, 0.7), Vec2d(0.8, 0.8))));
    REQUIRE(tree.Insert(20, Square(0.1, 0.1, 0.1)));
    REQUIRE(tree.Insert(30, Box(Vec2d(0.1, 0.1), Vec2d(0.9, 0.9))));
    REQUIRE(tree.Insert(40, Square(0.7, 0.1, 0.1)));
    REQUIRE(tree.Insert(50, Square(0.1, 0.7, 0.1)));
    CHECK(Same(Visit(tree, Square(0.0, 0.0, 1.0), allocator).View(), {30, 20, 40, 50, 10}));

    // 원소 box 경계에 닿는 점(0.8, 0.8)과 겹치지 않는 점.
    CHECK(Same(Visit(tree, Box(Vec2d(0.8, 0.8), Vec2d(0.8, 0.8)), allocator).View(), {30, 10}));
    CHECK(Same(Visit(tree, Box(Vec2d(0.95, 0.05), Vec2d(0.95, 0.05)), allocator).View(), {}));

    int32 calls = 0;
    tree.VisitElements(Square(0.0, 0.0, 1.0), [&](int32) noexcept {
        ++calls;
        return false;
    });
    CHECK(calls == Unit);

    // 중심선(x = 0.5)에 닿는 원소는 나누기에서 양쪽 자식에 중복되고, 중심선 위 점은 양쪽 자식을 다
    // 본다(같은 원소를 두 번 본다). 중심선 왼쪽 점은 BottomLeft만 본다.
    PlumeUvQuadTree line(allocator);
    REQUIRE(line.Insert(1, Box(Vec2d(0.45, 0.2), Vec2d(0.5, 0.3))));
    REQUIRE(line.Insert(2, Box(Vec2d(0.5, 0.2), Vec2d(0.55, 0.3))));
    for (int32 filler = 0; filler < PlumeUvQuadTree::DefaultNodeCapacity - 1; ++filler) {
        REQUIRE(line.Insert(100 + filler, Square(0.05 + 0.1 * filler, 0.8, 0.02)));
    }

    REQUIRE(line.NodeCount() == 5);
    CHECK(
        Same(Visit(line, Box(Vec2d(0.5, 0.25), Vec2d(0.5, 0.25)), allocator).View(), {1, 2, 1, 2}));
    CHECK(Same(Visit(line, Box(Vec2d(0.45, 0.25), Vec2d(0.45, 0.25)), allocator).View(), {1}));
}

// 만들기: 퇴화(UV 넓이 < 1e−8)·비유한 UV 삼각형은 건너뛰고, 방문·찾기 결과는 삼각형 번호다 —
// 퇴화 삼각형 0 뒤의 삼각형 1을 찾으면 1이다(UE CPU는 원소 번호 0을 삼각형 번호로 써 좌표를
// 삼각형 0으로 센다 — PUD349).
TEST(EnginePlumeUvQuadTree_BuildSkipsDegenerate) {
    SystemAllocator allocator;
    const double Nan = platform::PlatformMath::QuietNaN<double>();
    const Vec2d uvs[] = {
        Vec2d(0.1, 0.1), Vec2d(0.2, 0.2), Vec2d(0.3, 0.3), // 0: 넓이 0
        Vec2d(0.0, 0.0), Vec2d(1.0, 0.0), Vec2d(0.0, 1.0), // 1
        Vec2d(Nan, 0.0), Vec2d(1.0, 1.0), Vec2d(0.0, 1.0), // 2: 비유한
        Vec2d(1.0, 0.0), Vec2d(1.0, 1.0), Vec2d(0.0, 1.0), // 3
    };
    const UvList list{Span<const Vec2d>(uvs)};
    PlumeUvQuadTree tree(allocator);
    REQUIRE(PlumeBuildUvQuadTree(tree, list.Triangles(), list));
    REQUIRE(tree.ElementCount() == 2);
    CHECK(tree.ElementTriangle(0) == 1);
    CHECK(tree.ElementTriangle(1) == 3);

    Vec3d bary;
    CHECK(PlumeFindUvTriangleAt(tree, list, Vec2d(0.2, 0.25), 0.0f, bary) == 1);
    CHECK(bary == PlumeUvBarycentric(Vec2d(0.2, 0.25), uvs[3], uvs[4], uvs[5]));
    CHECK(PlumeFindUvTriangleAt(tree, list, Vec2d(0.8, 0.7), 0.0f, bary) == 3);
}

// 점 찾기: 좌표 최소 > −tolerance·최대 < 1 + tolerance. 변 위 점은 tolerance 0이면 못 찾고(0 > −0이
// 거짓 — UE 같음) 작은 tolerance로 찾는다. tolerance 안이어도 UV box 밖 점은 방문하지 않아 못
// 찾는다(UE 같음). 못 찾으면 bary는 그대로다. 겹친 UV는 먼저 넣은 삼각형이다.
TEST(EnginePlumeUvQuadTree_FindAt) {
    SystemAllocator allocator;
    const Vec2d uvs[] = {
        Vec2d(0.0, 0.0), Vec2d(0.5, 0.0), Vec2d(0.0, 0.5),
        Vec2d(0.0, 0.0), Vec2d(0.5, 0.0), Vec2d(0.0, 0.5),
    };
    const UvList list{Span<const Vec2d>(uvs)};
    PlumeUvQuadTree tree(allocator);
    REQUIRE(PlumeBuildUvQuadTree(tree, list.Triangles(), list));
    constexpr float Tolerance = 1.0e-4f;

    Vec3d bary;
    CHECK(PlumeFindUvTriangleAt(tree, list, Vec2d(0.1, 0.1), 0.0f, bary) == 0);
    CHECK(bary == PlumeUvBarycentric(Vec2d(0.1, 0.1), uvs[0], uvs[1], uvs[2]));
    CHECK(PlumeFindUvTriangleAt(tree, list, Vec2d(0.25, 0.0), 0.0f, bary) == PlumeUvNoTriangle);
    CHECK(PlumeFindUvTriangleAt(tree, list, Vec2d(0.25, 0.0), Tolerance, bary) == 0);
    // 빗변 바로 밖(box 안) 점은 tolerance로 찾는다.
    CHECK(PlumeFindUvTriangleAt(tree, list, Vec2d(0.25, 0.25001), 0.0f, bary) == PlumeUvNoTriangle);
    CHECK(PlumeFindUvTriangleAt(tree, list, Vec2d(0.25, 0.25001), Tolerance, bary) == 0);

    const Vec3d marker(7.0, 8.0, 9.0);
    bary = marker;
    CHECK(PlumeFindUvTriangleAt(tree, list, Vec2d(0.25, -0.00001), Tolerance, bary) ==
          PlumeUvNoTriangle);
    CHECK(PlumeFindUvTriangleAt(tree, list, Vec2d(0.3, 0.3), Tolerance, bary) == PlumeUvNoTriangle);
    CHECK(bary == marker);
    CHECK(PlumeFindUvTriangleAt(tree, list, Vec2d(0.4, 0.4), Tolerance, bary) == PlumeUvNoTriangle);
}

// box 찾기: 겹치는 첫 삼각형과 box 중심의 좌표. AABB는 겹치지만 빗변 밖인 box는 분리축이 거른다.
// 폭·높이가 0인 box도 같은 검사를 한다(UE는 정규화가 무한이 되어 AABB만 닿아도 냄 — PUD349):
// 빗변 밖 선분 box는 못 찾고, 삼각형 안 점 box는 찾는다.
TEST(EnginePlumeUvQuadTree_FindIn) {
    SystemAllocator allocator;
    const Vec2d uvs[] = {Vec2d(0.0, 0.0), Vec2d(1.0, 0.0), Vec2d(0.0, 1.0)};
    const UvList list{Span<const Vec2d>(uvs)};
    PlumeUvQuadTree tree(allocator);
    REQUIRE(PlumeBuildUvQuadTree(tree, list.Triangles(), list));

    Vec3d bary;
    const Box inside(Vec2d(0.1, 0.1), Vec2d(0.3, 0.2));
    CHECK(PlumeFindUvTriangleIn(tree, list, inside, bary) == 0);
    CHECK(bary == PlumeUvBarycentric(inside.Center(), uvs[0], uvs[1], uvs[2]));
    // 빗변을 걸친 box는 겹친다.
    CHECK(PlumeFindUvTriangleIn(tree, list, Box(Vec2d(0.4, 0.4), Vec2d(0.7, 0.7)), bary) == 0);
    // AABB 안이지만 빗변 밖(x + y > 1)이다.
    CHECK(PlumeFindUvTriangleIn(tree, list, Box(Vec2d(0.8, 0.8), Vec2d(0.9, 0.9)), bary) ==
          PlumeUvNoTriangle);
    CHECK(PlumeFindUvTriangleIn(tree, list, Box(Vec2d(1.5, 1.5), Vec2d(1.6, 1.6)), bary) ==
          PlumeUvNoTriangle);

    // 폭 0 box.
    CHECK(PlumeFindUvTriangleIn(tree, list, Box(Vec2d(0.8, 0.8), Vec2d(0.8, 0.9)), bary) ==
          PlumeUvNoTriangle);
    CHECK(
        !PlumeUvTriangleOverlapsBox(uvs[0], uvs[1], uvs[2], Box(Vec2d(0.8, 0.8), Vec2d(0.8, 0.9))));
    CHECK(PlumeFindUvTriangleIn(tree, list, Box(Vec2d(0.2, 0.1), Vec2d(0.2, 0.3)), bary) == 0);
    // 넓이 0 box(점).
    CHECK(PlumeFindUvTriangleIn(tree, list, Box(Vec2d(0.2, 0.2), Vec2d(0.2, 0.2)), bary) == 0);
    CHECK(bary == PlumeUvBarycentric(Vec2d(0.2, 0.2), uvs[0], uvs[1], uvs[2]));
    CHECK(PlumeFindUvTriangleIn(tree, list, Box(Vec2d(0.9, 0.9), Vec2d(0.9, 0.9)), bary) ==
          PlumeUvNoTriangle);
}

} // namespace engine_plume_uv_quad_tree_tests_file
