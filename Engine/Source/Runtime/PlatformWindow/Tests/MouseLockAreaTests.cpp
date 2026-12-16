#include <PlatformWindow/MouseLockArea.h>

#include <TestSupport/Test.h>

// 커서 가둠 사각형 판정 시험이다(Docs/Design/UiToolkit 51.5절 "창 안 viewport"): 빈 영역은 client
// 전체, 영역은 client로 자르고, 겹치지 않거나 client가 비면 빈 사각형이다.
using namespace rocks;
using namespace rocks::platform;
namespace mouse_lock_area_tests_file {

TEST(PlatformWindow_MouseLockClipEmptyAreaIsWholeClient) {
    CHECK(MouseLockClip(640, 480, IntRect{}) == IntRect({0, 0}, {640, 480}));
}

TEST(PlatformWindow_MouseLockClipKeepsInsideAreaAndCutsAtClient) {
    // 패널 안 영역은 그대로다.
    const IntRect panel({100, 40}, {500, 340});
    CHECK(MouseLockClip(640, 480, panel) == panel);
    // client 밖으로 넘는 부분은 자른다(음수 원점 포함).
    CHECK(MouseLockClip(640, 480, IntRect({-20, 400}, {700, 900})) ==
          IntRect({0, 400}, {640, 480}));
}

TEST(PlatformWindow_MouseLockClipWithoutOverlapIsEmpty) {
    CHECK(MouseLockClip(640, 480, IntRect({640, 0}, {800, 100})).IsEmpty());
    CHECK(MouseLockClip(0, 480, IntRect{}).IsEmpty());
    CHECK(MouseLockClip(640, 0, IntRect({0, 0}, {10, 10})).IsEmpty());
}

} // namespace mouse_lock_area_tests_file
