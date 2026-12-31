#include <SoundGraph/SoundGraphProgram.h>

#include "SoundGraphBankSlots.h"
#include "SoundGraphNodeKeys.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// SoundGraph 프로그램과 빌더다(Docs/Design/AudioSystem 3.57.4절).
namespace rocks::soundgraph {

namespace {

// 예약 그래프 입력·출력 이름이다(3.57.3절).
constexpr StringView OnPlayInputName = "OnPlay";
constexpr StringView StartTimeInputName = "StartTime";
constexpr StringView OnFinishedOutputName = "OnFinished";
// 칸 정렬(byte)이다: Audio는 SIMD 적재에 맞추고 나머지는 8이다.
constexpr uint32 AudioSlotAlignment = 16;
constexpr uint32 ValueSlotAlignment = 8;
// 마지막 사용이 그래프 출력이라 끝까지 사는 칸이다.
constexpr uint32 SlotLivesForever = NumericLimits<uint32>::Max();

uint32 AlignSlotOffset(uint32 offset, uint32 alignment) noexcept {
    return (offset + alignment - 1) / alignment * alignment;
}

bool IsValueType(SoundPinType type) noexcept {
    return type != SoundPinType::Audio && type != SoundPinType::Trigger;
}

} // namespace

SoundGraphProgram::SoundGraphProgram(Allocator& allocator) noexcept
    : nodes_(allocator), nodeKeys_(allocator), pinSlots_(allocator), slots_(allocator),
      constants_(allocator), inputs_(allocator), valueOutputs_(allocator), addresses_(allocator),
      beatClocks_(allocator), clips_(allocator), strings_(allocator), arrays_(allocator) {
    for (uint32& slot : outputSlots_) {
        slot = NoSoundSlot;
    }
}

uint32 SoundGraphProgram::FindInput(StringView name) const noexcept {
    for (uint32 index = 0; index < inputs_.Size(); ++index) {
        if (inputs_[index].name.View() == name) {
            return index;
        }
    }

    return NoSoundSlot;
}

uint32 SoundGraphProgram::FindValueOutput(StringView name) const noexcept {
    for (uint32 index = 0; index < valueOutputs_.Size(); ++index) {
        if (valueOutputs_[index].name.View() == name) {
            return index;
        }
    }

    return NoSoundSlot;
}

SoundGraphBuilder::SoundGraphBuilder(Allocator& allocator) noexcept
    : allocator_(allocator), nodes_(allocator), sources_(allocator), outputTypes_(allocator),
      inputs_(allocator), valueOutputs_(allocator), valueOutputNodes_(allocator),
      valueOutputPins_(allocator), addresses_(allocator), beatClocks_(allocator), clips_(allocator),
      strings_(allocator), arrays_(allocator) {
    // 기본 입력(OnPlay·StartTime)이다. 이름 할당 실패는 Build가 TooManyInputs가 아니라 메모리로
    // 본다(첫 오류).
    SoundGraphInput onPlay(allocator);
    SoundGraphInput startTime(allocator);
    onPlay.type = SoundPinType::Trigger;
    onPlay.defaultValue = SoundValue::Of(SoundPinType::Trigger);
    startTime.type = SoundPinType::Time;
    startTime.defaultValue = SoundValue::Time(0.0);
    if (!onPlay.name.TryAssign(OnPlayInputName) || !startTime.name.TryAssign(StartTimeInputName) ||
        !inputs_.TryPushBack(Move(onPlay)) || !inputs_.TryPushBack(Move(startTime))) {
        firstError_ =
            SoundGraphBuildError{SoundGraphBuildCode::TooManyInputs, NoSoundSlot, NoSoundSlot};
    }

    for (uint32 channel = 0; channel < audio::MaxOutputChannels; ++channel) {
        outputNodes_[channel] = NoSoundSlot;
        outputPins_[channel] = NoSoundSlot;
    }
}

Result<void> SoundGraphBuilder::Fail(SoundGraphBuildCode code, ErrorCode error, uint32 node,
                                     uint32 pin) noexcept {
    lastError_ = SoundGraphBuildError{code, node, pin};
    if (firstError_.code == SoundGraphBuildCode::None) {
        firstError_ = lastError_;
    }

    return Result<void>::Failure(error);
}

Result<uint32> SoundGraphBuilder::AddNode(StringView typeId,
                                          const SoundNodeSettings& settings) noexcept {
    const uint32 node = static_cast<uint32>(nodes_.Size());
    const SoundNodeType* type = FindSoundNodeType(typeId);
    if (type == nullptr) {
        (void)Fail(SoundGraphBuildCode::UnknownNodeType, ErrorCode::NotFound, node, NoSoundSlot);
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    if (nodes_.Size() >= MaxSoundGraphNodes) {
        (void)Fail(SoundGraphBuildCode::TooManyNodes, ErrorCode::CapacityExceeded, node,
                   NoSoundSlot);
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    SoundNodeLayout layout;
    if (auto described = type->describe(settings, layout); !described) {
        (void)Fail(SoundGraphBuildCode::InvalidSettings, ErrorCode::InvalidArgument, node,
                   NoSoundSlot);
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    PendingNode pending;
    pending.type = type;
    pending.settings = settings;
    pending.firstInput = static_cast<uint32>(sources_.Size());
    pending.inputCount = layout.inputCount;
    pending.firstOutput = static_cast<uint32>(outputTypes_.Size());
    pending.outputCount = layout.outputCount;
    if (!sources_.TryReserve(sources_.Size() + layout.inputCount) ||
        !outputTypes_.TryReserve(outputTypes_.Size() + layout.outputCount) ||
        !nodes_.TryReserve(nodes_.Size() + 1)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 pin = 0; pin < layout.inputCount; ++pin) {
        InputSource source;
        source.type = layout.inputs[pin].type;
        source.value = layout.inputs[pin].defaultValue;
        source.hasValue = IsValueType(source.type);
        (void)sources_.TryPushBack(source);
    }

    for (uint32 pin = 0; pin < layout.outputCount; ++pin) {
        (void)outputTypes_.TryPushBack(layout.outputs[pin].type);
    }

    (void)nodes_.TryPushBack(pending);
    return Result<uint32>::Success(node);
}

Result<uint32> SoundGraphBuilder::AddInput(StringView name, SoundPinType type,
                                           const SoundValue& defaultValue) noexcept {
    const uint32 input = static_cast<uint32>(inputs_.Size());
    if (name == OnPlayInputName || name == StartTimeInputName || name == OnFinishedOutputName) {
        (void)Fail(SoundGraphBuildCode::ReservedInputName, ErrorCode::InvalidArgument, NoSoundSlot,
                   input);
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    for (const SoundGraphInput& existing : inputs_) {
        if (existing.name.View() == name) {
            (void)Fail(SoundGraphBuildCode::DuplicateInputName, ErrorCode::InvalidArgument,
                       NoSoundSlot, input);
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 그래프 입력은 파라미터라 값 타입과 Trigger만 된다(Audio 입력 형식은 Patch — f9).
    if (name.IsEmpty() || type == SoundPinType::Audio ||
        (IsValueType(type) && (defaultValue.type != type || !ValidTableValue(defaultValue)))) {
        (void)Fail(SoundGraphBuildCode::TypeMismatch, ErrorCode::InvalidArgument, NoSoundSlot,
                   input);
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs_.Size() >= MaxSoundGraphInputs) {
        (void)Fail(SoundGraphBuildCode::TooManyInputs, ErrorCode::CapacityExceeded, NoSoundSlot,
                   input);
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    SoundGraphInput added(allocator_);
    added.type = type;
    added.defaultValue = IsValueType(type) ? defaultValue : SoundValue::Of(type);
    if (!added.name.TryAssign(name) || !inputs_.TryPushBack(Move(added))) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(input);
}

Result<SoundPinType> SoundGraphBuilder::OutputType(uint32 node, uint32 pin) noexcept {
    if (node >= nodes_.Size() || pin >= nodes_[node].outputCount) {
        (void)Fail(SoundGraphBuildCode::PinOutOfRange, ErrorCode::InvalidArgument, node, pin);
        return Result<SoundPinType>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<SoundPinType>::Success(outputTypes_[nodes_[node].firstOutput + pin]);
}

Result<void> SoundGraphBuilder::Connect(uint32 fromNode, uint32 fromPin, uint32 toNode,
                                        uint32 toPin) noexcept {
    return ConnectNode(fromNode, fromPin, toNode, toPin, false);
}

Result<void> SoundGraphBuilder::ConnectDelayed(uint32 fromNode, uint32 fromPin, uint32 toNode,
                                               uint32 toPin) noexcept {
    return ConnectNode(fromNode, fromPin, toNode, toPin, true);
}

Result<void> SoundGraphBuilder::ConnectNode(uint32 fromNode, uint32 fromPin, uint32 toNode,
                                            uint32 toPin, bool delayed) noexcept {
    auto type = OutputType(fromNode, fromPin);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (toNode >= nodes_.Size() || toPin >= nodes_[toNode].inputCount) {
        return Fail(SoundGraphBuildCode::PinOutOfRange, ErrorCode::InvalidArgument, toNode, toPin);
    }

    InputSource& source = sources_[nodes_[toNode].firstInput + toPin];
    if (source.type != type.Value()) {
        return Fail(SoundGraphBuildCode::TypeMismatch, ErrorCode::InvalidArgument, toNode, toPin);
    }

    if (source.fromNode != NoSoundSlot || source.fromInput != NoSoundSlot) {
        return Fail(SoundGraphBuildCode::InputAlreadyConnected, ErrorCode::InvalidArgument, toNode,
                    toPin);
    }

    source.fromNode = fromNode;
    source.fromPin = fromPin;
    source.delayed = delayed;
    return Result<void>::Success();
}

Result<void> SoundGraphBuilder::ConnectInput(uint32 input, uint32 toNode, uint32 toPin) noexcept {
    if (input >= inputs_.Size() || toNode >= nodes_.Size() || toPin >= nodes_[toNode].inputCount) {
        return Fail(SoundGraphBuildCode::PinOutOfRange, ErrorCode::InvalidArgument, toNode, toPin);
    }

    InputSource& source = sources_[nodes_[toNode].firstInput + toPin];
    if (source.type != inputs_[input].type) {
        return Fail(SoundGraphBuildCode::TypeMismatch, ErrorCode::InvalidArgument, toNode, toPin);
    }

    if (source.fromNode != NoSoundSlot || source.fromInput != NoSoundSlot) {
        return Fail(SoundGraphBuildCode::InputAlreadyConnected, ErrorCode::InvalidArgument, toNode,
                    toPin);
    }

    source.fromInput = input;
    return Result<void>::Success();
}

Result<void> SoundGraphBuilder::SetDefault(uint32 node, uint32 pin,
                                           const SoundValue& value) noexcept {
    if (node >= nodes_.Size() || pin >= nodes_[node].inputCount) {
        return Fail(SoundGraphBuildCode::PinOutOfRange, ErrorCode::InvalidArgument, node, pin);
    }

    InputSource& source = sources_[nodes_[node].firstInput + pin];
    if (!IsValueType(source.type) || value.type != source.type || !ValidTableValue(value)) {
        return Fail(SoundGraphBuildCode::TypeMismatch, ErrorCode::InvalidArgument, node, pin);
    }

    source.value = value;
    source.hasValue = true;
    return Result<void>::Success();
}

Result<uint32> SoundGraphBuilder::AddClip(SharedPtr<const SoundPcm> pcm) noexcept {
    if (!pcm) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 index = static_cast<uint32>(clips_.Size());
    if (!clips_.TryPushBack(SoundGraphClip{Move(pcm), SharedPtr<const SoundGraphClipInfo>(),
                                           SharedPtr<const SoundStreamData>()})) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(index);
}

bool SoundGraphBuilder::ValidTableValue(const SoundValue& value) const noexcept {
    const auto inTable = [&](usize size) noexcept {
        return value.intValue == NoSoundClip ||
               (value.intValue >= 0 && static_cast<usize>(value.intValue) < size);
    };

    if (value.type == SoundPinType::Clip) {
        return inTable(clips_.Size());
    }

    if (value.type == SoundPinType::String) {
        return inTable(strings_.Size());
    }

    // WaveTable 리터럴은 유한한 Float 배열 상수다(3.57.47절 f10d1 — 테이블은 늘 유한하다).
    if (value.type == SoundPinType::WaveTable) {
        if (value.intValue == NoSoundArray) {
            return true;
        }

        if (!inTable(arrays_.Size()) ||
            arrays_[static_cast<usize>(value.intValue)].type != SoundPinType::FloatArray) {
            return false;
        }

        for (const SoundValue& sample : arrays_[static_cast<usize>(value.intValue)].elements) {
            if (!platform::PlatformMath::IsFinite(sample.floatValue)) {
                return false;
            }
        }

        return true;
    }

    if (value.type == SoundPinType::WaveTableBank) {
        return inTable(waveTableBankSlots_);
    }

    if (IsSoundArrayType(value.type)) {
        return inTable(arrays_.Size()) &&
               (value.intValue == NoSoundArray ||
                arrays_[static_cast<usize>(value.intValue)].type == value.type);
    }

    return true;
}

Result<uint32> SoundGraphBuilder::AddString(StringView text) noexcept {
    // 같은 값이면 같은 번호다(변수 처음 값 비교가 번호 비교가 된다).
    for (uint32 existing = 0; existing < strings_.Size(); ++existing) {
        if (strings_[existing].View() == text) {
            return Result<uint32>::Success(existing);
        }
    }

    const uint32 index = static_cast<uint32>(strings_.Size());
    String copy(allocator_);
    if (!copy.TryAssign(text) || !strings_.TryPushBack(Move(copy))) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(index);
}

Result<uint32> SoundGraphBuilder::AddArray(SoundPinType arrayType,
                                           Span<const SoundValue> elements) noexcept {
    if (!IsSoundArrayType(arrayType)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (elements.Size() > MaxSoundGraphArray) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    const SoundPinType element = SoundArrayElementType(arrayType);
    for (const SoundValue& value : elements) {
        if (value.type != element || !ValidTableValue(value)) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (uint32 existing = 0; existing < arrays_.Size(); ++existing) {
        const PendingArray& other = arrays_[existing];
        bool same = other.type == arrayType && other.elements.Size() == elements.Size();
        for (usize at = 0; same && at < elements.Size(); ++at) {
            const SoundValue& left = other.elements[at];
            const SoundValue& right = elements[at];
            same = left.floatValue == right.floatValue && left.intValue == right.intValue &&
                   left.boolValue == right.boolValue && left.timeValue == right.timeValue;
        }

        if (same) {
            return Result<uint32>::Success(existing);
        }
    }

    const uint32 index = static_cast<uint32>(arrays_.Size());
    PendingArray pending(allocator_);
    pending.type = arrayType;
    if (!pending.elements.TryAppend(elements) || !arrays_.TryPushBack(Move(pending))) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(index);
}

Result<uint32> SoundGraphBuilder::AddClipSlot() noexcept {
    const uint32 index = static_cast<uint32>(clips_.Size());
    if (!clips_.TryPushBack(SoundGraphClip{})) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(index);
}

Result<void> SoundGraphBuilder::SetOutputFormat(audio::ChannelLayout format) noexcept {
    if (audio::ChannelCount(format) == 0) {
        return Fail(SoundGraphBuildCode::PinOutOfRange, ErrorCode::InvalidArgument, NoSoundSlot,
                    NoSoundSlot);
    }

    outputFormat_ = format;
    formatSet_ = true;
    return Result<void>::Success();
}

Result<void> SoundGraphBuilder::ConnectOutput(uint32 channel, uint32 fromNode,
                                              uint32 fromPin) noexcept {
    auto type = OutputType(fromNode, fromPin);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!formatSet_ || channel >= audio::ChannelCount(outputFormat_)) {
        return Fail(SoundGraphBuildCode::PinOutOfRange, ErrorCode::InvalidArgument, fromNode,
                    fromPin);
    }

    if (type.Value() != SoundPinType::Audio) {
        return Fail(SoundGraphBuildCode::TypeMismatch, ErrorCode::InvalidArgument, fromNode,
                    fromPin);
    }

    outputNodes_[channel] = fromNode;
    outputPins_[channel] = fromPin;
    outputConnected_[channel] = true;
    return Result<void>::Success();
}

Result<void> SoundGraphBuilder::ConnectFinished(uint32 fromNode, uint32 fromPin) noexcept {
    auto type = OutputType(fromNode, fromPin);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value() != SoundPinType::Trigger) {
        return Fail(SoundGraphBuildCode::TypeMismatch, ErrorCode::InvalidArgument, fromNode,
                    fromPin);
    }

    finishedNode_ = fromNode;
    finishedPin_ = fromPin;
    return Result<void>::Success();
}

Result<uint32> SoundGraphBuilder::AddValueOutput(StringView name, SoundPinType type) noexcept {
    const auto output = static_cast<uint32>(valueOutputs_.Size());
    if (name.IsEmpty() || type == SoundPinType::Audio) {
        (void)Fail(SoundGraphBuildCode::TypeMismatch, ErrorCode::InvalidArgument, NoSoundSlot,
                   output);
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    for (const SoundGraphValueOutput& existing : valueOutputs_) {
        if (existing.name.View() == name) {
            (void)Fail(SoundGraphBuildCode::DuplicateOutputName, ErrorCode::InvalidArgument,
                       NoSoundSlot, output);
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (valueOutputs_.Size() >= MaxSoundGraphValueOutputs) {
        (void)Fail(SoundGraphBuildCode::TooManyOutputs, ErrorCode::CapacityExceeded, NoSoundSlot,
                   output);
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    SoundGraphValueOutput added(allocator_);
    added.type = type;
    if (!added.name.TryAssign(name) || !valueOutputs_.TryPushBack(Move(added)) ||
        !valueOutputNodes_.TryPushBack(NoSoundSlot) || !valueOutputPins_.TryPushBack(NoSoundSlot)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(output);
}

Result<uint32> SoundGraphBuilder::AddAddress(StringView name, SoundPinType type) noexcept {
    const auto address = static_cast<uint32>(addresses_.Size());
    if (name.IsEmpty() || !IsTransmitType(type)) {
        (void)Fail(SoundGraphBuildCode::TypeMismatch, ErrorCode::InvalidArgument, NoSoundSlot,
                   address);
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < addresses_.Size(); ++index) {
        if (addresses_[index].type == type && addresses_[index].name.View() == name) {
            return Result<uint32>::Success(index);
        }
    }

    if (addresses_.Size() >= MaxSoundGraphAddresses) {
        (void)Fail(SoundGraphBuildCode::TooManyAddresses, ErrorCode::CapacityExceeded, NoSoundSlot,
                   address);
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    SoundGraphAddress added(allocator_);
    added.type = type;
    if (!added.name.TryAssign(name) || !addresses_.TryPushBack(Move(added))) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(address);
}

Result<uint32> SoundGraphBuilder::AddModulatorSlot() noexcept {
    if (modulatorSlots_ >= MaxSoundGraphModulators) {
        (void)Fail(SoundGraphBuildCode::TooManyModulators, ErrorCode::CapacityExceeded, NoSoundSlot,
                   modulatorSlots_);
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    return Result<uint32>::Success(modulatorSlots_++);
}

Result<uint32> SoundGraphBuilder::AddModulationParameterSlot() noexcept {
    if (modulationParameterSlots_ >= MaxSoundGraphModulationParameters) {
        (void)Fail(SoundGraphBuildCode::TooManyModulators, ErrorCode::CapacityExceeded, NoSoundSlot,
                   modulationParameterSlots_);
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    return Result<uint32>::Success(modulationParameterSlots_++);
}

Result<uint32> SoundGraphBuilder::AddSignalBusSlot() noexcept {
    if (signalBusSlots_ >= MaxSoundGraphSignalBuses) {
        (void)Fail(SoundGraphBuildCode::TooManySignalBuses, ErrorCode::CapacityExceeded,
                   NoSoundSlot, signalBusSlots_);
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    return Result<uint32>::Success(signalBusSlots_++);
}

Result<uint32> SoundGraphBuilder::AddWaveTableBankSlot() noexcept {
    if (waveTableBankSlots_ >= MaxSoundGraphWaveTableBanks) {
        (void)Fail(SoundGraphBuildCode::TooManyWaveTableBanks, ErrorCode::CapacityExceeded,
                   NoSoundSlot, waveTableBankSlots_);
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    return Result<uint32>::Success(waveTableBankSlots_++);
}

Result<uint32> SoundGraphBuilder::AddBeatClock(StringView name) noexcept {
    if (name.IsEmpty()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < beatClocks_.Size(); ++index) {
        if (beatClocks_[index].View() == name) {
            return Result<uint32>::Success(index);
        }
    }

    const auto index = static_cast<uint32>(beatClocks_.Size());
    if (index >= MaxSoundGraphBeatClocks) {
        (void)Fail(SoundGraphBuildCode::TooManyBeatClocks, ErrorCode::CapacityExceeded, NoSoundSlot,
                   index);
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    String added(allocator_);
    if (!added.TryAssign(name) || !beatClocks_.TryPushBack(Move(added))) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(index);
}

Result<void> SoundGraphBuilder::SetSharedKey(uint32 node, const Guid& key) noexcept {
    if (node >= nodes_.Size()) {
        return Fail(SoundGraphBuildCode::PinOutOfRange, ErrorCode::InvalidArgument, node,
                    NoSoundSlot);
    }

    if (nodes_[node].type->sharedBytes == nullptr && key != Guid{}) {
        return Fail(SoundGraphBuildCode::SharedKeyMismatch, ErrorCode::InvalidArgument, node,
                    NoSoundSlot);
    }

    nodes_[node].sharedKey = key;
    return Result<void>::Success();
}

Result<void> SoundGraphBuilder::SetNodeKey(uint32 node, const Guid& key) noexcept {
    if (node >= nodes_.Size()) {
        return Fail(SoundGraphBuildCode::PinOutOfRange, ErrorCode::InvalidArgument, node,
                    NoSoundSlot);
    }

    nodes_[node].nodeKey = key;
    hasNodeKeys_ = hasNodeKeys_ || key != Guid{};
    return Result<void>::Success();
}

Result<void> SoundGraphBuilder::ConnectValueOutput(uint32 output, uint32 fromNode,
                                                   uint32 fromPin) noexcept {
    if (output >= valueOutputs_.Size()) {
        return Fail(SoundGraphBuildCode::PinOutOfRange, ErrorCode::InvalidArgument, NoSoundSlot,
                    output);
    }

    auto type = OutputType(fromNode, fromPin);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value() != valueOutputs_[output].type) {
        return Fail(SoundGraphBuildCode::TypeMismatch, ErrorCode::InvalidArgument, fromNode,
                    fromPin);
    }

    valueOutputNodes_[output] = fromNode;
    valueOutputPins_[output] = fromPin;
    return Result<void>::Success();
}

// 노드를 위상 정렬한다(깊이 단위, 같은 깊이는 노드 번호 순 — 결정적). 지연 연결은 거꾸로(받는 노드
// → 소스 노드) 센다 — 받는 노드가 먼저 돌아 직전 블록 값을 읽는다. order는 실행 순서, position은
// 노드의 실행 위치다. 오류: 순환(error에 위치) InvalidArgument, 할당 실패.
Result<void> SoundGraphBuilder::SortNodes(Array<uint32>& order, Array<uint32>& position,
                                          SoundGraphBuildError& error) const noexcept {
    const uint32 nodeCount = static_cast<uint32>(nodes_.Size());
    Array<uint32> indegree(allocator_);
    Array<uint8> placed(allocator_);
    Array<uint32> level(allocator_);
    order.Clear();
    if (!indegree.TryResize(nodeCount) || !order.TryReserve(nodeCount) ||
        !position.TryResize(nodeCount) || !placed.TryResize(nodeCount) ||
        !level.TryReserve(nodeCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 node = 0; node < nodeCount; ++node) {
        indegree[node] = 0;
        placed[node] = 0;
    }

    for (uint32 node = 0; node < nodeCount; ++node) {
        const PendingNode& pending = nodes_[node];
        for (uint32 pin = 0; pin < pending.inputCount; ++pin) {
            const InputSource& source = sources_[pending.firstInput + pin];
            if (source.fromNode == NoSoundSlot) {
                continue;
            }

            if (!source.delayed) {
                ++indegree[node];
            } else if (source.fromNode != node) {
                ++indegree[source.fromNode];
            }
        }
    }

    while (order.Size() < nodeCount) {
        level.Clear();
        for (uint32 node = 0; node < nodeCount; ++node) {
            if (placed[node] == 0 && indegree[node] == 0) {
                (void)level.TryPushBack(node);
            }
        }

        if (level.IsEmpty()) {
            uint32 first = 0;
            while (placed[first] != 0) {
                ++first;
            }

            error = SoundGraphBuildError{SoundGraphBuildCode::Cycle, first, NoSoundSlot};
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const uint32 node : level) {
            placed[node] = 1;
            position[node] = static_cast<uint32>(order.Size());
            (void)order.TryPushBack(node);
        }

        // 이 깊이 노드에서 나가는 순서 간선의 차수를 내린다(일반은 소스 → 받는 노드, 지연은 받는
        // 노드 → 소스).
        const usize levelStart = order.Size() - level.Size();
        const auto inLevel = [&](uint32 node) noexcept {
            return placed[node] != 0 && position[node] >= levelStart;
        };

        for (uint32 node = 0; node < nodeCount; ++node) {
            const PendingNode& pending = nodes_[node];
            for (uint32 pin = 0; pin < pending.inputCount; ++pin) {
                const InputSource& source = sources_[pending.firstInput + pin];
                const uint32 from = source.fromNode;
                if (from == NoSoundSlot) {
                    continue;
                }

                if (!source.delayed) {
                    if (inLevel(from) && placed[node] == 0) {
                        --indegree[node];
                    }
                } else if (from != node && inLevel(node) && placed[from] == 0) {
                    --indegree[from];
                }
            }
        }
    }

    return Result<void>::Success();
}

// 실행 순서로 공유 묶음 번호를 매긴다(3.57.46절 f9b1): 키 없는 공유 노드는 저마다 새 번호, 같은
// 키는 처음 나온 번호다. 같은 키 노드는 종류·설정이 같아야 한다.
Result<uint32> SoundGraphBuilder::AssignSharedGroups(Span<const uint32> order,
                                                     Array<uint32>& groups,
                                                     SoundGraphBuildError& error) const noexcept {
    if (!groups.TryResize(nodes_.Size())) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    // 묶음마다 첫 노드다(키 비교·종류 확인).
    Array<uint32> firsts(allocator_);
    for (const uint32 node : order) {
        const PendingNode& pending = nodes_[node];
        groups[node] = NoSoundSlot;
        if (pending.type->sharedBytes == nullptr) {
            continue;
        }

        uint32 group = NoSoundSlot;
        for (uint32 at = 0; pending.sharedKey != Guid{} && at < firsts.Size(); ++at) {
            group = nodes_[firsts[at]].sharedKey == pending.sharedKey ? at : group;
        }

        if (group != NoSoundSlot) {
            const PendingNode& first = nodes_[firsts[group]];
            if (first.type != pending.type ||
                !SameSoundNodeSettings(first.settings, pending.settings)) {
                error =
                    SoundGraphBuildError{SoundGraphBuildCode::SharedKeyMismatch, node, NoSoundSlot};
                return Result<uint32>::Failure(ErrorCode::InvalidArgument);
            }

            groups[node] = group;
            continue;
        }

        groups[node] = static_cast<uint32>(firsts.Size());
        if (!firsts.TryPushBack(node)) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<uint32>::Success(static_cast<uint32>(firsts.Size()));
}

Result<uint32> FindDuplicateNodeKey(Span<const Guid> keys, Allocator& allocator) noexcept {
    Array<uint32> sorted(allocator);
    if (!sorted.TryReserve(keys.Size())) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < keys.Size(); ++index) {
        if (keys[index] != Guid{}) {
            (void)sorted.TryPushBack(index);
        }
    }

    algo::Sort(sorted.View(), [&](uint32 left, uint32 right) noexcept {
        return keys[left] == keys[right] ? left < right : GuidLess(keys[left], keys[right]);
    });
    for (usize at = 1; at < sorted.Size(); ++at) {
        if (keys[sorted[at]] == keys[sorted[at - 1]]) {
            return Result<uint32>::Success(sorted[at]);
        }
    }

    return Result<uint32>::Success(NoSoundSlot);
}

Result<void> SoundGraphBuilder::Check(SoundGraphBuildError& error) const noexcept {
    error = firstError_;
    if (firstError_.code != SoundGraphBuildCode::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint32> order(allocator_);
    Array<uint32> position(allocator_);
    if (auto sorted = SortNodes(order, position, error); !sorted) {
        return sorted;
    }

    Array<uint32> groups(allocator_);
    auto assigned = AssignSharedGroups(order.View(), groups, error);
    return assigned ? Result<void>::Success() : Result<void>::Failure(assigned.Error());
}

Result<SharedPtr<const SoundGraphProgram>>
SoundGraphBuilder::Build(Allocator& allocator, SoundGraphBuildError& error) noexcept {
    using Built = Result<SharedPtr<const SoundGraphProgram>>;
    error = firstError_;
    if (firstError_.code != SoundGraphBuildCode::None) {
        return Built::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 outputChannels = formatSet_ ? audio::ChannelCount(outputFormat_) : 0u;
    for (usize index = 0; index < valueOutputs_.Size(); ++index) {
        if (valueOutputNodes_[index] == NoSoundSlot) {
            error = SoundGraphBuildError{SoundGraphBuildCode::MissingValueOutput, NoSoundSlot,
                                         static_cast<uint32>(index)};
            return Built::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!formatSet_) {
        error = SoundGraphBuildError{SoundGraphBuildCode::MissingOutput, NoSoundSlot, NoSoundSlot};
        return Built::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<SoundGraphProgram>::TryMake(allocator, allocator);
    if (!made) {
        return Built::Failure(made.Error());
    }

    SoundGraphProgram& program = *made.Value().Get();
    const uint32 nodeCount = static_cast<uint32>(nodes_.Size());

    // 1. 위상 정렬(SortNodes).
    Array<uint32> order(allocator_);
    Array<uint32> position(allocator_);
    if (auto sorted = SortNodes(order, position, error); !sorted) {
        return Built::Failure(sorted.Error());
    }

    Array<uint32> sharedGroups(allocator_);
    auto groupCount = AssignSharedGroups(order.View(), sharedGroups, error);
    if (!groupCount) {
        return Built::Failure(groupCount.Error());
    }

    program.sharedGroupCount_ = groupCount.Value();

    // 2. 출력 칸의 마지막 사용(실행 위치)이다.
    Array<uint32> lastUse(allocator_);
    if (!lastUse.TryResize(outputTypes_.Size())) {
        return Built::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 node = 0; node < nodeCount; ++node) {
        const PendingNode& pending = nodes_[node];
        for (uint32 pin = 0; pin < pending.outputCount; ++pin) {
            lastUse[pending.firstOutput + pin] = position[node];
        }
    }

    for (uint32 node = 0; node < nodeCount; ++node) {
        const PendingNode& pending = nodes_[node];
        for (uint32 pin = 0; pin < pending.inputCount; ++pin) {
            const InputSource& source = sources_[pending.firstInput + pin];
            if (source.fromNode != NoSoundSlot) {
                uint32& use = lastUse[nodes_[source.fromNode].firstOutput + source.fromPin];
                if (source.delayed) {
                    // 지연 소스는 블록 사이에 값을 쥔다(지속 칸).
                    use = SlotLivesForever;
                } else if (use != SlotLivesForever && use < position[node]) {
                    use = position[node];
                }
            }
        }
    }

    for (uint32 channel = 0; channel < outputChannels; ++channel) {
        if (outputConnected_[channel]) {
            lastUse[nodes_[outputNodes_[channel]].firstOutput + outputPins_[channel]] =
                SlotLivesForever;
        }
    }

    if (finishedNode_ != NoSoundSlot) {
        lastUse[nodes_[finishedNode_].firstOutput + finishedPin_] = SlotLivesForever;
    }

    // 3. 칸 배정. 칸 테이블·offset을 만든다.
    uint32 offset = 0;
    const auto addSlot = [&](SoundPinType type) noexcept -> uint32 {
        const uint32 alignment =
            type == SoundPinType::Audio ? AudioSlotAlignment : ValueSlotAlignment;
        offset = AlignSlotOffset(offset, alignment);
        const uint32 slot = static_cast<uint32>(program.slots_.Size());
        if (!program.slots_.TryPushBack(SoundGraphSlot{type, offset})) {
            return NoSoundSlot;
        }

        offset += static_cast<uint32>(SoundSlotBytes(type));
        return slot;
    };

    // 그래프 입력 칸(기본값으로 시작한다 — 인스턴스가 파라미터로 덮는다).
    if (!program.inputs_.TryReserve(inputs_.Size()) || !program.clips_.TryResize(clips_.Size())) {
        return Built::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < clips_.Size(); ++index) {
        program.clips_[index] = clips_[index];
    }

    // String·배열 상수 테이블이다(칸 값은 원소 주소라 이후 크기를 바꾸지 않는다).
    if (!program.strings_.TryReserve(strings_.Size()) ||
        !program.arrays_.TryReserve(arrays_.Size())) {
        return Built::Failure(ErrorCode::OutOfMemory);
    }

    for (const String& text : strings_) {
        SoundGraphString copy(allocator);
        if (!copy.text.TryAssign(text.View()) || !program.strings_.TryPushBack(Move(copy))) {
            return Built::Failure(ErrorCode::OutOfMemory);
        }
    }

    const auto tableEntry = [](int32 index, auto& table) noexcept {
        return index >= 0 && static_cast<usize>(index) < table.Size()
                   ? &table[static_cast<usize>(index)]
                   : nullptr;
    };

    Array<SoundValue> resolved(allocator_);
    for (const PendingArray& pending : arrays_) {
        resolved.Clear();
        if (!resolved.TryAppend(pending.elements.View())) {
            return Built::Failure(ErrorCode::OutOfMemory);
        }

        for (SoundValue& element : resolved) {
            element.clipValue = element.type == SoundPinType::Clip
                                    ? tableEntry(element.intValue, program.clips_)
                                    : nullptr;
            element.stringValue = element.type == SoundPinType::String
                                      ? tableEntry(element.intValue, program.strings_)
                                      : nullptr;
        }

        SoundGraphArray array(allocator);
        array.type = pending.type;
        if (auto filled = FillSoundGraphArray(array, resolved.View()); !filled) {
            return Built::Failure(filled.Error());
        }

        // bank 배열은 주소 대신 칸 번호를 담는다(인스턴스가 푼다).
        if (array.type == SoundPinType::WaveTableBankArray) {
            StoreProgramBankSlots(array, resolved.View());
        }

        if (!program.arrays_.TryPushBack(Move(array))) {
            return Built::Failure(ErrorCode::OutOfMemory);
        }
    }

    const auto resolveClip = [&](SoundValue value) noexcept {
        if (value.type == SoundPinType::Clip) {
            value.clipValue = tableEntry(value.intValue, program.clips_);
        } else if (value.type == SoundPinType::String) {
            value.stringValue = tableEntry(value.intValue, program.strings_);
        } else if (IsSoundArrayType(value.type) || value.type == SoundPinType::WaveTable) {
            value.arrayValue = tableEntry(value.intValue, program.arrays_);
        }

        // WaveTableBank는 intValue(칸 번호)를 그대로 둔다(인스턴스가 bank 테이블로 푼다).
        return value;
    };

    for (const SoundGraphInput& input : inputs_) {
        SoundGraphInput copy(allocator);
        copy.type = input.type;
        copy.defaultValue = resolveClip(input.defaultValue);
        copy.slot = addSlot(input.type);
        if (copy.slot == NoSoundSlot || !copy.name.TryAssign(input.name.View()) ||
            !program.inputs_.TryPushBack(Move(copy))) {
            return Built::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 공유 무음 Audio 칸(연결 안 된 입력과 출력 채널)과 빈 Trigger 칸(연결 안 된 입력)이다.
    uint32 silentSlot = NoSoundSlot;
    uint32 emptyTriggerSlot = NoSoundSlot;
    Array<uint32> outputSlot(allocator_);
    Array<uint32> freeAudio(allocator_);
    if (!outputSlot.TryResize(outputTypes_.Size()) || !freeAudio.TryReserve(outputTypes_.Size()) ||
        !program.nodes_.TryReserve(nodeCount) ||
        !program.nodeKeys_.TryReserve(hasNodeKeys_ ? nodeCount : 0) ||
        !program.pinSlots_.TryReserve(sources_.Size() + outputTypes_.Size())) {
        return Built::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& slot : outputSlot) {
        slot = NoSoundSlot;
    }

    for (uint32 at = 0; at < nodeCount; ++at) {
        const uint32 node = order[at];
        const PendingNode& pending = nodes_[node];
        // 마지막 사용이 이 노드 앞인 Audio 칸을 돌려받는다(결정적 — 노드 순서대로).
        for (uint32 before = 0; before < at; ++before) {
            const PendingNode& earlier = nodes_[order[before]];
            for (uint32 pin = 0; pin < earlier.outputCount; ++pin) {
                const uint32 output = earlier.firstOutput + pin;
                if (outputTypes_[output] == SoundPinType::Audio && lastUse[output] + 1 == at) {
                    (void)freeAudio.TryPushBack(outputSlot[output]);
                }
            }
        }

        SoundGraphNodeRecord record;
        record.type = pending.type;
        record.settings = pending.settings;
        record.firstPin = static_cast<uint32>(program.pinSlots_.Size());
        record.inputCount = pending.inputCount;
        record.outputCount = pending.outputCount;
        record.sourceNode = node;
        record.sharedGroup = sharedGroups[node];
        for (uint32 pin = 0; pin < pending.inputCount; ++pin) {
            const InputSource& source = sources_[pending.firstInput + pin];
            uint32 slot = NoSoundSlot;
            if (source.fromNode != NoSoundSlot) {
                uint32& from = outputSlot[nodes_[source.fromNode].firstOutput + source.fromPin];
                // 지연 소스는 아직 돌지 않았을 수 있다 — 칸을 지금 정한다(재사용 없는 새 칸).
                from = from == NoSoundSlot
                           ? addSlot(
                                 outputTypes_[nodes_[source.fromNode].firstOutput + source.fromPin])
                           : from;
                slot = from;
            } else if (source.fromInput != NoSoundSlot) {
                slot = program.inputs_[source.fromInput].slot;
            } else if (source.type == SoundPinType::Audio) {
                silentSlot = silentSlot == NoSoundSlot ? addSlot(SoundPinType::Audio) : silentSlot;
                slot = silentSlot;
            } else if (source.type == SoundPinType::Trigger) {
                emptyTriggerSlot = emptyTriggerSlot == NoSoundSlot ? addSlot(SoundPinType::Trigger)
                                                                   : emptyTriggerSlot;
                slot = emptyTriggerSlot;
            } else {
                slot = addSlot(source.type);
                if (slot != NoSoundSlot && !program.constants_.TryPushBack(SoundGraphConstant{
                                               slot, resolveClip(source.value)})) {
                    return Built::Failure(ErrorCode::OutOfMemory);
                }
            }

            if (slot == NoSoundSlot) {
                return Built::Failure(ErrorCode::OutOfMemory);
            }

            (void)program.pinSlots_.TryPushBack(slot);
        }

        for (uint32 pin = 0; pin < pending.outputCount; ++pin) {
            const uint32 output = pending.firstOutput + pin;
            // 지연 연결의 받는 노드가 먼저 정한 칸이면 그대로 쓴다.
            uint32 slot = outputSlot[output];
            if (slot == NoSoundSlot && outputTypes_[output] == SoundPinType::Audio &&
                !freeAudio.IsEmpty()) {
                slot = freeAudio[freeAudio.Size() - 1];
                (void)freeAudio.TryRemoveAt(freeAudio.Size() - 1);
            } else if (slot == NoSoundSlot) {
                slot = addSlot(outputTypes_[output]);
            }

            if (slot == NoSoundSlot) {
                return Built::Failure(ErrorCode::OutOfMemory);
            }

            outputSlot[output] = slot;
            (void)program.pinSlots_.TryPushBack(slot);
        }

        (void)program.nodes_.TryPushBack(record);
        if (hasNodeKeys_) {
            (void)program.nodeKeys_.TryPushBack(pending.nodeKey);
        }
    }

    auto duplicate = FindDuplicateNodeKey(program.nodeKeys_.View(), allocator_);
    if (!duplicate) {
        return Built::Failure(duplicate.Error());
    }

    if (duplicate.Value() != NoSoundSlot) {
        error = SoundGraphBuildError{SoundGraphBuildCode::DuplicateNodeKey,
                                     program.nodes_[duplicate.Value()].sourceNode, NoSoundSlot};
        return Built::Failure(ErrorCode::InvalidArgument);
    }

    program.outputFormat_ = outputFormat_;
    for (uint32 channel = 0; channel < outputChannels; ++channel) {
        if (outputConnected_[channel]) {
            program.outputSlots_[channel] =
                outputSlot[nodes_[outputNodes_[channel]].firstOutput + outputPins_[channel]];
            continue;
        }

        silentSlot = silentSlot == NoSoundSlot ? addSlot(SoundPinType::Audio) : silentSlot;
        if (silentSlot == NoSoundSlot) {
            return Built::Failure(ErrorCode::OutOfMemory);
        }

        program.outputSlots_[channel] = silentSlot;
    }

    program.finishedSlot_ = finishedNode_ != NoSoundSlot
                                ? outputSlot[nodes_[finishedNode_].firstOutput + finishedPin_]
                                : NoSoundSlot;
    if (!program.valueOutputs_.TryReserve(valueOutputs_.Size())) {
        return Built::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < valueOutputs_.Size(); ++index) {
        SoundGraphValueOutput copy(allocator);
        copy.type = valueOutputs_[index].type;
        copy.slot =
            outputSlot[nodes_[valueOutputNodes_[index]].firstOutput + valueOutputPins_[index]];
        if (!copy.name.TryAssign(valueOutputs_[index].name.View()) ||
            !program.valueOutputs_.TryPushBack(Move(copy))) {
            return Built::Failure(ErrorCode::OutOfMemory);
        }
    }

    program.modulatorSlots_ = modulatorSlots_;
    program.modulationParameterSlots_ = modulationParameterSlots_;
    program.signalBusSlots_ = signalBusSlots_;
    program.waveTableBankSlots_ = waveTableBankSlots_;
    if (!program.beatClocks_.TryReserve(beatClocks_.Size())) {
        return Built::Failure(ErrorCode::OutOfMemory);
    }

    for (const String& name : beatClocks_) {
        String copy(allocator);
        if (!copy.TryAssign(name.View()) || !program.beatClocks_.TryPushBack(Move(copy))) {
            return Built::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (!program.addresses_.TryReserve(addresses_.Size())) {
        return Built::Failure(ErrorCode::OutOfMemory);
    }

    for (const SoundGraphAddress& address : addresses_) {
        SoundGraphAddress copy(allocator);
        copy.type = address.type;
        if (!copy.name.TryAssign(address.name.View()) ||
            !program.addresses_.TryPushBack(Move(copy))) {
            return Built::Failure(ErrorCode::OutOfMemory);
        }
    }

    program.arenaBytes_ = AlignSlotOffset(offset, AudioSlotAlignment);
    error = SoundGraphBuildError{};
    return Built::Success(SharedPtr<const SoundGraphProgram>(Move(made.Value())));
}

} // namespace rocks::soundgraph
