#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/GlyphGeometryResolve.h>

using namespace rocks;
namespace glyph_geometry_resolve_tests_file {

// 윤곽의 교차 풀기 시험이다(Docs/Design/Font 14.8·14.11절). 모양마다 결과의 윤곽 수와 채움을 보고,
// 채움은 해석기와 다른 방법(곡선을 잘게 나눈 선분의 회전수)으로 센다.

namespace {

using text::GeometryEdgeKind;
using text::GeometryPoint;
using text::GeometryResolution;
using text::GlyphGeometry;

// 채움을 셀 때 곡선을 나누는 수다.
constexpr int32 FlattenSteps = 48;

// 경계에 이보다 가까운 점은 견주지 않는다(곡선을 나눈 오차).
constexpr double FillMargin = 0.5;

struct Shape {
    explicit Shape(Allocator& allocator) noexcept : geometry(allocator) {
        geometry.unitsPerEm = 1000;
    }

    // 점을 차례로 잇는 닫힌 다각형을 더한다.
    void Polygon(std::initializer_list<GeometryPoint> points) noexcept {
        const GeometryPoint* previous = points.begin() + (points.size() - 1);
        for (const GeometryPoint& point : points) {
            Edge({*previous, point});
            previous = &point;
        }

        Close();
    }

    // 점 2–4개의 edge를 더한다.
    void Edge(std::initializer_list<GeometryPoint> points) noexcept {
        CHECK(static_cast<bool>(
            geometry.edgeKinds.TryPushBack(static_cast<GeometryEdgeKind>(points.size() - 1))));
        for (const GeometryPoint& point : points) {
            CHECK(static_cast<bool>(geometry.points.TryPushBack(point)));
        }
    }

    void Close() noexcept {
        CHECK(static_cast<bool>(
            geometry.contourEdgeEnds.TryPushBack(static_cast<uint32>(geometry.edgeKinds.Size()))));
    }

    GlyphGeometry geometry;
};

// 곡선의 점이다.
void Evaluate(const GeometryPoint* points, uint32 degree, double t, double& x, double& y) noexcept {
    double xs[4] = {};
    double ys[4] = {};
    for (uint32 index = 0; index <= degree; ++index) {
        xs[index] = static_cast<double>(points[index].x);
        ys[index] = static_cast<double>(points[index].y);
    }

    for (uint32 level = degree; level != 0; --level) {
        for (uint32 index = 0; index < level; ++index) {
            xs[index] = math::Lerp(xs[index], xs[index + 1], t);
            ys[index] = math::Lerp(ys[index], ys[index + 1], t);
        }
    }

    x = xs[0];
    y = ys[0];
}

struct Fill {
    int32 winding = 0;
    double squaredDistance = 1.0e30;
};

// (x, y)의 회전수와 가장 가까운 경계까지의 거리다.
Fill FillAt(const GlyphGeometry& geometry, double x, double y) noexcept {
    Fill fill;
    usize point = 0;
    for (const GeometryEdgeKind kind : geometry.edgeKinds) {
        const uint32 degree = static_cast<uint32>(kind);
        const GeometryPoint* points = &geometry.points[point];
        point += degree + 1;
        double x0 = 0.0;
        double y0 = 0.0;
        Evaluate(points, degree, 0.0, x0, y0);
        const int32 steps = degree == 1 ? 1 : FlattenSteps;
        for (int32 step = 1; step <= steps; ++step) {
            double x1 = 0.0;
            double y1 = 0.0;
            Evaluate(points, degree, static_cast<double>(step) / steps, x1, y1);
            if ((y0 <= y) != (y1 <= y) && x0 + (y - y0) * (x1 - x0) / (y1 - y0) > x) {
                fill.winding += y1 > y0 ? 1 : -1;
            }

            const double dx = x1 - x0;
            const double dy = y1 - y0;
            const double length = dx * dx + dy * dy;
            const double t = length == 0.0
                                 ? 0.0
                                 : math::Clamp(((x - x0) * dx + (y - y0) * dy) / length, 0.0, 1.0);
            fill.squaredDistance =
                math::Min(fill.squaredDistance,
                          math::Square(x0 + dx * t - x) + math::Square(y0 + dy * t - y));
            x0 = x1;
            y0 = y1;
        }
    }

    return fill;
}

bool IsFilled(const GlyphGeometry& geometry, double x, double y) noexcept {
    return FillAt(geometry, x, y).winding != 0;
}

// 두 윤곽의 채움이 [0, 1000] 상자의 고정 seed 점들에서 같은지다. 원본 경계 가까이는 건너뛴다.
bool HasSameFill(const GlyphGeometry& before, const GlyphGeometry& after,
                 int32 samples = 400) noexcept {
    RandomStream random(1234);
    for (int32 index = 0; index < samples; ++index) {
        const double x = static_cast<double>(random.NextFloatInRange(-10.0f, 1010.0f));
        const double y = static_cast<double>(random.NextFloatInRange(-10.0f, 1010.0f));
        const Fill fill = FillAt(before, x, y);
        if (fill.squaredDistance > FillMargin * FillMargin &&
            (fill.winding != 0) != IsFilled(after, x, y)) {
            return false;
        }
    }

    return true;
}

bool IsSame(const GlyphGeometry& a, const GlyphGeometry& b) noexcept {
    if (a.unitsPerEm != b.unitsPerEm || a.points.Size() != b.points.Size() ||
        a.edgeKinds.Size() != b.edgeKinds.Size() ||
        a.contourEdgeEnds.Size() != b.contourEdgeEnds.Size()) {
        return false;
    }

    bool same = true;
    for (usize index = 0; index < a.points.Size(); ++index) {
        same = same && a.points[index] == b.points[index];
    }

    for (usize index = 0; index < a.edgeKinds.Size(); ++index) {
        same = same && a.edgeKinds[index] == b.edgeKinds[index];
    }

    for (usize index = 0; index < a.contourEdgeEnds.Size(); ++index) {
        same = same && a.contourEdgeEnds[index] == b.contourEdgeEnds[index];
    }

    return same;
}

void Copy(const GlyphGeometry& from, GlyphGeometry& to) noexcept {
    to.Clear();
    to.unitsPerEm = from.unitsPerEm;
    CHECK(static_cast<bool>(to.points.TryAppend(from.points.View())));
    CHECK(static_cast<bool>(to.edgeKinds.TryAppend(from.edgeKinds.View())));
    CHECK(static_cast<bool>(to.contourEdgeEnds.TryAppend(from.contourEdgeEnds.View())));
}

// shape를 풀어 결과 종류를 돌려준다. 채움이 같은지, 풀지 않았으면 점까지 그대로인지, 푼 것을 다시
// 풀 것이 없는지를 함께 본다.
GeometryResolution Resolve(Shape& shape) noexcept {
    SystemAllocator allocator;
    GlyphGeometry before(allocator);
    Copy(shape.geometry, before);
    auto resolved = text::ResolveGlyphGeometry(shape.geometry);
    CHECK(resolved);
    if (!resolved) {
        return GeometryResolution::Unresolved;
    }

    if (resolved.Value() != GeometryResolution::Resolved) {
        CHECK(IsSame(before, shape.geometry));
        return resolved.Value();
    }

    CHECK(HasSameFill(before, shape.geometry));
    CHECK(shape.geometry.unitsPerEm == before.unitsPerEm);
    auto again = text::ResolveGlyphGeometry(shape.geometry);
    CHECK(again && again.Value() == GeometryResolution::Unchanged);
    return resolved.Value();
}

usize ContourCount(const Shape& shape) noexcept {
    return shape.geometry.contourEdgeEnds.Size();
}

bool HasPoint(const Shape& shape, float x, float y) noexcept {
    constexpr float Tolerance = 0.02f;
    for (const GeometryPoint& point : shape.geometry.points) {
        if (math::Abs(point.x - x) <= Tolerance && math::Abs(point.y - y) <= Tolerance) {
            return true;
        }
    }

    return false;
}

// 시계 방향(글꼴의 바깥 윤곽) 상자다.
void Box(Shape& shape, float left, float bottom, float right, float top) noexcept {
    shape.Polygon({{left, bottom}, {left, top}, {right, top}, {right, bottom}});
}

// 반시계 방향 상자다.
void ReversedBox(Shape& shape, float left, float bottom, float right, float top) noexcept {
    shape.Polygon({{left, bottom}, {right, bottom}, {right, top}, {left, top}});
}

} // namespace

TEST(TextLayout_ResolveKeepsCleanOutlines) {
    SystemAllocator allocator;
    // 구멍이 있는 상자다. 전체가 뒤집혀도 그대로 둔다(거리장 생성이 뒤집는다).
    Shape ring(allocator);
    Box(ring, 100, 100, 900, 900);
    ReversedBox(ring, 300, 300, 700, 700);
    CHECK(Resolve(ring) == GeometryResolution::Unchanged);

    Shape reversed(allocator);
    ReversedBox(reversed, 100, 100, 900, 900);
    Box(reversed, 300, 300, 700, 700);
    CHECK(Resolve(reversed) == GeometryResolution::Unchanged);

    // 곡선끼리 매끈하게 이어진 원과, 꼭짓점만 닿은 두 마름모다. 광선이 꼭짓점 높이를 지나도 된다.
    Shape circle(allocator);
    circle.Edge({{100, 500}, {100, 900}, {500, 900}});
    circle.Edge({{500, 900}, {900, 900}, {900, 500}});
    circle.Edge({{900, 500}, {900, 100}, {500, 100}});
    circle.Edge({{500, 100}, {100, 100}, {100, 500}});
    circle.Close();
    CHECK(Resolve(circle) == GeometryResolution::Unchanged);

    Shape diamonds(allocator);
    diamonds.Polygon({{100, 500}, {300, 700}, {500, 500}, {300, 300}});
    diamonds.Polygon({{500, 500}, {700, 700}, {900, 500}, {700, 300}});
    CHECK(Resolve(diamonds) == GeometryResolution::Unchanged);

    Shape empty(allocator);
    CHECK(Resolve(empty) == GeometryResolution::Unchanged);
}

TEST(TextLayout_ResolveSplitsASelfCrossingContour) {
    SystemAllocator allocator;
    // 8자다. 두 삼각형의 방향이 반대지만 nonzero라 모두 채운다.
    Shape bow(allocator);
    bow.Polygon({{100, 100}, {900, 900}, {900, 100}, {100, 900}});
    CHECK(Resolve(bow) == GeometryResolution::Resolved);
    CHECK(ContourCount(bow) == 2 && HasPoint(bow, 500, 500));
    CHECK(IsFilled(bow.geometry, 200, 500) && IsFilled(bow.geometry, 800, 500) &&
          !IsFilled(bow.geometry, 500, 800));

    // 한 윤곽이 두 번 감은 별이다. 가운데(회전수 2)도 채움이고 안쪽 변은 없어진다.
    Shape star(allocator);
    star.Polygon({{500, 950}, {765, 135}, {72, 639}, {928, 639}, {235, 135}});
    CHECK(Resolve(star) == GeometryResolution::Resolved);
    CHECK(ContourCount(star) == 1 && star.geometry.edgeKinds.Size() == 10);
    CHECK(IsFilled(star.geometry, 500, 500));

    // 'e'처럼 가로획이 제 몸을 뚫은 윤곽이다. 바깥과 구멍 둘이 된다.
    Shape hook(allocator);
    hook.Polygon({{100, 100},
                  {100, 900},
                  {900, 900},
                  {900, 400},
                  {50, 400},
                  {50, 500},
                  {800, 500},
                  {800, 800},
                  {200, 800},
                  {200, 200},
                  {900, 200},
                  {900, 100}});
    CHECK(Resolve(hook) == GeometryResolution::Resolved);
    CHECK(ContourCount(hook) == 2 && !IsFilled(hook.geometry, 500, 650) &&
          IsFilled(hook.geometry, 150, 450));
}

TEST(TextLayout_ResolveHandlesCurves) {
    SystemAllocator allocator;
    // 3차 곡선 하나가 고리를 이루며 자신과 만난다.
    Shape loop(allocator);
    loop.Edge({{200, 100}, {1200, 900}, {-200, 900}, {800, 100}});
    loop.Edge({{800, 100}, {200, 100}});
    loop.Close();
    CHECK(Resolve(loop) == GeometryResolution::Resolved);
    CHECK(IsFilled(loop.geometry, 500, 600) && IsFilled(loop.geometry, 500, 150));

    // 2차 곡선 둘이 두 점에서 만난다. 자르지 않은 edge의 점은 그대로다.
    Shape lens(allocator);
    lens.Edge({{100, 300}, {500, 1100}, {900, 300}});
    lens.Edge({{900, 300}, {100, 300}});
    lens.Close();
    lens.Edge({{100, 600}, {900, 600}});
    lens.Edge({{900, 600}, {500, -200}, {100, 600}});
    lens.Close();
    CHECK(Resolve(lens) == GeometryResolution::Resolved);
    CHECK(ContourCount(lens) == 1 && IsFilled(lens.geometry, 500, 450));

    // 거의 수평인 획과 곡선의 교차다(정수로 반올림하면 채움이 크게 어긋나는 모양).
    Shape slanted(allocator);
    slanted.Polygon({{203, 640}, {802, 639}, {802, 560}, {203, 561}});
    slanted.Edge({{250, 400}, {260, 600}, {330, 800}});
    slanted.Edge({{330, 800}, {420, 800}});
    slanted.Edge({{420, 800}, {340, 600}, {340, 400}});
    slanted.Edge({{340, 400}, {250, 400}});
    slanted.Close();
    CHECK(Resolve(slanted) == GeometryResolution::Resolved);
    CHECK(ContourCount(slanted) == 1);
}

TEST(TextLayout_ResolveUsesTheNonzeroRule) {
    SystemAllocator allocator;
    // 겹친 두 상자는 방향이 같으면 하나가 된다.
    Shape same(allocator);
    Box(same, 100, 100, 600, 600);
    Box(same, 400, 400, 900, 900);
    CHECK(Resolve(same) == GeometryResolution::Resolved);
    CHECK(ContourCount(same) == 1 && same.geometry.edgeKinds.Size() == 8 &&
          IsFilled(same.geometry, 500, 500));

    // 방향이 반대면 겹친 곳의 회전수가 0이라 빈다.
    Shape opposite(allocator);
    Box(opposite, 100, 100, 600, 600);
    ReversedBox(opposite, 400, 400, 900, 900);
    CHECK(Resolve(opposite) == GeometryResolution::Resolved);
    CHECK(!IsFilled(opposite.geometry, 500, 500) && IsFilled(opposite.geometry, 200, 200) &&
          IsFilled(opposite.geometry, 800, 800));

    // 같은 방향의 안쪽 윤곽은 구멍이 아니다(비트맵 글자와 같다).
    Shape inner(allocator);
    Box(inner, 100, 100, 900, 900);
    Box(inner, 300, 300, 700, 700);
    CHECK(Resolve(inner) == GeometryResolution::Resolved);
    CHECK(ContourCount(inner) == 1 && IsFilled(inner.geometry, 500, 500));

    // 떨어진 두 윤곽의 방향이 다르면 한쪽으로 맞춘다.
    Shape mixed(allocator);
    Box(mixed, 100, 100, 400, 400);
    ReversedBox(mixed, 600, 600, 900, 900);
    CHECK(Resolve(mixed) == GeometryResolution::Resolved);
    CHECK(ContourCount(mixed) == 2);
}

TEST(TextLayout_ResolveHandlesSharedEdges) {
    SystemAllocator allocator;
    // 변의 일부가 겹친 두 상자다. 겹친 변은 없어지고 하나가 된다.
    Shape beside(allocator);
    Box(beside, 100, 100, 500, 900);
    Box(beside, 500, 300, 900, 700);
    CHECK(Resolve(beside) == GeometryResolution::Resolved);
    CHECK(ContourCount(beside) == 1 && IsFilled(beside.geometry, 500, 500));

    // 꼭짓점이 상대 변의 가운데에 닿기만 한 것은 바꿀 것이 없다.
    Shape touch(allocator);
    Box(touch, 100, 100, 500, 900);
    touch.Polygon({{500, 500}, {700, 700}, {900, 500}, {700, 300}});
    CHECK(Resolve(touch) == GeometryResolution::Unchanged);

    // 나갔다가 온 길로 돌아오는 가시는 없어진다.
    Shape spike(allocator);
    spike.Polygon({{100, 100}, {100, 500}, {500, 500}, {900, 500}, {500, 500}, {500, 100}});
    CHECK(Resolve(spike) == GeometryResolution::Resolved);
    CHECK(ContourCount(spike) == 1 && !HasPoint(spike, 900, 500));

    // 완전히 같은 두 윤곽은 하나가 되고, 방향이 반대면 모두 없어진다.
    for (const bool curved : {false, true}) {
        const auto add = [curved](Shape& shape, bool reversed) noexcept {
            const GeometryPoint a{200, 200};
            const GeometryPoint b{800, 200};
            const GeometryPoint middle{500, curved ? 1400.0f : 800.0f};
            if (curved && reversed) {
                shape.Edge({b, middle, a});
                shape.Edge({a, b});
            } else if (curved) {
                shape.Edge({a, middle, b});
                shape.Edge({b, a});
            } else if (reversed) {
                shape.Polygon({a, b, middle});
                return;
            } else {
                shape.Polygon({a, middle, b});
                return;
            }

            shape.Close();
        };
        Shape twice(allocator);
        add(twice, false);
        add(twice, false);
        CHECK(Resolve(twice) == GeometryResolution::Resolved);
        CHECK(ContourCount(twice) == 1 && IsFilled(twice.geometry, 500, 300));

        Shape cancelled(allocator);
        add(cancelled, false);
        add(cancelled, true);
        CHECK(Resolve(cancelled) == GeometryResolution::Resolved);
        CHECK(ContourCount(cancelled) == 0 && cancelled.geometry.Empty());
    }
}

TEST(TextLayout_ResolveKeepsWhatItCannotResolve) {
    SystemAllocator allocator;
    // 글꼴 좌표의 범위를 넘는다.
    Shape huge(allocator);
    huge.Polygon({{100, 100}, {90000, 900}, {900, 100}, {100, 900}});
    CHECK(Resolve(huge) == GeometryResolution::Unresolved);

    // 점의 수가 edge와 맞지 않는다.
    Shape torn(allocator);
    Box(torn, 100, 100, 900, 900);
    CHECK(static_cast<bool>(torn.geometry.points.TryPopBack()));
    CHECK(Resolve(torn) == GeometryResolution::Unresolved);

    // 모르는 종류의 edge다.
    Shape unknown(allocator);
    Box(unknown, 100, 100, 900, 900);
    unknown.geometry.edgeKinds[0] = static_cast<GeometryEdgeKind>(7);
    CHECK(Resolve(unknown) == GeometryResolution::Unresolved);
    unknown.geometry.edgeKinds[0] = static_cast<GeometryEdgeKind>(0);
    CHECK(Resolve(unknown) == GeometryResolution::Unresolved);

    // 닫히지 않은 윤곽이다. 교차가 있어 이어야 하지만 이을 수 없다.
    Shape open(allocator);
    open.Edge({{100, 100}, {900, 900}});
    open.Edge({{900, 900}, {900, 100}});
    open.Edge({{900, 100}, {100, 900}});
    open.Close();
    CHECK(Resolve(open) == GeometryResolution::Unresolved);
}

// 망가진 글꼴의 글리프 하나가 글자를 그리는 스레드를 오래 붙잡지 못한다. 상한마다 원본으로 둔다.
TEST(TextLayout_ResolveStopsAtItsLimits) {
    SystemAllocator allocator;
    // 톱니가 많아도 교차가 없으면 상한에 닿지 않는다(이웃 edge가 함께 쓰는 점은 세지 않는다).
    constexpr int32 Teeth = 1500;
    Shape saw(allocator);
    GeometryPoint current{0, 0};
    const auto lineTo = [&current](Shape& shape, GeometryPoint next) noexcept {
        shape.Edge({current, next});
        current = next;
    };
    for (int32 index = 0; index < Teeth; ++index) {
        lineTo(saw, {static_cast<float>(index * 20 + 10), 1000});
        lineTo(saw, {static_cast<float>(index * 20 + 20), 500});
    }

    lineTo(saw, {static_cast<float>(Teeth * 20), 0});
    lineTo(saw, {0, 0});
    saw.Close();
    CHECK(Resolve(saw) == GeometryResolution::Unchanged);

    // 두 점을 오가기만 하는 선분이다. 서로 같은 edge라 교점은 없고 구간만 많다.
    Shape pacing(allocator);
    current = {100, 100};
    for (int32 index = 0; index < 5000; ++index) {
        lineTo(pacing, {900, 500});
        lineTo(pacing, {100, 100});
    }

    pacing.Close();
    CHECK(Resolve(pacing) == GeometryResolution::Unresolved);

    // 만나지 않는 나란한 곡선이다. 교점은 없고 쌍마다 나누는 횟수가 많다.
    Shape waves(allocator);
    current = {0, 0};
    for (int32 index = 0; index < 500; ++index) {
        const float y = static_cast<float>(index * 32);
        const GeometryPoint left{0, y};
        const GeometryPoint right{32000, y};
        const bool forward = index % 2 == 0;
        const GeometryPoint next = forward ? right : left;
        lineTo(waves, forward ? left : right);
        waves.Edge({current, {16000, y + 8000}, next});
        current = next;
    }

    lineTo(waves, {0, 0});
    waves.Close();
    CHECK(Resolve(waves) == GeometryResolution::Unresolved);

    // 가로줄과 세로줄이 모두 만나는 격자다. 교점이 많다.
    Shape grid(allocator);
    for (int32 index = 0; index < 60; ++index) {
        const float low = static_cast<float>(index * 16);
        Box(grid, low, 0, low + 8, 1000);
        Box(grid, 0, low, 1000, low + 8);
    }

    CHECK(Resolve(grid) == GeometryResolution::Unresolved);
}

TEST(TextLayout_ResolveKeepsTheInputWhenOutOfMemory) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    const auto make = [](Shape& shape) noexcept {
        Box(shape, 100, 100, 600, 600);
        Box(shape, 400, 400, 900, 900);
        shape.Edge({{200, 100}, {1200, 900}, {-200, 900}, {800, 100}});
        shape.Edge({{800, 100}, {200, 100}});
        shape.Close();
    };
    bool finished = false;
    uint64 attempt = 1;
    for (; !finished && attempt < 500; ++attempt) {
        Shape shape(allocator);
        make(shape);
        GlyphGeometry before(system);
        Copy(shape.geometry, before);
        allocator.FailOnAttempt(attempt);
        auto resolved = text::ResolveGlyphGeometry(shape.geometry);
        allocator.DisableFailure();
        if (resolved) {
            CHECK(resolved.Value() == GeometryResolution::Resolved);
            finished = true;
        } else {
            CHECK(resolved.Error() == ErrorCode::OutOfMemory && IsSame(before, shape.geometry));
        }
    }

    CHECK(finished && attempt > 10);
}

TEST(TextLayout_ResolveKeepsTheFillOfRandomOutlines) {
    constexpr int32 Shapes = 300;
    SystemAllocator allocator;
    RandomStream random(20261230);
    int32 resolvedCount = 0;
    int32 unresolvedCount = 0;
    int32 wrongCount = 0;
    for (int32 index = 0; index < Shapes; ++index) {
        // 정수 격자의 점을 이은 윤곽 1–3개다. 성긴 격자는 겹친 변과 점을 자주 만든다.
        const bool coarse = index % 3 == 0;
        const auto point = [&random, coarse]() noexcept {
            const int32 step = coarse ? 100 : 1;
            return GeometryPoint{
                static_cast<float>(random.NextInt32InRange(0, 1000 / step) * step),
                static_cast<float>(random.NextInt32InRange(0, 1000 / step) * step)};
        };
        Shape shape(allocator);
        const int32 contours = random.NextInt32InRange(1, 3);
        for (int32 contour = 0; contour < contours; ++contour) {
            const GeometryPoint first = point();
            GeometryPoint current = first;
            const int32 edges = random.NextInt32InRange(3, 8);
            for (int32 edge = 0; edge < edges; ++edge) {
                const GeometryPoint next = edge + 1 == edges ? first : point();
                switch (random.NextInt32InRange(1, 3)) {
                case 1:
                    shape.Edge({current, next});
                    break;
                case 2:
                    shape.Edge({current, point(), next});
                    break;
                default:
                    shape.Edge({current, point(), point(), next});
                    break;
                }

                current = next;
            }

            shape.Close();
        }

        GlyphGeometry before(allocator);
        Copy(shape.geometry, before);
        auto resolved = text::ResolveGlyphGeometry(shape.geometry);
        REQUIRE(resolved);
        resolvedCount += resolved.Value() == GeometryResolution::Resolved ? 1 : 0;
        unresolvedCount += resolved.Value() == GeometryResolution::Unresolved ? 1 : 0;
        wrongCount += HasSameFill(before, shape.geometry, 100) ? 0 : 1;
    }

    CHECK(resolvedCount > Shapes * 9 / 10);
    // 접힌 곡선이 제 몸을 따라 돌아오면 교점 상한에 걸려 원본으로 둔다.
    CHECK(unresolvedCount <= Shapes / 50);
    CHECK(wrongCount == 0);
}

} // namespace glyph_geometry_resolve_tests_file
