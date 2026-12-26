#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Object/PropertyBag.h>
#include <SmartObjects/SmartObjectRuntimeBehavior.h>
#include <StateTree/StateTreeTemplate.h>

namespace rocks {

// StateTreeInteractionBehavior의 불변 실행 몫이다(Docs/Design/SmartObject 6.1절).
// InteractionRunner가 돌린다.
class ROCKS_GAMEPLAYINTERACTIONS_API StateTreeInteractionRuntime final
    : public SmartObjectRuntimeBehavior {
public:
    // templates의 0번이 돌릴 tree이고, 나머지는 그것이 부르는 에셋들이다. 비면 안 된다.
    StateTreeInteractionRuntime(Array<SharedPtr<const StateTreeTemplate>> templates,
                                PropertyBag parameters) noexcept
        : templates_(Move(templates)), parameters_(Move(parameters)) {
    }

    ~StateTreeInteractionRuntime() noexcept override;

    const SharedPtr<const StateTreeTemplate>& Tree() const noexcept {
        return templates_[0];
    }

    Span<const SharedPtr<const StateTreeTemplate>> Templates() const noexcept {
        return templates_.View();
    }

    // 전역 매개변수다. 비면 에셋의 기본값이다.
    const PropertyBag& Parameters() const noexcept {
        return parameters_;
    }

private:
    Array<SharedPtr<const StateTreeTemplate>> templates_;
    PropertyBag parameters_;
};

} // namespace rocks
