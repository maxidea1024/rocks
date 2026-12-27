#pragma once

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipEventSettingsRule.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.h>
#include <AnimationTestFixtures/AimEventSettings.generated.h>
#include <Object/ModuleRegistration.h>

// 이벤트의 설정 시험이 함께 쓰는 값이다(Docs/Design/AnimationComposition 8.8절, ACM12c).
namespace rocks::event_settings_test {

using animation_fixture::AimEventSettings;

// 문자열이 값 안에 들어가지 않을 만큼 길어서 복사할 때 할당한다.
inline constexpr StringView AimNote =
    "The left hand reaches the door handle at the end of this window";
inline constexpr float AimStrength = 0.75f;

// 시험용 설정 타입을 등록한다.
bool RegisterSettings(ModuleRegistration& modules) noexcept;

// event에 설정을 싣는다. 값은 allocator로 만든다.
inline bool AddAim(TypeRegistry& types, Allocator& allocator, ClipEvent& event,
                   Name target) noexcept {
    if (!event.settings.Emplace<AimEventSettings>(types, allocator)) {
        return false;
    }

    AimEventSettings& aim = *event.settings.Get<AimEventSettings>();
    aim.target = target;
    aim.strength = AimStrength;
    return aim.note.TryAssign(AimNote).IsOk();
}

// AddAim이 넣은 값 그대로인지다.
inline bool HasAim(const InstancedStruct<ClipEventSettings>& settings, Name target) noexcept {
    const AimEventSettings* aim = settings.Get<AimEventSettings>();
    return aim != nullptr && aim->target == target && aim->strength == AimStrength &&
           aim->note.View() == AimNote;
}

inline constexpr const char* WeakIssue = "the strength is below 0.5";
inline constexpr const char* BoneIssue = "the skeleton does not have the target";

// 시험용 설정의 규칙이다. 스켈레톤을 알 때만 target 본을 찾는다.
inline const char* CheckAim(const ClipEvent& event, const Skeleton* skeleton) noexcept {
    const AimEventSettings& aim = *event.settings.GetAs<AimEventSettings>();
    if (aim.strength < 0.5f) {
        return WeakIssue;
    }

    return skeleton == nullptr || FindBoneIndex(skeleton->bones, aim.target) != NoParentBone
               ? nullptr
               : BoneIssue;
}

// 시험이 끝나면 규칙을 뺀다.
struct RuleScope {
    RuleScope(TypeId ruleType, ClipEventSettingsRule rule) noexcept
        : type(ruleType), added(RegisterClipEventSettingsRule(ruleType, rule).IsOk()) {
    }

    ~RuleScope() {
        if (added) {
            (void)UnregisterClipEventSettingsRule(type);
        }
    }

    RuleScope(const RuleScope&) = delete;
    RuleScope& operator=(const RuleScope&) = delete;

    TypeId type;
    bool added = false;
};

} // namespace rocks::event_settings_test
