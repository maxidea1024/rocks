#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <AnimationGraph/Nodes/AnimationSelectTransition.h>
#include <AnimationGraph/Nodes/AnimationSelectUpdateMode.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 고르기 노드 셋이 함께 갖는 속성이다(Docs/Design/AnimationGraph 14.8절, UE
// FAnimNode_BlendListBase). 바뀌는 시간은 입력마다의 핀이다.
ROCKS_STRUCT()
struct AnimationSelectBlend {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Blend", DisplayName = "Transition Type")
    AnimationSelectTransition transition = AnimationSelectTransition::Blend;
    // transition이 Inertial이면 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Blend", DisplayName = "Blend Option")
    BlendEasing easing = BlendEasing::Hermite;
    // easing이 Custom일 때 쓰는 FloatCurveAsset의 id다.
    ROCKS_PROPERTY(Edit, Category = "Blend", DisplayName = "Custom Blend Curve",
                   AllowedTypes = "rocks::FloatCurveAsset",
                   ShowIf = "easing == BlendEasing::Custom")
    AssetId customCurve{};
    // 스켈레톤의 본별 블렌드 프로필이다. 본마다 섞는 속도나 가중이 달라진다. 비우면 모두 같다.
    ROCKS_PROPERTY(Edit, Category = "Blend", DisplayName = "Blend Profile") Name boneProfile;
    ROCKS_PROPERTY(Edit, Category = "Blend", DisplayName = "Input Update Mode")
    AnimationSelectUpdateMode updateMode = AnimationSelectUpdateMode::WhenRelevant;
};

} // namespace rocks
