#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationPreviewEvents.h"
#include "../Private/Preview/AnimationPreviewSpeed.h"
#include "AnimationBlendEditsTestBench.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 미리 보기의 빠르기와 이벤트 글이다(Docs/Design/AnimationGraph 23.5, 23.6절).
namespace animation_preview_speed_tests_file {

using namespace rocks;
using namespace rocks::editor;
using animation_blend_edits_test_support::ShowsAs;

namespace {

using Choice = AnimationPreviewSpeedChoice;

struct EventsBench {
    bool Shows(StringView expected) noexcept {
        String text(allocator);
        return events.Write(text) && text.View() == expected;
    }

    SystemAllocator allocator;
    AnimationPreviewEvents events{allocator};
};

} // namespace

TEST(EditorAnimation_PreviewSpeedLabels) {
    struct Row {
        Choice choice;
        double value;
        StringView label;
    };
    constexpr Row Rows[] = {
        {Choice::Tenth, 0.1, "x0.1"},     {Choice::Quarter, 0.25, "x0.25"},
        {Choice::Half, 0.5, "x0.5"},      {Choice::ThreeQuarters, 0.75, "x0.75"},
        {Choice::Normal, 1.0, "x1.0"},    {Choice::Double, 2.0, "x2.0"},
        {Choice::FiveTimes, 5.0, "x5.0"}, {Choice::TenTimes, 10.0, "x10.0"}};
    SystemAllocator allocator;
    AnimationPreviewSpeed speed;
    CHECK(speed.Choice() == Choice::Normal && speed.Value() == 1.0);
    for (const Row& row : Rows) {
        speed.Choose(row.choice);
        CHECK(speed.Value() == row.value && ShowsAs(speed.Label(allocator), row.label));
        CHECK(ShowsAs(AnimationPreviewSpeed::ChoiceLabel(row.choice, allocator), row.label));
    }

    CHECK(ShowsAs(AnimationPreviewSpeed::ChoiceLabel(Choice::Custom, allocator), "xCustom"));
}

TEST(EditorAnimation_PreviewSpeedTakesACustomValue) {
    SystemAllocator allocator;
    AnimationPreviewSpeed speed;
    REQUIRE(speed.SetCustom(1.5));
    CHECK(speed.Choice() == Choice::Custom && speed.Value() == 1.5);
    CHECK(ShowsAs(speed.Label(allocator), "x1.5"));
    speed.Choose(Choice::Half);
    for (const double refused :
         {0.0, -1.0, AnimationPreviewSpeed::MinCustom * 0.5,
          platform::PlatformMath::QuietNaN<double>(), platform::PlatformMath::Infinity<double>()}) {
        CHECK(speed.SetCustom(refused).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(speed.Choice() == Choice::Half && speed.Custom() == 1.5);
    REQUIRE(speed.SetCustom(AnimationPreviewSpeed::MinCustom));
    // 칸을 끌 때의 끝보다 큰 값도 칠 수 있다.
    CHECK(speed.SetCustom(AnimationPreviewSpeed::MaxCustomSlider * 2.0));
}

TEST(EditorAnimation_PreviewEventsCountRepeats) {
    EventsBench bench;
    CHECK(bench.events.IsEmpty() && bench.Shows(""));
    REQUIRE(bench.events.Add("Footstep") && bench.events.Add("Footstep") &&
            bench.events.Add("Swing") && bench.events.Add("Footstep"));
    CHECK(bench.Shows("Footstep x2\nSwing\nFootstep"));
    const uint64 revision = bench.events.Revision();
    bench.events.Clear();
    CHECK(bench.events.IsEmpty() && bench.events.Revision() != revision);
    const uint64 cleared = bench.events.Revision();
    bench.events.Clear();
    CHECK(bench.events.Revision() == cleared);
}

TEST(EditorAnimation_PreviewEventsGoAway) {
    constexpr double Shown = AnimationPreviewEvents::ShownSeconds;
    EventsBench bench;
    REQUIRE(bench.events.Add("Footstep"));
    bench.events.Advance(Shown * 0.75);
    REQUIRE(bench.events.Add("Swing"));
    const uint64 revision = bench.events.Revision();
    bench.events.Advance(Shown * 0.125);
    CHECK(bench.events.Revision() == revision);
    bench.events.Advance(Shown * 0.125);
    CHECK(bench.Shows("Swing") && bench.events.Revision() != revision);
    // 이어진 이름은 시간을 다시 센다.
    REQUIRE(bench.events.Add("Swing"));
    bench.events.Advance(Shown * 0.75);
    CHECK(bench.Shows("Swing x2"));
    bench.events.Advance(Shown * 0.25);
    CHECK(bench.events.IsEmpty());
}

TEST(EditorAnimation_PreviewEventsKeepTheNewest) {
    EventsBench bench;
    for (const StringView name : {StringView("A"), StringView("B"), StringView("C"),
                                  StringView("D"), StringView("E"), StringView("F")}) {
        REQUIRE(bench.events.Add(name));
    }

    static_assert(AnimationPreviewEvents::MaxLines == 5);
    CHECK(bench.Shows("B\nC\nD\nE\nF"));
}

} // namespace animation_preview_speed_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
