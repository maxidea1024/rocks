#include "Nodes/SoundNodeList.h"

// SoundGraph 노드 종류 표와 칸 크기다(Docs/Design/AudioSystem 3.57.3·3.57.9절).
namespace rocks::soundgraph {

namespace {

// 이 빌드의 노드 종류다(대응표 3.57.A — 단계마다 더한다).
const SoundNodeType* const RegisteredSoundNodes[] = {&nodes::ConstantFloatNode,
                                                     &nodes::ConstantIntNode,
                                                     &nodes::ConstantBoolNode,
                                                     &nodes::AddAudioNode,
                                                     &nodes::MultiplyAudioNode,
                                                     &nodes::GainNode,
                                                     &nodes::AddFloatNode,
                                                     &nodes::MultiplyFloatNode,
                                                     &nodes::MixerNode,
                                                     &nodes::DecibelsToLinearNode,
                                                     &nodes::LinearToDecibelsNode,
                                                     &nodes::SemitoneToRatioNode,
                                                     &nodes::RatioToSemitoneNode,
                                                     &nodes::MidiToFrequencyNode,
                                                     &nodes::FrequencyToMidiNode,
                                                     &nodes::BpmToSecondsNode,
                                                     &nodes::ConvertNode,
                                                     &nodes::ClipPlayerNode,
                                                     &nodes::TriggerAccumulateNode,
                                                     &nodes::TriggerAnyNode,
                                                     &nodes::TriggerChanceNode,
                                                     &nodes::TriggerCompareNode,
                                                     &nodes::TriggerControlNode,
                                                     &nodes::TriggerCounterNode,
                                                     &nodes::TriggerDelayNode,
                                                     &nodes::TriggerOnThresholdNode,
                                                     &nodes::TriggerOnValueChangeNode,
                                                     &nodes::TriggerOnceNode,
                                                     &nodes::TriggerPipeNode,
                                                     &nodes::TriggerRepeatNode,
                                                     &nodes::TriggerRouteNode,
                                                     &nodes::TriggerSelectNode,
                                                     &nodes::TriggerSequenceNode,
                                                     &nodes::TriggerToggleNode,
                                                     &nodes::TriggerOnNanNode,
                                                     &nodes::ValueNode,
                                                     &nodes::RandomNode,
                                                     &nodes::InterpToNode,
                                                     &nodes::SampleAndHoldNode,
                                                     &nodes::MathNode,
                                                     &nodes::AbsNode,
                                                     &nodes::MinNode,
                                                     &nodes::MaxNode,
                                                     &nodes::ClampNode,
                                                     &nodes::MapRangeNode,
                                                     &nodes::CrossfadeNode,
                                                     &nodes::SwitchAndRampNode,
                                                     &nodes::StereoPannerNode,
                                                     &nodes::AdEnvelopeNode,
                                                     &nodes::AdsrEnvelopeNode,
                                                     &nodes::DelayNode,
                                                     &nodes::VariableStoreNode,
                                                     &nodes::VariableDelayedNode};

// 값 칸 byte 수(64비트 값 하나)다.
constexpr usize SoundValueSlotBytes = 8;

} // namespace

Span<const SoundNodeType* const> SoundNodeTypes() noexcept {
    return Span<const SoundNodeType* const>(RegisteredSoundNodes);
}

const SoundNodeType* FindSoundNodeType(StringView id) noexcept {
    for (const SoundNodeType* type : RegisteredSoundNodes) {
        if (type->id == id) {
            return type;
        }
    }

    return nullptr;
}

usize SoundSlotBytes(SoundPinType type) noexcept {
    switch (type) {
    case SoundPinType::Audio:
        return sizeof(float) * SoundGraphBlockFrames;
    case SoundPinType::Trigger:
        return sizeof(TriggerBuffer);
    default:
        return SoundValueSlotBytes;
    }
}

} // namespace rocks::soundgraph
