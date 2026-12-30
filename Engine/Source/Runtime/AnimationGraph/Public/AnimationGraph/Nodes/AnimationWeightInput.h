#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <AnimationGraph/Nodes/AnimationWeightSource.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 섞는 가중을 정하는 방법이다(Docs/Design/AnimationGraph 14.9절, UE FInputScaleBiasClamp와
// FInputAlphaBoolBlend). 둘 섞기와 가산 더하기의 속성이 갖는다.
//
// 값은 범위 바꾸기, 곱하고 더하기, 자르기, 부드럽게 따라가기의 순서로 바뀐다. 노드가 마지막에 0에서
// 1로 자른다. Bool이면 이 넷을 쓰지 않고 두 시간과 곡선을 쓴다.
ROCKS_STRUCT()
struct AnimationWeightInput {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Weight")
    AnimationWeightSource source = AnimationWeightSource::Float;
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "Curve Name",
                   ShowIf = "source == AnimationWeightSource::Curve")
    Name curveName;

    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "Map Range",
                   ShowIf = "source != AnimationWeightSource::Bool")
    bool mapRange = false;
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "In Min",
                   ShowIf = "source != AnimationWeightSource::Bool && mapRange")
    float inMin = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "In Max",
                   ShowIf = "source != AnimationWeightSource::Bool && mapRange")
    float inMax = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "Out Min",
                   ShowIf = "source != AnimationWeightSource::Bool && mapRange")
    float outMin = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "Out Max",
                   ShowIf = "source != AnimationWeightSource::Bool && mapRange")
    float outMax = 1.0f;

    ROCKS_PROPERTY(Edit, Category = "Weight", ShowIf = "source != AnimationWeightSource::Bool")
    float scale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Weight", ShowIf = "source != AnimationWeightSource::Bool")
    float bias = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "Weight", ShowIf = "source != AnimationWeightSource::Bool")
    bool clamp = false;
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "Clamp Min",
                   ShowIf = "source != AnimationWeightSource::Bool && clamp")
    float clampMin = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "Clamp Max",
                   ShowIf = "source != AnimationWeightSource::Bool && clamp")
    float clampMax = 1.0f;

    // 참이면 값이 한 번에 바뀌지 않고 남은 거리에 비례해 따라간다. 속도가 0 이하면 바로 바뀐다.
    ROCKS_PROPERTY(Edit, Category = "Weight", ShowIf = "source != AnimationWeightSource::Bool")
    bool smooth = false;
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "Increase Speed", Min = 0,
                   ShowIf = "source != AnimationWeightSource::Bool && smooth")
    float increaseSpeed = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "Decrease Speed", Min = 0,
                   ShowIf = "source != AnimationWeightSource::Bool && smooth")
    float decreaseSpeed = 10.0f;

    // 참이 되고 거짓이 될 때 걸리는 시간(초)이다.
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "Blend In Duration", Min = 0,
                   ShowIf = "source == AnimationWeightSource::Bool")
    float blendInDuration = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "Blend Out Duration", Min = 0,
                   ShowIf = "source == AnimationWeightSource::Bool")
    float blendOutDuration = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Weight", DisplayName = "Blend Option",
                   ShowIf = "source == AnimationWeightSource::Bool")
    BlendEasing easing = BlendEasing::Hermite;
    // easing이 Custom일 때 쓰는 FloatCurveAsset의 id다.
    ROCKS_PROPERTY(
        Edit, Category = "Weight", DisplayName = "Custom Blend Curve",
        AllowedTypes = "rocks::FloatCurveAsset",
        ShowIf = "source == AnimationWeightSource::Bool && easing == BlendEasing::Custom")
    AssetId customCurve{};
};

} // namespace rocks
