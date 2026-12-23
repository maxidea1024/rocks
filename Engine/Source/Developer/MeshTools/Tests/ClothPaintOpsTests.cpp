#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshTools/Clothing/ClothPaintOps.h>
#include <TestSupport/Test.h>

// 천 칠하기 순수 함수 시험이다(Docs/Design/MeshEditor 14장 MX6a). 기대 값은 14.3절 식으로 손으로
// 구한 것이다.
using namespace rocks;
namespace cloth_paint_ops_tests_file {

namespace {

constexpr Vec3 Up(0.0f, 0.0f, 1.0f);

// 한 줄로 이은 삼각형 띠다(xy 평면, z = 0). 앞줄 0·1·2·3은 y = 0, 뒷줄 4·5·6·7은 y = 10이고 x는
// 0·10·20·30이다. 정점 8은 삼각형이 쓰지 않는다(원점에 있음).
constexpr Vec3 StripPositions[] = {
    Vec3(0.0f, 0.0f, 0.0f),   Vec3(10.0f, 0.0f, 0.0f),  Vec3(20.0f, 0.0f, 0.0f),
    Vec3(30.0f, 0.0f, 0.0f),  Vec3(0.0f, 10.0f, 0.0f),  Vec3(10.0f, 10.0f, 0.0f),
    Vec3(20.0f, 10.0f, 0.0f), Vec3(30.0f, 10.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)};
constexpr uint32 StripVertices = 9;
constexpr uint32 StripIndices[] = {0, 1, 4, 1, 5, 4, 1, 2, 5, 2, 6, 5, 2, 3, 6, 3, 7, 6};

ClothPaintSurface Strip() noexcept {
    return {.positions = StripPositions, .indices = StripIndices};
}

template <usize Count>
bool Is(Span<const uint32> found, const uint32 (&wanted)[Count]) noexcept {
    bool same = found.Size() == Count;
    for (usize index = 0; same && index < Count; ++index) {
        same = found[index] == wanted[index];
    }

    return same;
}

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= 1.0e-4f;
}

bool Near(const Vec3& a, const Vec3& b) noexcept {
    return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z);
}

} // namespace

// 이웃은 삼각형 차례로 처음 나온 순서이고 겹치지 않는다. 쓰지 않는 정점과 표 밖은 빈다. 잘못된
// index는 거부하고 앞선 표가 남는다.
TEST(ClothPaint_Topology) {
    SystemAllocator allocator;
    ClothPaintTopology topology(allocator);
    CHECK(topology.VertexCount() == 0u && topology.Neighbors(0).IsEmpty());
    REQUIRE(topology.Build(StripIndices, StripVertices));
    CHECK(topology.VertexCount() == StripVertices);
    CHECK(Is(topology.Neighbors(0), {1u, 4u}));
    // 삼각형 (0,1,4)·(1,5,4)·(1,2,5) 차례다.
    CHECK(Is(topology.Neighbors(1), {0u, 4u, 5u, 2u}));
    CHECK(Is(topology.Neighbors(5), {1u, 4u, 2u, 6u}));
    CHECK(topology.Neighbors(8).IsEmpty() && topology.Neighbors(StripVertices).IsEmpty());

    const uint32 outside[] = {0, 1, 9};
    CHECK(topology.Build(outside, StripVertices).Error() == ErrorCode::InvalidArgument);
    CHECK(topology.Build(Span<const uint32>(StripIndices, 4), StripVertices).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(topology.VertexCount() == StripVertices && topology.Neighbors(1).Size() == 4u);
    // 정점을 되풀이하는 삼각형은 자기를 이웃으로 넣지 않는다.
    const uint32 repeated[] = {0, 0, 1};
    REQUIRE(topology.Build(repeated, 2));
    CHECK(Is(topology.Neighbors(0), {1u}) && Is(topology.Neighbors(1), {0u}));
    REQUIRE(topology.Build({}, 0));
    CHECK(topology.VertexCount() == 0u);
}

// 교점: 가까운 면, 뒷면, 변 위, 빗나감, 뒤쪽, 넓이 0. direction 길이는 상관없다.
TEST(ClothPaint_Trace) {
    const ClothPaintSurface strip = Strip();
    const auto down = TraceClothPaint(strip, Vec3d(2.0, 3.0, 50.0), Vec3d(0.0, 0.0, -7.0));
    REQUIRE(down.HasValue());
    CHECK(Near(down.Value().position, Vec3(2.0f, 3.0f, 0.0f)) && Near(down.Value().normal, Up) &&
          down.Value().triangle == 0u);
    // 아래에서 봐도 같은 자리·같은 법선이다.
    const auto below = TraceClothPaint(strip, Vec3d(2.0, 3.0, -50.0), Vec3d(0.0, 0.0, 1.0));
    REQUIRE(below.HasValue());
    CHECK(Near(below.Value().position, Vec3(2.0f, 3.0f, 0.0f)) && Near(below.Value().normal, Up));
    // 두 삼각형이 만나는 변 위는 번호가 작은 삼각형이다.
    const auto edge = TraceClothPaint(strip, Vec3d(5.0, 5.0, 9.0), Vec3d(0.0, 0.0, -1.0));
    REQUIRE(edge.HasValue());
    CHECK(edge.Value().triangle == 0u);
    CHECK(!TraceClothPaint(strip, Vec3d(40.0, 5.0, 9.0), Vec3d(0.0, 0.0, -1.0)).HasValue());
    CHECK(!TraceClothPaint(strip, Vec3d(2.0, 3.0, 9.0), Vec3d(0.0, 0.0, 1.0)).HasValue());
    CHECK(!TraceClothPaint(strip, Vec3d(-5.0, 3.0, 9.0), Vec3d(1.0, 0.0, 0.0)).HasValue());

    // 겹친 두 면은 순서와 상관없이 가까운 쪽이다. 넓이 0 삼각형은 건너뛴다.
    const Vec3 layers[] = {Vec3(0.0f, 0.0f, 0.0f),  Vec3(10.0f, 0.0f, 0.0f),
                           Vec3(0.0f, 10.0f, 0.0f), Vec3(0.0f, 0.0f, 5.0f),
                           Vec3(10.0f, 0.0f, 5.0f), Vec3(0.0f, 10.0f, 5.0f)};
    const uint32 stacked[] = {3, 3, 4, 0, 1, 2, 3, 4, 5};
    const ClothPaintSurface surface{.positions = layers, .indices = stacked};
    const auto top = TraceClothPaint(surface, Vec3d(2.0, 2.0, 9.0), Vec3d(0.0, 0.0, -1.0));
    const auto bottom = TraceClothPaint(surface, Vec3d(2.0, 2.0, -9.0), Vec3d(0.0, 0.0, 1.0));
    REQUIRE(top.HasValue() && bottom.HasValue());
    CHECK(top.Value().triangle == 2u && Near(top.Value().position.z, 5.0f));
    CHECK(bottom.Value().triangle == 1u && Near(bottom.Value().position.z, 0.0f));
}

// 기울고 꺾인 두 삼각형이 함께 쓰는 변을 겨눈 ray는 언제나 하나에 맞는다(반올림으로 둘 다 빗나가지
// 않는다). 유한하지 않은 교점은 맞지 않은 것이다.
TEST(ClothPaint_TraceSharedEdge) {
    RandomStream random(20261224);
    const auto pick = [&random](float low, float high) noexcept {
        return random.NextFloatInRange(low, high);
    };
    uint32 missed = 0;
    for (uint32 round = 0; round < 20000; ++round) {
        const Vec3 fold[] = {Vec3(pick(-20.0f, -5.0f), pick(-9.0f, 9.0f), pick(-9.0f, 9.0f)),
                             Vec3(pick(-3.0f, 3.0f), pick(-20.0f, -10.0f), pick(-9.0f, 9.0f)),
                             Vec3(pick(-3.0f, 3.0f), pick(10.0f, 20.0f), pick(-9.0f, 9.0f)),
                             Vec3(pick(5.0f, 20.0f), pick(-9.0f, 9.0f), pick(-9.0f, 9.0f))};
        const uint32 sides[] = {0, 1, 2, 2, 1, 3};
        const Vec3d origin(pick(-2.0f, 2.0f), pick(-2.0f, 2.0f), 200.0);
        const Vec3d low(fold[1]);
        const Vec3d target = low + (Vec3d(fold[2]) - low) * pick(0.1f, 0.9f);
        const ClothPaintSurface surface{.positions = fold, .indices = sides};
        missed += TraceClothPaint(surface, origin, target - origin).HasValue() ? 0 : 1;
    }

    // 겨눈 점 자체가 반올림되어 변에서 조금 벗어나도 두 삼각형 중 하나 안이다.
    CHECK(missed == 0u);

    const Vec3 flat[] = {Vec3(), Vec3(10.0f, 0.0f, 0.0f), Vec3(0.0f, 10.0f, 0.0f)};
    const uint32 one[] = {0, 1, 2};
    CHECK(!TraceClothPaint({.positions = flat, .indices = one}, Vec3d(0.0, 1.0, 50.0),
                           Vec3d(1.0, 0.0, -1.0e-310))
               .HasValue());
}

// 고르기: 반지름 경계는 든다, 삼각형이 쓰지 않는 정점은 뺀다, 앞면만이면 시점을 등진 삼각형을
// 뺀다. 가장 가까운 정점은 거리가 같으면 번호가 작은 것이다.
TEST(ClothPaint_CollectAndNearest) {
    SystemAllocator allocator;
    Array<uint32> found(allocator);
    REQUIRE(found.TryPushBack(77));
    ClothPaintBrush brush{
        .position = Vec3(), .viewPosition = Vec3(0.0f, 0.0f, 100.0f), .radius = 10.0f};
    REQUIRE(CollectClothPaintVertices(Strip(), brush, found));
    CHECK(Is(found.View(), {0u, 1u, 4u}));
    brush.radius = 9.9f;
    REQUIRE(CollectClothPaintVertices(Strip(), brush, found));
    CHECK(Is(found.View(), {0u}));

    // 앞면 판정은 UE처럼 법선 반대쪽에서 본 면이다(Dot(시점 − a, 법선) < 0).
    brush.frontFacingOnly = true;
    REQUIRE(CollectClothPaintVertices(Strip(), brush, found));
    CHECK(found.IsEmpty() && !NearestClothPaintVertex(Strip(), brush).HasValue());
    brush.viewPosition = Vec3(0.0f, 0.0f, -100.0f);
    REQUIRE(CollectClothPaintVertices(Strip(), brush, found));
    CHECK(Is(found.View(), {0u}));

    brush.frontFacingOnly = false;
    brush.position = Vec3(15.0f, 5.0f, 0.0f);
    brush.radius = 20.0f;
    const auto nearest = NearestClothPaintVertex(Strip(), brush);
    REQUIRE(nearest.HasValue());
    // 1·2·5·6이 같은 거리다.
    CHECK(nearest.Value() == 1u);
    brush.position = Vec3(18.0f, 8.0f, 0.0f);
    CHECK(NearestClothPaintVertex(Strip(), brush).ValueOr(99u) == 6u);
    brush.position = Vec3(500.0f, 0.0f, 0.0f);
    CHECK(!NearestClothPaintVertex(Strip(), brush).HasValue());
}

// Brush: 안쪽은 Strength 그대로, 바깥으로 줄고, 반지름 밖은 그대로다. 거리는 브러시 평면에 내린
// 것이라 깊이는 상관없다. Falloff 1이면 가장자리까지 같다.
TEST(ClothPaint_Brush) {
    const Vec3 line[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(4.0f, 0.0f, 0.0f), Vec3(6.0f, 0.0f, 0.0f),
                         Vec3(8.0f, 0.0f, 3.0f), Vec3(11.0f, 0.0f, 0.0f)};
    const uint32 all[] = {0, 1, 2, 3, 4};
    const ClothPaintSurface surface{.positions = line, .indices = {}};
    ClothPaintBrush brush{.position = Vec3(), .normal = Up, .radius = 8.0f, .strength = 0.5f};
    float values[] = {0.0f, 0.0f, 20.0f, 7.0f, 7.0f};
    PaintClothVertices(surface, brush, all, 100.0f, values);
    // 거리 6: 세기 0.5 × (1 − (6 − 4) / 4) = 0.25 → 20 × 0.75 + 25 = 40.
    CHECK(values[0] == 50.0f && values[1] == 50.0f && Near(values[2], 40.0f));
    // 거리 8(가장자리)은 세기 0이고, 11은 밖이다.
    CHECK(values[3] == 7.0f && values[4] == 7.0f);

    brush.falloff = 1.0f;
    brush.strength = 1.0f;
    PaintClothVertices(surface, brush, all, 100.0f, values);
    CHECK(values[0] == 100.0f && values[2] == 100.0f && values[3] == 100.0f && values[4] == 7.0f);
}

// Smooth: 평균을 바꾸기 전 값으로 먼저 구한다(차례로 바꾸면 다른 값이 된다). 이웃 없는 정점과
// 고르지 않은 정점은 그대로다.
TEST(ClothPaint_Smooth) {
    SystemAllocator allocator;
    ClothPaintTopology topology(allocator);
    REQUIRE(topology.Build(StripIndices, StripVertices));
    float values[StripVertices] = {10.0f, 20.0f, 0.0f, 0.0f, 40.0f, 0.0f, 0.0f, 0.0f, 9.0f};
    const uint32 some[] = {0, 1, 8};
    REQUIRE(SmoothClothVertices(topology, some, 0.5f, values));
    // 정점 0: 평균 (20 + 40) / 2 = 30 → 20. 정점 1: 평균 (10 + 40 + 0 + 0) / 4 = 12.5 → 16.25.
    CHECK(values[0] == 20.0f && values[1] == 16.25f && values[8] == 9.0f && values[4] == 40.0f);

    const uint32 outside[] = {0, StripVertices};
    CHECK(SmoothClothVertices(topology, outside, 0.5f, values).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(SmoothClothVertices(topology, some, 0.5f, Span<float>(values, 8)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(values[0] == 20.0f);
}

// Fill: 문턱 안의 이어진 정점만 채운다. 끊긴 조각과 문턱 밖 너머는 그대로다. 문턱은 시작 정점의 옛
// 값 기준이다(퍼지며 밀리지 않는다).
TEST(ClothPaint_Fill) {
    SystemAllocator allocator;
    ClothPaintTopology topology(allocator);
    REQUIRE(topology.Build(StripIndices, StripVertices));
    float values[StripVertices] = {1.0f, 1.5f, 5.0f, 1.0f, 2.0f, 2.6f, 5.0f, 1.0f, 1.0f};
    REQUIRE(FillClothVertices(topology, 0, 1.0f, 100.0f, values));
    CHECK(values[0] == 100.0f && values[1] == 100.0f && values[4] == 100.0f);
    // 5(2.6)는 1.5·2.0과는 가깝지만 시작 값에서 1.6 떨어졌다. 3·7은 값이 같아도 이어지지 않는다.
    CHECK(values[5] == 2.6f && values[2] == 5.0f && values[3] == 1.0f && values[7] == 1.0f &&
          values[8] == 1.0f);

    // 문턱 0이면 같은 값만이다. 이미 채운 값은 지나가지 않는다.
    float flat[StripVertices] = {4.0f, 9.0f, 4.0f, 4.0f, 9.0f, 9.0f, 4.0f, 4.0f, 4.0f};
    REQUIRE(FillClothVertices(topology, 3, 0.0f, 9.0f, flat));
    CHECK(flat[3] == 9.0f && flat[2] == 9.0f && flat[6] == 9.0f && flat[7] == 9.0f &&
          flat[0] == 4.0f);

    // 채움 값이 문턱 안이어도 이미 그 값인 정점은 지나가지 않는다(0–1–2 사슬).
    const uint32 chain[] = {0, 1, 1, 1, 2, 2};
    ClothPaintTopology links(allocator);
    REQUIRE(links.Build(chain, 3));
    float gate[] = {4.0f, 9.0f, 4.0f};
    REQUIRE(FillClothVertices(links, 0, 5.0f, 9.0f, gate));
    CHECK(gate[0] == 9.0f && gate[1] == 9.0f && gate[2] == 4.0f);

    CHECK(FillClothVertices(topology, StripVertices, 0.0f, 1.0f, flat).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(FillClothVertices(topology, 0, 0.0f, 1.0f, Span<float>(flat, 8)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(flat[0] == 4.0f);
}

// Gradient: 거리 제곱 비다(거리 비가 아니다). 두 집합이 같은 자리면 시작 값이다. 집합이 비거나
// 번호가 밖이면 그대로다.
TEST(ClothPaint_Gradient) {
    const uint32 starts[] = {0, 4};
    const uint32 ends[] = {3, 7};
    float values[StripVertices] = {};
    REQUIRE(ApplyClothGradient(StripPositions, starts, ends, 0.0f, 100.0f, values));
    CHECK(values[0] == 0.0f && values[4] == 0.0f && values[3] == 100.0f && values[7] == 100.0f);
    // x = 10: 100 / (100 + 400) = 0.2, x = 20: 0.8.
    CHECK(Near(values[1], 20.0f) && Near(values[5], 20.0f) && Near(values[2], 80.0f));

    // 정점 0과 8은 같은 자리다.
    const uint32 same[] = {8};
    REQUIRE(ApplyClothGradient(StripPositions, Span<const uint32>(starts, 1), same, 5.0f, 9.0f,
                               values));
    CHECK(values[0] == 5.0f && values[8] == 5.0f && Near(values[3], 7.0f));

    const uint32 outside[] = {StripVertices};
    values[0] = 3.0f;
    CHECK(ApplyClothGradient(StripPositions, {}, ends, 0.0f, 1.0f, values).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(ApplyClothGradient(StripPositions, starts, outside, 0.0f, 1.0f, values).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(ApplyClothGradient(StripPositions, starts, ends, 0.0f, 1.0f, Span<float>(values, 8))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(values[0] == 3.0f);
}

} // namespace cloth_paint_ops_tests_file
