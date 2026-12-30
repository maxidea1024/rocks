#include "SoundNodeList.h"

#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphServices.h>

// Debug Log 노드다(Docs/Design/AudioSystem 3.57.44절 f7a2 — UE Print Log). 블록에 trigger가
// 하나라도 있으면 label·값을 재생의 로그 링(SoundGraphServices)에 넣는다(UE와 같게 블록당 한 줄).
// 문자열 서식화·로그는 제어 쪽이 한다(AudioRT 무할당·무잠금).
namespace rocks::soundgraph::nodes {

namespace {

struct DebugLogState {
    // 프로그램 안 노드 번호다(init의 environment.node).
    uint32 node = 0;
};

bool IsDebugLogType(SoundPinType type) noexcept {
    return type == SoundPinType::Bool || type == SoundPinType::Float || type == SoundPinType::Int ||
           type == SoundPinType::String;
}

Result<void> DescribeDebugLog(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsDebugLogType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Trigger", SoundPinType::Trigger);
    layout.AddInput("Label", SoundPinType::String);
    layout.AddInput("Value To Log", type);
    return Result<void>::Success();
}

usize DebugLogStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(DebugLogState);
}

void InitDebugLog(void* state, const SoundNodeSettings&,
                  const SoundNodeEnvironment& environment) noexcept {
    ConstructAt<DebugLogState>(state)->node = environment.node;
}

void ExecuteDebugLog(void* state, const SoundNodeContext& context) noexcept {
    SoundGraphServices* services = context.environment->services;
    // 교체 페이드 동안에는 새 인스턴스만 적는다(3.60b절).
    if (services == nullptr || context.fade.IsRetiring() || !context.TriggerIn(0).IsTriggered()) {
        return;
    }

    SoundGraphLogRecord record;
    record.node = static_cast<const DebugLogState*>(state)->node;
    record.type = static_cast<SoundPinType>(context.settings->ints[0]);
    record.label = context.StringIn(1);
    switch (record.type) {
    case SoundPinType::Bool:
        record.bits = context.BoolIn(2) ? 1u : 0u;
        break;
    case SoundPinType::Float: {
        const float value = context.FloatIn(2);
        platform::MemoryCopy(&record.bits, &value, sizeof(value));
        break;
    }
    case SoundPinType::Int: {
        const int32 value = context.IntIn(2);
        platform::MemoryCopy(&record.bits, &value, sizeof(value));
        break;
    }
    default:
        record.text = context.StringIn(2);
        break;
    }

    (void)TryPushSoundGraphLog(*services, record);
}

// 노드 번호는 새 프로그램 것을 둔다(제어 쪽이 새 프로그램의 노드로 찾는다).
void CarryDebugLog(SoundNodeCarry&) noexcept {
}

} // namespace

const SoundNodeType DebugLogNode{
    "Sound.DebugLog", 1, &DescribeDebugLog, &DebugLogStateBytes, &InitDebugLog, &ExecuteDebugLog,
    &CarryDebugLog};

} // namespace rocks::soundgraph::nodes
