#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Renderer/VirtualShadowPoolPressure.h>
#include <TestSupport/Test.h>

// 풀이 찰 때 그림자를 함께 성기게 하는 값의 시험이다(Docs/Design/VirtualShadows 13.2절): 식, 늦게
// 온 수, 여유, 되튐, 풀의 크기가 바뀐 때, 그리고 요청이 주는 모양마다 넘침이 멎는가.
using namespace rocks;

namespace virtual_shadow_pool_pressure_tests_file {

using render::VirtualShadowMaxPoolBias;
using render::VirtualShadowPageStats;
using render::VirtualShadowPoolPressure;

constexpr uint32 Pool = 1000;
constexpr uint32 FullPages = 850;
constexpr uint32 FirstWait = 30;

VirtualShadowPageStats StatsOf(uint32 frame, uint32 requested, double bias) noexcept {
    VirtualShadowPageStats stats;
    stats.frame = frame;
    stats.poolPages = Pool;
    stats.usedPages = math::Min(requested, Pool);
    stats.failedRequests = requested - stats.usedPages;
    stats.poolBias = static_cast<float>(bias);
    return stats;
}

// 요청 수가 치우침에 따라 주는 모양이다.
enum class Falloff : uint8 {
    // 넓은 면: 한 단계에 4분의 1.
    Surface,
    // 가는 선: 한 단계에 절반.
    Edge,
    // 치우침이 1에 이르러야 4분의 1이 된다.
    Step,
    // 줄지 않는다.
    Fixed,
};

uint32 Requested(Falloff falloff, uint32 pages, double bias) noexcept {
    double levels = 2.0 * bias;
    switch (falloff) {
    case Falloff::Surface:
        break;
    case Falloff::Edge:
        levels = bias;
        break;
    case Falloff::Step:
        levels = 2.0 * math::Floor(bias);
        break;
    case Falloff::Fixed:
        levels = 0.0;
        break;
    }

    return static_cast<uint32>(pages * platform::PlatformMath::Pow(2.0, -levels));
}

// 수가 Latency프레임 늦게 오는 장면이다.
struct Loop {
    static constexpr uint32 Latency = 3;

    explicit Loop(Falloff shape) noexcept : falloff(shape) {
    }

    void Frame(uint32 pages) noexcept {
        pressure.Advance();
        ++frame;
        const double bias = pressure.Bias();
        const uint32 requested = Requested(falloff, pages, bias);
        full = requested > FullPages;
        missing = requested > Pool;
        const uint32 slot = frame % Latency;
        if (frame > Latency) {
            pressure.Report(late[slot], Pool);
        }

        late[slot] = StatsOf(frame, requested, bias);
    }

    VirtualShadowPoolPressure pressure;
    Falloff falloff;
    uint32 frame = 0;
    bool full = false;
    bool missing = false;
    VirtualShadowPageStats late[Latency];
};

bool Near(double left, double right) noexcept {
    return math::Abs(left - right) < 1e-5;
}

TEST(VirtualShadowPoolPressure_RaisesByTheMeasuredLoad) {
    VirtualShadowPoolPressure pressure;
    CHECK(pressure.Bias() == 0.0);
    pressure.Report(StatsOf(1, FullPages, 0.0), Pool);
    CHECK(pressure.Bias() == 0.0);
    // 받지 못한 요청도 센다.
    pressure.Report(StatsOf(2, FullPages * 2, 0.0), Pool);
    CHECK(Near(pressure.Bias(), 0.5));
    // 같은 치우침으로 잰 수가 늦게 또 와도 더하지 않는다.
    pressure.Report(StatsOf(3, FullPages * 2, 0.0), Pool);
    CHECK(Near(pressure.Bias(), 0.5));
    // 더 적게 넘친 수가 늦게 와도 내리지 않는다.
    pressure.Report(StatsOf(4, FullPages + 100, 0.0), Pool);
    CHECK(Near(pressure.Bias(), 0.5));
    // 올린 뒤에도 넘치면 그 위에 더한다.
    pressure.Report(StatsOf(5, FullPages * 2, 0.5), Pool);
    CHECK(Near(pressure.Bias(), 1.0));
    // 조금 넘쳐도 눈에 띄게 올린다.
    pressure.Report(StatsOf(6, FullPages + 1, 1.0), Pool);
    CHECK(Near(pressure.Bias(), 1.05));
    pressure.Report(StatsOf(7, Pool * 100, 1.0), Pool);
    CHECK(pressure.Bias() == VirtualShadowMaxPoolBias);
}

TEST(VirtualShadowPoolPressure_IgnoresOtherPoolsAndRepeats) {
    VirtualShadowPoolPressure pressure;
    pressure.Report(VirtualShadowPageStats{}, Pool);
    pressure.Report(StatsOf(1, Pool * 4, 0.0), Pool * 2);
    CHECK(pressure.Bias() == 0.0);
    pressure.Report(StatsOf(2, FullPages * 2, 0.0), Pool);
    CHECK(Near(pressure.Bias(), 0.5));
    // 같은 프레임의 수다. 값이 달라도 보지 않는다.
    pressure.Report(StatsOf(2, FullPages * 4, 0.0), Pool);
    CHECK(Near(pressure.Bias(), 0.5));
}

TEST(VirtualShadowPoolPressure_LowersSlowlyAfterWaiting) {
    VirtualShadowPoolPressure pressure;
    pressure.Report(StatsOf(1, FullPages * 4, 0.0), Pool);
    REQUIRE(Near(pressure.Bias(), 1.0));
    pressure.Report(StatsOf(2, 0, 1.0), Pool);
    for (uint32 frame = 1; frame < FirstWait; ++frame) {
        pressure.Advance();
        CHECK(Near(pressure.Bias(), 1.0));
    }

    double last = pressure.Bias();
    uint32 frames = 0;
    while (pressure.Bias() > 0.0 && frames < 200) {
        pressure.Advance();
        CHECK(pressure.Bias() < last && last - pressure.Bias() < 0.11);
        last = pressure.Bias();
        ++frames;
    }

    CHECK(pressure.Bias() == 0.0 && frames > 20 && frames < 60);
}

// 바라는 값이 조금 낮으면 그대로 둔다.
TEST(VirtualShadowPoolPressure_KeepsAMargin) {
    VirtualShadowPoolPressure pressure;
    pressure.Report(StatsOf(1, FullPages * 4, 0.0), Pool);
    const double raised = pressure.Bias();
    // 0.08단계의 여유다.
    pressure.Report(StatsOf(2, static_cast<uint32>(FullPages * 0.9), raised), Pool);
    for (uint32 frame = 0; frame < 500; ++frame) {
        pressure.Advance();
    }

    CHECK(pressure.Bias() == raised);
    pressure.Report(StatsOf(3, FullPages / 2, raised), Pool);
    for (uint32 frame = 0; frame < 500; ++frame) {
        pressure.Advance();
    }

    // 바라는 값(0.5)의 바로 위에서 멈춘다.
    CHECK(pressure.Bias() > 0.5 && pressure.Bias() <= 0.6 + 1e-5);
}

// 요청이 매끄럽게 줄면 몇 프레임 안에 넘침이 멎고 다시 넘치지 않는다. 장면이 가벼워지면 0으로
// 돌아온다.
TEST(VirtualShadowPoolPressure_SettlesWithoutOverflowing) {
    constexpr Falloff Falloffs[] = {Falloff::Surface, Falloff::Edge};
    for (const Falloff falloff : Falloffs) {
        for (uint32 pages = 400; pages < 3300; pages += 100) {
            Loop loop(falloff);
            for (uint32 frame = 0; frame < 60; ++frame) {
                loop.Frame(pages);
            }

            CHECK(!loop.missing);
            double settled = 0.0;
            for (uint32 frame = 0; frame < 3000; ++frame) {
                loop.Frame(pages);
                CHECK(!loop.full);
                settled = frame == 2000 ? loop.pressure.Bias() : settled;
            }

            CHECK(loop.pressure.Bias() == settled);
            CHECK((settled > 0.0) == (pages > FullPages));
            for (uint32 frame = 0; frame < 200; ++frame) {
                loop.Frame(100);
            }

            CHECK(loop.pressure.Bias() == 0.0);
        }
    }
}

// 계단으로 주는 장면은 되튄다. 넘치는 사이가 갈수록 길어지고, 가벼워지면 처음의 기다림으로
// 돌아온다.
TEST(VirtualShadowPoolPressure_BouncesLessAndLess) {
    Loop loop(Falloff::Step);
    uint32 bounces = 0;
    uint32 lastStart = 0;
    uint32 lastGap = 0;
    bool wasFull = false;
    for (uint32 frame = 0; frame < 12000; ++frame) {
        loop.Frame(1200);
        if (loop.full && !wasFull) {
            const uint32 gap = loop.frame - lastStart;
            // 기다림이 두 배가 된다. 내리는 데 드는 프레임은 늘 같다. 처음 한 번은 여러 걸음에
            // 올라가느라 길다.
            CHECK(bounces < 3 || gap > lastGap + FirstWait / 2 || lastGap > 1900);
            lastGap = gap;
            lastStart = loop.frame;
            ++bounces;
        }

        wasFull = loop.full;
    }

    CHECK(bounces > 5 && bounces < 14);
    CHECK(lastGap > 1900 && lastGap < 2000);

    // 0에 머문 뒤에는 처음부터 다시 센다.
    for (uint32 frame = 0; frame < 6000; ++frame) {
        loop.Frame(100);
    }

    REQUIRE(loop.pressure.Bias() == 0.0);
    loop.Frame(1200);
    while (loop.pressure.Bias() == 0.0) {
        loop.Frame(1200);
    }

    const uint32 raisedAt = loop.frame;
    const double raised = loop.pressure.Bias();
    while (loop.pressure.Bias() >= raised && loop.frame < raisedAt + 500) {
        loop.Frame(100);
    }

    CHECK(loop.frame - raisedAt < FirstWait + 2 * Loop::Latency);
}

// 치우침으로 줄지 않는 요청이면 상한에 머문다.
TEST(VirtualShadowPoolPressure_StopsAtTheLimit) {
    Loop loop(Falloff::Fixed);
    for (uint32 frame = 0; frame < 300; ++frame) {
        loop.Frame(1200);
    }

    CHECK(loop.missing && loop.pressure.Bias() == VirtualShadowMaxPoolBias);
}

} // namespace virtual_shadow_pool_pressure_tests_file
