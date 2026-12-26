#include "../Private/Common/DisplayFocus.h"

#include <TestSupport/Test.h>

// 해상도를 바꾼 창이 앱을 떠났는지의 판정 시험이다(Docs/Design/UiToolkit 19.2절): 바로 되돌아온
// 활성, OS가 앞 창을 바꾸는 동안, 변경 때문에 잃은 앞 자리의 되찾기 한 번, 사용자가 떠난 경우.
using namespace rocks;
using namespace rocks::platform;
namespace display_focus_tests_file {

using Action = DisplayFocus::Action;
using Front = DisplayFocus::Front;

constexpr uint64 Start = 1'000;
constexpr uint64 Later = Start + DisplayFocus::ChangeNanoseconds + 1;

TEST(PlatformWindow_DisplayFocusIgnoresAnActivationThatComesRightBack) {
    // 해상도를 바꾸면 비활성과 활성이 한 펌프 안에 온다.
    DisplayFocus focus;
    focus.NoteChanged(Start);
    focus.NoteLeft();
    CHECK(focus.Settle(Front::Ours, Start) == Action::None);
    // 지난 신호가 남아 나중에 창을 내리지 않는다.
    CHECK(focus.Settle(Front::Other, Later) == Action::None);
}

TEST(PlatformWindow_DisplayFocusWaitsWhileNobodyIsInFront) {
    DisplayFocus focus;
    focus.NoteLeft();
    CHECK(focus.Settle(Front::Nobody, Later) == Action::None);
    CHECK(focus.Settle(Front::Nobody, Later + 1) == Action::None);
    CHECK(focus.Settle(Front::Other, Later + 2) == Action::Leave);
    CHECK(focus.Settle(Front::Other, Later + 3) == Action::None);
}

TEST(PlatformWindow_DisplayFocusReclaimsOnceAfterAChange) {
    DisplayFocus focus;
    focus.NoteChanged(Start);
    focus.NoteLeft();
    CHECK(focus.Settle(Front::Other, Start + 1) == Action::Reclaim);
    // 되찾지 못했거나 사용자가 다시 떠났으면 붙잡지 않는다.
    CHECK(focus.Settle(Front::Other, Start + 2) == Action::Leave);
    // 다음 변경은 다시 한 번 되찾는다.
    focus.NoteChanged(Later);
    focus.NoteLeft();
    CHECK(focus.Settle(Front::Other, Later) == Action::Reclaim);
    CHECK(focus.Settle(Front::Ours, Later) == Action::None);
    CHECK(focus.Settle(Front::Other, Later) == Action::None);
}

TEST(PlatformWindow_DisplayFocusLeavesWhenTheUserSwitchesAway) {
    DisplayFocus focus;
    focus.NoteChanged(Start);
    CHECK(focus.Settle(Front::Ours, Start) == Action::None);
    focus.NoteLeft();
    CHECK(focus.Settle(Front::Other, Later) == Action::Leave);
}

} // namespace display_focus_tests_file
