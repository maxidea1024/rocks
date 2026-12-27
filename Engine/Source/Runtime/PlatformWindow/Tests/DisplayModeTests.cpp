#include "../Private/Common/DisplayMode.h"

#include <TestSupport/Test.h>

// 모니터를 바꾸지 않고 써도 되는지의 판정 시험이다(Docs/Design/UiToolkit 19.2절).
using namespace rocks;
using namespace rocks::platform;
namespace display_mode_tests_file {

constexpr DisplayMode Wide{{3440, 1440}, 32, 100};
constexpr DisplayMode Small{{1920, 1080}, 32, 100};

TEST(PlatformWindow_DisplayIsReadyWhenItAlreadyRunsTheMode) {
    CHECK(IsDisplayReady(Wide, Wide, Wide));
    // 사용자가 정해 둔 해상도가 아니어도 지금 그 모드면 된다.
    CHECK(IsDisplayReady(Small, Small, Wide));
}

TEST(PlatformWindow_DisplayChangesForAnotherSizeOrDepth) {
    CHECK(!IsDisplayReady(Small, Wide, Wide));
    CHECK(!IsDisplayReady(Wide, Small, Wide));
    CHECK(!IsDisplayReady(Wide, {{3440, 1440}, 16, 100}, Wide));
}

TEST(PlatformWindow_DisplayRateIsTheUsersOwn) {
    // 59.94 Hz는 59나 60으로 읽힌다.
    CHECK(IsDisplayReady({{1920, 1080}, 32, 60}, {{1920, 1080}, 32, 59}, Wide));
    // 다른 앱이 낮춘 주사율은 물려받지 않는다.
    CHECK(!IsDisplayReady(Wide, {{3440, 1440}, 32, 60}, Wide));
    // 정해 두지 않은 주사율(0, 1)은 지금 값이 사용자의 것이다. 다른 해상도에는 쓰지 않는다.
    CHECK(IsDisplayReady(Wide, {{3440, 1440}, 32, 60}, {{3440, 1440}, 32, 0}));
    CHECK(IsDisplayReady(Wide, {{3440, 1440}, 32, 60}, {{3440, 1440}, 32, 1}));
    CHECK(!IsDisplayReady(Small, {{1920, 1080}, 32, 60}, {{3440, 1440}, 32, 0}));
}

} // namespace display_mode_tests_file
