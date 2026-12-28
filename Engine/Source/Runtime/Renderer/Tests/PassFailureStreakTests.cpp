#include <Platform/Atomics.h>
#include <Renderer/PassFailureStreak.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::render;

// 이어지는 실패에서는 처음 한 번만 0에서 오른다.
TEST(PassFailureStreak_RisesFromZeroOncePerStreak) {
    PassFailureStreak streak;
    const auto fail = [&streak]() noexcept {
        return platform::AtomicFetchAdd(streak.Counter(), 1u) == 0;
    };
    CHECK(streak.Take() == 0);
    CHECK((fail() && !fail()));
    CHECK(streak.Take() == 2);
    CHECK(!fail());
    CHECK(streak.Take() == 1);
    // pass가 없던 프레임은 이어짐을 끝내지 않는다.
    CHECK(streak.Take() == 0);
    CHECK(!fail());
    CHECK(streak.Take() == 1);
    // 실패하지 않은 pass가 끝낸다.
    (void)streak.Counter();
    CHECK(streak.Take() == 0);
    CHECK(fail());
    CHECK(streak.Take() == 1);
}
