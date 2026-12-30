#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/ElementAnimation.h>
#include <UiFramework/Layout/Overlay.h>

// 요소 애니메이션 시간 시험이다(Docs/Design/UiToolkit 20.3절): 시작한 프레임과 다음 프레임은 세지
// 않음, 마지막 값은 1, 끝난 자리에서 다시 시작, 멈춤, 트리 밖과 잘못된 길이의 오류.
namespace element_animation_tests_file {

using namespace rocks;
using namespace rocks::ui;

namespace {

constexpr Vec2 AnimationViewport{100.0f, 100.0f};
constexpr double AnimationSeconds = 0.1;
constexpr double HalfStep = 0.05;
// 시작을 부른 일이 오래 걸린 프레임이다.
constexpr double HitchSeconds = 0.09;

struct AnimationRig {
    AnimationRig() noexcept : app(allocator) {
        app.SetClock(clock.Function());
    }

    bool Start() noexcept {
        auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!root || !made || !root.Value()->TryAddChild(made.Value())) {
            return false;
        }

        owner = made.Value();
        app.SetRoot(root.Value());
        return Frame(0.0);
    }

    bool Frame(double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return app.UpdatePaintCache(Geometry::Root(AnimationViewport, {}), 1).IsOk();
    }

    SystemAllocator allocator;
    ManualClock clock;
    Application app;
    SharedPtr<Overlay> owner;
};

} // namespace

TEST(UiFramework_ElementAnimationCountsFromTheFrameAfterTheHitch) {
    AnimationRig rig;
    float ratio = -1.0f;
    uint32 steps = 0;
    ElementAnimation animation(
        Delegate<void(float)>::CreateLambda([&ratio, &steps](float value) noexcept {
            ratio = value;
            ++steps;
        }));
    REQUIRE(rig.Start());
    CHECK(!animation.IsPlaying());
    REQUIRE(animation.Play(*rig.owner, AnimationSeconds));
    CHECK(animation.IsPlaying() && steps == 0);

    // 시작한 프레임, 그 일의 시간이 실려 온 프레임이다.
    REQUIRE(rig.Frame(0.0));
    REQUIRE(rig.Frame(HitchSeconds));
    CHECK(steps == 2 && ratio == 0.0f);

    REQUIRE(rig.Frame(HalfStep));
    CHECK(ratio > 0.49f && ratio < 0.51f);
    REQUIRE(rig.Frame(HalfStep + HalfStep));
    CHECK(ratio == 1.0f && !animation.IsPlaying());
    const uint32 finished = steps;
    REQUIRE(rig.Frame(HalfStep));
    CHECK(steps == finished);
}

TEST(UiFramework_ElementAnimationRestartsAndStops) {
    AnimationRig rig;
    REQUIRE(rig.Start());
    // 끝난 자리에서 한 번 더 시작한다.
    struct Chain {
        ElementAnimation* animation = nullptr;
        Element* owner = nullptr;
        uint32 finished = 0;
    } chain;
    ElementAnimation animation(Delegate<void(float)>::CreateLambda([&chain](float ratio) noexcept {
        if (ratio < 1.0f) {
            return;
        }

        ++chain.finished;
        if (chain.finished == 1) {
            CHECK(chain.animation->Play(*chain.owner, AnimationSeconds).IsOk());
        }
    }));
    chain.animation = &animation;
    chain.owner = rig.owner.Get();
    REQUIRE(animation.Play(*rig.owner, AnimationSeconds));
    REQUIRE(rig.Frame(0.0));
    REQUIRE(rig.Frame(0.0));
    REQUIRE(rig.Frame(AnimationSeconds));
    CHECK(chain.finished == 1 && animation.IsPlaying());
    REQUIRE(rig.Frame(0.0));
    REQUIRE(rig.Frame(0.0));
    REQUIRE(rig.Frame(AnimationSeconds));
    CHECK(chain.finished == 2 && !animation.IsPlaying());

    REQUIRE(animation.Play(*rig.owner, AnimationSeconds));
    animation.Stop();
    CHECK(!animation.IsPlaying());
    REQUIRE(rig.Frame(AnimationSeconds));
    REQUIRE(rig.Frame(AnimationSeconds));
    REQUIRE(rig.Frame(AnimationSeconds));
    CHECK(chain.finished == 2);
}

TEST(UiFramework_ElementAnimationRefusesBadOwnersAndLengths) {
    AnimationRig rig;
    REQUIRE(rig.Start());
    ElementAnimation animation(Delegate<void(float)>::CreateLambda([](float) noexcept {}));
    CHECK(animation.Play(*rig.owner, 0.0).Error() == ErrorCode::InvalidArgument);
    CHECK(animation.Play(*rig.owner, -1.0).Error() == ErrorCode::InvalidArgument);
    // 루트는 타이머의 주인이 될 수 없다.
    CHECK(animation.Play(*rig.owner->Parent(), AnimationSeconds).Error() == ErrorCode::NotReady);
    auto lone = SharedPtr<Overlay>::TryMake(rig.allocator, rig.allocator);
    REQUIRE(lone);
    CHECK(animation.Play(*lone.Value(), AnimationSeconds).Error() == ErrorCode::NotReady);
    CHECK(!animation.IsPlaying());
}

} // namespace element_animation_tests_file
