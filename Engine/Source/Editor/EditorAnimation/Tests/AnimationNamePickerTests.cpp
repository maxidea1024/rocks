#include "../Private/Details/AnimationNamePicker.h"

#include "AnimationBlendWindowTestBench.h"

#include <Base/InitializerList.h>
#include <UiFramework/Controls/SearchBox.h>

// 이름을 고르는 목록의 시험이다(Docs/Design/AnimationComposition 13.16.7절).
namespace animation_name_picker_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_blend_window_test_support;

struct PickerBench {
    PickerBench() noexcept : picked(screen.allocator) {
        auto made = SharedPtr<AnimationNamePicker>::TryMake(screen.allocator, screen.allocator,
                                                            screen.MakeShaper(), ui::Platform{});
        Array<String> names(screen.allocator);
        for (const StringView name : {"Hit", "HitHeavy", "Step"}) {
            String copy(screen.allocator);
            if (!copy.TryAssign(name) || !names.TryPushBack(Move(copy))) {
                return;
            }
        }

        if (!made) {
            return;
        }

        picker = made.Value();
        ready =
            picker->Initialize(
                Move(names),
                {.verify = Delegate<Text(StringView)>::CreateLambda([](StringView name) noexcept {
                     return name == StringView("Bad") ? Text::FromValue("No") : Text();
                 }),
                 .picked =
                     Delegate<void(StringView)>::CreateLambda([this](StringView name) noexcept {
                         ++picks;
                         CHECK(picked.TryAssign(name));
                         if (closes) {
                             screen.app.SetRoot({});
                         }
                     })}) &&
            screen.SetRoot(picker);
    }

    bool Press(input::Key key) noexcept {
        return screen.Key(key) && screen.Key(key, false) && screen.Paint();
    }

    GridBenchBase screen;
    SharedPtr<AnimationNamePicker> picker;
    String picked;
    int32 picks = 0;
    bool closes = false;
    bool ready = false;
};

TEST(EditorAnimation_NamePickerFilters) {
    PickerBench bench;
    REQUIRE(bench.ready);
    AnimationNamePicker& picker = *bench.picker;
    CHECK(picker.RowCount() == 3 && picker.Highlighted() == IndexNone);
    // 강조가 없으면 고르지 않는다.
    picker.PickHighlighted();
    CHECK(bench.picks == 0);

    // 있는 이름과 같으면 만드는 줄이 없다. 대소문자와 앞뒤 빈칸은 보지 않는다.
    picker.SetFilter("  hit ");
    REQUIRE(picker.RowCount() == 2 && !picker.IsCreateRow(0));
    CHECK(picker.NameAt(0) == StringView("Hit") && picker.Highlighted() == 0);

    // 만드는 줄은 맨 위이고, 강조는 있는 이름이다.
    picker.SetFilter("HitH");
    REQUIRE(picker.RowCount() == 2 && picker.IsCreateRow(0));
    CHECK(picker.NameAt(0) == StringView("HitH") && picker.NameAt(1) == StringView("HitHeavy"));
    CHECK(picker.Highlighted() == 1);
    picker.SetFilter("Boom");
    REQUIRE(picker.RowCount() == 1 && picker.IsCreateRow(0));
    CHECK(picker.Highlighted() == 0 && picker.NameAt(5).IsEmpty());

    // 쓸 수 없는 이름이면 만드는 줄이 없다.
    picker.SetFilter("Bad");
    CHECK(picker.RowCount() == 0 && picker.Highlighted() == IndexNone);
    picker.PickHighlighted();
    CHECK(bench.picks == 0);
    picker.SetFilter("");
    CHECK(picker.RowCount() == 3 && picker.Highlighted() == IndexNone);
}

TEST(EditorAnimation_NamePickerKeys) {
    PickerBench bench;
    REQUIRE(bench.ready && bench.picker->FocusDelegate());
    REQUIRE(bench.screen.app.SetFocus(0, *bench.picker) && bench.screen.Paint());
    REQUIRE(bench.Press(input::Key::Down) && bench.Press(input::Key::Down));
    CHECK(bench.picker->Highlighted() == 1);
    REQUIRE(bench.Press(input::Key::Up) && bench.Press(input::Key::Up));
    CHECK(bench.picker->Highlighted() == 0);
    // 고르는 함수가 이 목록을 화면에서 떼도 된다.
    bench.closes = true;
    REQUIRE(bench.screen.Key(input::Key::Enter));
    CHECK(bench.picks == 1 && bench.picked.View() == StringView("Hit"));
}

} // namespace animation_name_picker_tests_file
