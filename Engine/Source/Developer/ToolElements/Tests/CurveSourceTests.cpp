#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Curves/CurveSampling.h>
#include <ToolElements/Curves/FixedCurveSource.h>
#include <ToolElements/Curves/TangentCurveSource.h>

// 곡선 편집의 바탕 시험이다(Docs/Design/UiToolkit 53.12.3절): 화면 좌표, TangentCurve 소스의 쓰기
// 규칙, 화면에 그릴 점.

namespace rocks::ui {

namespace curve_source_tests_file {

bool Near(double value, double expected, double tolerance = 1e-9) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

struct CurveBench {
    CurveBench() noexcept
        : curve(allocator),
          source(allocator, curve, Text::FromValue("Test"), LinearColor{1, 1, 1, 1}),
          keys(allocator), points(allocator) {
    }

    bool Read() noexcept {
        return source.ReadKeys(keys).IsOk();
    }

    CurveKeyHandle Add(double time, double value,
                       CurveInterp interp = CurveInterp::Linear) noexcept {
        CurveKeyShape shape;
        shape.interp = interp;
        auto added = source.AddKey(time, value, shape);
        CHECK(added);
        return added ? added.Value() : CurveKeyHandle{};
    }

    bool Sample(const CurveSpace& space) noexcept {
        return Read() && SampleCurve(source, keys.View(), space, points).IsOk();
    }

    SystemAllocator allocator;
    TangentCurve curve;
    TangentCurveSource source;
    Array<CurveKeyView> keys;
    Array<Vec2> points;
};

TEST(ToolElements_CurveSpaceConvertsPansAndZooms) {
    CurveSpace space;
    CHECK(!space.IsValid());
    space.SetSize({800, 200});
    REQUIRE(space.SetView({0, 10}, {-1, 1}));
    CHECK(space.ToPixel(5, 0) == Vec2(400, 100));
    CHECK(space.ToPixel(0, 1) == Vec2(0, 0));
    CHECK(Near(space.TimeAt(space.TimeToPixel(3.25)), 3.25));
    CHECK(Near(space.ValueAt(space.ValueToPixel(-0.4)), -0.4));

    // 내용이 커서를 따라간다.
    space.Pan({80, 20});
    CHECK(Near(space.Time().min, -1) && Near(space.Time().max, 9));
    CHECK(Near(space.Value().min, -0.8) && Near(space.Value().max, 1.2));

    // 커서 아래 값은 그대로다.
    const double time = space.TimeAt(200), value = space.ValueAt(50);
    space.ZoomAround({200, 50}, 0.5, 2);
    CHECK(Near(space.TimeAt(200), time) && Near(space.ValueAt(50), value));
    CHECK(Near(space.Time().Size(), 5) && Near(space.Value().Size(), 4));

    space.ZoomAround({0, 0}, 1e30, 1e-30);
    CHECK(space.Time().max <= ViewRangeLimit && space.Time().min >= -ViewRangeLimit);
    CHECK(space.Value().Size() >= ViewRangeMinimumSpan * 0.5);
    CHECK(space.SetView({1, 0}, {0, 1}).Error() == ErrorCode::InvalidArgument);
}

TEST(ToolElements_TangentCurveSourceMovesKeysTogether) {
    CurveBench bench;
    const CurveKeyHandle a = bench.Add(0, 0), b = bench.Add(1, 10), c = bench.Add(2, 20);
    const uint64 revision = bench.source.Revision();
    CHECK(bench.source.Revision() == revision);

    // 순서가 바뀌어도 핸들은 같은 키를 가리킨다.
    const CurveKeyMove moves[] = {{a, 3, 1}, {b, 4, 11}};
    REQUIRE(bench.source.MoveKeys(moves, EditChange::Interactive));
    CHECK(bench.source.Revision() > revision);
    REQUIRE(bench.Read());
    REQUIRE(bench.keys.Size() == 3);
    CHECK(bench.keys[0].handle == c && bench.keys[1].handle == a && bench.keys[2].handle == b);
    CHECK(bench.keys[1].time == 3 && bench.keys[1].value == 1);

    // 하나라도 틀리면 아무것도 바꾸지 않는다.
    const CurveKeyMove wrong[] = {{a, 0, 0}, {CurveKeyHandle{77}, 1, 1}};
    CHECK(bench.source.MoveKeys(wrong, EditChange::Final).Error() == ErrorCode::NotFound);
    const CurveKeyMove twice[] = {{a, 0, 0}, {a, 1, 1}};
    CHECK(bench.source.MoveKeys(twice, EditChange::Final).Error() == ErrorCode::InvalidArgument);
    const CurveKeyMove huge[] = {{a, 1e300, 0}};
    CHECK(bench.source.MoveKeys(huge, EditChange::Final).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.curve.Keys()[1].time == 3.0f);

    const CurveKeyHandle gone[] = {c, b};
    REQUIRE(bench.source.RemoveKeys(gone));
    CHECK(bench.curve.KeyCount() == 1);
    CHECK(bench.source.RemoveKeys(gone).Error() == ErrorCode::NotFound);
    bench.source.SetReadOnly(true);
    CHECK(bench.source.AddKey(0, 0, {}).Error() == ErrorCode::Unsupported);
    CHECK(bench.source.MoveKeys(twice, EditChange::Final).Error() == ErrorCode::Unsupported);
}

TEST(ToolElements_TangentCurveSourceNoticesOutsideChanges) {
    CurveBench bench;
    bench.Add(0, 0);
    uint64 revision = bench.source.Revision();
    REQUIRE(bench.curve.TrySetKeyValue(0, 5));
    CHECK(bench.source.Revision() > revision);
    revision = bench.source.Revision();
    bench.curve.postExtrapolation = CurveExtrapolation::Cycle;
    CHECK(bench.source.Revision() > revision);
    revision = bench.source.Revision();
    REQUIRE(bench.source.SetExtrapolation(CurveExtrapolation::Linear, CurveExtrapolation::Cycle));
    CHECK(bench.source.Revision() > revision);
    CHECK(bench.source.ExtrapolationBefore() == CurveExtrapolation::Linear);
    REQUIRE(bench.Read());
    CHECK(bench.keys[0].value == 5);
}

TEST(ToolElements_TangentCurveSourceFollowsTangentRules) {
    CurveBench bench;
    bench.Add(0, 0, CurveInterp::Cubic);
    const CurveKeyHandle middle = bench.Add(1, 1, CurveInterp::Cubic);
    bench.Add(2, 4, CurveInterp::Cubic);
    // 자동 접선은 이웃 두 키의 기울기다.
    CHECK(Near(bench.curve.Keys()[1].leaveTangent, 2, 1e-6));

    // 자동 접선 키에 접선을 주면 사용자 접선이 되고 양쪽이 같다.
    CurveKeyEdit edit;
    edit.handle = middle;
    edit.leaveTangent = 0.75f;
    REQUIRE(bench.source.EditKeys({&edit, 1}, EditChange::Final));
    CHECK(bench.curve.Keys()[1].tangentMode == CurveTangentMode::User);
    CHECK(bench.curve.Keys()[1].arriveTangent == 0.75f);

    // 가중치를 처음 켜면 구간의 1/3 길이에서 시작한다: √(1² + 0.75²) / 3.
    CurveKeyEdit weighted;
    weighted.handle = middle;
    weighted.tangentWeight = CurveTangentWeight::Both;
    REQUIRE(bench.source.EditKeys({&weighted, 1}, EditChange::Final));
    CHECK(Near(bench.curve.Keys()[1].leaveTangentWeight, 1.25 / 3, 1e-6));
    CHECK(Near(bench.curve.Keys()[1].arriveTangentWeight, 1.25 / 3, 1e-6));

    // 꺾기면 한쪽만 바뀐다.
    CurveKeyEdit broken;
    broken.handle = middle;
    broken.tangentMode = CurveTangentMode::Break;
    broken.arriveTangent = -3.0f;
    REQUIRE(bench.source.EditKeys({&broken, 1}, EditChange::Final));
    CHECK(bench.curve.Keys()[1].arriveTangent == -3.0f);
    CHECK(bench.curve.Keys()[1].leaveTangent == 0.75f);

    // 자동으로 돌리면 가중치가 꺼지고 접선을 다시 계산한다.
    CurveKeyEdit automatic;
    automatic.handle = middle;
    automatic.tangentMode = CurveTangentMode::Auto;
    REQUIRE(bench.source.EditKeys({&automatic, 1}, EditChange::Final));
    CHECK(bench.curve.Keys()[1].tangentWeight == CurveTangentWeight::None);
    CHECK(Near(bench.curve.Keys()[1].leaveTangent, 2, 1e-6));
}

// 읽기만 하는 소스는 TangentCurveSource와 같은 그림을 준다.
TEST(ToolElements_FixedCurveSourceReadsTheSameCurve) {
    CurveBench bench;
    bench.Add(0, -1, CurveInterp::Cubic);
    const CurveKeyHandle middle = bench.Add(1, 3, CurveInterp::Constant);
    bench.Add(2, 0);
    CurveSpace space;
    space.SetSize({300, 100});
    REQUIRE(space.SetView({-1, 3}, {-2, 4}) && bench.Sample(space));

    FixedCurveSource fixed(bench.curve, Text::FromValue("Test"), LinearColor{1, 0, 0, 1});
    CHECK(fixed.IsReadOnly() && fixed.Color() == LinearColor(1, 0, 0, 1));
    CHECK(fixed.Name().IsIdentical(Text::FromValue("Test")));
    Array<CurveKeyView> keys(bench.allocator);
    Array<Vec2> points(bench.allocator);
    REQUIRE(fixed.ReadKeys(keys) && SampleCurve(fixed, keys.View(), space, points));
    REQUIRE(keys.Size() == 3 && points.Size() == bench.points.Size());
    for (usize index = 0; index < points.Size(); ++index) {
        CHECK(points[index] == bench.points[index]);
    }

    CHECK(keys[1].time == 1 && keys[1].value == 3 && keys[1].shape.interp == CurveInterp::Constant);
    CHECK(keys[0].handle.IsValid() && !(keys[0].handle == keys[1].handle));
    CHECK(fixed.Evaluate(1.5) == bench.source.Evaluate(1.5));
    const Optional<Interval<double>> range = fixed.ValueRange();
    REQUIRE(range && bench.source.ValueRange());
    CHECK(*range == *bench.source.ValueRange());

    const uint64 revision = fixed.Revision();
    const CurveKeyMove move[] = {{middle, 1, 1}};
    CHECK(fixed.AddKey(0, 0, {}).Error() == ErrorCode::Unsupported);
    CHECK(fixed.MoveKeys(move, EditChange::Final).Error() == ErrorCode::Unsupported);
    CHECK(fixed.RemoveKeys(Span<const CurveKeyHandle>(&middle, 1)).Error() ==
          ErrorCode::Unsupported);
    CHECK(fixed.Revision() == revision && bench.curve.KeyCount() == 3);
}

TEST(ToolElements_CurveSamplesFollowTheCurveWithinAPixel) {
    CurveBench bench;
    bench.Add(0, 0, CurveInterp::Cubic);
    bench.Add(1, 1, CurveInterp::Constant);
    bench.Add(2, 0, CurveInterp::Linear);
    bench.Add(3, 1, CurveInterp::Linear);
    CurveSpace space;
    space.SetSize({400, 200});
    REQUIRE(space.SetView({-1, 4}, {-0.5, 1.5}));
    REQUIRE(bench.Sample(space));
    CHECK(bench.points[0].x == 0);
    CHECK(bench.points[bench.points.Size() - 1].x == 400);

    // 점 사이를 이은 선이 곡선에서 벗어나지 않는다(수직선 자리는 뺀다).
    usize segment = 1;
    for (int32 x = 0; x <= 400; ++x) {
        const double time = space.TimeAt(x);
        if (math::Abs(time - 2) < 0.02) {
            continue;
        }

        while (segment + 1 < bench.points.Size() && bench.points[segment].x < x) {
            ++segment;
        }

        const Vec2 from = bench.points[segment - 1], to = bench.points[segment];
        const float t = to.x > from.x ? (x - from.x) / (to.x - from.x) : 0.0f;
        const double drawn = from.y + (to.y - from.y) * t;
        CHECK(Near(drawn, space.ValueToPixel(bench.source.Evaluate(time)), 1.5));
    }

    // 계단은 다음 키 시간에 수직선이다.
    bool vertical = false;
    for (usize index = 1; index < bench.points.Size(); ++index) {
        vertical = vertical || (bench.points[index].x == bench.points[index - 1].x &&
                                math::Abs(bench.points[index].y - bench.points[index - 1].y) > 90);
    }

    CHECK(vertical);

    // 키가 없거나 넓이가 없어도 실패하지 않는다.
    CurveBench empty;
    empty.curve.defaultValue = 0.5f;
    REQUIRE(empty.Sample(space));
    CHECK(empty.points.Size() == 2);
    CurveSpace none;
    REQUIRE(bench.Sample(none));
    CHECK(bench.points.IsEmpty());
}

// 키가 아무리 많아도 점 수는 화면 너비에 비례한다.
TEST(ToolElements_CurveSampleCountFollowsTheScreenWidth) {
    CurveBench bench;
    constexpr usize KeyCount = 10000;
    constexpr float Width = 300;
    Array<TangentCurveKey> keys(bench.allocator);
    REQUIRE(keys.TryResize(KeyCount));
    for (usize index = 0; index < KeyCount; ++index) {
        keys[index].time = static_cast<float>(index);
        keys[index].value = index % 2 == 0 ? 0.0f : 1.0f;
    }

    REQUIRE(bench.curve.TrySetKeys(keys.View()));
    CurveSpace space;
    space.SetSize({Width, 100});
    REQUIRE(space.SetView({0, KeyCount - 1}, {0, 1}));
    REQUIRE(bench.Sample(space));
    CHECK(bench.points.Size() <= static_cast<usize>(Width + 1) * 4);
    // 위아래 끝을 잃지 않는다.
    bool top = false, bottom = false;
    for (const Vec2& point : bench.points) {
        top = top || point.y == 0;
        bottom = bottom || point.y == 100;
    }

    CHECK(top && bottom);
}

} // namespace curve_source_tests_file

} // namespace rocks::ui
