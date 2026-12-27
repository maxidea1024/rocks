#pragma once

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipEventSettingsRule.h>
#include <Animation/Tests/CompositionTestSupport.h>
#include <MotionWarping/MotionWarpEventSettings.generated.h>
#include <MotionWarping/MotionWarpingModule.h>
#include <MotionWarping/RootMotionScaleEventSettings.generated.h>

namespace rocks::motion_warp_test {

// 구간 설정의 규칙을 시험하는 동안 넣어 둔다. 모듈 로더가 이미 넣었으면 그대로 쓴다.
struct SettingsRules {
    SettingsRules() noexcept {
        const auto added = RegisterMotionWarpSettingsRules();
        owns = added.IsOk();
        ready = owns || added.Error() == ErrorCode::AlreadyExists;
    }

    ~SettingsRules() {
        if (owns) {
            UnregisterMotionWarpSettingsRules();
        }
    }

    SettingsRules(const SettingsRules&) = delete;
    SettingsRules& operator=(const SettingsRules&) = delete;

    bool owns = false;
    bool ready = false;
};

// event에 목표 target의 구간 설정을 싣고 그 설정을 돌려준다. 실패하면 null이다.
inline MotionWarpEventSettings* AddWarp(TypeRegistry& types, Allocator& allocator, ClipEvent& event,
                                        Name target) noexcept {
    if (!event.settings.Emplace<MotionWarpEventSettings>(types, allocator)) {
        return nullptr;
    }

    MotionWarpEventSettings* const settings = event.settings.Get<MotionWarpEventSettings>();
    settings->target = target;
    return settings;
}

inline RootMotionScaleEventSettings* AddScale(TypeRegistry& types, Allocator& allocator,
                                              ClipEvent& event, const Vec3& scale) noexcept {
    if (!event.settings.Emplace<RootMotionScaleEventSettings>(types, allocator)) {
        return nullptr;
    }

    RootMotionScaleEventSettings* const settings =
        event.settings.Get<RootMotionScaleEventSettings>();
    settings->scale = scale;
    return settings;
}

} // namespace rocks::motion_warp_test
