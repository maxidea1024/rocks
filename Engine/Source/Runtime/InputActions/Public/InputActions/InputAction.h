#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <InputActions/InputActionSettings.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>

namespace rocks::input {

// 입력 액션이다(UE UInputAction — Docs/Design/InputActions 2.3절). 바인딩은 id로 가리킨다(2.7절).
// 같은 액션을 쓰는 컨텍스트가 actions로 붙잡는다. UE처럼 에셋 클래스다(Asset 파생 — 2.8절):
// 패키지의 대표 에셋으로 저장·쿠킹하고, 패키지 없는 Registry에서는 코드로 만든 객체로
// 쓴다(assetId는 null).
//
// 사용 예(객체 만들기):
//   auto jump = registry.NewObject<InputAction>(access, TypeIdOf<InputAction>());
//
// 스레드: 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_INPUTACTIONS_API InputAction final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit InputAction(Allocator& allocator) noexcept
        : settings(allocator), curveAssets(allocator) {
    }

    // 실효 id다(Docs/Design/InputActions 2.8절): 대표 에셋은 언제나 AssetId 값이고, 대표가 아닌
    // 객체(코드로 만든 것, 하위 객체)는 id다. 모으기·사본이 이 값을 쓴다.
    Guid EffectiveId() const noexcept {
        return Id().IsNull() ? id : Id().value;
    }

    // 대표가 아닌 액션의 저장·리바인딩·바인딩 참조 키다. 대표 에셋은 쓰지 않으므로 0으로
    // 둔다(EffectiveId — 값이 있으면 모으기가 Warning을 낸다). 실효 id가 0이면 잘못된
    // 액션이다(검증이 거부한다).
    ROCKS_PROPERTY() Guid id;
    ROCKS_PROPERTY(Edit, Category = "Action", FlattenStruct) InputActionSettings settings;
    // settings.modifiers의 응답 커브 slot이 가리키는 커브 에셋이다(Hard — 2.9절 IA9). 편집기는 이
    // 목록을 숨기고 커브 칸이 채운다(9.6절).
    ROCKS_PROPERTY(Edit, Required, Category = "Action", Advanced)
    ObjectRefArray<FloatCurveAsset> curveAssets;
};

} // namespace rocks::input
