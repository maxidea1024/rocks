#pragma once

#include <AssetRuntime/Package.h>
#include <Attenuation/ShapeAttenuationSettings.h>
#include <Core/Memory/Allocator.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks::input {

// 월드의 진동이 거리에 따라 약해지는 방식의 에셋이다(UE UForceFeedbackAttenuation —
// Docs/Design/InputActions 10.2절). 여러 HapticComponent가 함께 쓴다. 재생은 사본을 쓰므로 lease로
// 읽어 사본을 만든다: CopyHapticAttenuation(InputAssetAccess.h).
//
// 스레드: 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_INPUTACTIONS_API HapticAttenuation final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit HapticAttenuation(Allocator& allocator) noexcept : attenuation(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Attenuation", FlattenStruct)
    ShapeAttenuationSettings attenuation;
    // null이 아니면 attenuation.customCurve 대신 쓴다(Hard).
    ROCKS_PROPERTY(Edit, Category = "Attenuation Distance", DisplayName = "External Curve",
                   Help = "Curve asset used instead of the custom attenuation curve.")
    ObjectRef<FloatCurveAsset> customCurveAsset;
};

} // namespace rocks::input
