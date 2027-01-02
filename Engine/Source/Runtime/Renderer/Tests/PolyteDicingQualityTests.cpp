#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/PolyteDicingQuality.h>
#include <TestSupport/Test.h>

// 변위 표면을 나눈 목록이 상한을 넘을 때의 배율의 시험이다(Docs/Design/Polyte 9.4.1절).
namespace polyte_dicing_quality_tests {

using namespace rocks;
using namespace rocks::render;

constexpr uint32 Limit = 1000;

PolyteDicingDemand Demand(uint32 patches, uint32 triangles) {
    return PolyteDicingDemand{patches, triangles, Limit, Limit};
}

// 배율 scale로 나눈 장면이다. 배율 1에서 작은 삼각형 triangles개, patch는 줄지 않는 floor개와
// 줄어드는 patches개다.
PolyteDicingDemand SceneAt(float scale, float floor, float patches, float triangles) {
    return Demand(static_cast<uint32>(floor + patches * scale * scale),
                  static_cast<uint32>(triangles * scale * scale));
}

TEST(PolyteDicingQuality_LowersAtOnceUntilTheListsFit) {
    PolyteDicingQuality quality;
    CHECK(!quality.Update(Demand(900, 900), 1.0f) && quality.Scale() == 1.0f);
    // 어느 목록이든 많이 쓰는 쪽을 본다.
    constexpr uint32 Patches[] = {0u, 4000u};
    for (const uint32 patches : Patches) {
        quality.Reset();
        CHECK(quality.Update(Demand(patches, 4000 - patches), 1.0f));
        CHECK(math::Abs(quality.Scale() - math::Sqrt(0.2f)) < 1.0e-4f);
    }

    // 줄지 않는 patch가 있으면 몇 번에 나눠 맞춘다.
    quality.Reset();
    for (uint32 update = 0; update < 8; ++update) {
        (void)quality.Update(SceneAt(quality.Scale(), 500.0f, 3000.0f, 1000.0f), quality.Scale());
    }

    const PolyteDicingDemand settled = SceneAt(quality.Scale(), 500.0f, 3000.0f, 1000.0f);
    CHECK(settled.patches <= 900 && settled.microTriangles <= 900);
    CHECK(quality.Scale() > 0.25f && !quality.IsLowest());
}

// 바탕 삼각형마다 patch 하나는 줄지 않는다. 그것만으로 거의 차도 다 들어가면 성기게 나누지 않는다.
TEST(PolyteDicingQuality_StopsWhenLoweringDoesNotHelp) {
    PolyteDicingQuality quality;
    for (uint32 update = 0; update < 100; ++update) {
        (void)quality.Update(SceneAt(quality.Scale(), 950.0f, 0.0f, 0.0f), quality.Scale());
    }

    CHECK(quality.Scale() > 0.9f);
    // 줄어드는 몫이 많아지면 다시 낮춘다: 한 번 여유가 생겼거나, 실제로 넘쳤을 때다.
    const float held = quality.Scale();
    CHECK(!quality.Update(Demand(950, 950), held));
    (void)quality.Update(Demand(100, 100), held);
    CHECK(quality.Update(Demand(0, 950), held) && quality.Scale() < held);

    quality.Reset();
    for (uint32 update = 0; update < 100; ++update) {
        (void)quality.Update(SceneAt(quality.Scale(), 950.0f, 500.0f, 0.0f), quality.Scale());
    }

    CHECK(SceneAt(quality.Scale(), 950.0f, 500.0f, 0.0f).patches <= 1000);
    CHECK(quality.Scale() > 0.25f);

    // 낮춘 뒤 화면이 바뀌어 더 쓰는 것은 낮춘 것이 듣지 않아서가 아니다.
    quality.Reset();
    CHECK(quality.Update(Demand(0, 1000), 1.0f));
    const float lowered = quality.Scale();
    CHECK(!quality.Update(Demand(0, 800), lowered));
    CHECK(quality.Update(Demand(0, 950), lowered) && quality.Scale() < lowered);
}

// 카운터는 몇 프레임 늦게 온다. 낮추기 전의 프레임이 센 수가 이어 와도 더 낮추지 않는다.
TEST(PolyteDicingQuality_IgnoresFramesDicedBeforeTheChange) {
    PolyteDicingQuality quality;
    CHECK(quality.Update(Demand(0, 4000), 1.0f));
    const float lowered = quality.Scale();
    CHECK(!quality.Update(Demand(0, 4000), 1.0f) && !quality.Update(Demand(0, 4000), 1.0f));
    CHECK(quality.Scale() == lowered);
    // 더 많이 센 것이면 더 낮춘다.
    CHECK(quality.Update(Demand(0, 8000), 1.0f) && quality.Scale() < lowered);
}

TEST(PolyteDicingQuality_ReturnsSlowlyAndStaysInTheBand) {
    PolyteDicingQuality quality;
    (void)quality.Update(Demand(0, 4000), 1.0f);
    const float lowered = quality.Scale();
    // 70%와 90% 사이에서는 그대로 둔다.
    for (uint32 update = 0; update < 100; ++update) {
        CHECK(!quality.Update(Demand(0, 800), quality.Scale()) && quality.Scale() == lowered);
    }

    for (uint32 update = 0; update < 29; ++update) {
        CHECK(!quality.Update(Demand(0, 100), quality.Scale()) && quality.Scale() == lowered);
    }

    CHECK(!quality.Update(Demand(0, 100), quality.Scale()) && quality.Scale() > lowered);
    // 되돌리는 동안 다시 차면 멈춘다. 그래서 넘침과 되돌림을 되풀이하지 않는다.
    uint32 lowerings = 0;
    for (uint32 update = 0; update < 1000; ++update) {
        const PolyteDicingDemand demand = SceneAt(quality.Scale(), 0.0f, 0.0f, 2000.0f);
        lowerings += quality.Update(demand, quality.Scale()) ? 1u : 0u;
    }

    CHECK(lowerings == 0 && quality.Scale() > 0.55f && quality.Scale() < 0.65f);
    for (uint32 update = 0; update < 200; ++update) {
        (void)quality.Update(Demand(0, 100), quality.Scale());
    }

    CHECK(quality.Scale() == 1.0f);
}

TEST(PolyteDicingQuality_KeepsTheLoweredScaleWhenAsked) {
    PolyteDicingQuality quality;
    quality.KeepLowered();
    (void)quality.Update(Demand(4000, 0), 1.0f);
    const float lowered = quality.Scale();
    for (uint32 update = 0; update < 100; ++update) {
        (void)quality.Update(Demand(0, 0), quality.Scale());
    }

    CHECK(lowered < 1.0f && quality.Scale() == lowered);
    quality.Reset();
    CHECK(quality.Scale() == 1.0f);
}

// 카메라가 한 번에 옮겨 간 프레임은 새 자리의 수를 모른다. 성기게 시작하고, 처음 센 수로 바로
// 맞춘다.
TEST(PolyteDicingQuality_StartsCoarseAfterACutAndSettlesAtOnce) {
    // 배율 1에서 상한의 네 배에 가까운 장면도 첫 프레임부터 든다.
    PolyteDicingQuality quality;
    quality.BeginCut();
    CHECK(quality.IsSettling() && quality.Scale() == 0.5f);
    PolyteDicingDemand demand = SceneAt(quality.Scale(), 100.0f, 1000.0f, 3000.0f);
    CHECK(demand.patches <= Limit && demand.microTriangles <= Limit);
    CHECK(!quality.Update(demand, quality.Scale()) && !quality.IsSettling());
    demand = SceneAt(quality.Scale(), 100.0f, 1000.0f, 3000.0f);
    CHECK(quality.Scale() > 0.5f && demand.patches <= 810 && demand.microTriangles <= 810);
    CHECK(demand.microTriangles >= 790);

    // 넉넉한 장면은 바로 제 모양으로 돌아온다. 아무것도 세지 않았어도 같다.
    constexpr uint32 Counted[] = {0u, 150u};
    for (const uint32 triangles : Counted) {
        quality.BeginCut();
        CHECK(quality.Scale() == 0.5f);
        CHECK(!quality.Update(Demand(0, triangles), 0.5f) && quality.Scale() == 1.0f);
    }

    // 성기게 시작해도 넘치면 여느 때처럼 낮춘다.
    quality.BeginCut();
    CHECK(quality.Update(Demand(0, 2000), 0.5f) && quality.Scale() < 0.5f);
    CHECK(!quality.IsSettling());

    // 이미 더 낮춘 배율은 올리지 않는다. 그 뒤로는 천천히 되돌린다.
    const float lowered = quality.Scale();
    quality.BeginCut();
    CHECK(quality.Scale() == lowered);
    CHECK(!quality.Update(Demand(0, 790), lowered) && quality.Scale() < lowered * 1.02f);
    const float settled = quality.Scale();
    CHECK(!quality.Update(Demand(0, 10), settled) && quality.Scale() == settled);

    quality.BeginCut();
    quality.Reset();
    CHECK(!quality.IsSettling() && quality.Scale() == 1.0f);
}

TEST(PolyteDicingQuality_StopsAtTheLargestTriangles) {
    PolyteDicingQuality quality;
    constexpr uint32 Most = NumericLimits<uint32>::Max();
    CHECK(quality.Update(Demand(Most, Most), 1.0f) && quality.IsLowest());
    CHECK(quality.Scale() == 0.125f);
    CHECK(!quality.Update(Demand(Most, Most), quality.Scale()) && quality.Scale() == 0.125f);
    // 상한이 0이어도 나누지 않는다.
    quality.Reset();
    CHECK(quality.Update(PolyteDicingDemand{1, 0, 0, 0}, 1.0f) && quality.Scale() > 0.5f);
}

} // namespace polyte_dicing_quality_tests
