#include "CurveViewTestBench.h"

#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Platform/PlatformMath.h>
#include <ToolElements/Editing/LabelPool.h>
#include <ToolElements/Time/TimeTicks.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Text/TextLabel.h>

// 곡선 화면의 시간 한계·값 점선·가리킨 글 시험이다(Docs/Design/UiToolkit 53.12.4절 14–16).
namespace rocks::ui {

namespace curve_view_limit_tests_file {

using namespace curve_test_support;

constexpr Interval<double> Limit{1, 9};
constexpr float GuideDash = 6;

// 화면이 지금 그리는 것이다.
struct Painted {
    explicit Painted(Bench& bench) noexcept : list(bench.allocator) {
        CHECK(bench.view->OnPaint(list, 0));
    }

    // 키 범위 밖의 곡선도 더 짧은 점선이라 점 길이로 고른다.
    usize Guides() const noexcept {
        usize count = 0;
        for (const PaintBox& box : list.Boxes()) {
            count += box.dashLength == GuideDash ? 1 : 0;
        }

        return count;
    }

    // 가로 left에서 right까지 화면 높이를 다 덮는 단색 상자가 있는지다.
    bool Covers(float left, float right) const noexcept {
        for (const PaintBox& box : list.Boxes()) {
            const Vec2 min = box.geometry.render.Apply({0, 0});
            const Vec2 max = box.geometry.render.Apply(box.geometry.size);
            if (box.kind == PaintBoxKind::Box && math::Abs(min.x - left) < 0.5f &&
                math::Abs(max.x - right) < 0.5f && min.y <= 0.5f &&
                max.y >= CurveViewport.y - 0.5f) {
                return true;
            }
        }

        return false;
    }

    PaintList list;
};

TEST(ToolElements_CurveViewKeepsDraggedKeysInTheTimeLimit) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->SetKeyTimeLimit(Limit));
    CHECK(bench.view->KeyTimeLimit() == Optional<Interval<double>>(Limit));
    // 시간만 막고 값은 막지 않는다.
    REQUIRE(bench.Drag(bench.At(8, 0), bench.At(9.75, 0.5)));
    CHECK(Near(bench.curves[0].Keys()[2].time, 9) && Near(bench.curves[0].Keys()[2].value, 0.5));

    // 함께 끄는 키는 가장 먼저 닿는 키에서 간격을 지킨 채 멈춘다. 곡선이 달라도 같다.
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 0), SelectMode::Replace));
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 1), SelectMode::Add));
    REQUIRE(bench.view->Select(bench.KeyAt(bench.second, 1), SelectMode::Add));
    REQUIRE(bench.Drag(bench.At(5, 0.5), bench.At(8, 0.5)));
    CHECK(Near(bench.curves[0].Keys()[0].time, 3) && Near(bench.curves[0].Keys()[1].time, 6));
    CHECK(Near(bench.curves[1].Keys()[1].time, 9));
    REQUIRE(bench.Drag(bench.At(6, 0.5), bench.At(0.5, 0.5)));
    CHECK(Near(bench.curves[0].Keys()[0].time, 1) && Near(bench.curves[0].Keys()[1].time, 4));
    CHECK(Near(bench.curves[1].Keys()[1].time, 7));

    // 비우면 막지 않는다.
    REQUIRE(bench.view->SetKeyTimeLimit({}));
    CHECK(!bench.view->KeyTimeLimit());
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 0), SelectMode::Replace));
    REQUIRE(bench.Drag(bench.At(1, 0), bench.At(0.25, 0)));
    CHECK(Near(bench.curves[0].Keys()[0].time, 0.25));
}

TEST(ToolElements_CurveViewTimeLimitBeatsTheSnap) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->SetKeyTimeLimit(Interval<double>(1, 8.5)));
    bench.view->SetTimeSnap(3);
    // 8 + 0.5의 가장 가까운 눈금은 9다.
    REQUIRE(bench.Drag(bench.At(8, 0), bench.At(9.5, 0)));
    CHECK(Near(bench.curves[0].Keys()[2].time, 8.5));
    // 넣는 키도 눈금을 거친 뒤 한계로 막는다.
    REQUIRE(bench.view->AddKey(bench.b, 0));
    CHECK(bench.curves[1].KeyCount() == 3 && Near(bench.curves[1].Keys()[0].time, 1));
}

TEST(ToolElements_CurveViewTimeLimitCoversEveryWayToPlaceKeys) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->SetKeyTimeLimit(Interval<double>(3, 7)));
    // 가운데 누름이다. b는 어디서나 평평하다.
    REQUIRE(bench.Click(bench.At(2.5, -0.5), input::MouseButton::Middle));
    REQUIRE(bench.curves[1].KeyCount() == 3);
    CHECK(Near(bench.curves[1].Keys()[1].time, 3));
    // 현재 시간에 넣기다.
    bench.view->SetCurrentTime(9.5);
    REQUIRE(bench.view->AddKeysAtCurrentTime());
    REQUIRE(bench.curves[0].KeyCount() == 4 && bench.curves[1].KeyCount() == 4);
    CHECK(Near(bench.curves[0].Keys()[2].time, 7) && Near(bench.curves[1].Keys()[2].time, 7));
    // 숫자로 넣는 시간이다.
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 1), SelectMode::Replace));
    REQUIRE(bench.view->SetSelectedTime(100));
    REQUIRE(bench.view->Select(bench.KeyAt(bench.second, 1), SelectMode::Replace));
    REQUIRE(bench.view->SetSelectedTime(-100));
    CHECK(Near(bench.curves[1].Keys()[1].time, 3));
    // 화살표로 옮기기다.
    const int32 kept = bench.log.kept;
    bench.view->SetTimeSnap(1);
    REQUIRE(bench.view->NudgeSelected(-1));
    CHECK(Near(bench.curves[1].Keys()[1].time, 3));
    REQUIRE(bench.view->NudgeSelected(2));
    CHECK(Near(bench.curves[1].Keys()[1].time, 5) && bench.log.kept == kept + 1);
    // 한계에 막혀 제자리인 둘은 되돌리기로 남기지 않는다.
    CHECK(!bench.log.open && bench.log.dropped == 2);
}

// 한계까지 끌 때마다 끝 키를 지우면 안 된다. 옮긴 키가 바로 안쪽에 선다.
TEST(ToolElements_CurveViewTimeLimitKeepsTheEndKeys) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->SetKeyTimeLimit(Interval<double>(2, 8)));
    const auto kept = [&bench](double expected) noexcept {
        const Span<const TangentCurveKey> keys = bench.curves[0].Keys();
        return keys.Size() == 3 && keys[0].time == 2 && keys[2].time == 8 &&
               Near(keys[1].time, expected, 0.01) && keys[1].time > 2 && keys[1].time < 8;
    };
    REQUIRE(bench.Drag(bench.At(5, 0.5), bench.At(9, 0.5)));
    CHECK(kept(8));
    REQUIRE(bench.view->SetSelectedTime(0));
    CHECK(kept(2));
    REQUIRE(bench.view->SetSelectedTime(100));
    CHECK(kept(8));
    bench.view->SetTimeSnap(1);
    REQUIRE(bench.view->NudgeSelected(1));
    CHECK(kept(8));

    // 끝 키도 함께 끌면 그 키가 한계에 선다.
    bench.view->SetTimeSnap(0);
    REQUIRE(bench.view->SetSelectedTime(5));
    REQUIRE(bench.view->SetKeyTimeLimit(Interval<double>(2, 9)));
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 2), SelectMode::Add));
    REQUIRE(bench.Drag(bench.At(5, 0.5), bench.At(9.5, 0.5)));
    REQUIRE(bench.curves[0].KeyCount() == 3);
    CHECK(Near(bench.curves[0].Keys()[1].time, 6) && Near(bench.curves[0].Keys()[2].time, 9));
}

// 끄는 동안 밖에서 지운 키는 나머지를 막지 않는다.
TEST(ToolElements_CurveViewTimeLimitForgetsRemovedKeys) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->SetKeyTimeLimit(Interval<double>(1, 9)));
    const CurveKeyRef gone = bench.KeyAt(bench.first, 2);
    REQUIRE(bench.view->Select(gone, SelectMode::Replace));
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 1), SelectMode::Add));
    REQUIRE(bench.Send(PointerEventType::Down, bench.At(5, 0.5)));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(5.5, 0.5)));
    REQUIRE(bench.first.RemoveKeys({&gone.key, 1}));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(8, 0.5)));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(8.5, 0.5)));
    REQUIRE(bench.Send(PointerEventType::Up, bench.At(8.5, 0.5)));
    REQUIRE(bench.curves[0].KeyCount() == 2);
    CHECK(Near(bench.curves[0].Keys()[1].time, 8.5));
}

// 파일에서 읽은 한계 밖의 키는 끌어들이지 않고 더 멀리만 막는다.
TEST(ToolElements_CurveViewTimeLimitLeavesOutsideKeys) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->SetKeyTimeLimit(Interval<double>(3, 7)));
    CHECK(Near(bench.curves[0].Keys()[0].time, 2) && Near(bench.curves[0].Keys()[2].time, 8));
    REQUIRE(bench.Drag(bench.At(8, 0), bench.At(9, 0.5)));
    CHECK(Near(bench.curves[0].Keys()[2].time, 8) && Near(bench.curves[0].Keys()[2].value, 0.5));
    REQUIRE(bench.Drag(bench.At(8, 0.5), bench.At(7.5, 0.5)));
    CHECK(Near(bench.curves[0].Keys()[2].time, 7.5));
    // 숫자로 넣어도 같다: 지금 자리와 한계 사이는 되고 더 멀리는 안 된다.
    REQUIRE(bench.view->SetSelectedTime(7.25));
    CHECK(Near(bench.curves[0].Keys()[2].time, 7.25));
    REQUIRE(bench.view->SetSelectedTime(20));
    CHECK(Near(bench.curves[0].Keys()[2].time, 7.25));
    REQUIRE(bench.Drag(bench.At(7.25, 0.5), bench.At(6, 0.5)));
    CHECK(Near(bench.curves[0].Keys()[2].time, 6));
}

TEST(ToolElements_CurveViewRefusesBadTimeLimits) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->SetKeyTimeLimit(Limit));
    const double nan = platform::PlatformMath::QuietNaN<double>();
    CHECK(bench.view->SetKeyTimeLimit(Interval<double>(2, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.view->SetKeyTimeLimit(Interval<double>(nan, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.view->KeyTimeLimit() == Optional<Interval<double>>(Limit));
}

TEST(ToolElements_CurveViewPaintsTheLimitAndTheGuide) {
    Bench bench;
    REQUIRE(bench.Make());
    const float left = bench.At(1, 0).x;
    const float right = bench.At(9, 0).x;
    CHECK(!Painted(bench).Covers(0, left) && !Painted(bench).Covers(right, CurveViewport.x));
    CHECK(Painted(bench).Guides() == 0);
    REQUIRE(bench.view->SetKeyTimeLimit(Limit));
    CHECK(Painted(bench).Covers(0, left) && Painted(bench).Covers(right, CurveViewport.x));

    bench.view->SetValueGuide(0.75);
    CHECK(bench.view->ValueGuide() == Optional<double>(0.75));
    CHECK(Painted(bench).Guides() == 1);
    // 보이는 값 밖이면 긋지 않는다.
    bench.view->SetValueGuide(5.0);
    CHECK(Painted(bench).Guides() == 0);
    // 쌓은 화면은 그 값이 보이는 곡선마다 긋는다. b는 늘 -0.5다.
    bench.view->SetValueGuide(-0.5);
    bench.view->SetMode(CurveViewMode::Stacked);
    REQUIRE(bench.Paint());
    CHECK(Painted(bench).Guides() == 1);
    bench.view->SetMode(CurveViewMode::Absolute);
    bench.view->SetValueGuide(platform::PlatformMath::QuietNaN<double>());
    CHECK(!bench.view->ValueGuide() && Painted(bench).Guides() == 0);
}

TEST(ToolElements_CurveViewAsksForTheHoverText) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(3.5, 0.25)));
    const auto labelOf = [](Element* at) noexcept -> const TextLabel* {
        while (at != nullptr && ElementCast<TextLabel>(at) == nullptr) {
            at = at->ChildCount() > 0 ? at->ChildAt(0) : nullptr;
        }

        return ElementCast<TextLabel>(at);
    };
    auto tip = bench.view->MakeToolTip();
    REQUIRE(tip && tip.Value());
    const TextLabel* label = labelOf(tip.Value().Get());
    REQUIRE(label != nullptr);
    // 이미 떠 있는 글도 바로 바꾼다.
    double time = 0;
    double value = 0;
    const CurveSource* asked = nullptr;
    bench.view->SetHoverText(CurveView::HoverTextHandler::CreateLambda(
        [&](const CurveSource& source, double atTime, double atValue) noexcept {
            asked = &source;
            time = atTime;
            value = atValue;
            return Result<Text>::Success(Text::FromValue("custom"));
        }));
    CHECK(label->GetText() == "custom");
    CHECK(asked == &bench.first && Near(time, 3.5, 0.02) && Near(value, 0.25, 0.02));
    // 키 위면 그 키의 값이다.
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(5, 0.5) + Vec2(2, 0)));
    auto keyTip = bench.view->MakeToolTip();
    REQUIRE(keyTip && keyTip.Value());
    CHECK(time == 5 && value == 0.5);
    // 바뀌는 것은 마지막에 만든 글이다.
    label = labelOf(keyTip.Value().Get());
    REQUIRE(label != nullptr);
    bench.view->SetHoverText({});
    CHECK(label->GetText().Contains("Curve"));
}

// 두 축의 글자가 구석에서 만나면 먼저 놓은 쪽만 남는다. 뒤에 놓은 것끼리는 견주지 않는다.
TEST(ToolElements_LabelPoolSkipsCoveredLabels) {
    SystemAllocator allocator;
    RichTestShaper shaper(allocator);
    LabelPool labels(allocator);
    const ColorRef color = ColorRef::FromTheme(ThemeSlot::Foreground);
    // 8 px 글자는 폭 4 px, 높이 10 px이다. 값의 글자는 (3, 88)–(15, 98)이다.
    labels.Begin();
    REQUIRE(labels.Add(shaper, "0.0", 8, color, {3, 98}, {0, 1}));
    REQUIRE(labels.AddIfClear(1, 20, shaper, "-1", 8, color, {10, 97}, {0, 1}));
    CHECK(labels.Count() == 1);
    // 맞닿기만 한 것은 겹침이 아니다.
    REQUIRE(labels.AddIfClear(1, 20, shaper, "0", 8, color, {15, 97}, {0, 1}));
    REQUIRE(labels.AddIfClear(1, 20, shaper, "1", 8, color, {16, 97}, {0, 1}));
    // (17, 97)에 놓으면 오른쪽 한계 20을 1 px 넘는다.
    REQUIRE(labels.AddIfClear(1, 20, shaper, "2", 8, color, {17, 97}, {0, 1}));
    labels.End();
    REQUIRE(labels.Count() == 3);
    CHECK(labels.TextAt(0) == "0.0" && labels.TextAt(1) == "0" && labels.TextAt(2) == "1");
}

// 오른쪽 끝에서 잘릴 시간 글자는 내지 않는다. 자리가 있으면 낸다.
TEST(ToolElements_CurveViewTimeLabelsStayWhole) {
    Bench bench;
    bench.drawsText = true;
    REQUIRE(bench.Make());
    // 10초의 글자(8 px)가 차지하는 끝과, 화면 밖까지 나간 글자 수다.
    const auto labelsPast = [&](float left) noexcept {
        PaintList list(bench.allocator);
        CHECK(bench.view->OnPaint(list, 0));
        usize found = 0;
        for (const PaintBox& box : list.Boxes()) {
            const Vec2 at = box.geometry.render.Apply({0, 0});
            const bool timeText =
                box.geometry.size == Vec2(DrawnTextShaper::DrawnSize, DrawnTextShaper::DrawnSize) &&
                at.y > CurveViewport.y - DrawnTextShaper::DrawnSize * 2;
            found += timeText && at.x + box.geometry.size.x > left ? 1u : 0u;
        }

        return found;
    };
    // 10초가 392.2 px이다. 글자는 395.2–403.2 px이라 잘린다.
    REQUIRE(bench.view->SetView({0, 10.2}, {-1, 1}) && bench.Paint());
    CHECK(labelsPast(0) > 0 && labelsPast(390) == 0);
    // 10초가 380.95 px이다. 글자는 383.95–391.95 px이라 들어간다.
    REQUIRE(bench.view->SetView({0, 10.5}, {-1, 1}) && bench.Paint());
    CHECK(labelsPast(390) == 1);
}

// 가로가 시간이 아닌 곡선이다: 눈금에 초 표시가 없고 칸 이름을 바꾼다.
TEST(ToolElements_CurveViewShowsPlainNumbers) {
    Bench bench;
    REQUIRE(bench.Make());
    String shown(bench.allocator);
    REQUIRE(FormatTime({TimeDisplay::Number}, 1.5, 0.5, shown));
    CHECK(shown.View() == "1.5");
    CHECK(FindTimeTickStep({TimeDisplay::Number}, 100, 40).major ==
          FindTimeTickStep({TimeDisplay::Seconds}, 100, 40).major);

    auto shaper = SharedPtr<RichTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    CurveView plain(bench.allocator, shaper.Value());
    CHECK(plain.Initialize({.timeFormat = {.display = TimeDisplay::Frames}}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(plain.Initialize({.timeFormat = {.display = TimeDisplay::Number}}));
}

TEST(ToolElements_CurveViewReadOnlyChangeRefreshesTheSelection) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 1), SelectMode::Replace));
    CHECK(bench.view->SelectionInfo().editable);
    bench.first.SetReadOnly(true);
    bench.view->Refresh();
    CHECK(!bench.view->SelectionInfo().editable && bench.view->Selection().Size() == 1);
    bench.first.SetReadOnly(false);
    bench.view->Refresh();
    CHECK(bench.view->SelectionInfo().editable);
}

} // namespace curve_view_limit_tests_file

} // namespace rocks::ui
