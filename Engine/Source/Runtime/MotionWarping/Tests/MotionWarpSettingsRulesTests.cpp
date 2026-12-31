#include "MotionWarpSettingsTestSupport.h"

#include <ModuleLoader/ModuleLoader.h>
#include <TestSupport/Test.h>

namespace rocks::test {

// 시험 실행기(Main.cpp)가 만든 프로세스 로더다.
ModuleLoader& ProcessModules() noexcept;

} // namespace rocks::test

// 구간 설정의 검증 시험이다(Docs/Design/MotionWarping 2.1절 "검증").
namespace rocks::motion_warp_test {
namespace settings_rules_tests_file {

using composition_test::CompositionScene;

struct RulesScene {
    RulesScene() noexcept
        : registered(env.Ready() && RegisterAnimationTypes(env.modules).IsOk() &&
                     RegisterMotionWarpingTypes(env.modules).IsOk()),
          scene(env, *env.source) {
        if (registered && scene.ready && rules.ready) {
            Reset();
        }
    }

    // 구간 이벤트에 문제가 없는 설정을 다시 싣는다.
    void Reset() noexcept {
        Event().duration = 0.5f;
        settings = AddWarp(env.types, env.source->ObjectAllocator(), Event(), scene.N("Ledge"));
    }

    ClipEvent& Event() noexcept {
        return scene.Value()->events[1];
    }

    // 컴포지션의 검증이 알린 문장이다. 통과했으면 빈 문자열이고, 다른 문제면 "other"다.
    StringView Issue() noexcept {
        AnimationCompositionDiagnostic failure;
        if (scene.Validate(&failure)) {
            return StringView("");
        }

        return failure.clipIssue == ClipIssue::EventSettings && failure.index == 1 &&
                       failure.settingsIssue != nullptr
                   ? StringView(failure.settingsIssue)
                   : StringView("other");
    }

    SettingsRules rules;
    asset_test::AssetEnv env;
    bool registered = false;
    CompositionScene scene;
    MotionWarpEventSettings* settings = nullptr;
};

struct BrokenSetting {
    void (*breaks)(RulesScene& scene) noexcept;
    const char* issue;
};

constexpr const char* NoIssue = "";

const BrokenSetting Cases[] = {
    {[](RulesScene& s) noexcept { (void)s; }, NoIssue},
    {[](RulesScene& s) noexcept { s.settings->target = Name{}; }, "the warp target name is empty"},
    {[](RulesScene& s) noexcept { s.Event().duration = 0.0f; }, "the event has no length"},
    {[](RulesScene& s) noexcept { s.settings->pointSource = MotionWarpPointSource::Bone; },
     "the warp point bone is empty"},
    {[](RulesScene& s) noexcept {
         s.settings->pointSource = MotionWarpPointSource::Bone;
         s.settings->pointBone = s.scene.N("nowhere");
     },
     "the skeleton does not have the warp point bone"},
    {[](RulesScene& s) noexcept {
         s.settings->pointSource = MotionWarpPointSource::Bone;
         s.settings->pointBone = s.scene.N("spine");
     },
     NoIssue},
    // 쓰지 않는 본은 보지 않는다.
    {[](RulesScene& s) noexcept { s.settings->pointBone = s.scene.N("nowhere"); }, NoIssue},
    {[](RulesScene& s) noexcept {
         s.settings->pointSource = MotionWarpPointSource::Fixed;
         s.settings->pointTransform.translation.x = clip_test::ClipNaN();
     },
     "the warp point transform is not finite or its rotation is not normalized"},
    {[](RulesScene& s) noexcept {
         s.settings->pointSource = MotionWarpPointSource::Fixed;
         s.settings->pointTransform.rotation = Quat(0.0f, 0.0f, 0.0f, 0.0f);
     },
     "the warp point transform is not finite or its rotation is not normalized"},
    {[](RulesScene& s) noexcept {
         s.settings->pointSource = static_cast<MotionWarpPointSource>(3);
     },
     "the warp point provider is unknown"},
    {[](RulesScene& s) noexcept { s.settings->maxSpeedRatio = -1.0f; },
     "the maximum speed ratio is negative or not finite"},
    {[](RulesScene& s) noexcept { s.settings->maxSpeedRatio = clip_test::ClipNaN(); },
     "the maximum speed ratio is negative or not finite"},
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.easing = static_cast<BlendEasing>(BlendEasingCount);
     },
     "the easing of the translation pace is unknown"},
    {[](RulesScene& s) noexcept { s.settings->translationPace.easing = BlendEasing::Custom; },
     "the curve of the translation pace has no keys"},
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.easing = BlendEasing::Custom;
         (void)s.settings->translationPace.curve.TryAddKey(0.0f, 0.0f);
         (void)s.settings->translationPace.curve.TryAddKey(1.0f, 0.5f);
     },
     "the curve of the translation pace does not end at 1"},
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.easing = BlendEasing::Custom;
         (void)s.settings->translationPace.curve.TryAddKey(0.0f, 1.0f);
     },
     "the curve of the translation pace starts at 1 or above"},
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.easing = BlendEasing::Custom;
         (void)s.settings->translationPace.curve.TryAddKey(0.0f, 1.5f);
         (void)s.settings->translationPace.curve.TryAddKey(1.0f, 1.0f);
     },
     "the curve of the translation pace starts at 1 or above"},
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.easing = BlendEasing::Custom;
         (void)s.settings->translationPace.curve.TryAddKey(0.0f, 0.0f);
         (void)s.settings->translationPace.curve.TryAddKey(2.0f, 1.0f);
     },
     NoIssue},
    // 이동을 맞추지 않으면 곡선을 쓰지 않는다.
    {[](RulesScene& s) noexcept {
         s.settings->warpTranslation = false;
         s.settings->translationPace.easing = BlendEasing::Custom;
     },
     NoIssue},
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.source = static_cast<MotionWarpPaceSource>(5);
     },
     "the source of the translation pace is unknown"},
    {[](RulesScene& s) noexcept {
         s.settings->sidewaysPace.source = static_cast<MotionWarpPaceSource>(5);
     },
     "the source of the sideways pace is unknown"},
    {[](RulesScene& s) noexcept {
         s.settings->rotationPace.easing = static_cast<BlendEasing>(BlendEasingCount);
     },
     "the easing of the rotation pace is unknown"},
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.startRatio = 0.6f;
         s.settings->translationPace.endRatio = 0.5f;
     },
     "the ratios of the translation pace are not in order between 0 and 1"},
    {[](RulesScene& s) noexcept { s.settings->sidewaysPace.startRatio = -0.1f; },
     "the ratios of the sideways pace are not in order between 0 and 1"},
    {[](RulesScene& s) noexcept { s.settings->rotationPace.startRatio = clip_test::ClipNaN(); },
     "the ratios of the rotation pace are not in order between 0 and 1"},
    // 같은 비율은 한 번에 옮긴다는 뜻이다.
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.startRatio = 1.0f;
         s.settings->rotationPace.endRatio = 0.0f;
     },
     NoIssue},
    {[](RulesScene& s) noexcept { s.settings->rotationPace.easing = BlendEasing::Custom; },
     "the curve of the rotation pace has no keys"},
    // 쓰지 않는 빠르기의 커브는 보지 않는다.
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.source = MotionWarpPaceSource::PathLength;
         s.settings->translationPace.easing = BlendEasing::Custom;
         s.settings->sidewaysPace.easing = BlendEasing::Custom;
     },
     NoIssue},
    {[](RulesScene& s) noexcept {
         s.settings->separatesSideways = true;
         s.settings->sidewaysPace.easing = BlendEasing::Custom;
     },
     "the curve of the sideways pace has no keys"},
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.source = MotionWarpPaceSource::None;
     },
     "the translation is warped but its pace is None"},
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.source = MotionWarpPaceSource::None;
         s.settings->separatesSideways = true;
     },
     NoIssue},
    {[](RulesScene& s) noexcept {
         s.settings->translationPace.source = MotionWarpPaceSource::None;
         s.settings->sidewaysPace.source = MotionWarpPaceSource::None;
         s.settings->separatesSideways = true;
     },
     "the translation is warped but its pace is None"},
    {[](RulesScene& s) noexcept { s.settings->rotationPace.source = MotionWarpPaceSource::None; },
     "the rotation is warped but its pace is None"},
    {[](RulesScene& s) noexcept {
         s.settings->rotationPace.source = MotionWarpPaceSource::None;
         s.settings->rotationMethod = MotionWarpRotationMethod::Scale;
     },
     NoIssue},
    {[](RulesScene& s) noexcept { s.settings->turnSmoothingMs = -1.0f; },
     "the turn smoothing time is negative or not finite"},
    {[](RulesScene& s) noexcept { s.settings->maxTurnAngle = 0.0f; },
     "the maximum turn angle is not above 0 and at most 180"},
    {[](RulesScene& s) noexcept { s.settings->maxTurnAngle = 181.0f; },
     "the maximum turn angle is not above 0 and at most 180"},
    {[](RulesScene& s) noexcept { s.settings->turnsTowardMovement = true; }, NoIssue},
    {[](RulesScene& s) noexcept {
         s.settings->turnsTowardMovement = true;
         s.settings->warpTranslation = false;
     },
     "turning toward the movement needs both the translation and the rotation warped"},
    {[](RulesScene& s) noexcept {
         s.settings->turnsTowardMovement = true;
         s.settings->rotationMethod = MotionWarpRotationMethod::Scale;
     },
     "turning toward the movement needs the Slerp or the clamped Slerp method"},
    {[](RulesScene& s) noexcept { s.settings->rotationPace.endRatio = 1.5f; },
     "the ratios of the rotation pace are not in order between 0 and 1"},
    {[](RulesScene& s) noexcept { s.settings->rotationPace.endRatio = clip_test::ClipNaN(); },
     "the ratios of the rotation pace are not in order between 0 and 1"},
    {[](RulesScene& s) noexcept { s.settings->maxRotationRate = -90.0f; },
     "the maximum rotation rate is negative or not finite"},
    {[](RulesScene& s) noexcept {
         s.settings->rotationOffset.yaw = static_cast<double>(clip_test::ClipNaN());
     },
     "the rotation offset is not finite"},
    {[](RulesScene& s) noexcept {
         s.settings->rotationType = static_cast<MotionWarpRotationType>(2);
     },
     "the rotation type is unknown"},
    {[](RulesScene& s) noexcept {
         s.settings->rotationMethod = static_cast<MotionWarpRotationMethod>(4);
     },
     "the rotation method is unknown"},
    {[](RulesScene& s) noexcept {
         s.settings->rotationMethod = MotionWarpRotationMethod::ConstantRate;
     },
     "the rotation method needs a maximum rotation rate above 0"},
    {[](RulesScene& s) noexcept {
         s.settings->rotationMethod = MotionWarpRotationMethod::ClampedSlerp;
     },
     "the rotation method needs a maximum rotation rate above 0"},
    // 구간의 끝에서 돌기 시작하면 속도의 상한이 0도다.
    {[](RulesScene& s) noexcept {
         s.settings->rotationMethod = MotionWarpRotationMethod::ClampedSlerp;
         s.settings->maxRotationRate = 90.0f;
         s.settings->rotationPace.startRatio = 1.0f;
     },
     "the clamped rotation starts at the end of the window and has no time to turn"},
    {[](RulesScene& s) noexcept {
         s.settings->rotationMethod = MotionWarpRotationMethod::ConstantRate;
         s.settings->maxRotationRate = 90.0f;
     },
     NoIssue},
    {[](RulesScene& s) noexcept {
         s.settings->rotationMethod = MotionWarpRotationMethod::ConstantRate;
         s.settings->warpRotation = false;
     },
     NoIssue},
    // 배율에서 0은 제한이 없다는 뜻이다.
    {[](RulesScene& s) noexcept { s.settings->rotationMethod = MotionWarpRotationMethod::Scale; },
     NoIssue},
};

TEST(MotionWarpSettings_Rules) {
    RulesScene scene;
    REQUIRE(scene.settings != nullptr);
    for (const BrokenSetting& broken : Cases) {
        scene.Reset();
        REQUIRE(scene.settings != nullptr);
        broken.breaks(scene);
        CHECK(scene.Issue() == StringView(broken.issue));
    }
}

// 가상 본도 기준점이 된다.
TEST(MotionWarpSettings_VirtualBone) {
    RulesScene scene;
    REQUIRE(scene.settings != nullptr);
    VirtualBone added;
    added.sourceBone = scene.scene.N("spine");
    added.targetBone = scene.scene.N("head");
    added.name = scene.scene.N("VB grip");
    scene.settings->pointSource = MotionWarpPointSource::Bone;
    scene.settings->pointBone = added.name;
    CHECK(scene.Issue() == StringView("the skeleton does not have the warp point bone"));
    REQUIRE(scene.scene.SkeletonValue()->virtualBones.TryPushBack(added));
    CHECK(scene.Issue() == StringView(NoIssue));
}

TEST(MotionWarpSettings_ScaleRules) {
    RulesScene scene;
    REQUIRE(scene.settings != nullptr);
    Allocator& allocator = scene.env.source->ObjectAllocator();
    RootMotionScaleEventSettings* const scale =
        AddScale(scene.env.types, allocator, scene.Event(), Vec3(-1.0f, 0.0f, 2.0f));
    REQUIRE(scale != nullptr);
    CHECK(scene.Issue() == StringView(NoIssue));
    scale->scale.y = clip_test::ClipNaN();
    CHECK(scene.Issue() == StringView("the root motion scale is not finite"));
    scale->scale.y = 1.0f;
    scene.Event().duration = 0.0f;
    CHECK(scene.Issue() == StringView("the event has no length"));
}

// 모듈이 올라가면 규칙이 들어가고 내려가면 빠진다. 규칙을 넣지 않으면 쿠킹이 잘못된 설정을 조용히
// 받는다.
TEST(MotionWarpSettings_ModuleAddsRules) {
    ModuleLoader& modules = test::ProcessModules();
    REQUIRE(modules.Load("MotionWarping").IsOk());
    const auto isAdded = [] {
        const auto again = RegisterMotionWarpSettingsRules();
        if (again) {
            UnregisterMotionWarpSettingsRules();
        }

        return !again && again.Error() == ErrorCode::AlreadyExists;
    };
    CHECK(isAdded());
    modules.ShutdownGroup(ModuleGroup::Host);
    CHECK(!isAdded());
}

} // namespace settings_rules_tests_file
} // namespace rocks::motion_warp_test
