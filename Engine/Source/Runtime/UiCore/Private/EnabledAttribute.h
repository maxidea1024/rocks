#pragma once

#include <UiCore/ElementAttribute.h>

namespace rocks::ui {

// Element 활성 묶음이다(Docs/Design/UiToolkit 32.3절 — UE IsEnabled 속성). Element::BindEnabled가
// 만들어 semantics에 두고, 속성 갱신 단계(UpdateBoundAttributes)가 다른 묶음과 함께 평가한다.
class EnabledAttribute final : public AttributeBinding {
public:
    EnabledAttribute(Element& owner, Delegate<bool()>&& getter) noexcept
        : AttributeBinding(owner), getter_(Move(getter)) {
        SetRegistered(true);
    }

    // 묶음 목록에서 뺀다(평가 중 교체 — 객체는 갱신이 끝난 뒤 해제된다).
    void Retire() noexcept {
        SetRegistered(false);
    }

private:
    void EvaluateValue() noexcept override {
        Owner().ApplyEnabled(getter_.Execute());
    }

    Delegate<bool()> getter_;
};

} // namespace rocks::ui
