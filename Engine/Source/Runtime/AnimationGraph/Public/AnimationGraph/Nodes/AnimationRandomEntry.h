#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 무작위 재생의 클립 하나다(AnimationPlayRandomProperties — UE FRandomPlayerSequenceEntry).
ROCKS_STRUCT()
struct AnimationRandomEntry {
    ROCKS_GENERATED_BODY()

    // 재생할 AnimationClip의 id다.
    ROCKS_PROPERTY(Edit, Category = "Entry", AllowedTypes = "rocks::AnimationClip")
    AssetId clip{};
    // 골라질 비율이다. 모든 원소의 합으로 나눈다. shuffle이면 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Entry", DisplayName = "Chance To Play", Min = 0)
    float chance = 1.0f;
    // 한 번 재생한 뒤 더 되풀이할 횟수를 이 사이에서 고른다.
    ROCKS_PROPERTY(Edit, Category = "Entry", DisplayName = "Min Loop Count", Min = 0, Max = 10000)
    uint32 minLoops = 0;
    ROCKS_PROPERTY(Edit, Category = "Entry", DisplayName = "Max Loop Count", Min = 0, Max = 10000)
    uint32 maxLoops = 0;
    // 재생 배율을 이 사이에서 고른다.
    ROCKS_PROPERTY(Edit, Category = "Entry", DisplayName = "Min Play Rate", Min = 0)
    float minRate = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Entry", DisplayName = "Max Play Rate", Min = 0)
    float maxRate = 1.0f;
    // 앞의 클립에서 이 클립으로 섞는 시간(초)과 모양이다.
    ROCKS_PROPERTY(Edit, Category = "Entry", DisplayName = "Blend In Time", Min = 0,
                   Units = "Seconds")
    float blendDuration = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Entry", DisplayName = "Blend Option")
    BlendEasing easing = BlendEasing::Linear;
    // easing이 Custom일 때 쓰는 FloatCurveAsset의 id다.
    ROCKS_PROPERTY(Edit, Category = "Entry", DisplayName = "Custom Blend Curve",
                   AllowedTypes = "rocks::FloatCurveAsset",
                   ShowIf = "easing == BlendEasing::Custom")
    AssetId customCurve{};
};

} // namespace rocks
