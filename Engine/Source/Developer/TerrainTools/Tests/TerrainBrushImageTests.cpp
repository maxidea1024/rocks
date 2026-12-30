// 붓 그림 시험이다(Docs/Design/Terrain 8.9.4절 — 에디터 데이터 빌드): 그림의 보간과 이음매, 자리의
// 세 식을 손으로 계산한 값과 견주기, 설정의 검사, 포인터를 따라 도는 각도.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Brush/TerrainBrushDirection.h>
#include <TerrainTools/Brush/TerrainBrushImage.h>
#include <TerrainTools/Brush/TerrainBrushImageValues.h>
#include <TerrainTools/Brush/TerrainImagePlacement.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_brush_image_tests_file {

namespace {

constexpr double ImageTolerance = 1.0e-9;
constexpr double ImageQuarterTurn = math::Pi<double> / 2.0;
constexpr IntVec2 ImageSize{4, 2};

SharedPtr<const TerrainBrushImage> ImageOf(IntVec2 size, Span<const uint8> values) noexcept {
    Array<uint8> copy(TerrainAllocator());
    if (!copy.TryAppend(values)) {
        return {};
    }

    auto made = TerrainBrushImage::Create(size, Move(copy));
    return made ? Move(made.Value()) : SharedPtr<const TerrainBrushImage>();
}

bool ImageNear(double value, double expected) noexcept {
    return math::Abs(value - expected) <= ImageTolerance;
}

bool ImageNear(const Vec2d& value, const Vec2d& expected) noexcept {
    return ImageNear(value.x, expected.x) && ImageNear(value.y, expected.y);
}

// 되풀이하는 그림에서 같은 texel인지다.
bool ImageSameTexel(const Vec2d& value, const Vec2d& expected) noexcept {
    const auto same = [](double left, double right, int32 size) noexcept {
        const double apart = TerrainImagePlacement::Wrap(left - right, size);
        return apart <= ImageTolerance || static_cast<double>(size) - apart <= ImageTolerance;
    };
    return same(value.x, expected.x, ImageSize.x) && same(value.y, expected.y, ImageSize.y);
}

} // namespace

TEST(Terrain_BrushImageSamples) {
    const uint8 pair[] = {0, 255};
    const SharedPtr<const TerrainBrushImage> row = ImageOf(IntVec2(2, 1), pair);
    REQUIRE(row);
    CHECK(row->Sample(Vec2d(0.0, 0.0)) == 0.0f);
    CHECK(row->Sample(Vec2d(1.0, 0.0)) == 1.0f);
    CHECK(row->Sample(Vec2d(0.5, 0.0)) == 0.5f);
    // 오른쪽 끝은 왼쪽 끝과 이어진다.
    CHECK(row->Sample(Vec2d(1.5, 0.0)) == 0.5f);
    CHECK(row->Sample(Vec2d(2.0, 5.0)) == 0.0f);
    CHECK(row->Sample(Vec2d(-1.0, -3.0)) == 1.0f);
    CHECK(row->Sample(Vec2d(-0.5, 0.0)) == 0.5f);

    // 가로 0.25, 세로 0.75 자리다: 0.25 × 0.25. 두 몫을 서로 바꾸면 0.5625가 된다.
    const uint8 corner[] = {0, 255, 0, 0};
    const SharedPtr<const TerrainBrushImage> square = ImageOf(IntVec2(2, 2), corner);
    REQUIRE(square);
    CHECK(math::Abs(square->Sample(Vec2d(0.25, 0.75)) - 0.0625f) <= 1.0e-6f);
}

TEST(Terrain_BrushImageRefuses) {
    const auto refused = [](IntVec2 size, usize count) noexcept {
        Array<uint8> values(TerrainAllocator());
        if (!values.TryResize(count)) {
            return false;
        }

        auto made = TerrainBrushImage::Create(size, Move(values));
        return !made && made.Error() == ErrorCode::InvalidArgument && values.Size() == count;
    };
    CHECK(refused(IntVec2(0, 1), 0));
    CHECK(refused(IntVec2(-2, -2), 4));
    CHECK(refused(IntVec2(2, 2), 3));
    CHECK(refused(IntVec2(2, 2), 5));
    CHECK(refused(IntVec2(TerrainBrushImage::MaxSide + 1, 1),
                  static_cast<usize>(TerrainBrushImage::MaxSide) + 1));
}

TEST(Terrain_BrushImageWraps) {
    CHECK(TerrainImagePlacement::Wrap(-1.0, 4) == 3.0);
    CHECK(TerrainImagePlacement::Wrap(4.0, 4) == 0.0);
    CHECK(TerrainImagePlacement::Wrap(9.5, 4) == 1.5);
    // 길이를 더하면 길이와 같아지는 작은 음수도 범위 안이다.
    CHECK(TerrainImagePlacement::Wrap(-1.0e-20, 4) == 0.0);
}

// 바깥 원에 닿는 정사각형의 한 변이 8정점이면 4×2 그림은 정점마다 0.5 texel이다.
TEST(Terrain_BrushImageStamp) {
    const Vec2d center(10.0, 10.0);
    const double radius = 8.0 / math::Sqrt(2.0);
    const TerrainImagePlacement flat = TerrainImagePlacement::Stamp(ImageSize, center, radius, 0.0);
    CHECK(ImageNear(flat.TexelAt(center), Vec2d(2.0, 1.0)));
    CHECK(ImageNear(flat.TexelAt(Vec2d(12.0, 10.0)), Vec2d(3.0, 1.0)));
    CHECK(ImageNear(flat.TexelAt(Vec2d(10.0, 8.0)), Vec2d(2.0, 0.0)));
    CHECK(!flat.repeats);
    CHECK(flat.Covers(Vec2d(3.0, 1.0)));
    CHECK(flat.Covers(Vec2d(0.0, 0.0)));
    CHECK(!flat.Covers(Vec2d(3.001, 1.0)));
    CHECK(!flat.Covers(Vec2d(2.0, 1.001)));
    CHECK(!flat.Covers(Vec2d(-0.001, 0.0)));

    const TerrainImagePlacement turned =
        TerrainImagePlacement::Stamp(ImageSize, center, radius, ImageQuarterTurn);
    CHECK(ImageNear(turned.TexelAt(center), Vec2d(2.0, 1.0)));
    CHECK(ImageNear(turned.TexelAt(Vec2d(12.0, 10.0)), Vec2d(2.0, 2.0)));
    CHECK(ImageNear(turned.TexelAt(Vec2d(10.0, 12.0)), Vec2d(1.0, 1.0)));
}

// 붓의 가운데가 달라도 무늬는 지형에 붙어 있다.
TEST(Terrain_BrushImageTiled) {
    const Vec2d pan(0.5, 0.5);
    const Vec2d centers[] = {Vec2d(0.0, 0.0), Vec2d(100.0, -30.0), Vec2d(-7.25, 3.5)};
    for (const Vec2d& center : centers) {
        const TerrainImagePlacement flat =
            TerrainImagePlacement::Tiled(ImageSize, center, 2.0, 0.0, pan);
        CHECK(flat.repeats);
        CHECK(flat.Covers(Vec2d(-50.0, 70.0)));
        CHECK(ImageSameTexel(flat.TexelAt(Vec2d(0.0, 0.0)), Vec2d(2.0, 1.0)));
        CHECK(ImageSameTexel(flat.TexelAt(Vec2d(4.0, 0.0)), Vec2d(0.0, 1.0)));
        CHECK(ImageSameTexel(flat.TexelAt(Vec2d(-6.0, -2.0)), Vec2d(3.0, 0.0)));

        // 민 뒤에 함께 돈다: (2, 4) → (1 + 2, 2 + 1) → (−3, 3).
        const TerrainImagePlacement turned =
            TerrainImagePlacement::Tiled(ImageSize, center, 2.0, ImageQuarterTurn, pan);
        CHECK(ImageSameTexel(turned.TexelAt(Vec2d(2.0, 4.0)), Vec2d(1.0, 1.0)));
    }
}

// 그림의 세로 2 texel이 8정점을 덮으면 정점마다 0.25 texel이다.
TEST(Terrain_BrushImageTiledFromOrigin) {
    const Vec2d origin(10.0, 20.0);
    const Vec2d center(-3.0, 41.5);
    const TerrainImagePlacement flat =
        TerrainImagePlacement::TiledFrom(ImageSize, center, origin, 8.0, 0.0, false);
    CHECK(flat.repeats);
    CHECK(ImageSameTexel(flat.TexelAt(origin), Vec2d(0.0, 0.0)));
    CHECK(ImageSameTexel(flat.TexelAt(Vec2d(18.0, 20.0)), Vec2d(2.0, 0.0)));
    CHECK(ImageSameTexel(flat.TexelAt(Vec2d(10.0, 28.0)), Vec2d(0.0, 0.0)));
    CHECK(ImageSameTexel(flat.TexelAt(Vec2d(10.0, 16.0)), Vec2d(0.0, 1.0)));

    const TerrainImagePlacement centered =
        TerrainImagePlacement::TiledFrom(ImageSize, center, origin, 8.0, 0.0, true);
    CHECK(ImageSameTexel(centered.TexelAt(origin), Vec2d(2.0, 1.0)));

    // 지형에 붙인 무늬와 반대로 돈다(UE): (4, 0) → (0, −4).
    const TerrainImagePlacement turned =
        TerrainImagePlacement::TiledFrom(ImageSize, center, origin, 8.0, ImageQuarterTurn, false);
    CHECK(ImageSameTexel(turned.TexelAt(Vec2d(14.0, 20.0)), Vec2d(0.0, -1.0)));
    CHECK(ImageSameTexel(turned.TexelAt(Vec2d(10.0, 24.0)), Vec2d(1.0, 0.0)));

    // 돌려도 원점에는 그림의 가운데가 있다.
    const TerrainImagePlacement both =
        TerrainImagePlacement::TiledFrom(ImageSize, center, origin, 8.0, ImageQuarterTurn, true);
    CHECK(ImageSameTexel(both.TexelAt(origin), Vec2d(2.0, 1.0)));
}

TEST(Terrain_BrushImageValues) {
    TerrainBrushImageValues values;
    CHECK(values.IsValid());
    CHECK(values.Clamped() == values);
    values.scale = 100.0f;
    values.rotation = -500.0f;
    values.panU = -1.0f;
    values.panV = 2.0f;
    values.worldRotation = 361.0f;
    values.repeatSize = 0.0f;
    CHECK(!values.IsValid());
    const TerrainBrushImageValues clamped = values.Clamped();
    CHECK(clamped.IsValid());
    CHECK(clamped.scale == TerrainBrushImageValues::MaxScale);
    CHECK(clamped.rotation == -TerrainBrushImageValues::MaxRotation);
    CHECK(clamped.panU == 0.0f);
    CHECK(clamped.panV == 1.0f);
    CHECK(clamped.worldRotation == TerrainBrushImageValues::MaxRotation);
    CHECK(clamped.repeatSize == TerrainBrushImageValues::MinRepeatSize);

    const float nan = math::Sqrt(-1.0f);
    float TerrainBrushImageValues::* const fields[] = {
        &TerrainBrushImageValues::scale,         &TerrainBrushImageValues::rotation,
        &TerrainBrushImageValues::panU,          &TerrainBrushImageValues::panV,
        &TerrainBrushImageValues::worldRotation, &TerrainBrushImageValues::repeatSize};
    for (float TerrainBrushImageValues::* const field : fields) {
        TerrainBrushImageValues broken;
        broken.*field = nan;
        CHECK(!broken.IsValid());
        CHECK(!broken.Clamped().IsValid());
    }

    TerrainBrushImageValues broken;
    broken.origin.y = static_cast<double>(nan);
    CHECK(!broken.IsValid());
}

TEST(Terrain_BrushDirectionFollows) {
    TerrainBrushDirection direction;
    direction.Move(Vec2d(5.0, 5.0), 100.0);
    CHECK(direction.Angle() == 0.0);
    // 정점 하나의 반보다 적게 움직이면 그대로다.
    direction.Move(Vec2d(5.0, 5.4), 101.0);
    CHECK(direction.Angle() == 0.0);

    // 0.05초면 절반만 간다. 지형의 +Y가 그림에서는 시계 반대쪽이다.
    direction.Move(Vec2d(5.0, 15.0), 100.05);
    CHECK(ImageNear(direction.Angle(), -ImageQuarterTurn / 2.0));
    // 0.1초가 넘으면 다 간다.
    direction.Move(Vec2d(5.0, 25.0), 101.0);
    CHECK(ImageNear(direction.Angle(), -ImageQuarterTurn));
    // 시각이 거꾸로 가도 각도는 돌아가지 않는다.
    direction.Move(Vec2d(15.0, 25.0), 100.0);
    CHECK(ImageNear(direction.Angle(), -ImageQuarterTurn));

    // 자리를 잊으면 다음 자리는 적기만 하고 각도는 남는다.
    direction.ForgetPosition();
    direction.Move(Vec2d(500.0, 0.0), 200.0);
    CHECK(ImageNear(direction.Angle(), -ImageQuarterTurn));

    const double nan = math::Sqrt(-1.0);
    direction.Move(Vec2d(nan, 0.0), 201.0);
    direction.Move(Vec2d(510.0, 0.0), nan);
    CHECK(ImageNear(direction.Angle(), -ImageQuarterTurn));
}

// ±π를 지날 때 한 바퀴를 돌지 않는다.
TEST(Terrain_BrushDirectionShortestArc) {
    TerrainBrushDirection direction;
    direction.Move(Vec2d(0.0, 0.0), 0.0);
    direction.Move(Vec2d(-10.0, -1.0), 1.0);
    const double before = direction.Angle();
    CHECK(ImageNear(before, math::Atan2(1.0, -10.0)));
    direction.Move(Vec2d(-20.0, 0.0), 1.05);
    CHECK(ImageNear(math::Abs(direction.Angle()), math::Pi<double>));
    direction.Move(Vec2d(-30.0, 1.0), 2.0);
    CHECK(ImageNear(direction.Angle(), -before));
}

} // namespace rocks::test::terrain_brush_image_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
