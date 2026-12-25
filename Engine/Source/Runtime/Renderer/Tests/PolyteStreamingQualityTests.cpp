#include <Core/Math/MathUtility.h>
#include <Renderer/PolyteStreamingQuality.h>
#include <TestSupport/Test.h>

// 요청이 자리를 넘을 때의 화질 배율의 시험이다(Docs/Design/Polyte 4.5절).
using namespace rocks;
using namespace rocks::render;

TEST(PolyteStreamingQuality_LowersOnlyWhenTheOverflowLasts) {
    PolyteStreamingQuality quality;
    CHECK(quality.Update(85, 100) == 1.0f);
    // 한 번 넘친 것은 보지 않는다.
    CHECK(quality.Update(86, 100) == 1.0f && quality.Update(80, 100) == 1.0f);
    CHECK(quality.Update(200, 100) == 1.0f);
    const float lowered = quality.Update(200, 100);
    CHECK(lowered < 1.0f && lowered > 0.96f);
    CHECK(quality.Scale() == lowered && quality.ReducedUpdates() == 1);
    for (uint32 update = 0; update < 100; ++update) {
        (void)quality.Update(200, 100);
    }

    CHECK(math::Abs(quality.Scale() - 0.3f) < 1.0e-6f && quality.ReducedUpdates() == 101);
}

TEST(PolyteStreamingQuality_ReturnsSlowly) {
    PolyteStreamingQuality quality;
    for (uint32 update = 0; update < 10; ++update) {
        (void)quality.Update(100, 100);
    }

    const float lowered = quality.Scale();
    REQUIRE(lowered < 0.8f);
    // 70%와 85% 사이에서는 그대로 둔다.
    for (uint32 update = 0; update < 100; ++update) {
        CHECK(quality.Update(75, 100) == lowered);
    }

    for (uint32 update = 0; update < 29; ++update) {
        CHECK(quality.Update(50, 100) == lowered);
    }

    CHECK(quality.Update(50, 100) > lowered);
    for (uint32 update = 0; update < 100; ++update) {
        (void)quality.Update(50, 100);
    }

    CHECK(quality.Scale() == 1.0f && quality.ReducedUpdates() == 0);
}

// 자리가 없는데 요청이 있으면 넘친 것이고, 요청이 없으면 되돌린다.
TEST(PolyteStreamingQuality_HandlesAnEmptyPool) {
    PolyteStreamingQuality quality;
    (void)quality.Update(1, 0);
    CHECK(quality.Update(1, 0) < 1.0f);
    for (uint32 update = 0; update < 40; ++update) {
        (void)quality.Update(0, 0);
    }

    CHECK(quality.Scale() == 1.0f);
    (void)quality.Update(1, 0);
    (void)quality.Update(1, 0);
    quality.Reset();
    CHECK(quality.Scale() == 1.0f && quality.ReducedUpdates() == 0);
}
