#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// 블렌드 인·블렌드 아웃 하나의 설정이다(UE FAlphaBlendArgs —
// Docs/Design/AnimationComposition 4.1절).
//
// 참조 struct다: 에셋 객체의 직접 필드로만 두고 customCurve는 ObjectRegistry::SetReference로
// 바꾼다.
ROCKS_STRUCT()
struct AnimationCompositionBlend {
    ROCKS_GENERATED_BODY()

    // 가중이 다 바뀌는 데 걸리는 시간(초 — 유한, 0 이상)이다. 0이면 바로 바뀐다.
    ROCKS_PROPERTY(Edit, Category = "Blend", Min = 0, DisplayName = "Blend Time")
    float time = 0.25f;
    ROCKS_PROPERTY(Edit, Category = "Blend", DisplayName = "Blend Option")
    BlendEasing easing = BlendEasing::Hermite;
    // easing이 Custom일 때 쓰는 커브(시간 0~1 → 가중 0~1)다. 그때는 비어 있으면 안 된다.
    ROCKS_PROPERTY(Edit, Category = "Blend", ShowIf = "easing == BlendEasing::Custom")
    ObjectRef<FloatCurveAsset> customCurve;
};

} // namespace rocks
