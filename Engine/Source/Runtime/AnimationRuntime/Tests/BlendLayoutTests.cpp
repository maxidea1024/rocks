#include <AnimationRuntime/Blend/AnimationBlendInput.h>
#include <AnimationRuntime/Blend/AnimationBlendLayout.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AB2 시험이다(Docs/Design/AnimationBlend 4장, 8.2절): 입력 정리, 직선과 삼각형과 격자의 표본 찾기.
namespace rocks::test {
namespace blend_layout_tests_file {

namespace {

constexpr float WeightTolerance = 1.0e-5f;

AnimationBlendAxis Axis(float min, float max, uint32 divisions = 4) noexcept {
    AnimationBlendAxis axis;
    axis.min = min;
    axis.max = max;
    axis.gridDivisions = divisions;
    return axis;
}

struct Point {
    float x = 0.0f;
    float y = 0.0f;
};

// 되풀이할 수 있는 의사 난수다.
class Random {
public:
    explicit Random(uint32 seed) noexcept : state_(seed) {
    }

    uint32 Below(uint32 limit) noexcept {
        constexpr uint32 Multiplier = 1664525u;
        constexpr uint32 Increment = 1013904223u;
        constexpr uint32 HighBits = 16;
        state_ = state_ * Multiplier + Increment;
        return (state_ >> HighBits) % limit;
    }

    // 0에서 1까지다.
    float Unit() noexcept {
        constexpr uint32 Steps = 65536;
        return static_cast<float>(Below(Steps)) / static_cast<float>(Steps - 1);
    }

private:
    uint32 state_;
};

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : axes(allocator), samples(allocator), layout(allocator) {
    }

    bool Add(Point point) noexcept {
        AnimationBlendSample sample;
        sample.position = Vec2(point.x, point.y);
        return samples.TryPushBack(sample).IsOk();
    }

    template <usize Count>
    bool Fill(const Point (&points)[Count]) noexcept {
        for (const Point& point : points) {
            if (!Add(point)) {
                return false;
            }
        }

        return true;
    }

    Result<void>
    Build(bool useGrid = false,
          AnimationBlendDiagonal diagonal = AnimationBlendDiagonal::Tangential) noexcept {
        return BuildAnimationBlendLayout(axes.View(), samples.View(), useGrid, diagonal, layout);
    }

    AnimationBlendWeights Find(double x, double y, uint32 start = 0) const noexcept {
        AnimationBlendWeights out;
        uint32 triangle = start;
        FindAnimationBlendWeights(axes.View(), layout, Vec2d(x, y), triangle, out);
        return out;
    }

    Array<AnimationBlendAxis> axes;
    Array<AnimationBlendSample> samples;
    AnimationBlendLayout layout;
};

float WeightOf(const AnimationBlendWeights& weights, uint32 sample) noexcept {
    for (const AnimationBlendWeight& weight : weights) {
        if (weight.sample == sample) {
            return weight.weight;
        }
    }

    return 0.0f;
}

// 합이 1이고, 가중이 0보다 크고, 큰 순서로 놓였는지다.
bool IsWellFormed(const AnimationBlendWeights& weights) noexcept {
    float total = 0.0f;
    for (usize index = 0; index < weights.Size(); ++index) {
        total += weights[index].weight;
        if (!(weights[index].weight > 0.0f) ||
            (index > 0 && weights[index].weight > weights[index - 1].weight)) {
            return false;
        }
    }

    return !weights.IsEmpty() && Near(total, 1.0f, WeightTolerance);
}

// 가중으로 섞은 표본의 위치다(범위로 나눈 좌표).
Vec2d BlendPosition(const Scene& scene, const AnimationBlendWeights& weights) noexcept {
    Vec2d out;
    for (const AnimationBlendWeight& weight : weights) {
        out = out + scene.layout.positions[weight.sample] * static_cast<double>(weight.weight);
    }

    return out;
}

// blended가 표본들을 감싸는 볼록한 영역에서 point에 가장 가까운 점인지다. 가장 가까운 점이면 어느
// 표본도 point 쪽으로 더 나와 있지 않다. 안에 있는 점이면 둘이 같다.
bool IsClosestInHull(const Scene& scene, Vec2d point, Vec2d blended, double tolerance) noexcept {
    const Vec2d outward = point - blended;
    for (const Vec2d& position : scene.layout.positions) {
        const Vec2d toSample = position - blended;
        if (outward.x * toSample.x + outward.y * toSample.y > tolerance) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(BlendInput_ClampAndWrap) {
    SystemAllocator allocator;
    Array<AnimationBlendAxis> axes(allocator);
    REQUIRE(axes.TryPushBack(Axis(0.0f, 600.0f)) && axes.TryPushBack(Axis(-180.0f, 180.0f)));
    axes[1].wrapInput = true;
    struct Case {
        Vec2d input;
        Vec2d expected;
    };

    const Case cases[] = {
        {{300.0, 90.0}, {300.0, 90.0}},
        {{-5.0, 190.0}, {0.0, -170.0}},
        {{601.0, -190.0}, {600.0, 170.0}},
        // 끝은 그대로 남고, 범위의 정수 배만큼 벗어나면 넘어간 쪽의 끝이다.
        {{0.0, 180.0}, {0.0, 180.0}},
        {{0.0, -180.0}, {0.0, -180.0}},
        {{0.0, 540.0}, {0.0, 180.0}},
        {{0.0, -540.0}, {0.0, -180.0}},
        {{0.0, 3700.0}, {0.0, 100.0}},
        {{0.0, -3700.0}, {0.0, -100.0}},
    };
    for (const Case& item : cases) {
        const Vec2d clamped = ClampAnimationBlendInput(axes.View(), item.input);
        CHECK(clamped.x == item.expected.x && clamped.y == item.expected.y);
    }

    const Vec2d normalized = NormalizeAnimationBlendInput(axes.View(), Vec2d(150.0, 90.0));
    CHECK(normalized.x == 0.25 && normalized.y == 0.75);
    // 축이 하나면 y는 보지 않는다.
    REQUIRE(axes.TryRemoveAt(1));
    CHECK(ClampAnimationBlendInput(axes.View(), Vec2d(700.0, 5.0)).y == 0.0 &&
          NormalizeAnimationBlendInput(axes.View(), Vec2d(600.0, 5.0)).x == 1.0 &&
          NormalizeAnimationBlendInput(axes.View(), Vec2d(600.0, 5.0)).y == 0.0);
}

// 1차원: 이웃한 두 표본을 섞고, 양 끝을 넘으면 끝 표본이다. 표본의 순서는 상관없다.
TEST(BlendLayout_OneAxis) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.axes.TryPushBack(Axis(0.0f, 600.0f)));
    REQUIRE(scene.Fill({{500.0f, 0.0f}, {100.0f, 0.0f}, {200.0f, 0.0f}}) && scene.Build());
    CHECK(scene.layout.triangles.IsEmpty() && scene.layout.line.Size() == 3);
    const AnimationBlendWeights between = scene.Find(125.0, 0.0);
    REQUIRE(between.Size() == 2 && IsWellFormed(between));
    CHECK(between[0].sample == 1 && Near(between[0].weight, 0.75f, WeightTolerance) &&
          between[1].sample == 2);
    const AnimationBlendWeights wide = scene.Find(425.0, 0.0);
    CHECK(wide.Size() == 2 && wide[0].sample == 0 && Near(wide[0].weight, 0.75f, WeightTolerance));
    // 가중이 같으면 번호가 작은 표본이 먼저다.
    const AnimationBlendWeights middle = scene.Find(350.0, 0.0);
    CHECK(middle.Size() == 2 && middle[0].sample == 0 && middle[1].sample == 2);

    struct Case {
        double input;
        uint32 sample;
    };

    constexpr Case Alone[] = {{100.0, 1}, {200.0, 2}, {500.0, 0}, {0.0, 1}, {-50.0, 1}, {900.0, 0}};
    for (const Case& item : Alone) {
        const AnimationBlendWeights weights = scene.Find(item.input, 0.0);
        CHECK(weights.Size() == 1 && weights[0].sample == item.sample && weights[0].weight == 1.0f);
    }
}

// 표본이 하나거나, 축이 둘이어도 한 축에만 퍼져 있으면 1차원이다.
TEST(BlendLayout_DegenerateAxes) {
    SystemAllocator allocator;
    Scene single(allocator);
    REQUIRE(single.axes.TryPushBack(Axis(0.0f, 1.0f)) && single.axes.TryPushBack(Axis(0.0f, 1.0f)));
    REQUIRE(single.Add({0.5f, 0.5f}) && single.Build(true));
    CHECK(single.layout.grid.Size() == 1);
    CHECK(single.Find(0.0, 1.0).Size() == 1 && single.Find(0.0, 1.0)[0].weight == 1.0f);
    REQUIRE(single.Build());
    CHECK(single.Find(1.0, 0.0).Size() == 1 && single.Find(1.0, 0.0)[0].weight == 1.0f);

    Scene vertical(allocator);
    REQUIRE(vertical.axes.TryPushBack(Axis(0.0f, 100.0f)) &&
            vertical.axes.TryPushBack(Axis(-1.0f, 1.0f)));
    REQUIRE(vertical.Fill({{50.0f, 1.0f}, {50.0f, -1.0f}, {50.0f, 0.0f}}) && vertical.Build());
    CHECK(vertical.layout.line.Size() == 3);
    const AnimationBlendWeights weights = vertical.Find(0.0, 0.75);
    CHECK(weights.Size() == 2 && weights[0].sample == 0 &&
          Near(weights[0].weight, 0.75f, WeightTolerance) && weights[1].sample == 2);
    // 격자도 y축만 쓴다.
    REQUIRE(vertical.Build(true));
    CHECK(vertical.layout.gridCounts[0] == 1 && vertical.layout.gridCounts[1] == 5);
    CHECK(Near(WeightOf(vertical.Find(99.0, 0.75), 0), 0.75f, WeightTolerance));
}

// 비스듬한 직선: 표본이 직선에서 조금 벗어나도 이웃한 점을 잇는 선분에서 섞는다.
TEST(BlendLayout_SlantedLine) {
    SystemAllocator allocator;
    Scene pair(allocator);
    REQUIRE(pair.axes.TryPushBack(Axis(0.0f, 100.0f)) && pair.axes.TryPushBack(Axis(0.0f, 1.0f)));
    REQUIRE(pair.Fill({{100.0f, 1.0f}, {0.0f, 0.0f}}) && pair.Build());
    // (1, 0)은 범위로 나눈 좌표에서 직선의 가운데에 가장 가깝다.
    const AnimationBlendWeights middle = pair.Find(100.0, 0.0);
    CHECK(middle.Size() == 2 && Near(middle[0].weight, 0.5f, WeightTolerance));
    CHECK(pair.Find(100.0, 1.0).Size() == 1 && pair.Find(100.0, 1.0)[0].sample == 0);

    constexpr float Offset = 3.0e-6f;
    Scene line(allocator);
    REQUIRE(line.axes.TryPushBack(Axis(0.0f, 1.0f)) && line.axes.TryPushBack(Axis(0.0f, 1.0f)));
    REQUIRE(line.Fill({{0.5f, 0.5f + Offset}, {1.0f, 1.0f}, {0.0f, 0.0f}, {0.25f, 0.25f}}) &&
            line.Build());
    CHECK(line.layout.line.Size() == 4 && line.layout.triangles.IsEmpty());
    CHECK(Near(WeightOf(line.Find(0.375, 0.375), 0), 0.5f, 1.0e-3f) &&
          Near(WeightOf(line.Find(0.375, 0.375), 3), 0.5f, 1.0e-3f));
    CHECK(Near(WeightOf(line.Find(0.0, 0.25), 3), 0.5f, 1.0e-3f) &&
          Near(WeightOf(line.Find(0.0, 0.25), 2), 0.5f, 1.0e-3f));

    // 허용 오차보다 벗어나면 얇은 삼각형이다. 표본 위와 그 둘레에서 결과가 튀지 않는다.
    Scene thin(allocator);
    REQUIRE(thin.axes.TryPushBack(Axis(0.0f, 1.0f)) && thin.axes.TryPushBack(Axis(0.0f, 1.0f)));
    REQUIRE(thin.Fill({{0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.503f}}) && thin.Build());
    CHECK(thin.layout.triangles.Size() == 1);
    constexpr double Distances[] = {-0.2, -1.0e-5, -1.0e-13, 0.0, 1.0e-13, 5.0e-4, 2.0e-3, 0.2};
    for (double distance : Distances) {
        const AnimationBlendWeights weights = thin.Find(0.25 - distance, 0.25 + distance);
        CHECK(IsWellFormed(weights));
        CHECK(IsClosestInHull(thin, Vec2d(0.25 - distance, 0.25 + distance),
                              BlendPosition(thin, weights), 1.0e-6));
    }
}

// 직선에 손으로 놓은 표본은 소수 자리를 반올림한 만큼 벗어난다. 이웃한 표본끼리만 섞는다.
TEST(BlendLayout_RoundedLine) {
    constexpr uint32 SampleCount = 8;
    constexpr uint32 InputCount = 200;
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.axes.TryPushBack(Axis(0.0f, 600.0f)) &&
            scene.axes.TryPushBack(Axis(-180.0f, 180.0f)));
    REQUIRE(scene.Fill({{0.0f, -180.0f},
                        {85.7f, -128.6f},
                        {171.4f, -77.1f},
                        {257.1f, -25.7f},
                        {342.9f, 25.7f},
                        {428.6f, 77.1f},
                        {514.3f, 128.6f},
                        {600.0f, 180.0f}}) &&
            scene.Build());
    CHECK(scene.layout.line.Size() == SampleCount && scene.layout.triangles.IsEmpty());
    for (uint32 input = 0; input <= InputCount; ++input) {
        const double share = static_cast<double>(input) / InputCount;
        const AnimationBlendWeights weights = scene.Find(600.0 * share, -180.0 + 360.0 * share);
        CHECK(IsWellFormed(weights) && weights.Size() <= 2);
        CHECK(weights.Size() < 2 || weights[0].sample + 1 == weights[1].sample ||
              weights[1].sample + 1 == weights[0].sample);
    }
}

// 거의 한 직선이거나 한곳에 몰린 배치: 어느 삼각형에서 찾기 시작해도 표본 위의 입력은 그 표본이다.
// 뾰족한 끝을 지난 점을 삼각형 안으로 보면 먼 표본이 나온다.
TEST(BlendLayout_EveryStart) {
    constexpr uint32 ClusterCount = 20;
    SystemAllocator allocator;
    Scene flat(allocator);
    Scene cluster(allocator);
    Scene zigzag(allocator);
    Scene* const scenes[] = {&flat, &cluster, &zigzag};
    for (Scene* scene : scenes) {
        REQUIRE(scene->axes.TryPushBack(Axis(0.0f, 1.0f)) &&
                scene->axes.TryPushBack(Axis(0.0f, 1.0f)));
    }

    REQUIRE(
        flat.Fill({{0.0f, 0.0f}, {1.0f, 0.0f}, {0.5f, 0.00005f}, {0.5f, 1.0f}, {0.51f, 0.0001f}}));
    REQUIRE(cluster.Fill({{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}}));
    Random random(3);
    for (uint32 index = 0; index < ClusterCount; ++index) {
        REQUIRE(cluster.Add({0.5f + 0.01f * random.Unit(), 0.5f + 0.01f * random.Unit()}));
    }

    // 직선에서 벗어난 거리에 견주어 간격이 짧아 직선이 아니다.
    REQUIRE(zigzag.Fill({{0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5005f}, {0.501f, 0.5f}}));
    for (const Scene* scene : scenes) {
        REQUIRE(const_cast<Scene*>(scene)->Build() && scene->layout.triangles.Size() > 1);
        for (uint32 sample = 0; sample < scene->samples.Size(); ++sample) {
            const Vec2 at = scene->samples[sample].position;
            for (uint32 start = 0; start <= scene->layout.triangles.Size(); ++start) {
                const AnimationBlendWeights weights =
                    scene->Find(static_cast<double>(at.x), static_cast<double>(at.y), start);
                CHECK(weights[0].sample == sample && weights[0].weight > 0.9999f);
            }
        }
    }
}

// 감싸는 축은 찾기에서도 이어진다. 끝의 입력은 넘어간 쪽의 끝이다.
TEST(BlendLayout_WrappedAxis) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.axes.TryPushBack(Axis(-180.0f, 180.0f)));
    scene.axes[0].wrapInput = true;
    REQUIRE(scene.Fill({{-180.0f, 0.0f}, {0.0f, 0.0f}, {180.0f, 0.0f}}) && scene.Build());
    CHECK(Near(WeightOf(scene.Find(270.0, 0.0), 0), 0.5f, WeightTolerance) &&
          Near(WeightOf(scene.Find(270.0, 0.0), 1), 0.5f, WeightTolerance));
    CHECK(Near(WeightOf(scene.Find(-225.0, 0.0), 2), 0.75f, WeightTolerance));
    CHECK(scene.Find(180.0, 0.0)[0].sample == 2 && scene.Find(-180.0, 0.0)[0].sample == 0 &&
          scene.Find(540.0, 0.0)[0].sample == 2);
}

// 2차원: 삼각형 안의 무게중심 좌표, 변 위, 둘레 밖, 모서리 밖이다.
TEST(BlendLayout_Triangle) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.axes.TryPushBack(Axis(0.0f, 100.0f)) &&
            scene.axes.TryPushBack(Axis(0.0f, 10.0f)));
    REQUIRE(scene.Fill({{100.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 10.0f}}) && scene.Build());
    REQUIRE(scene.layout.triangles.Size() == 1);
    CHECK(scene.layout.perimeter.Size() == 3);
    const AnimationBlendWeights inside = scene.Find(25.0, 5.0);
    REQUIRE(inside.Size() == 3 && IsWellFormed(inside));
    CHECK(Near(WeightOf(inside, 0), 0.25f, WeightTolerance) &&
          Near(WeightOf(inside, 1), 0.25f, WeightTolerance) &&
          Near(WeightOf(inside, 2), 0.5f, WeightTolerance));
    CHECK(inside[0].sample == 2);
    const AnimationBlendWeights edge = scene.Find(75.0, 0.0);
    CHECK(edge.Size() == 2 && Near(WeightOf(edge, 0), 0.75f, WeightTolerance));
    // 빗변 밖이다. 범위로 나눈 좌표에서 (1, 1)은 빗변의 가운데에 가장 가깝다.
    const AnimationBlendWeights outside = scene.Find(100.0, 10.0);
    CHECK(outside.Size() == 2 && Near(WeightOf(outside, 0), 0.5f, WeightTolerance) &&
          Near(WeightOf(outside, 2), 0.5f, WeightTolerance));
    constexpr Point Corners[] = {{100.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 10.0f}};
    for (uint32 sample = 0; sample < 3; ++sample) {
        const AnimationBlendWeights at = scene.Find(static_cast<double>(Corners[sample].x),
                                                    static_cast<double>(Corners[sample].y));
        CHECK(at.Size() == 1 && at[0].sample == sample && at[0].weight == 1.0f);
    }

    // 모서리 밖이면 그 표본 하나다.
    Scene corner(allocator);
    REQUIRE(corner.axes.TryPushBack(Axis(0.0f, 1.0f)) && corner.axes.TryPushBack(Axis(0.0f, 1.0f)));
    REQUIRE(corner.Fill({{0.4f, 0.4f}, {0.6f, 0.4f}, {0.5f, 0.6f}}) && corner.Build());
    CHECK(corner.Find(0.0, 0.0).Size() == 1 && corner.Find(0.0, 0.0)[0].sample == 0);
    CHECK(corner.Find(1.0, 0.0).Size() == 1 && corner.Find(1.0, 0.0)[0].sample == 1);
    CHECK(corner.Find(0.5, 1.0).Size() == 1 && corner.Find(0.5, 1.0)[0].sample == 2);
}

// 직사각형의 대각선이다. 가운데 입력은 대각선 양 끝의 표본을 절반씩 섞는다.
TEST(BlendLayout_Diagonals) {
    struct Case {
        Point low;
        Point high;
        AnimationBlendDiagonal diagonal;
        // 왼쪽 아래에서 오른쪽 위로 가는 대각선인지다.
        bool rising;
    };

    using Diagonal = AnimationBlendDiagonal;
    constexpr Case Cases[] = {
        // 오른쪽 위 사분면에서는 원점을 향하는 대각선이 올라간다.
        {{0.0f, 0.0f}, {100.0f, 100.0f}, Diagonal::Tangential, false},
        {{0.0f, 0.0f}, {100.0f, 100.0f}, Diagonal::Radial, true},
        {{0.0f, 0.0f}, {100.0f, 100.0f}, Diagonal::None, false},
        {{-100.0f, -100.0f}, {0.0f, 0.0f}, Diagonal::Tangential, false},
        {{-100.0f, -100.0f}, {0.0f, 0.0f}, Diagonal::Radial, true},
        // 왼쪽 위 사분면에서는 내려간다.
        {{-100.0f, 0.0f}, {0.0f, 100.0f}, Diagonal::Tangential, true},
        {{-100.0f, 0.0f}, {0.0f, 100.0f}, Diagonal::Radial, false},
        {{-100.0f, 0.0f}, {0.0f, 100.0f}, Diagonal::None, false},
        // 가운데가 축 위에 있으면 x × y가 0이다.
        {{-100.0f, -100.0f}, {100.0f, 100.0f}, Diagonal::Tangential, false},
        {{-100.0f, -100.0f}, {100.0f, 100.0f}, Diagonal::Radial, true},
    };
    SystemAllocator allocator;
    for (const Case& item : Cases) {
        Scene scene(allocator);
        REQUIRE(scene.axes.TryPushBack(Axis(-100.0f, 100.0f)) &&
                scene.axes.TryPushBack(Axis(-100.0f, 100.0f)));
        REQUIRE(scene.Fill(
                    {item.low, {item.high.x, item.low.y}, {item.low.x, item.high.y}, item.high}) &&
                scene.Build(false, item.diagonal));
        REQUIRE(scene.layout.triangles.Size() == 2 && scene.layout.perimeter.Size() == 4);
        const AnimationBlendWeights center =
            scene.Find(static_cast<double>(item.low.x + item.high.x) * 0.5,
                       static_cast<double>(item.low.y + item.high.y) * 0.5);
        const uint32 first = item.rising ? 0 : 1;
        const uint32 second = item.rising ? 3 : 2;
        CHECK(center.Size() == 2 && Near(WeightOf(center, first), 0.5f, WeightTolerance) &&
              Near(WeightOf(center, second), 0.5f, WeightTolerance));
    }
}

// 원점을 둘러싼 3×3: 사분면마다 대각선의 방향이 다르다.
TEST(BlendLayout_DiagonalQuadrants) {
    constexpr uint32 Side = 3;
    SystemAllocator allocator;
    for (const AnimationBlendDiagonal diagonal :
         {AnimationBlendDiagonal::Tangential, AnimationBlendDiagonal::Radial}) {
        Scene scene(allocator);
        REQUIRE(scene.axes.TryPushBack(Axis(-1.0f, 1.0f)) &&
                scene.axes.TryPushBack(Axis(-1.0f, 1.0f)));
        for (uint32 index = 0; index < Side * Side; ++index) {
            REQUIRE(scene.Add({static_cast<float>(index % Side) - 1.0f,
                               static_cast<float>(index / Side) - 1.0f}));
        }

        REQUIRE(scene.Build(false, diagonal) && scene.layout.triangles.Size() == 8);
        for (uint32 cell = 0; cell < 4; ++cell) {
            const uint32 column = cell % 2;
            const uint32 row = cell / 2;
            const uint32 low = row * Side + column;
            // 오른쪽 위와 왼쪽 아래 칸에서는 원점을 향하는 대각선이 올라간다.
            const bool rising = (column == row) == (diagonal == AnimationBlendDiagonal::Radial);
            const AnimationBlendWeights center =
                scene.Find(static_cast<double>(column) - 0.5, static_cast<double>(row) - 0.5);
            CHECK(center.Size() == 2 && center[0].sample == (rising ? low : low + 1) &&
                  center[1].sample == (rising ? low + Side + 1 : low + Side));
        }
    }

    // 빗변 건너편이 직각삼각형이 아니면 바꾸지 않는다.
    Scene uneven(allocator);
    REQUIRE(uneven.axes.TryPushBack(Axis(0.0f, 100.0f)) &&
            uneven.axes.TryPushBack(Axis(0.0f, 100.0f)));
    REQUIRE(uneven.Fill({{0.0f, 0.0f}, {100.0f, 0.0f}, {0.0f, 100.0f}, {90.0f, 100.0f}}) &&
            uneven.Build());
    const AnimationBlendWeights kept = uneven.Find(45.0, 50.0);
    CHECK(Near(WeightOf(kept, 0), 0.5f, WeightTolerance) &&
          Near(WeightOf(kept, 3), 0.5f, WeightTolerance));
}

// 한 원 위의 점 여덟은 뒤집는 순서가 결과를 정한다. UE의 생성기를 옮긴 것과 같은 결과다.
TEST(BlendLayout_CircleOrder) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.axes.TryPushBack(Axis(-4.0f, 4.0f)) && scene.axes.TryPushBack(Axis(-4.0f, 4.0f)));
    REQUIRE(scene.Fill({{3.0f, 1.0f},
                        {1.0f, 3.0f},
                        {-1.0f, 3.0f},
                        {-3.0f, 1.0f},
                        {-3.0f, -1.0f},
                        {-1.0f, -3.0f},
                        {1.0f, -3.0f},
                        {3.0f, -1.0f}}) &&
            scene.Build(false, AnimationBlendDiagonal::None));
    constexpr uint16 Expected[][3] = {{5, 6, 4}, {6, 7, 4}, {7, 3, 4},
                                      {7, 0, 3}, {0, 2, 3}, {0, 1, 2}};
    REQUIRE(scene.layout.triangles.Size() == sizeof(Expected) / sizeof(Expected[0]));
    for (usize index = 0; index < scene.layout.triangles.Size(); ++index) {
        for (usize vertex = 0; vertex < 3; ++vertex) {
            CHECK(scene.layout.triangles[index].samples[vertex] == Expected[index][vertex]);
        }
    }
}

// 무작위 배치: 섞은 위치가 표본들의 볼록한 영역에서 입력에 가장 가깝다. 표본 위의 입력은 그
// 표본이다. 검색의 시작점과 표본의 순서가 결과를 바꾸지 않는다.
TEST(BlendLayout_RandomPlacements) {
    constexpr uint32 SceneCount = 120;
    constexpr uint32 InputCount = 24;
    constexpr double PositionTolerance = 1.0e-5;
    SystemAllocator allocator;
    uint32 triangulated = 0;
    for (uint32 seed = 1; seed <= SceneCount; ++seed) {
        Random random(seed);
        Scene scene(allocator);
        REQUIRE(scene.axes.TryPushBack(Axis(-50.0f, 150.0f)) &&
                scene.axes.TryPushBack(Axis(-2.0f, 2.0f)));
        // 짝수 번은 정수 격자 위에 놓아 한 직선이나 한 원 위의 점이 많이 나오게 한다.
        const bool onLattice = seed % 2 == 0;
        constexpr uint32 LatticeSize = 9;
        bool taken[LatticeSize][LatticeSize] = {};
        const uint32 wanted = 1 + random.Below(40);
        for (uint32 index = 0; index < wanted; ++index) {
            const uint32 column = random.Below(LatticeSize);
            const uint32 row = random.Below(LatticeSize);
            if (onLattice && taken[column][row]) {
                continue;
            }

            taken[column][row] = true;
            const float x =
                onLattice ? static_cast<float>(column) * 0.125f : random.Unit() * 0.9f + 0.05f;
            const float y =
                onLattice ? static_cast<float>(row) * 0.125f : random.Unit() * 0.9f + 0.05f;
            REQUIRE(scene.Add({-50.0f + 200.0f * x, -2.0f + 4.0f * y}));
        }

        REQUIRE(scene.Build());
        triangulated += scene.layout.triangles.IsEmpty() ? 0 : 1;
        for (uint32 sample = 0; sample < scene.samples.Size(); ++sample) {
            const Vec2 at = scene.samples[sample].position;
            const AnimationBlendWeights weights =
                scene.Find(static_cast<double>(at.x), static_cast<double>(at.y));
            CHECK(weights[0].sample == sample && weights[0].weight > 0.9999f);
        }

        // 순서를 뒤집은 배치다.
        Scene reversed(allocator);
        REQUIRE(reversed.axes.TryAppend(scene.axes.View()));
        for (usize index = scene.samples.Size(); index > 0; --index) {
            REQUIRE(reversed.samples.TryPushBack(scene.samples[index - 1]));
        }

        REQUIRE(reversed.Build());
        CHECK(reversed.layout.triangles.Size() == scene.layout.triangles.Size());
        const uint32 last = static_cast<uint32>(scene.samples.Size()) - 1;
        for (uint32 input = 0; input < InputCount; ++input) {
            const double x = -50.0 + 200.0 * static_cast<double>(random.Unit());
            const double y = -2.0 + 4.0 * static_cast<double>(random.Unit());
            const AnimationBlendWeights weights = scene.Find(x, y);
            REQUIRE(IsWellFormed(weights));
            const Vec2d point = NormalizeAnimationBlendInput(scene.axes.View(), Vec2d(x, y));
            CHECK(IsClosestInHull(scene, point, BlendPosition(scene, weights), PositionTolerance));
            const AnimationBlendWeights other =
                scene.Find(x, y, random.Below(static_cast<uint32>(scene.samples.Size()) * 2 + 1));
            const AnimationBlendWeights turned = reversed.Find(x, y);
            for (const AnimationBlendWeight& weight : weights) {
                constexpr float SearchTolerance = 1.0e-4f;
                CHECK(Near(WeightOf(other, weight.sample), weight.weight, SearchTolerance));
                CHECK(Near(WeightOf(turned, last - weight.sample), weight.weight, SearchTolerance));
            }
        }
    }

    CHECK(triangulated > SceneCount / 2);
}

// 외접원 안에 다른 표본이 들어 있는 삼각형이 없다.
TEST(BlendLayout_Delaunay) {
    constexpr uint32 SampleCount = 60;
    constexpr double CircleTolerance = 1.0e-6;
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.axes.TryPushBack(Axis(0.0f, 1.0f)) && scene.axes.TryPushBack(Axis(0.0f, 1.0f)));
    Random random(7);
    for (uint32 index = 0; index < SampleCount; ++index) {
        REQUIRE(scene.Add({random.Unit(), random.Unit()}));
    }

    REQUIRE(scene.Build(false, AnimationBlendDiagonal::None));
    const auto distance = [](Vec2d left, Vec2d right) noexcept {
        return math::Sqrt((left.x - right.x) * (left.x - right.x) +
                          (left.y - right.y) * (left.y - right.y));
    };
    for (const AnimationBlendTriangle& triangle : scene.layout.triangles) {
        const Vec2d a = scene.layout.positions[triangle.samples[0]];
        const Vec2d b = scene.layout.positions[triangle.samples[1]] - a;
        const Vec2d c = scene.layout.positions[triangle.samples[2]] - a;
        const double twiceArea = b.x * c.y - b.y * c.x;
        REQUIRE(twiceArea > 0.0);
        const double bb = b.x * b.x + b.y * b.y;
        const double cc = c.x * c.x + c.y * c.y;
        const Vec2d center =
            a + Vec2d(c.y * bb - b.y * cc, b.x * cc - c.x * bb) * (1.0 / (2.0 * twiceArea));
        const double radius = distance(center, a);
        for (const Vec2d& position : scene.layout.positions) {
            // 반지름이 큰 원에서는 판정의 허용 오차가 거리로 크게 보인다.
            CHECK(distance(center, position) >
                  radius - CircleTolerance * (1.0 + radius) / twiceArea);
        }
    }

    // 볼록한 영역의 삼각형 수는 2n − 2 − (둘레의 점 수)다.
    CHECK(scene.layout.triangles.Size() == 2 * SampleCount - 2 - scene.layout.perimeter.Size());
}

// 표본 수의 상한에서도 만들 수 있고, 모두 한 원 위에 놓인 격자 배치도 끝난다.
TEST(BlendLayout_MaxSamples) {
    constexpr uint32 Side = 16;
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.axes.TryPushBack(Axis(0.0f, 15.0f, 64)) &&
            scene.axes.TryPushBack(Axis(0.0f, 15.0f, 64)));
    for (uint32 index = 0; index < Side * Side; ++index) {
        REQUIRE(scene.Add({static_cast<float>(index % Side), static_cast<float>(index / Side)}));
    }

    REQUIRE(scene.Build(true));
    CHECK(scene.layout.triangles.Size() == (Side - 1) * (Side - 1) * 2 &&
          scene.layout.perimeter.Size() == (Side - 1) * 4 && scene.layout.grid.Size() == 65 * 65);
    // (7, 9)는 격자점이 아니라서 결과가 무뎌진다. 격자를 쓰지 않으면 그 표본 하나다.
    constexpr uint32 Center = 9 * Side + 7;
    const AnimationBlendWeights blurred = scene.Find(7.0, 9.0);
    CHECK(IsWellFormed(blurred) && blurred[0].sample == Center && blurred[0].weight > 0.75f);
    REQUIRE(scene.Build());
    CHECK(scene.Find(7.0, 9.0).Size() == 1 && scene.Find(7.0, 9.0)[0].sample == Center);
}

// 격자: 격자점 위에서는 삼각형의 결과와 같고, 사이에서는 네 점을 섞는다.
TEST(BlendLayout_Grid) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.axes.TryPushBack(Axis(0.0f, 100.0f, 4)) &&
            scene.axes.TryPushBack(Axis(0.0f, 1.0f, 2)));
    REQUIRE(scene.Fill({{0.0f, 0.0f}, {100.0f, 0.0f}, {0.0f, 1.0f}}));
    Scene plain(allocator);
    REQUIRE(plain.axes.TryAppend(scene.axes.View()) &&
            plain.samples.TryAppend(scene.samples.View()) && plain.Build());
    REQUIRE(scene.Build(true) && scene.layout.grid.Size() == 5 * 3);
    constexpr Point GridInside[] = {{0.0f, 0.0f}, {25.0f, 0.5f}, {50.0f, 0.5f}, {75.0f, 0.0f}};
    for (const Point& point : GridInside) {
        const double x = static_cast<double>(point.x);
        const double y = static_cast<double>(point.y);
        for (uint32 sample = 0; sample < 3; ++sample) {
            CHECK(Near(WeightOf(scene.Find(x, y), sample), WeightOf(plain.Find(x, y), sample),
                       WeightTolerance));
        }
    }

    // 삼각형 안에서는 선형이라 격자점 사이도 같다.
    const AnimationBlendWeights between = scene.Find(12.5, 0.25);
    CHECK(IsWellFormed(between) && Near(WeightOf(between, 1), 0.125f, WeightTolerance) &&
          Near(WeightOf(between, 2), 0.25f, WeightTolerance));

    // 밖의 격자점은 축의 원래 단위로 잰다. (100, 1)에서 빗변까지는 x가 훨씬 길어 (100, 0)에 가깝다.
    // 빗변 위의 자리는 1 ÷ (100² + 1)이다.
    CHECK(Near(WeightOf(plain.Find(100.0, 1.0), 1), 0.5f, WeightTolerance));
    CHECK(Near(WeightOf(scene.Find(100.0, 1.0), 1), 0.9999f, WeightTolerance));
    // 격자점 (75, 0.5)의 가장 가까운 자리 (25·100 + 0.5) ÷ 10001과 이웃 셋을 절반씩 섞는다. 이웃은
    // (100, 0.5)의 0.5 ÷ 10001, (75, 1)의 2501 ÷ 10001, (100, 1)의 1 ÷ 10001이다.
    const float expected = static_cast<float>((2500.5 + 0.5 + 2501.0 + 1.0) / (4.0 * 10001.0));
    CHECK(Near(WeightOf(scene.Find(87.5, 0.75), 2), expected, WeightTolerance));

    // 비스듬한 직선의 격자점도 원래 단위로 잰다.
    Scene line(allocator);
    REQUIRE(line.axes.TryPushBack(Axis(0.0f, 100.0f, 1)) &&
            line.axes.TryPushBack(Axis(0.0f, 1.0f, 1)));
    REQUIRE(line.Fill({{0.0f, 0.0f}, {50.0f, 0.5f}, {100.0f, 1.0f}}) && line.Build(true));
    CHECK(Near(WeightOf(line.Find(100.0, 0.0), 2), 0.9998f, WeightTolerance));

    // 1차원 격자는 격자점 사이를 선형으로 섞는다. 표본 20은 격자점이 아니라서 결과가 무뎌진다.
    Scene single(allocator);
    REQUIRE(single.axes.TryPushBack(Axis(0.0f, 100.0f, 4)));
    REQUIRE(single.Fill({{0.0f, 0.0f}, {20.0f, 0.0f}, {100.0f, 0.0f}}) && single.Build(true));
    // 격자점 25는 표본 1이 0.9375, 2가 0.0625다.
    const AnimationBlendWeights blurred = single.Find(20.0, 0.0);
    CHECK(Near(WeightOf(blurred, 0), 0.2f, WeightTolerance) &&
          Near(WeightOf(blurred, 1), 0.75f, WeightTolerance) &&
          Near(WeightOf(blurred, 2), 0.05f, WeightTolerance));
    CHECK(single.Find(100.0, 0.0).Size() == 1 && single.Find(100.0, 0.0)[0].sample == 2);
}

// 같은 클립의 같은 한 장은 작은 번호 하나로 합친다. 움직이는 표본과 시간이 다른 한 장은 합치지
// 않는다.
TEST(BlendLayout_MergedSamples) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.axes.TryPushBack(Axis(0.0f, 4.0f)));
    REQUIRE(scene.Fill({{0.0f, 0.0f}, {1.0f, 0.0f}, {2.0f, 0.0f}, {3.0f, 0.0f}, {4.0f, 0.0f}}));
    for (uint32 index = 1; index < 5; ++index) {
        scene.samples[index].useSingleFrame = true;
        scene.samples[index].singleFrameTime = 0.5f;
    }

    scene.samples[3].singleFrameTime = 0.25f;
    scene.samples[4].clip = 1;
    REQUIRE(scene.Build());
    const uint16 expected[] = {0, 1, 1, 3, 4};
    for (usize index = 0; index < 5; ++index) {
        CHECK(scene.layout.mergedSamples[index] == expected[index]);
    }

    const AnimationBlendWeights merged = scene.Find(1.75, 0.0);
    CHECK(merged.Size() == 1 && merged[0].sample == 1 && merged[0].weight == 1.0f);
    CHECK(scene.Find(0.5, 0.0).Size() == 2);
    const AnimationBlendWeights different = scene.Find(2.5, 0.0);
    CHECK(different.Size() == 2 && different[0].sample == 1 && different[1].sample == 3);
    CHECK(scene.Find(3.5, 0.0).Size() == 2);

    // 격자에서는 둘러싼 네 점의 표본을 합친다. 네 모서리가 모두 같은 한 장이다.
    Scene grid(allocator);
    REQUIRE(grid.axes.TryPushBack(Axis(0.0f, 1.0f, 1)) &&
            grid.axes.TryPushBack(Axis(0.0f, 1.0f, 1)));
    REQUIRE(grid.Fill({{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}}));
    for (AnimationBlendSample& sample : grid.samples) {
        sample.useSingleFrame = true;
    }

    REQUIRE(grid.Build(true));
    const AnimationBlendWeights same = grid.Find(0.25, 0.75);
    CHECK(same.Size() == 1 && same[0].sample == 0 && same[0].weight == 1.0f);
}

TEST(BlendLayout_AllocationFailures) {
    constexpr uint32 MaxAttempts = 1000;
    SystemAllocator allocator;
    NFailAllocator failing(allocator);
    Scene slanted(allocator);
    Scene spread(allocator);
    for (Scene* scene : {&slanted, &spread}) {
        REQUIRE(scene->axes.TryPushBack(Axis(0.0f, 1.0f)) &&
                scene->axes.TryPushBack(Axis(0.0f, 1.0f)));
        REQUIRE(scene->Fill({{0.0f, 0.0f}, {0.5f, 0.5f}, {1.0f, 1.0f}}));
    }

    REQUIRE(spread.Fill({{1.0f, 0.0f}, {0.0f, 1.0f}, {0.25f, 0.5f}}));
    for (const Scene* scene : {&slanted, &spread}) {
        uint32 failures = 0;
        for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
            AnimationBlendLayout layout(failing);
            // 이미 만든 배치에 다시 만든다. 실패하면 앞의 것이 남는다.
            REQUIRE(BuildAnimationBlendLayout(scene->axes.View(), scene->samples.View().Left(1),
                                              false, AnimationBlendDiagonal::Tangential, layout));
            failing.FailOnAttempt(attempt);
            const auto built =
                BuildAnimationBlendLayout(scene->axes.View(), scene->samples.View(), true,
                                          AnimationBlendDiagonal::Tangential, layout);
            failing.DisableFailure();
            if (built) {
                CHECK(layout.grid.Size() == 25);
                break;
            }

            CHECK(built.Error() == ErrorCode::OutOfMemory && layout.positions.Size() == 1 &&
                  layout.line.Size() == 1 && layout.triangles.IsEmpty() && layout.grid.IsEmpty());
            ++failures;
        }

        CHECK(failures > 0 && failures < MaxAttempts);
    }
}

} // namespace blend_layout_tests_file
} // namespace rocks::test
