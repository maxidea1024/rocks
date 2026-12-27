#include "InputCurveSlots.h"

#include <CurveAssets/CurveAssetConstants.h>

namespace rocks::editor {

namespace {

// 아래 함수들은 데이터의 slot마다 visit(slot&)를 부른다. const 데이터면 const uint32&다.
template <class Modifiers, class Visit>
void VisitModifierSlots(Modifiers& modifiers, const Visit& visit) noexcept {
    for (auto& modifier : modifiers) {
        visit(modifier.responseXAsset);
        visit(modifier.responseYAsset);
        visit(modifier.responseZAsset);
    }
}

template <class Data, class Visit>
void VisitContextSlots(Data& data, const Visit& visit) noexcept {
    for (auto& binding : data.bindings) {
        VisitModifierSlots(binding.modifiers, visit);
    }

    for (auto& profile : data.profileOverrides) {
        for (auto& binding : profile.bindings) {
            VisitModifierSlots(binding.modifiers, visit);
        }
    }
}

template <class Effect, class Visit>
void VisitHapticSlots(Effect& effect, const Visit& visit) noexcept {
    for (auto& channel : effect.channels) {
        visit(channel.curveAsset);
    }
}

// slot을 배열에 모은다. 첫 실패 뒤로는 더하지 않는다.
struct SlotCollector {
    void operator()(const uint32& slot) const noexcept {
        if (result && slot != NoCurveAssetSlot) {
            result = slots.TryPushBack(slot);
        }
    }

    Array<uint32>& slots;
    Result<void>& result;
};

struct SlotMover {
    void operator()(uint32& slot) const noexcept {
        slot = plan.Moved(slot);
    }

    const CurveSlotPlan& plan;
};

} // namespace

Result<void> TryCollectCurveSlots(const input::InputActionSettings& settings,
                                  Array<uint32>& slots) noexcept {
    Result<void> result = Result<void>::Success();
    VisitModifierSlots(settings.modifiers, SlotCollector{slots, result});
    return result;
}

Result<void> TryCollectCurveSlots(const input::InputContextData& data,
                                  Array<uint32>& slots) noexcept {
    Result<void> result = Result<void>::Success();
    VisitContextSlots(data, SlotCollector{slots, result});
    return result;
}

Result<void> TryCollectCurveSlots(const input::HapticEffect& effect,
                                  Array<uint32>& slots) noexcept {
    Result<void> result = Result<void>::Success();
    VisitHapticSlots(effect, SlotCollector{slots, result});
    return result;
}

Result<void> TryCollectCurveSlots(Span<const input::InputBinding> bindings,
                                  Array<uint32>& slots) noexcept {
    Result<void> result = Result<void>::Success();
    for (const input::InputBinding& binding : bindings) {
        VisitModifierSlots(binding.modifiers, SlotCollector{slots, result});
    }

    return result;
}

void MoveCurveSlots(input::InputActionSettings& settings, const CurveSlotPlan& plan) noexcept {
    VisitModifierSlots(settings.modifiers, SlotMover{plan});
}

void MoveCurveSlots(input::InputContextData& data, const CurveSlotPlan& plan) noexcept {
    VisitContextSlots(data, SlotMover{plan});
}

void MoveCurveSlots(input::HapticEffect& effect, const CurveSlotPlan& plan) noexcept {
    VisitHapticSlots(effect, SlotMover{plan});
}

void ReplaceCurveSlots(Span<input::InputBinding> bindings, Span<const uint32> moved) noexcept {
    for (input::InputBinding& binding : bindings) {
        VisitModifierSlots(binding.modifiers, [moved](uint32& slot) noexcept {
            slot = slot < moved.Size() ? moved[slot] : NoCurveAssetSlot;
        });
    }
}

} // namespace rocks::editor
