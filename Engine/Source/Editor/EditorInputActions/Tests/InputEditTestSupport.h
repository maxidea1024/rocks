#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <InputActions/InputBinding.h>
#include <TestSupport/Test.h>

// 매핑 계산 시험의 도우미다(Docs/Design/InputActions 9.10절 IA6c1). 바인딩을 숫자 하나로 적는다:
// 십의 자리가 액션, 일의 자리가 그 바인딩의 이름이다(예: 12는 액션 1의 둘째 바인딩). 액션 0은 빈
// 액션이다.
namespace rocks::input_edit_test {

inline constexpr uint64 ActionIdHigh = 0x45494131;
inline constexpr uint32 LabelsPerAction = 10;

inline Guid ActionId(uint32 action) noexcept {
    return action == 0 ? Guid{} : Guid{ActionIdHigh, action};
}

// label의 바인딩을 bindings 끝에 붙인다. 이름은 holdTime 하나인 트리거에 적는다(깊은 데이터가 함께
// 옮겨지는지도 본다).
inline bool AddBinding(Array<input::InputBinding>& bindings, uint32 label) noexcept {
    input::InputBinding binding(bindings.GetAllocator());
    binding.action = ActionId(label / LabelsPerAction);
    input::InputTrigger trigger;
    trigger.holdTime = static_cast<float>(label);
    return binding.key.TryAssign("SpaceBar").IsOk() &&
           binding.triggers.TryPushBack(trigger).IsOk() &&
           bindings.TryPushBack(Move(binding)).IsOk();
}

inline Array<input::InputBinding> Bindings(Allocator& allocator,
                                           Span<const uint32> labels) noexcept {
    Array<input::InputBinding> bindings(allocator);
    for (const uint32 label : labels) {
        CHECK(AddBinding(bindings, label));
    }

    return bindings;
}

// bindings가 labels의 차례인지다.
inline bool HasLabels(Span<const input::InputBinding> bindings,
                      Span<const uint32> labels) noexcept {
    if (bindings.Size() != labels.Size()) {
        return false;
    }

    for (usize index = 0; index < labels.Size(); ++index) {
        const input::InputBinding& binding = bindings[index];
        if (binding.action != ActionId(labels[index] / LabelsPerAction) ||
            binding.key.View() != "SpaceBar" || binding.triggers.Size() != 1 ||
            binding.triggers[0].holdTime != static_cast<float>(labels[index])) {
            return false;
        }
    }

    return true;
}

inline bool SameNumbers(Span<const uint32> left, Span<const uint32> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::input_edit_test
