#include "AbilityActiveTestSupport.h"

#include <Base/InitializerList.h>
#include <Platform/Clock.h>
#include <stdio.h>

// 효과의 프레임 비용을 잰다(Docs/Design/Abilities 11.3절). 시간으로 판정하지 않고 적기만 한다.
namespace rocks::test {
namespace {
namespace ability_effect_cost_tests_file {

using ability_test::AbilityScene;
using ability_test::ActiveScene;
using ability_test::TestVitalsSet;

constexpr usize ActorCount = 1000;
constexpr usize EffectsPerActor = 4;
constexpr usize FramesPerSecond = 60;
constexpr usize MeasuredFrames = 2 * FramesPerSecond;
constexpr float DamagePerPeriod = 0.0078125f; // 2의 거듭제곱이라 더해도 오차가 없다.

// 한 프레임의 평균 시간이다(ms).
double FrameMilliseconds(ActiveScene& scene) noexcept {
    const uint64 start = platform::MonotonicTicks();
    for (usize frame = 0; frame < MeasuredFrames; ++frame) {
        scene.Advance(AbilityScene::FrameSeconds);
    }

    const uint64 elapsed = platform::MonotonicTicks() - start;
    return static_cast<double>(elapsed) * 1000.0 /
           static_cast<double>(platform::MonotonicTickFrequency()) /
           static_cast<double>(MeasuredFrames);
}

// 컴포넌트 1,000개에 1초마다 실행하는 효과가 넷씩 붙어 있다. 실행은 프레임에 고르게 퍼진다.
TEST(AbilityEffect_PeriodicCostIsMeasured) {
    ActiveScene scene;
    ObjectHandle effects[EffectsPerActor];
    for (ObjectHandle& effect : effects) {
        effect = scene.assets.Effect();
        scene.MakeInfinite(effect).period.value = 1.0f;
        (void)scene.Change(effect, "health", AttributeOp::Add, -DamagePerPeriod);
    }

    Array<ObjectHandle> targets(scene.world.system);
    for (usize index = 0; index < ActorCount; ++index) {
        REQUIRE(targets.TryPushBack(scene.world.MakeWith<TestVitalsSet>()));
    }

    scene.Advance(AbilityScene::FrameSeconds);
    const double empty = FrameMilliseconds(scene);

    // 붙일 때 한 번 실행하고, 그 뒤 1초마다 실행한다.
    for (usize frame = 0; frame < FramesPerSecond; ++frame) {
        for (usize index = frame; index < ActorCount; index += FramesPerSecond) {
            for (const ObjectHandle effect : effects) {
                const AbilityEffectSpec spec = scene.SpecOf(effect, scene.source);
                const auto applied = scene.world.Abilities(targets[index]).ApplyEffect(spec);
                REQUIRE(applied && !applied.Value().effect.IsNull());
            }
        }

        scene.Advance(AbilityScene::FrameSeconds);
    }

    const double busy = FrameMilliseconds(scene);
    printf("ability effects: %zu components x %zu periodic effects: %.3f ms per frame "
           "(%.3f ms without effects)\n",
           ActorCount, EffectsPerActor, busy, empty);

    // 처음 하나와 그 뒤 둘 또는 셋이다. 잰 동안에 실제로 실행되었다.
    for (const ObjectHandle target : {targets[0], targets[ActorCount - 1]}) {
        const float lost = 100.0f - scene.world.Current(target, scene.keys.health);
        const float executions = lost / (DamagePerPeriod * static_cast<float>(EffectsPerActor));
        CHECK(executions == 3.0f || executions == 4.0f);
    }
}

} // namespace ability_effect_cost_tests_file
} // namespace
} // namespace rocks::test
