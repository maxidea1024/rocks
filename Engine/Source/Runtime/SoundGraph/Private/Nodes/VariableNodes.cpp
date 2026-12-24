#include "SoundNodeList.h"

#include <Core/Move.h>
#include <Platform/Memory.h>

// 지연 변수 노드 짝이다(Docs/Design/AudioSystem 3.57.28절, UE TVariableMutatorNode의 PostExecute
// 복사·TVariableDeferredAccessorNode). 컴파일러가 Get Delayed가 있는 변수마다 하나씩 만든다.
// VariableStore는 이 블록 값을 자기 출력 칸에 옮기고, VariableDelayed는 그 칸을 지연 연결로 받아
// store보다 먼저 돈다 — 칸에 남은 직전 블록 값을 낸다(첫 블록·Reset 뒤는 Initial). 설정 ints[0]은
// 값 타입이다. VariableStore는 그래프 입력이나 고정 값을 그래프 출력에 이을 때도 쓴다(값을 그대로
// 낸다).
namespace rocks::soundgraph::nodes {

namespace {

bool IsPinType(SoundPinType type) noexcept {
    return static_cast<uint32>(type) < SoundPinTypeCount;
}

// WaveTable은 늦춰 읽을 수 없다(3.57.47절 f10d1). view가 소스 버퍼를 가리켜 다음 블록에는 다른
// 값이다.
bool IsDelayedType(SoundPinType type) noexcept {
    return IsPinType(type) && type != SoundPinType::WaveTable;
}

// 배열 변수의 원소 버퍼다(소스 노드 버퍼는 블록 안에서 바뀌어 깊은 복사가 필요하다).
struct VariableArrayBuffer {
    uint64 storage[MaxSoundGraphArray] = {};
};

usize VariableArrayBytes(const SoundNodeSettings& settings) noexcept {
    return IsSoundArrayType(static_cast<SoundPinType>(settings.ints[0]))
               ? sizeof(VariableArrayBuffer)
               : 0;
}

// 칸 하나를 옮긴다(Audio 블록, TriggerBuffer, 값 8 byte — 배열은 원소를 buffer로 깊은 복사하고
// view를 buffer로 바꾼다).
void CopyVariableSlot(void* to, const void* from, SoundPinType type, void* buffer) noexcept {
    if (!IsSoundArrayType(type)) {
        platform::MemoryCopy(to, from, SoundSlotBytes(type));
        return;
    }

    const SoundArrayView& source = *static_cast<const SoundArrayView*>(from);
    const uint32 count = source.count < MaxSoundGraphArray ? source.count : MaxSoundGraphArray;
    if (count != 0 && source.data != buffer) {
        platform::MemoryCopy(buffer, source.data,
                             static_cast<usize>(count) *
                                 SoundArrayElementBytes(SoundArrayElementType(type)));
    }

    *static_cast<SoundArrayView*>(to) = SoundArrayView{buffer, count};
}

usize VariableStoreStateBytes(const SoundNodeSettings& settings,
                              const SoundNodeEnvironment&) noexcept {
    return VariableArrayBytes(settings);
}

void InitVariableStore(void* state, const SoundNodeSettings& settings,
                       const SoundNodeEnvironment&) noexcept {
    if (VariableArrayBytes(settings) != 0) {
        (void)ConstructAt<VariableArrayBuffer>(state);
    }
}

Result<void> DescribeVariableStore(const SoundNodeSettings& settings,
                                   SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsPinType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Value", type, SoundValue::Of(type));
    layout.AddOutput("Value", type);
    return Result<void>::Success();
}

void ExecuteVariableStore(void* state, const SoundNodeContext& context) noexcept {
    CopyVariableSlot(context.outputs[0], context.inputs[0],
                     static_cast<SoundPinType>(context.settings->ints[0]), state);
}

// 배열 타입이면 VariableArrayBuffer가 뒤따른다.
struct VariableDelayedState {
    bool started = false;
};

// 상태 뒤 배열 버퍼 위치다(8 byte 정렬).
constexpr usize VariableDelayedBufferOffset = 8;
static_assert(sizeof(VariableDelayedState) <= VariableDelayedBufferOffset,
              "Variable delayed state must fit before its array buffer");

Result<void> DescribeVariableDelayed(const SoundNodeSettings& settings,
                                     SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsDelayedType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Initial", type, SoundValue::Of(type));
    layout.AddInput("Stored", type, SoundValue::Of(type));
    layout.AddOutput("Value", type);
    return Result<void>::Success();
}

usize VariableDelayedStateBytes(const SoundNodeSettings& settings,
                                const SoundNodeEnvironment&) noexcept {
    return VariableDelayedBufferOffset + VariableArrayBytes(settings);
}

void InitVariableDelayed(void* state, const SoundNodeSettings& settings,
                         const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<VariableDelayedState>(state);
    if (VariableArrayBytes(settings) != 0) {
        (void)ConstructAt<VariableArrayBuffer>(static_cast<uint8*>(state) +
                                               VariableDelayedBufferOffset);
    }
}

void ExecuteVariableDelayed(void* state, const SoundNodeContext& context) noexcept {
    VariableDelayedState& delayed = *static_cast<VariableDelayedState*>(state);
    const uint32 from = delayed.started ? 1u : 0u;
    delayed.started = true;
    CopyVariableSlot(context.outputs[0], context.inputs[from],
                     static_cast<SoundPinType>(context.settings->ints[0]),
                     static_cast<uint8*>(state) + VariableDelayedBufferOffset);
}

// 배열 변수의 버퍼를 옮기고 원소가 가리키는 앞 소유물을 쥔다(3.60b절). 버퍼는 채운 수를 모르므로
// 전부 본다(안 쓴 칸은 null이거나 앞 원소다).
void HoldVariableArray(const SoundNodeCarry& carry, usize offset) noexcept {
    if (VariableArrayBytes(*carry.settings) != 0) {
        carry.HoldElements(
            SoundArrayElementType(static_cast<SoundPinType>(carry.settings->ints[0])),
            static_cast<const uint8*>(carry.to) + offset, MaxSoundGraphArray);
    }
}

void CarryVariableStore(SoundNodeCarry& carry) noexcept {
    carry.CopyState();
    HoldVariableArray(carry, 0);
}

void CarryVariableDelayed(SoundNodeCarry& carry) noexcept {
    carry.CopyState();
    HoldVariableArray(carry, VariableDelayedBufferOffset);
}

} // namespace

const SoundNodeType VariableStoreNode{"Sound.VariableStore",  1,
                                      &DescribeVariableStore, &VariableStoreStateBytes,
                                      &InitVariableStore,     &ExecuteVariableStore,
                                      &CarryVariableStore};

const SoundNodeType VariableDelayedNode{"Sound.VariableDelayed",  1,
                                        &DescribeVariableDelayed, &VariableDelayedStateBytes,
                                        &InitVariableDelayed,     &ExecuteVariableDelayed,
                                        &CarryVariableDelayed};

} // namespace rocks::soundgraph::nodes
