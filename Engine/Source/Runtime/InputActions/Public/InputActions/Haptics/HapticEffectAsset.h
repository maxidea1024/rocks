#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <InputActions/Haptics/HapticEffect.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>

namespace rocks::input {

// 게임패드 진동 효과 에셋이다(UE UForceFeedbackEffect — Docs/Design/InputActions 2.8절). 값 struct
// HapticEffect를 그대로 감싼다. 재생은 효과의 깊은 사본을 쓰므로(6.2절) lease로 읽어 사본을 만든다:
// CopyHapticEffect(InputAssetAccess.h) 또는 HapticPlayer::PlayHapticEffect의 lease 판.
//
// 사용 예(로드한 lease로 재생):
//   (void)controller.Haptics().PlayHapticEffect(assets, hitLease, params);
//
// 스레드: 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_INPUTACTIONS_API HapticEffectAsset final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit HapticEffectAsset(Allocator& allocator) noexcept
        : effect(allocator), curveAssets(allocator) {
    }

    // 실효 효과 id다(2.8절): 대표 에셋은 언제나 AssetId 값이고, 코드로 만든 객체는 effect.id다.
    // CopyHapticEffect가 사본의 id로 쓴다.
    Guid EffectiveId() const noexcept {
        return Id().IsNull() ? effect.id : Id().value;
    }

    ROCKS_PROPERTY(Edit, Category = "Force Feedback Effect", FlattenStruct) HapticEffect effect;
    // effect.channels의 curveAsset slot이 가리키는 커브 에셋이다(Hard — 2.9절 IA9). 편집기는 이
    // 목록을 숨기고 커브 칸이 채운다(9.6절).
    ROCKS_PROPERTY(Edit, Required, Category = "Force Feedback Effect", Advanced)
    ObjectRefArray<FloatCurveAsset> curveAssets;
};

} // namespace rocks::input
