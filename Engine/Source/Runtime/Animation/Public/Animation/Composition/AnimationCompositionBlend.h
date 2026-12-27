#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <Animation/Composition/CompositionBlendMode.h>
#include <Core/Text/Name.h>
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
    // Inertial이면 easing과 customCurve를 쓰지 않는다(7.4절).
    ROCKS_PROPERTY(Edit, Category = "Blend", DisplayName = "Blend Mode",
                   Help = "Inertial switches at once and fades out the pose difference over the "
                          "blend time. It ignores the blend option.")
    CompositionBlendMode mode = CompositionBlendMode::Standard;
    // easing이 Custom일 때 쓰는 커브(시간 0~1 → 가중 0~1)다. 그때는 비어 있으면 안 된다.
    ROCKS_PROPERTY(Edit, Category = "Blend", ShowIf = "easing == BlendEasing::Custom")
    ObjectRef<FloatCurveAsset> customCurve;
    // 스켈레톤의 본별 블렌드 프로필(Skeleton::blendProfiles)이다. 비어 있으면 모든 본이 같은
    // 가중이다(7.3절).
    ROCKS_PROPERTY(Edit, Category = "Blend", DisplayName = "Blend Profile",
                   Help = "Name of a blend profile on the skeleton that scales the blend per bone.")
    Name boneProfile;
};

} // namespace rocks
