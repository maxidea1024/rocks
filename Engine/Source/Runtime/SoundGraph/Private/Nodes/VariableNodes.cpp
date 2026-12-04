#include "SoundNodeList.h"

#include <Core/Move.h>
#include <Platform/Memory.h>

// 지연 변수 노드 짝이다(Docs/Design/AudioSystem 3.57.28절, UE TVariableMutatorNode의 PostExecute
// 복사·TVariableDeferredAccessorNode). 컴파일러가 Get Delayed가 있는 변수마다 하나씩 만든다.
// VariableStore는 이 블록 값을 자기 출력 칸에 옮기고, VariableDelayed는 그 칸을 지연 연결로 받아
// store보다 먼저 돈다 — 칸에 남은 직전 블록 값을 낸다(첫 블록·Reset 뒤는 Initial). 설정 ints[0]은
// 값 타입(Audio·Trigger·Float·Int·Bool·Time·Clip)이다.
namespace rocks::soundgraph::nodes {

namespace {

bool IsVariableNodeType(SoundPinType type) noexcept {
    switch (type) {
    case SoundPinType::Audio:
    case SoundPinType::Trigger:
    case SoundPinType::Float:
    case SoundPinType::Int:
    case SoundPinType::Bool:
    case SoundPinType::Time:
    case SoundPinType::Clip:
        return true;
    default:
        return false;
    }
}

// 칸 하나를 통째로 옮긴다(타입별 칸 크기 — Audio 블록, TriggerBuffer, 값 8 byte).
void CopyVariableSlot(void* to, const void* from, SoundPinType type) noexcept {
    platform::MemoryCopy(to, from, SoundSlotBytes(type));
}

usize NoVariableStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void NoVariableStateInit(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

Result<void> DescribeVariableStore(const SoundNodeSettings& settings,
                                   SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsVariableNodeType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Value", type, SoundValue::Of(type));
    layout.AddOutput("Value", type);
    return Result<void>::Success();
}

void ExecuteVariableStore(void*, const SoundNodeContext& context) noexcept {
    CopyVariableSlot(context.outputs[0], context.inputs[0],
                     static_cast<SoundPinType>(context.settings->ints[0]));
}

struct VariableDelayedState {
    bool started = false;
};

Result<void> DescribeVariableDelayed(const SoundNodeSettings& settings,
                                     SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsVariableNodeType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Initial", type, SoundValue::Of(type));
    layout.AddInput("Stored", type, SoundValue::Of(type));
    layout.AddOutput("Value", type);
    return Result<void>::Success();
}

usize VariableDelayedStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(VariableDelayedState);
}

void InitVariableDelayed(void* state, const SoundNodeSettings&,
                         const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<VariableDelayedState>(state);
}

void ExecuteVariableDelayed(void* state, const SoundNodeContext& context) noexcept {
    VariableDelayedState& delayed = *static_cast<VariableDelayedState*>(state);
    const uint32 from = delayed.started ? 1u : 0u;
    delayed.started = true;
    CopyVariableSlot(context.outputs[0], context.inputs[from],
                     static_cast<SoundPinType>(context.settings->ints[0]));
}

} // namespace

const SoundNodeType VariableStoreNode{"Sound.VariableStore",  1,
                                      &DescribeVariableStore, &NoVariableStateBytes,
                                      &NoVariableStateInit,   &ExecuteVariableStore};

const SoundNodeType VariableDelayedNode{"Sound.VariableDelayed",  1,
                                        &DescribeVariableDelayed, &VariableDelayedStateBytes,
                                        &InitVariableDelayed,     &ExecuteVariableDelayed};

} // namespace rocks::soundgraph::nodes
