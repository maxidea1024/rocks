#include "Nodes/SoundNodeList.h"

#include <Core/Move.h>
#include <Platform/Memory.h>

// SoundGraph 노드 종류 표와 칸 크기다(Docs/Design/AudioSystem 3.57.3·3.57.9절).
namespace rocks::soundgraph {

namespace {

// 이 빌드의 노드 종류다(대응표 3.57.A — 단계마다 더한다).
const SoundNodeType* const RegisteredSoundNodes[] = {&nodes::AddAudioNode,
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
                                                     &nodes::ClipInfoNode,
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
                                                     &nodes::VariableDelayedNode,
                                                     &nodes::ArrayNumNode,
                                                     &nodes::ArrayLastIndexNode,
                                                     &nodes::ArrayGetNode,
                                                     &nodes::ArraySetNode,
                                                     &nodes::ArrayConcatenateNode,
                                                     &nodes::ArraySubsetNode,
                                                     &nodes::ArrayRandomGetNode,
                                                     &nodes::ArrayShuffleNode,
                                                     &nodes::OscillatorNode,
                                                     &nodes::LfoNode,
                                                     &nodes::NoiseNode,
                                                     &nodes::LfNoiseNode,
                                                     &nodes::PerlinNoiseNode,
                                                     &nodes::EnvelopeFollowerNode,
                                                     &nodes::SuperOscillatorNode,
                                                     &nodes::AdditiveSynthNode,
                                                     &nodes::OnePoleLowPassNode,
                                                     &nodes::OnePoleHighPassNode,
                                                     &nodes::BiquadFilterNode,
                                                     &nodes::StateVariableFilterNode,
                                                     &nodes::LadderFilterNode,
                                                     &nodes::QToBandwidthNode,
                                                     &nodes::DynamicFilterNode,
                                                     &nodes::BandSplitterNode,
                                                     &nodes::StereoDelayNode,
                                                     &nodes::FlangerNode,
                                                     &nodes::BitcrusherNode,
                                                     &nodes::RingModNode,
                                                     &nodes::WaveShaperNode,
                                                     &nodes::GrainDelayNode,
                                                     &nodes::CompressorNode,
                                                     &nodes::LimiterNode,
                                                     &nodes::DiffuserNode,
                                                     &nodes::DelayPitchShiftNode,
                                                     &nodes::SubharmonizerNode,
                                                     &nodes::PlateReverbNode,
                                                     &nodes::ItdPannerNode,
                                                     &nodes::MidSideEncodeNode,
                                                     &nodes::MidSideDecodeNode,

                                                     &nodes::LinearToLogFrequencyNode,
                                                     &nodes::MidiNoteQuantizerNode,
                                                     &nodes::ScaleToNoteArrayNode,

                                                     &nodes::DebugLogNode,
                                                     &nodes::SendNode,
                                                     &nodes::ReceiveNode,
                                                     &nodes::ModulatorValueNode,
                                                     &nodes::MixModulatorsNode,
                                                     &nodes::SignalBusReadNode,
                                                     &nodes::SignalBusWriteNode,
                                                     &nodes::BeatClockNode,
                                                     &nodes::WaveWriterNode,

                                                     &nodes::WaveTableEvaluateNode,
                                                     &nodes::WaveTableBankEvaluateNode,
                                                     &nodes::WaveTableGetNode,
                                                     &nodes::WaveTableEnvelopeNode,
                                                     &nodes::WaveTableOscillatorNode,
                                                     &nodes::WaveTablePlayerNode};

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

Result<SharedPtr<const SoundGraphClipInfo>>
MakeSoundGraphClipInfo(Allocator& allocator, Span<const SoundCuePoint> cues) noexcept {
    using Made = Result<SharedPtr<const SoundGraphClipInfo>>;
    if (cues.IsEmpty()) {
        return Made::Success(SharedPtr<const SoundGraphClipInfo>());
    }

    auto made = SharedPtr<SoundGraphClipInfo>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphClipInfo& info = *made.Value().Get();
    // label 주소가 바뀌지 않게 먼저 크기를 정한다.
    if (!info.labels.TryReserve(cues.Size()) || !info.cues.TryReserve(cues.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (const SoundCuePoint& cue : cues) {
        SoundGraphString label(allocator);
        if (!label.text.TryAssign(cue.name.View()) || !info.labels.TryPushBack(Move(label))) {
            return Made::Failure(ErrorCode::OutOfMemory);
        }

        SoundGraphClipCue entry;
        entry.frame = cue.frame;
        entry.id = static_cast<int32>(cue.id);
        entry.label = &info.labels[info.labels.Size() - 1];
        // frame 순 안정 삽입(같은 frame은 id 순)이다.
        usize at = info.cues.Size();
        while (at != 0 &&
               (info.cues[at - 1].frame > entry.frame ||
                (info.cues[at - 1].frame == entry.frame && info.cues[at - 1].id > entry.id))) {
            --at;
        }

        if (!info.cues.TryInsert(entry, at)) {
            return Made::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Made::Success(SharedPtr<const SoundGraphClipInfo>(Move(made.Value())));
}

Result<void> FillSoundGraphArray(SoundGraphArray& out, Span<const SoundValue> elements) noexcept {
    if (!IsSoundArrayType(out.type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (elements.Size() > MaxSoundGraphArray) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const SoundPinType element = SoundArrayElementType(out.type);
    const usize stride = SoundArrayElementBytes(element);
    const usize words = (elements.Size() * stride + sizeof(uint64) - 1) / sizeof(uint64);
    if (auto resized = out.storage.TryResize(words); !resized) {
        return resized;
    }

    auto* bytes = reinterpret_cast<uint8*>(out.storage.Data());
    for (usize index = 0; index < elements.Size(); ++index) {
        const SoundValue& value = elements[index];
        if (value.type != element) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        uint8* at = bytes + index * stride;
        switch (element) {
        case SoundPinType::Float:
            platform::MemoryCopy(at, &value.floatValue, stride);
            break;
        case SoundPinType::Int:
            platform::MemoryCopy(at, &value.intValue, stride);
            break;
        case SoundPinType::Bool:
            platform::MemoryCopy(at, &value.boolValue, stride);
            break;
        case SoundPinType::Time:
            platform::MemoryCopy(at, &value.timeValue, stride);
            break;
        case SoundPinType::Clip:
            platform::MemoryCopy(at, &value.clipValue, stride);
            break;
        case SoundPinType::WaveTableBank:
            platform::MemoryCopy(at, &value.waveTableBankValue, stride);
            break;
        default:
            platform::MemoryCopy(at, &value.stringValue, stride);
            break;
        }
    }

    out.count = static_cast<uint32>(elements.Size());
    return Result<void>::Success();
}

SoundValue SoundArrayElement(SoundPinType arrayType, const SoundArrayView& view,
                             uint32 index) noexcept {
    const SoundPinType element = SoundArrayElementType(arrayType);
    SoundValue value = SoundValue::Of(element);
    if (index >= view.count || view.data == nullptr) {
        return value;
    }

    const uint8* at =
        static_cast<const uint8*>(view.data) + index * SoundArrayElementBytes(element);
    switch (element) {
    case SoundPinType::Float:
        platform::MemoryCopy(&value.floatValue, at, sizeof(float));
        break;
    case SoundPinType::Int:
        platform::MemoryCopy(&value.intValue, at, sizeof(int32));
        break;
    case SoundPinType::Bool:
        platform::MemoryCopy(&value.boolValue, at, sizeof(bool));
        break;
    case SoundPinType::Time:
        platform::MemoryCopy(&value.timeValue, at, sizeof(double));
        break;
    case SoundPinType::Clip:
        platform::MemoryCopy(&value.clipValue, at, sizeof(value.clipValue));
        break;
    case SoundPinType::String:
        platform::MemoryCopy(&value.stringValue, at, sizeof(value.stringValue));
        break;
    case SoundPinType::WaveTableBank:
        platform::MemoryCopy(&value.waveTableBankValue, at, sizeof(value.waveTableBankValue));
        break;
    default:
        break;
    }

    return value;
}

usize SoundSlotBytes(SoundPinType type) noexcept {
    switch (type) {
    case SoundPinType::Audio:
        return sizeof(float) * SoundGraphBlockFrames;
    case SoundPinType::Trigger:
        return sizeof(TriggerBuffer);
    case SoundPinType::FloatArray:
    case SoundPinType::IntArray:
    case SoundPinType::BoolArray:
    case SoundPinType::ClipArray:
    case SoundPinType::StringArray:
    case SoundPinType::TimeArray:
    case SoundPinType::WaveTableBankArray:
        return sizeof(SoundArrayView);
    case SoundPinType::WaveTable:
        return sizeof(SoundWaveTableView);
    default:
        return SoundValueSlotBytes;
    }
}

} // namespace rocks::soundgraph
