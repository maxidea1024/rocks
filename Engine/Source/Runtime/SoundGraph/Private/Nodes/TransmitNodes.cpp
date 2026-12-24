#include "SoundNodeList.h"

#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphServices.h>

// Send·Receive 노드다(Docs/Design/AudioSystem 3.57.44절 f7b — UE Send·Receive). 설정 ints[0]은 형식
// (Bool·Int·Float·Time·Trigger), ints[1]은 프로그램 주소 번호다. 채널은 인스턴스가 생성 때 잡아
// 환경(channels)에 둔다(없으면 null — Send는 보내지 않고 Receive는 Default).
namespace rocks::soundgraph::nodes {

namespace {

struct ReceiveState {
    // Trigger Receive가 이미 낸 trigger 누계다(생성 때 채널 누계에서 시작).
    uint64 triggersSeen = 0;
};

// 값 핀을 채널 64비트 표현으로 읽는다.
uint64 ReadTransmitBits(const SoundNodeContext& context, uint32 pin, SoundPinType type) noexcept {
    uint64 bits = 0;
    switch (type) {
    case SoundPinType::Bool:
        bits = context.BoolIn(pin) ? 1u : 0u;
        break;
    case SoundPinType::Int: {
        const int32 value = context.IntIn(pin);
        platform::MemoryCopy(&bits, &value, sizeof(value));
        break;
    }
    case SoundPinType::Float: {
        const float value = context.FloatIn(pin);
        platform::MemoryCopy(&bits, &value, sizeof(value));
        break;
    }
    default: {
        const double value = context.TimeIn(pin);
        platform::MemoryCopy(&bits, &value, sizeof(value));
        break;
    }
    }

    return bits;
}

// 채널 64비트 표현을 출력 칸에 쓴다.
void WriteTransmitBits(const SoundNodeContext& context, uint32 pin, SoundPinType type,
                       uint64 bits) noexcept {
    switch (type) {
    case SoundPinType::Bool:
        context.BoolOut(pin) = bits != 0;
        break;
    case SoundPinType::Int:
        platform::MemoryCopy(&context.IntOut(pin), &bits, sizeof(int32));
        break;
    case SoundPinType::Float:
        platform::MemoryCopy(&context.FloatOut(pin), &bits, sizeof(float));
        break;
    default:
        platform::MemoryCopy(&context.TimeOut(pin), &bits, sizeof(double));
        break;
    }
}

Result<void> DescribeSend(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsTransmitType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput(type == SoundPinType::Trigger ? "Trigger" : "Value", type);
    return Result<void>::Success();
}

Result<void> DescribeReceive(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsTransmitType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (type != SoundPinType::Trigger) {
        layout.AddInput("Default", type);
    }

    layout.AddOutput("Value", type);
    return Result<void>::Success();
}

usize SendStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void InitSend(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

// 블록 끝 값을 쓰고 sequence를 올린다(Trigger는 이 블록 trigger 수를 더한다).
void ExecuteSend(void*, const SoundNodeContext& context) noexcept {
    SoundGraphTransmitChannel* channel = context.environment->Channel(context.settings->ints[1]);
    // 교체 페이드 동안에는 새 인스턴스만 보낸다(3.60b절 — 옛 값이 새 값을 덮지 않는다).
    if (channel == nullptr || context.fade.IsRetiring()) {
        return;
    }

    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    if (type == SoundPinType::Trigger) {
        const uint32 count = context.TriggerIn(0).count;
        if (count != 0) {
            (void)platform::AtomicFetchAdd<platform::MemoryOrder::Release>(&channel->triggers,
                                                                           count);
        }

        return;
    }

    platform::AtomicStore<platform::MemoryOrder::Release>(&channel->bits,
                                                          ReadTransmitBits(context, 0, type));
    (void)platform::AtomicFetchAdd<platform::MemoryOrder::Release>(&channel->sequence, 1);
}

usize ReceiveStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(ReceiveState);
}

void InitReceive(void* state, const SoundNodeSettings& settings,
                 const SoundNodeEnvironment& environment) noexcept {
    ReceiveState& receive = *ConstructAt<ReceiveState>(state);
    if (SoundGraphTransmitChannel* channel = environment.Channel(settings.ints[1])) {
        receive.triggersSeen =
            platform::AtomicLoad<platform::MemoryOrder::Acquire>(&channel->triggers);
    }
}

// 블록 시작 값이다: 보낸 적이 없으면 Default, 있으면 마지막 값. Trigger는 늘어난 수만큼 frame 0,
// 1, …에 낸다(블록 frame 수를 넘으면 다음 블록으로).
void ExecuteReceive(void* state, const SoundNodeContext& context) noexcept {
    ReceiveState& receive = *static_cast<ReceiveState*>(state);
    SoundGraphTransmitChannel* channel = context.environment->Channel(context.settings->ints[1]);
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    if (type == SoundPinType::Trigger) {
        TriggerBuffer& out = context.TriggerOut(0);
        out.Clear();
        if (channel == nullptr) {
            return;
        }

        const uint64 total =
            platform::AtomicLoad<platform::MemoryOrder::Acquire>(&channel->triggers);
        const uint64 pending = total - receive.triggersSeen;
        const auto count = static_cast<uint32>(pending < context.frames ? pending : context.frames);
        for (uint32 frame = 0; frame < count; ++frame) {
            out.Add(frame);
        }

        receive.triggersSeen += count;
        return;
    }

    if (channel != nullptr &&
        platform::AtomicLoad<platform::MemoryOrder::Acquire>(&channel->sequence) != 0) {
        WriteTransmitBits(context, 0, type,
                          platform::AtomicLoad<platform::MemoryOrder::Acquire>(&channel->bits));
        return;
    }

    WriteTransmitBits(context, 0, type, ReadTransmitBits(context, 0, type));
}

} // namespace

const SoundNodeType SendNode{
    "Sound.Send", 1, &DescribeSend, &SendStateBytes, &InitSend, &ExecuteSend, &CopySoundNodeState};

const SoundNodeType ReceiveNode{
    "Sound.Receive",    1, &DescribeReceive, &ReceiveStateBytes, &InitReceive, &ExecuteReceive,
    &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
