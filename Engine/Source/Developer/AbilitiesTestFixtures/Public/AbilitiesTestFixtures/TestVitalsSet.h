#pragma once

#include <Abilities/AttributeSet.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks::abilities_fixture {

// 체력 묶음이다(Docs/Design/Abilities 11.4절). health는 0과 maxHealth 사이로 자른다. 시험이 hook이
// 할 일을 정하고, 불린 횟수와 마지막 값을 본다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestVitalsSet : public AttributeSet {
    ROCKS_GENERATED_BODY()

public:
    using Hook = void (*)(TestVitalsSet& set, const AttributeKey& attribute, float old, float now);
    using ClampHook = void (*)(const TestVitalsSet& set, const AttributeKey& attribute);
    using AllowHook = bool (*)(TestVitalsSet& set, AttributeExecution& execution);
    using ExecutedHook = void (*)(TestVitalsSet& set, const AttributeExecution& execution);

    explicit TestVitalsSet(Allocator& allocator) noexcept : AttributeSet(allocator) {
    }

    ~TestVitalsSet() noexcept;

    float ClampBase(const AttributeKey& attribute, float value) const noexcept override;
    float ClampCurrent(const AttributeKey& attribute, float value) const noexcept override;
    void OnBaseChanged(const AttributeKey& attribute, float old, float now) noexcept override;
    void OnCurrentChanged(const AttributeKey& attribute, float old, float now) noexcept override;
    bool CanExecute(AttributeExecution& execution) noexcept override;
    void OnEffectExecuted(const AttributeExecution& execution) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Vitals") AttributeValue health { 100.0f, 100.0f };
    ROCKS_PROPERTY(Edit, Category = "Vitals") AttributeValue maxHealth { 100.0f, 100.0f };
    ROCKS_PROPERTY(Edit, Category = "Vitals") AttributeValue mana { 50.0f, 50.0f };
    // 수치가 아닌 필드다.
    ROCKS_PROPERTY(Edit, Category = "Vitals") float regeneration = 1.0f;

    // mana의 바탕값이 이것이면 ClampBase가 NaN을 돌려준다. 묶음을 붙일 때의 시험에 쓴다.
    static constexpr float BrokenMana = -1234.0f;

    // 0보다 크면 ClampBase가 maxHealth를 이 값까지 자른다. 상한을 낮춘 게임을 흉내 낸다.
    ROCKS_NATIVE() float maxHealthLimit = 0.0f;
    // 참이면 그 자르기가 mana에 NaN을 돌려준다.
    ROCKS_NATIVE() bool breaksBase = false;
    ROCKS_NATIVE() bool breaksCurrent = false;
    // 횟수를 센 뒤에 부른다.
    ROCKS_NATIVE() Hook baseHook = nullptr;
    ROCKS_NATIVE() Hook currentHook = nullptr;
    // ClampBase와 ClampCurrent가 자르기 전에 부른다.
    ROCKS_NATIVE() ClampHook clampBaseHook = nullptr;
    ROCKS_NATIVE() ClampHook clampHook = nullptr;
    // CanExecute와 OnEffectExecuted다. 뒤의 것은 횟수를 센 뒤에 부른다.
    ROCKS_NATIVE() AllowHook allowHook = nullptr;
    ROCKS_NATIVE() ExecutedHook executedHook = nullptr;
    // hook이 쓰는 시험의 값이다.
    ROCKS_NATIVE() void* hookData = nullptr;

    ROCKS_NATIVE() uint32 baseChanges = 0;
    ROCKS_NATIVE() uint32 currentChanges = 0;
    ROCKS_NATIVE() uint32 executions = 0;
    // 마지막 OnBaseChanged의 값과, 그때 이 묶음에 적힌 지금 값이다.
    ROCKS_NATIVE() float lastOld = 0.0f;
    ROCKS_NATIVE() float lastNow = 0.0f;
    ROCKS_NATIVE() float lastSeenCurrent = 0.0f;
};

} // namespace rocks::abilities_fixture
