#pragma once

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <AnimationTestFixtures/AimEventSettings.generated.h>
#include <AnimationTestFixtures/AnimationTestFixtures.module.generated.h>
#include <Object/ModuleRegistration.h>

// 이벤트의 설정 시험이 함께 쓰는 값이다(Docs/Design/AnimationComposition 8.8절, ACM12c).
namespace rocks::event_settings_test {

using animation_fixture::AimEventSettings;

// 문자열이 값 안에 들어가지 않을 만큼 길어서 복사할 때 할당한다.
inline constexpr StringView AimNote =
    "The left hand reaches the door handle at the end of this window";
inline constexpr float AimStrength = 0.75f;

inline bool RegisterSettings(ModuleRegistration& modules) noexcept {
    return generated::AnimationTestFixtures::RegisterModuleTypes(modules).IsOk();
}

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

} // namespace rocks::event_settings_test
