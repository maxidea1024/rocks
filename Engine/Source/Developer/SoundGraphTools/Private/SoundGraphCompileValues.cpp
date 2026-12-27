#include "SoundGraphCompilation.h"

#include <Platform/PlatformMath.h>

// SoundGraph 컴파일 — 노드 속성·핀 값·표 번호 읽기(Docs/Design/AudioSystem 3.57.17절).
namespace rocks::soundgraph::compile {

// 상수 값을 읽는다(런타임 노드 없이 받는 핀 기본값이 된다 — 3.57.29절).
Result<void> SoundGraphCompilation::ReadConstant(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundConstantProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The constant node properties cannot be read");
    }

    auto read =
        ReadValueFields(reader.Value(), node.document->valueType, index, Name(), node.literal);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (read.Value() == ValueRead::Invalid) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The constant node properties cannot be read");
    }

    node.literalReady = read.Value() == ValueRead::Read;
    return Result<void>::Success();
}

// Random Get 공유 범위(0–2)를 설정 ints[1]에 둔다(3.57.32절).
Result<void> SoundGraphCompilation::ReadArrayRandomProperties(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundArrayRandomProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The random get node properties cannot be read");
    }

    auto value = reader.Value().ReadInteger("sharedStateBehavior",
                                            SoundArrayRandomProperties{}.sharedStateBehavior);
    if (!value || value.Value() < 0 || value.Value() > ArrayRandomLastBehavior) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The random get shared state behavior is out of range");
    }

    node.settings.ints[1] = static_cast<int32>(value.Value());
    return Result<void>::Success();
}

// Super Oscillator voice 수([1, 16]으로 자른다 — UE)·모양([0, 3] 밖은 오류)을 설정에
// 둔다(3.57.38절).
Result<void> SoundGraphCompilation::ReadSuperOscillatorProperties(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, node.node->properties.bytes.View(),
        GeneratedType<SoundSuperOscillatorProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The super oscillator properties cannot be read");
    }

    const SoundSuperOscillatorProperties defaults;
    auto voices = reader.Value().ReadInteger("voices", defaults.voices);
    auto shape = reader.Value().ReadInteger("waveshape", defaults.waveshape);
    if (!voices || !shape || shape.Value() < 0 || shape.Value() > SuperOscillatorLastShape) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The super oscillator waveshape is out of range");
    }

    const int64 count = voices.Value() < 1                          ? 1
                        : voices.Value() > SuperOscillatorMaxVoices ? SuperOscillatorMaxVoices
                                                                    : voices.Value();
    node.settings.ints[0] = static_cast<int32>(count);
    node.settings.ints[1] = static_cast<int32>(shape.Value());
    return Result<void>::Success();
}

// Clip Player의 Maintain Audio Sync를 설정 ints[1]에 둔다(3.65.2절).
Result<void> SoundGraphCompilation::ReadClipPlayerProperties(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundClipPlayerProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The clip player properties cannot be read");
    }

    auto sync =
        reader.Value().ReadBool("maintainAudioSync", SoundClipPlayerProperties{}.maintainAudioSync);
    if (!sync) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The clip player properties cannot be read");
    }

    node.settings.ints[1] = sync.Value() ? 1 : 0;
    return Result<void>::Success();
}

Result<bool> SoundGraphCompilation::Diagnosed(Result<void> reported) noexcept {
    return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
}

// 값 칸(floatValue·intValue·boolValue·timeValue·clipAsset·waveTableBankAsset·stringValue·
// arrayValue — SoundPinValue·SoundGraphInputProperties·SoundVariableProperties·
// SoundConstantProperties 공통)을 type대로 읽는다. Audio·Trigger는 값이 없다(Read). WaveTable은
// arrayValue의 유한한 floatValue 표본이다(3.57.47절 f10d2).
Result<ValueRead> SoundGraphCompilation::ReadValueFields(nodegraph::NodePropertyReader& reader,
                                                         SoundPinType type, uint32 index, Name pin,
                                                         SoundValue& out) noexcept {
    out = SoundValue::Of(type);
    bool ok = true;
    switch (type) {
    case SoundPinType::Float: {
        auto read = reader.ReadFloat("floatValue", 0.0f);
        ok = static_cast<bool>(read);
        out.floatValue = ok ? read.Value() : 0.0f;
        break;
    }
    case SoundPinType::Int: {
        auto read = reader.ReadInteger("intValue", 0);
        ok = read && read.Value() >= NumericLimits<int32>::Min() &&
             read.Value() <= NumericLimits<int32>::Max();
        out.intValue = ok ? static_cast<int32>(read.Value()) : 0;
        break;
    }
    case SoundPinType::Bool: {
        auto read = reader.ReadBool("boolValue", false);
        ok = static_cast<bool>(read);
        out.boolValue = ok && read.Value();
        break;
    }
    case SoundPinType::Time: {
        auto read = reader.ReadDouble("timeValue", 0.0);
        ok = static_cast<bool>(read);
        out.timeValue = ok ? read.Value() : 0.0;
        break;
    }
    case SoundPinType::Clip: {
        auto read = reader.ReadGuid("clipAsset", Guid{});
        ok = static_cast<bool>(read);
        if (ok) {
            auto clip = ReadClip(index, pin, read.Value(), out);
            if (!clip) {
                return Result<ValueRead>::Failure(clip.Error());
            }

            if (!clip.Value()) {
                return Result<ValueRead>::Success(ValueRead::Reported);
            }
        }

        break;
    }
    case SoundPinType::WaveTableBank: {
        auto read = reader.ReadGuid("waveTableBankAsset", Guid{});
        ok = static_cast<bool>(read);
        if (ok) {
            auto bank = ReadWaveTableBank(index, pin, read.Value(), out);
            if (!bank) {
                return Result<ValueRead>::Failure(bank.Error());
            }

            if (!bank.Value()) {
                return Result<ValueRead>::Success(ValueRead::Reported);
            }
        }

        break;
    }
    case SoundPinType::WaveTable: {
        // 리터럴은 Float 배열 상수다(빈 배열은 빈 표).
        SoundValue samples = SoundValue::Of(SoundPinType::FloatArray);
        auto read = ReadArrayValue(reader, SoundPinType::FloatArray, index, pin, samples, true);
        if (!read || read.Value() != ValueRead::Read) {
            return read;
        }

        out.intValue = samples.intValue;
        break;
    }
    case SoundPinType::String: {
        auto read = reader.ReadText("stringValue");
        ok = static_cast<bool>(read);
        if (ok && !read.Value().IsEmpty()) {
            auto added = builder_.AddString(read.Value());
            if (!added) {
                return Result<ValueRead>::Failure(added.Error());
            }

            out.intValue = static_cast<int32>(added.Value());
        }

        break;
    }
    case SoundPinType::Audio:
    case SoundPinType::Trigger:
        break;
    default:
        if (!IsSoundArrayType(type)) {
            ok = false;
            break;
        }

        return ReadArrayValue(reader, type, index, pin, out, false);
    }

    return Result<ValueRead>::Success(ok ? ValueRead::Read : ValueRead::Invalid);
}

// 배열 값(arrayValue 원소 struct 배열)을 읽어 빌더 배열 표에 더한다(빈 배열은 NoSoundArray).
// finiteOnly면 유한하지 않은 Float 원소를 받지 않는다(Invalid — WaveTable 표).
Result<ValueRead> SoundGraphCompilation::ReadArrayValue(nodegraph::NodePropertyReader& reader,
                                                        SoundPinType type, uint32 index, Name pin,
                                                        SoundValue& out, bool finiteOnly) noexcept {
    auto list =
        reader.OpenStructArray("arrayValue", GeneratedType<SoundArrayElementValue>::Schema());
    if (!list) {
        return list.Error() == ErrorCode::OutOfMemory
                   ? Result<ValueRead>::Failure(list.Error())
                   : Result<ValueRead>::Success(ValueRead::Invalid);
    }

    if (list.Value().Count() > MaxSoundGraphArray) {
        return Result<ValueRead>::Success(ValueRead::Invalid);
    }

    if (list.Value().Count() == 0) {
        return Result<ValueRead>::Success(ValueRead::Read);
    }

    Array<SoundValue> elements(allocator_);
    if (!elements.TryReserve(list.Value().Count())) {
        return Result<ValueRead>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < list.Value().Count(); ++at) {
        auto element = list.Value().Element(at);
        if (!element) {
            return element.Error() == ErrorCode::OutOfMemory
                       ? Result<ValueRead>::Failure(element.Error())
                       : Result<ValueRead>::Success(ValueRead::Invalid);
        }

        SoundValue value;
        auto read =
            ReadValueFields(element.Value(), SoundArrayElementType(type), index, pin, value);
        if (!read || read.Value() != ValueRead::Read) {
            return read;
        }

        if (finiteOnly && !platform::PlatformMath::IsFinite(value.floatValue)) {
            return Result<ValueRead>::Success(ValueRead::Invalid);
        }

        (void)elements.TryPushBack(value);
    }

    auto added = builder_.AddArray(type, elements.View());
    if (!added) {
        return added.Error() == ErrorCode::OutOfMemory
                   ? Result<ValueRead>::Failure(added.Error())
                   : Result<ValueRead>::Success(ValueRead::Invalid);
    }

    out.intValue = static_cast<int32>(added.Value());
    return Result<ValueRead>::Success(ValueRead::Read);
}

// 변수 노드 속성을 읽어 이름으로 묶는다. 같은 이름은 타입·처음 값이 같아야 하고 Set은 하나다(UE).
Result<void> SoundGraphCompilation::ReadVariable(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    const SoundPinType type = node.document->valueType;
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundVariableProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The variable node properties cannot be read");
    }

    auto text = reader.Value().ReadText("name");
    SoundValue initial;
    auto read = ReadValueFields(reader.Value(), type, index, Name(), initial);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (read.Value() == ValueRead::Reported) {
        return Result<void>::Success();
    }

    if (!text || read.Value() == ValueRead::Invalid) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The variable node properties cannot be read");
    }

    if (text.Value().IsEmpty()) {
        return Report(SoundGraphDiagnosticCode::VariableEmptyName, index, Name(),
                      "The variable has no name");
    }

    auto name = input_.names.TryIntern(text.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    // 변수는 (범위, 이름)으로 묶는다(Patch 안 변수는 그 호출 사본 안에서만 보인다 — 3.57.46절).
    uint32 found = NoSoundSlot;
    for (uint32 variable = 0; variable < variables_.Size(); ++variable) {
        found =
            variables_[variable].name == name.Value() && variables_[variable].scope == node.scope
                ? variable
                : found;
    }

    if (found == NoSoundSlot) {
        CompileVariable added;
        added.name = name.Value();
        added.scope = node.scope;
        added.type = type;
        added.initial = initial;
        if (!variables_.TryPushBack(added)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        found = static_cast<uint32>(variables_.Size() - 1);
    } else if (variables_[found].type != type ||
               !SameVariableValue(variables_[found].initial, initial)) {
        return Report(SoundGraphDiagnosticCode::VariableMismatch, index, Name(),
                      "Another node of this variable has a different type or initial value");
    }

    node.variable = found;
    if (node.document->role == SoundDocumentRole::VariableSet) {
        if (variables_[found].setNode != NoCompileNode) {
            return Report(SoundGraphDiagnosticCode::VariableMultipleSet, index, Name(),
                          "The variable already has a set node");
        }

        variables_[found].setNode = index;
    }

    return Result<void>::Success();
}

Result<bool> SoundGraphCompilation::ReadClip(uint32 index, Name pin, Guid asset,
                                             SoundValue& out) noexcept {
    out = SoundValue::Of(SoundPinType::Clip);
    if (asset == Guid{}) {
        return Result<bool>::Success(true);
    }

    // 프로그램 clip 칸은 입력 clip 표와 같은 순서라 번호가 그대로다.
    for (usize slot = 0; slot < input_.clips.Size(); ++slot) {
        if (input_.clips[slot] == asset) {
            out.intValue = static_cast<int32>(slot);
            return Result<bool>::Success(true);
        }
    }

    auto reported = Report(SoundGraphDiagnosticCode::UnresolvedClip, index, pin,
                           "The clip asset is not in the sound graph clip table");
    return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
}

Result<bool> SoundGraphCompilation::ReadWaveTableBank(uint32 index, Name pin, Guid asset,
                                                      SoundValue& out) noexcept {
    out = SoundValue::Of(SoundPinType::WaveTableBank);
    if (asset == Guid{}) {
        return Result<bool>::Success(true);
    }

    // 프로그램 bank 칸은 입력 bank 표와 같은 순서라 번호가 그대로다(3.57.47절 f10d2).
    for (usize slot = 0; slot < input_.waveTableBanks.Size(); ++slot) {
        if (input_.waveTableBanks[slot] == asset) {
            out.intValue = static_cast<int32>(slot);
            return Result<bool>::Success(true);
        }
    }

    auto reported = Report(SoundGraphDiagnosticCode::UnresolvedWaveTableBank, index, pin,
                           "The wave table bank asset is not in the sound graph bank table");
    return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
}

// 입력 기본값 Record를 읽는다(true = 값 있음, false = 기본값 없음 또는 진단함).
Result<bool> SoundGraphCompilation::ReadPinDefault(uint32 index, Name key, SoundPinType type,
                                                   SoundValue& out) noexcept {
    return ReadPinDefaultAs(index, key, type, out, SoundGraphDiagnosticCode::InvalidPinValue,
                            "The input value cannot be read or the pin takes no value");
}

// key 입력 기본값을 type으로 읽는다(없으면 false). 읽지 못하면 code·message로 진단하고 false다.
Result<bool> SoundGraphCompilation::ReadPinDefaultAs(uint32 index, Name key, SoundPinType type,
                                                     SoundValue& out, SoundGraphDiagnosticCode code,
                                                     StringView message) noexcept {
    const nodegraph::PinValueEntry* entry = nullptr;
    for (const nodegraph::PinValueEntry& value : nodes_[index].node->inputDefaults) {
        entry = value.pin == key ? &value : entry;
    }

    return entry != nullptr ? ReadPinValue(*entry, type, index, out, code, message)
                            : Result<bool>::Success(false);
}

Result<bool> SoundGraphCompilation::ReadPinValue(const nodegraph::PinValueEntry& entry,
                                                 SoundPinType type, uint32 index, SoundValue& out,
                                                 SoundGraphDiagnosticCode code,
                                                 StringView message) noexcept {
    const Name key = entry.pin;
    auto reader = nodegraph::NodePropertyReader::Open(allocator_, entry.value.bytes.View(),
                                                      GeneratedType<SoundPinValue>::Schema());
    if (!reader && reader.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    ValueRead read = ValueRead::Invalid;
    if (reader && HasLiteralValue(type)) {
        auto fields = ReadValueFields(reader.Value(), type, index, key, out);
        if (!fields) {
            return Result<bool>::Failure(fields.Error());
        }

        read = fields.Value();
    }

    if (read == ValueRead::Reported) {
        return Result<bool>::Success(false);
    }

    if (read == ValueRead::Invalid) {
        // Audio·Trigger(값 없음)와 아직 없는 값 타입이다.
        return Diagnosed(Report(code, index, key, message));
    }

    return Result<bool>::Success(true);
}

// Send·Receive 주소(SoundTransmitProperties.address)를 빌더 주소 표 번호로 바꿔 settings.ints[1]에
// 둔다(3.57.44절 f7b). 빈 이름은 EmptyAddress다.
Result<void> SoundGraphCompilation::ReadTransmitAddress(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundTransmitProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The send/receive properties cannot be read");
    }

    auto address = reader.Value().ReadText("address");
    if (!address) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The send/receive properties cannot be read");
    }

    if (address.Value().IsEmpty()) {
        return Report(SoundGraphDiagnosticCode::EmptyAddress, index, Name(),
                      "The send/receive node has no address");
    }

    auto added =
        builder_.AddAddress(address.Value(), static_cast<SoundPinType>(node.settings.ints[0]));
    if (!added) {
        return added.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(added.Error())
                                                       : ReportBuilderError(index);
    }

    node.settings.ints[1] = static_cast<int32>(added.Value());
    return Result<void>::Success();
}

// 모듈레이션 노드 속성의 에셋 id를 프로그램 칸 번호로 바꿔 settings.ints에 둔다(3.57.44절 f7c —
// Modulator Value ints[0], Mix ints[0]·ints[1]·매개변수 ints[2], id 0은 −1 = 없음). 표에 없는 id는
// UnresolvedModulator다.
Result<void> SoundGraphCompilation::ReadModulation(uint32 index) noexcept {
    constexpr StringView MixFields[] = {"firstAsset", "secondAsset", "parameterAsset"};
    constexpr uint32 MixParameterField = 2;
    CompileNode& node = nodes_[index];
    const bool mix = node.document->properties == SoundDocumentProperties::MixModulators;
    const Span<const uint8> bytes = node.node->properties.bytes.View();
    if (bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, bytes,
        mix ? GeneratedType<SoundMixModulatorsProperties>::Schema()
            : GeneratedType<SoundModulatorProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The modulation properties cannot be read");
    }

    const uint32 fields = mix ? static_cast<uint32>(sizeof(MixFields) / sizeof(MixFields[0])) : 1u;
    for (uint32 field = 0; field < fields; ++field) {
        auto asset =
            reader.Value().ReadGuid(mix ? MixFields[field] : StringView("modulatorAsset"), Guid{});
        if (!asset) {
            return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                          "The modulation properties cannot be read");
        }

        node.settings.ints[field] = -1;
        if (asset.Value() == Guid{}) {
            continue;
        }

        const Span<const Guid> table =
            mix && field == MixParameterField ? input_.modulationParameters : input_.modulators;
        for (usize slot = 0; slot < table.Size(); ++slot) {
            if (table[slot] == asset.Value()) {
                node.settings.ints[field] = static_cast<int32>(slot);
                break;
            }
        }

        if (node.settings.ints[field] < 0) {
            return Report(SoundGraphDiagnosticCode::UnresolvedModulator, index, Name(),
                          "The modulation asset is not in the sound graph modulation tables");
        }
    }

    return Result<void>::Success();
}

// 신호 버스 노드 속성의 에셋 id를 프로그램 칸 번호로 바꿔 settings.ints[1]에 둔다(3.57.44절 f7d —
// id 0은 −1 = 없음). 표에 없는 id는 UnresolvedSignalBus다.
Result<void> SoundGraphCompilation::ReadSignalBus(uint32 index) noexcept {
    constexpr uint32 BusSetting = 1;
    CompileNode& node = nodes_[index];
    node.settings.ints[BusSetting] = -1;
    const Span<const uint8> bytes = node.node->properties.bytes.View();
    if (bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, bytes, GeneratedType<SoundSignalBusProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The signal bus properties cannot be read");
    }

    auto asset = reader.Value().ReadGuid("busAsset", Guid{});
    if (!asset) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The signal bus properties cannot be read");
    }

    if (asset.Value() == Guid{}) {
        return Result<void>::Success();
    }

    for (usize slot = 0; slot < input_.signalBuses.Size(); ++slot) {
        if (input_.signalBuses[slot] == asset.Value()) {
            node.settings.ints[BusSetting] = static_cast<int32>(slot);
            return Result<void>::Success();
        }
    }

    return Report(SoundGraphDiagnosticCode::UnresolvedSignalBus, index, Name(),
                  "The signal bus asset is not in the sound graph signal bus table");
}

// BeatClock 노드 속성의 시계 이름을 프로그램 이름 표 번호로 바꿔 settings.ints[0]에 둔다(3.57.44절
// f7e — 빈 이름은 −1 = 없음). 표가 한도를 넘으면 TooManyBeatClocks다.
Result<void> SoundGraphCompilation::ReadBeatClock(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    node.settings.ints[0] = -1;
    const Span<const uint8> bytes = node.node->properties.bytes.View();
    if (bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, bytes, GeneratedType<SoundBeatClockProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The beat clock properties cannot be read");
    }

    auto clock = reader.Value().ReadText("clock");
    if (!clock) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The beat clock properties cannot be read");
    }

    if (clock.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    auto added = builder_.AddBeatClock(clock.Value());
    if (!added) {
        return added.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(added.Error())
                                                       : ReportBuilderError(index);
    }

    node.settings.ints[0] = static_cast<int32>(added.Value());
    return Result<void>::Success();
}

} // namespace rocks::soundgraph::compile
