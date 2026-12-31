#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <AnimationGraph/Nodes/AnimationTransitionMode.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 두 상태 사이의 전이의 속성이다(Docs/Design/AnimationGraph 6.1절, UE UAnimStateTransitionNode).
ROCKS_STRUCT()
struct AnimationStateTransitionProperties {
    ROCKS_GENERATED_BODY()

    // 켜면 없는 전이로 본다. 편집하는 동안 잠깐 끌 때 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Transition") bool disabled = false;
    // 작을수록 먼저 본다.
    ROCKS_PROPERTY(Edit, Category = "Transition", DisplayName = "Priority Order")
    int32 priority = 1;
    // 상태에 다시 들어가기까지의 최소 시간(초)이다. 음수면 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Transition", DisplayName = "Min Time Before Reentry",
                   Units = "Seconds")
    float minTimeBeforeReentry = -1.0f;
    // 자기 자신으로 가는 것을 허용한다. 편집기에서 새로 만든 전이는 켜져 있다.
    ROCKS_PROPERTY(Edit, Category = "Transition", DisplayName = "Allow Self Transition")
    bool allowSelf = false;
    // 상태 기계가 밀려나는 가지에 있으면 전이하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Transition", DisplayName = "Only When Active")
    bool onlyWhenActive = false;
    // 이 동기 그룹에 앞 갱신의 지점이 있어야 전이한다. 마커로 맞추는 그룹이면 두 마커의 사이에
    // 있어야 한다. 조건보다 먼저 본다. 비우면 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Transition", DisplayName = "Required Sync Group")
    Name requiredSyncGroup;

    // 재생이 끝날 때 저절로 전이한다. 켜면 조건 그래프를 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Transition", DisplayName = "Automatic Rule")
    bool automatic = false;
    // 재생이 끝나기 몇 초 전에 전이하는지다. 음수면 섞는 시간이다.
    ROCKS_PROPERTY(Edit, Category = "Transition", DisplayName = "Trigger Time", Units = "Seconds",
                   ShowIf = "automatic")
    float automaticTriggerTime = -1.0f;

    ROCKS_PROPERTY(Edit, Category = "Transition", DisplayName = "Blend Logic")
    AnimationTransitionMode mode = AnimationTransitionMode::Standard;
    // 섞는 시간(초)이다.
    ROCKS_PROPERTY(Edit, Category = "Blend Settings", Min = 0, Units = "Seconds")
    float duration = 0.2f;
    // Inertial이면 쓰지 않는다. Custom이면 전이 그래프가 TransitionAlpha로 읽는다.
    ROCKS_PROPERTY(Edit, Category = "Blend Settings",
                   ShowIf = "mode != AnimationTransitionMode::Inertial")
    BlendEasing easing = BlendEasing::Hermite;
    // FloatCurveAsset의 id다. easing이 Custom일 때만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Blend Settings", DisplayName = "Custom Blend Curve",
                   AllowedTypes = "rocks::FloatCurveAsset",
                   ShowIf = "mode != AnimationTransitionMode::Inertial && "
                            "easing == BlendEasing::Custom")
    AssetId customCurve{};
    // 스켈레톤의 본별 블렌드 프로필이다. 본마다 섞는 속도나 가중이 달라진다. 비우면 모두 같다.
    // Custom이면 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Blend Settings", DisplayName = "Blend Profile",
                   ShowIf = "mode != AnimationTransitionMode::Custom")
    Name boneProfile;

    // 컴포넌트의 이벤트로 나가는 이름이다. 비우면 내지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Notifications", DisplayName = "Started Event")
    Name startedEvent;
    ROCKS_PROPERTY(Edit, Category = "Notifications", DisplayName = "Ended Event") Name endedEvent;
    ROCKS_PROPERTY(Edit, Category = "Notifications", DisplayName = "Interrupted Event")
    Name interruptedEvent;
};

} // namespace rocks
