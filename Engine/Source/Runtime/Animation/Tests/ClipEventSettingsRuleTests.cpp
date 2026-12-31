#include "CompositionTestSupport.h"
#include "EventSettingsTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

// 이벤트 설정의 규칙 시험이다(Docs/Design/AnimationComposition 8.8절): 등록과 해제, 파생 타입,
// 클립과 컴포지션의 검증이 알리는 것, 스켈레톤을 주는 검증.
using namespace rocks;
namespace clip_event_settings_rule_tests_file {

using namespace rocks::composition_test;
using namespace rocks::event_settings_test;

namespace {

constexpr const char* BaseIssue = "the base rule is broken";

const char* CheckAimAgain(const ClipEvent& event, const Skeleton* skeleton) noexcept {
    (void)event;
    (void)skeleton;
    return BaseIssue;
}

const char* Accept(const ClipEvent& event, const Skeleton* skeleton) noexcept {
    (void)event;
    (void)skeleton;
    return nullptr;
}

struct RuleScene {
    RuleScene() noexcept
        : registered(env.Ready() && RegisterAnimationTypes(env.modules).IsOk() &&
                     RegisterSettings(env.modules)),
          scene(env, *env.source) {
        ready = registered && scene.ready;
    }

    // 컴포지션의 둘째 이벤트에 설정을 싣는다.
    bool Aim(StringView target, float strength) noexcept {
        ClipEvent& event = scene.Value()->events[1];
        if (!AddAim(env.types, env.source->ObjectAllocator(), event, scene.N(target))) {
            return false;
        }

        event.settings.Get<AimEventSettings>()->strength = strength;
        return true;
    }

    asset_test::AssetEnv env;
    bool registered = false;
    CompositionScene scene;
    bool ready = false;
};

} // namespace

TEST(ClipEventSettingsRule_RegistrationErrors) {
    const TypeId type = TypeIdOf<AimEventSettings>();
    CHECK(RegisterClipEventSettingsRule(TypeId{}, &Accept).Error() == ErrorCode::InvalidArgument);
    CHECK(RegisterClipEventSettingsRule(type, nullptr).Error() == ErrorCode::InvalidArgument);
    CHECK(UnregisterClipEventSettingsRule(type).Error() == ErrorCode::NotFound);
    REQUIRE(RegisterClipEventSettingsRule(type, &Accept));
    CHECK(RegisterClipEventSettingsRule(type, &CheckAim).Error() == ErrorCode::AlreadyExists);
    CHECK(UnregisterClipEventSettingsRule(type));
    CHECK(UnregisterClipEventSettingsRule(type).Error() == ErrorCode::NotFound);
}

// 표가 가득 차면 알린다. 가운데 것을 빼도 나머지가 남는다. 다른 모듈이 넣은 규칙이 있을 수 있다.
TEST(ClipEventSettingsRule_Capacity) {
    TypeId types[MaxClipEventSettingsRules + 1];
    usize added = 0;
    ErrorCode error = ErrorCode::None;
    while (added <= MaxClipEventSettingsRules && error == ErrorCode::None) {
        types[added] = TypeId{0x72756c6574657374ull, 1 + added};
        error = RegisterClipEventSettingsRule(types[added], &Accept).Error();
        added += error == ErrorCode::None ? 1 : 0;
    }

    CHECK(error == ErrorCode::CapacityExceeded && added > 2 && added <= MaxClipEventSettingsRules);
    CHECK(UnregisterClipEventSettingsRule(types[1]));
    CHECK(RegisterClipEventSettingsRule(types[0], &Accept).Error() == ErrorCode::AlreadyExists);
    CHECK(RegisterClipEventSettingsRule(types[added - 1], &Accept).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(RegisterClipEventSettingsRule(types[1], &Accept));
    for (usize index = 0; index < added; ++index) {
        CHECK(UnregisterClipEventSettingsRule(types[index]));
    }
}

// 규칙이 없으면 무엇이든 받는다. 바탕 타입의 규칙은 파생 설정에도 쓰고, 먼저 등록한 것부터 본다.
TEST(ClipEventSettingsRule_FindsIssue) {
    RuleScene scene;
    REQUIRE(scene.ready && scene.Aim("nowhere", 0.0f));
    const ClipEvent& event = scene.scene.Value()->events[1];
    const Skeleton* const skeleton = scene.scene.SkeletonValue();
    CHECK(FindClipEventSettingsIssue(event, skeleton) == nullptr);
    {
        const RuleScope own(TypeIdOf<AimEventSettings>(), &CheckAim);
        const RuleScope base(TypeIdOf<ClipEventSettings>(), &CheckAimAgain);
        REQUIRE(own.added && base.added);
        CHECK(FindClipEventSettingsIssue(event, skeleton) == WeakIssue);
        REQUIRE(scene.Aim("nowhere", 1.0f));
        CHECK(FindClipEventSettingsIssue(event, skeleton) == BoneIssue);
        // 스켈레톤을 모르면 본은 보지 않고 다음 규칙으로 간다.
        CHECK(FindClipEventSettingsIssue(event, nullptr) == BaseIssue);
        // 설정이 없는 이벤트에는 규칙을 부르지 않는다.
        CHECK(FindClipEventSettingsIssue(scene.scene.Value()->events[0], skeleton) == nullptr);
    }

    CHECK(FindClipEventSettingsIssue(event, skeleton) == nullptr);
}

// 컴포지션의 검증은 스켈레톤을 주고, 어긴 문장과 이벤트 번호를 알린다.
TEST(ClipEventSettingsRule_CompositionValidation) {
    RuleScene scene;
    REQUIRE(scene.ready && scene.Aim("nowhere", 1.0f));
    CHECK(scene.scene.Validate());
    const RuleScope rule(TypeIdOf<AimEventSettings>(), &CheckAim);
    REQUIRE(rule.added);
    AnimationCompositionDiagnostic failure;
    CHECK(scene.scene.Validate(&failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.issue == AnimationCompositionIssue::Event &&
          failure.clipIssue == ClipIssue::EventSettings && failure.index == 1 &&
          failure.settingsIssue == BoneIssue);
    CHECK(failure.code == AssetDiagnosticCode::InvalidAnimationComposition);

    // 문제 목록도 문장을 갖는다. 다른 문제에는 문장이 없다.
    scene.scene.Value()->events[0].triggerChance = 2.0f;
    Array<AnimationCompositionDiagnostic> issues(scene.env.allocator);
    REQUIRE(scene.scene.Collect(issues) && issues.Size() == 2);
    CHECK(issues[0].clipIssue == ClipIssue::EventChance && issues[0].settingsIssue == nullptr);
    CHECK(issues[1].clipIssue == ClipIssue::EventSettings && issues[1].settingsIssue == BoneIssue);

    scene.scene.Value()->events[0].triggerChance = 1.0f;
    REQUIRE(scene.Aim("spine", 1.0f));
    CHECK(scene.scene.Validate());
}

#if ROCKS_WITH_EDITOR_DATA
// 클립의 검증은 스켈레톤 없이 보고, 본은 ValidateClipEventSettings가 본다.
TEST(ClipEventSettingsRule_ClipValidation) {
    RuleScene scene;
    REQUIRE(scene.ready);
    AnimationClip& clip = *scene.scene.Clip(scene.scene.swing);
    ClipEvent event;
    event.time = 0.25f;
    REQUIRE(AddAim(scene.env.types, scene.env.source->ObjectAllocator(), event,
                   scene.scene.N("nowhere")) &&
            clip.events.TryPushBack(Move(event)));
    const RuleScope rule(TypeIdOf<AimEventSettings>(), &CheckAim);
    REQUIRE(rule.added);
    Allocator& scratch = scene.env.allocator;
    const Skeleton& skeleton = *scene.scene.SkeletonValue();
    CHECK(ValidateAnimationClip(clip, scratch));
    ClipDiagnostic failure;
    CHECK(ValidateClipEventSettings(clip.events.View(), skeleton, &failure).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(failure.issue == ClipIssue::EventSettings && failure.index == 0 &&
          failure.settingsIssue == BoneIssue &&
          failure.code == AssetDiagnosticCode::InvalidClipData);

    clip.events[0].settings.Get<AimEventSettings>()->strength = 0.0f;
    failure = ClipDiagnostic{};
    CHECK(!ValidateAnimationClip(clip, scratch, &failure));
    CHECK(failure.issue == ClipIssue::EventSettings && failure.settingsIssue == WeakIssue);

    AimEventSettings& aim = *clip.events[0].settings.Get<AimEventSettings>();
    aim.strength = 1.0f;
    aim.target = scene.scene.N("spine");
    CHECK(ValidateAnimationClip(clip, scratch));
    CHECK(ValidateClipEventSettings(clip.events.View(), skeleton));
}
#endif

} // namespace clip_event_settings_rule_tests_file
