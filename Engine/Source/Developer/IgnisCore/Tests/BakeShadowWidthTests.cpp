// 한 채널을 나눠 쓰는 광원의 반그림자 폭 시험(Docs/Design/Ignis 14.15.7절): 가장 넓은 폭으로 읽어도
// 광원마다 제 폭으로 구운 것과 같은지, 폭이 하나면 값이 그대로인지, 그림자를 끈 광원이 폭을 바꾸지
// 않는지 본다.
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeShadowChannelWidth.h>
#include <IgnisCore/Lightmap/LightmapEncode.h>
#include <StaticLighting/Lightmap/LightmapDecode.h>

#include "BakeShadowTestScene.h"

namespace rocks::ignis::test::bake_shadow_width_tests_file {

namespace {

constexpr uint32 Resolution = 64;
constexpr float HalfSize = 62.0f;
constexpr float Offset = 32.0f;
constexpr float Height = 10.0f;
constexpr float Radius = 28.0f;
constexpr float Narrow = 0.05f;
constexpr float Wide = 0.5f;
constexpr float ColorSteps = 255.0f;

// 좌우에 광원이 하나씩 있고 저마다 가운데가 판의 가장자리인 그림자를 만든다. 폭이 0이면 그 광원을
// 만들지 않는다.
void Build(BakeShadowTestScene& scene, float leftWidth, float rightWidth) noexcept {
    constexpr float Edge = 20.0f;
    const float widths[] = {leftWidth, rightWidth};
    for (uint32 side = 0; side < 2; ++side) {
        const float center = side == 0 ? -Offset : Offset;
        scene.AddOccluder(center, center + Edge, -HalfSize, HalfSize, 0.5f * Height, 0);
        if (widths[side] > 0.0f) {
            scene.AddStationary(BakeLightType::Point, Vec3(center, 0.0f, Height), Radius)
                .uniformPenumbraSize = widths[side];
        }
    }
}

float WidthOf(BakeShadowTestScene& scene) noexcept {
    return BakeShadowChannelWidth(scene.Scene().lights.View(), scene.Data().lights.View(), 0);
}

// 저장한 값(양자화까지)을 폭 width로 읽은 그림자의 제곱근이다. 제곱하기 전의 값이 저장한 값에
// 비례한다.
float Decode(float value, float width) noexcept {
    const float stored = static_cast<float>(QuantizeStaticShadow(value)) / ColorSteps;
    const Vec4 shadow = DecodeStaticShadow(Vec4(stored, 0.0f, 0.0f, 0.0f),
                                           Vec4(1.0f / width, 0.0f, 0.0f, 0.0f), 0x01);
    return math::Sqrt(shadow.x);
}

} // namespace

TEST(BakeShadowWidth_SharedChannelDecodesLikeAlone) {
    BakeShadowTestScene both(Resolution, HalfSize);
    Build(both, Narrow, Wide);
    REQUIRE(both.Bake());
    REQUIRE(both.Data().lights.Size() == 2);
    REQUIRE(both.Data().lights[0].channel == 0);
    REQUIRE(both.Data().lights[1].channel == 0);
    CHECK(WidthOf(both) == Wide);

    for (const bool isLeft : {true, false}) {
        const float width = isLeft ? Narrow : Wide;
        BakeShadowTestScene alone(Resolution, HalfSize);
        Build(alone, isLeft ? Narrow : 0.0f, isLeft ? 0.0f : Wide);
        REQUIRE(alone.Bake());
        CHECK(WidthOf(alone) == width);
        // 양자화는 버림이라 오차가 0과 한 단계 / 폭 사이다. 두 오차의 차는 큰 쪽을 넘지 않는다.
        constexpr float Slack = 1.0e-4f;
        const float tolerance = 1.0f / ColorSteps * math::Max(1.0f / width, 1.0f / Wide) + Slack;
        uint32 graded = 0;
        for (uint32 y = 1; y + 1 < Resolution; ++y) {
            for (uint32 x = 1; x + 1 < Resolution; ++x) {
                const float expected = alone.Value(0, x, y);
                if (expected == BakeShadowNotCovered) {
                    continue;
                }

                const float actual = both.Value(0, x, y);
                REQUIRE(actual != BakeShadowNotCovered);
                const float shadow = Decode(expected, width);
                CHECK(math::Abs(Decode(actual, Wide) - shadow) <= tolerance);
                graded += shadow > 0.0f && shadow < 1.0f ? 1 : 0;
                // 넓은 쪽은 값이 그대로다.
                CHECK((isLeft || actual == expected));
            }
        }

        CHECK(graded > Resolution / 4);
    }
}

TEST(BakeShadowWidth_OneWidthKeepsValues) {
    BakeShadowTestScene narrow(Resolution, HalfSize);
    BakeShadowTestScene full(Resolution, HalfSize);
    Build(narrow, Narrow, Narrow);
    Build(full, 1.0f, 1.0f);
    REQUIRE(narrow.Bake());
    REQUIRE(full.Bake());
    CHECK(WidthOf(narrow) == Narrow);
    CHECK(WidthOf(full) == 1.0f);
    const Array<float>& left = narrow.Data().channels[0];
    const Array<float>& right = full.Data().channels[0];
    REQUIRE((!left.IsEmpty() && left.Size() == right.Size()));
    CHECK(platform::MemoryCompare(left.Data(), right.Data(), left.Size() * sizeof(float)) == 0);
}

// 그림자를 만들지 않는 광원은 늘 1을 써서 폭과 관계없다.
TEST(BakeShadowWidth_UnshadowedLightDoesNotCount) {
    BakeShadowTestScene scene(Resolution, HalfSize);
    Build(scene, Narrow, Wide);
    scene.Scene().lights[1].castShadow = false;
    REQUIRE(scene.Bake());
    REQUIRE(scene.Data().lights.Size() == 2);
    CHECK(scene.Data().lights[1].state == BakeShadowState::Unshadowed);
    CHECK(WidthOf(scene) == Narrow);
    // 다른 채널에는 광원이 없다.
    CHECK(BakeShadowChannelWidth(scene.Scene().lights.View(), scene.Data().lights.View(), 1) ==
          1.0f);
}

} // namespace rocks::ignis::test::bake_shadow_width_tests_file
