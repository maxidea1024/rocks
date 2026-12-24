#include <SoundGraph/SoundGraphProgramFormat.h>

#include "SoundGraphBankSlots.h"
#include "SoundGraphNodeKeys.h"

#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

// SoundGraph 프로그램 byte 형식이다(Docs/Design/AudioSystem 3.57.4절).
namespace rocks::soundgraph {

// 프로그램 비공개 칸에 쓰는 통로다(형식 읽기만 — SoundGraphProgram의 friend).
struct SoundGraphProgramAccess {
    static SoundGraphProgram& Mutable(SoundGraphProgram& program) noexcept {
        return program;
    }

    static Array<SoundGraphNodeRecord>& Nodes(SoundGraphProgram& program) noexcept {
        return program.nodes_;
    }

    static Array<uint32>& PinSlots(SoundGraphProgram& program) noexcept {
        return program.pinSlots_;
    }

    static Array<SoundGraphSlot>& Slots(SoundGraphProgram& program) noexcept {
        return program.slots_;
    }

    static Array<Guid>& NodeKeys(SoundGraphProgram& program) noexcept {
        return program.nodeKeys_;
    }

    static Array<SoundGraphConstant>& Constants(SoundGraphProgram& program) noexcept {
        return program.constants_;
    }

    static Array<SoundGraphInput>& Inputs(SoundGraphProgram& program) noexcept {
        return program.inputs_;
    }

    static Array<SoundGraphValueOutput>& ValueOutputs(SoundGraphProgram& program) noexcept {
        return program.valueOutputs_;
    }

    static Array<SoundGraphAddress>& Addresses(SoundGraphProgram& program) noexcept {
        return program.addresses_;
    }

    static Array<String>& BeatClocks(SoundGraphProgram& program) noexcept {
        return program.beatClocks_;
    }

    static uint32& SharedGroupCount(SoundGraphProgram& program) noexcept {
        return program.sharedGroupCount_;
    }

    static Array<SoundGraphClip>& Clips(SoundGraphProgram& program) noexcept {
        return program.clips_;
    }

    static Array<SoundGraphString>& Strings(SoundGraphProgram& program) noexcept {
        return program.strings_;
    }

    static Array<SoundGraphArray>& Arrays(SoundGraphProgram& program) noexcept {
        return program.arrays_;
    }

    static void SetModulationSlots(SoundGraphProgram& program, uint32 modulators, uint32 parameters,
                                   uint32 signalBuses) noexcept {
        program.modulatorSlots_ = modulators;
        program.modulationParameterSlots_ = parameters;
        program.signalBusSlots_ = signalBuses;
    }

    // bank 칸 수다(값·배열을 읽기 전에 정한다 — 번호 검사).
    static void SetWaveTableBankSlots(SoundGraphProgram& program, uint32 slots) noexcept {
        program.waveTableBankSlots_ = slots;
    }

    static void SetShape(SoundGraphProgram& program, audio::ChannelLayout format,
                         const uint32 (&outputs)[audio::MaxOutputChannels], uint32 finished,
                         usize arenaBytes) noexcept {
        program.outputFormat_ = format;
        for (uint32 channel = 0; channel < audio::MaxOutputChannels; ++channel) {
            program.outputSlots_[channel] = outputs[channel];
        }

        program.finishedSlot_ = finished;
        program.arenaBytes_ = arenaBytes;
    }
};

namespace {

constexpr uint8 ProgramMagic[] = {'R', 'S', 'G', 'P'};
// clip 상수가 비었다(번호 없음).
constexpr uint32 NoProgramClip = NumericLimits<uint32>::Max();
// 이름·id 길이 상한(u16)이다.
constexpr usize MaxProgramNameBytes = NumericLimits<uint16>::Max();
// 출력 형식의 마지막 값이다(읽기 범위 검사).
constexpr uint8 LastProgramLayout = static_cast<uint8>(audio::ChannelLayout::Surround71);

// String 원문 길이 상한이다(u32 길이 — 형식 손상 판정).
constexpr uint32 MaxProgramStringBytes = 1u << 20;

// bank 칸 번호를 형식 값으로(없음 −1은 NoProgramClip).
uint32 ProgramBankSlotIndex(int32 slot) noexcept {
    return slot < 0 ? NoProgramClip : static_cast<uint32>(slot);
}

// 형식 bank 칸 번호를 읽는다(NoProgramClip은 없음). 칸 수 밖이면 false.
bool ReadProgramBankSlot(uint32 index, uint32 slots, int32& out) noexcept {
    if (index == NoProgramClip) {
        out = NoSoundClip;
        return true;
    }

    if (index >= slots) {
        return false;
    }

    out = static_cast<int32>(index);
    return true;
}

bool IsProgramValueType(SoundPinType type) noexcept {
    return type != SoundPinType::Audio && type != SoundPinType::Trigger &&
           static_cast<uint32>(type) < SoundPinTypeCount;
}

// 표 원소 주소의 번호다(null·표 밖은 NoProgramClip).
template <class T>
uint32 ProgramTableIndex(Span<const T> table, const T* entry) noexcept {
    for (usize index = 0; index < table.Size(); ++index) {
        if (&table[index] == entry) {
            return static_cast<uint32>(index);
        }
    }

    return NoProgramClip;
}

uint32 ProgramClipIndex(const SoundGraphProgram& program, const SoundGraphClip* clip) noexcept {
    return ProgramTableIndex(program.Clips(), clip);
}

// 표 번호를 주소로(NoProgramClip은 null). 표 밖이면 false.
template <class T>
bool ProgramTableEntry(Array<T>& table, uint32 index, const T*& out) noexcept {
    if (index != NoProgramClip && index >= table.Size()) {
        return false;
    }

    out = index == NoProgramClip ? nullptr : &table[index];
    return true;
}

void WriteProgramValue(ByteWriter& writer, const SoundGraphProgram& program,
                       const SoundValue& value) noexcept {
    writer.WriteU8(static_cast<uint8>(value.type));
    switch (value.type) {
    case SoundPinType::Float:
        writer.WriteF32LE(value.floatValue);
        break;
    case SoundPinType::Int:
        writer.WriteU32LE(static_cast<uint32>(value.intValue));
        break;
    case SoundPinType::Bool:
        writer.WriteU8(value.boolValue ? 1u : 0u);
        break;
    case SoundPinType::Time:
        writer.WriteF64LE(value.timeValue);
        break;
    case SoundPinType::Clip:
        writer.WriteU32LE(value.clipValue != nullptr ? ProgramClipIndex(program, value.clipValue)
                                                     : NoProgramClip);
        break;
    case SoundPinType::String:
        writer.WriteU32LE(ProgramTableIndex(program.Strings(), value.stringValue));
        break;
    case SoundPinType::WaveTable:
        writer.WriteU32LE(ProgramTableIndex(program.Arrays(), value.arrayValue));
        break;
    case SoundPinType::WaveTableBank:
        writer.WriteU32LE(ProgramBankSlotIndex(value.intValue));
        break;
    default:
        if (IsSoundArrayType(value.type)) {
            writer.WriteU32LE(ProgramTableIndex(program.Arrays(), value.arrayValue));
        }

        break;
    }
}

// 배열 상수 하나(타입·원소 — Clip·String 원소는 표 번호)다.
void WriteProgramArray(ByteWriter& writer, const SoundGraphProgram& program,
                       const SoundGraphArray& array) noexcept {
    writer.WriteU8(static_cast<uint8>(array.type));
    writer.WriteU32LE(array.count);
    for (uint32 index = 0; index < array.count; ++index) {
        const SoundValue element = SoundArrayElement(array.type, array.View(), index);
        switch (element.type) {
        case SoundPinType::Float:
            writer.WriteF32LE(element.floatValue);
            break;
        case SoundPinType::Int:
            writer.WriteU32LE(static_cast<uint32>(element.intValue));
            break;
        case SoundPinType::Bool:
            writer.WriteU8(element.boolValue ? 1u : 0u);
            break;
        case SoundPinType::Time:
            writer.WriteF64LE(element.timeValue);
            break;
        case SoundPinType::Clip:
            writer.WriteU32LE(ProgramClipIndex(program, element.clipValue));
            break;
        case SoundPinType::WaveTableBank:
            writer.WriteU32LE(ProgramBankSlotIndex(ProgramBankSlot(array, index)));
            break;
        default:
            writer.WriteU32LE(ProgramTableIndex(program.Strings(), element.stringValue));
            break;
        }
    }
}

void WriteProgramText(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU16LE(static_cast<uint16>(text.ByteCount()));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

// 값을 읽는다(clip 번호는 program의 clip 표 주소로). 실패하면 false.
bool ReadProgramValue(ByteReader& reader, SoundGraphProgram& program, SoundValue& value) noexcept {
    const uint8 type = reader.ReadU8();
    if (reader.Failed() || type >= SoundPinTypeCount ||
        (!IsProgramValueType(static_cast<SoundPinType>(type)) &&
         static_cast<SoundPinType>(type) != SoundPinType::Trigger)) {
        return false;
    }

    value = SoundValue::Of(static_cast<SoundPinType>(type));
    switch (value.type) {
    case SoundPinType::Float: {
        const uint32 bits = reader.ReadU32LE();
        platform::MemoryCopy(&value.floatValue, &bits, sizeof(float));
        break;
    }
    case SoundPinType::Int:
        value.intValue = static_cast<int32>(reader.ReadU32LE());
        break;
    case SoundPinType::Bool:
        value.boolValue = reader.ReadU8() != 0;
        break;
    case SoundPinType::Time: {
        const uint64 bits = reader.ReadU64LE();
        platform::MemoryCopy(&value.timeValue, &bits, sizeof(double));
        break;
    }
    case SoundPinType::Clip:
        if (!ProgramTableEntry(SoundGraphProgramAccess::Clips(program), reader.ReadU32LE(),
                               value.clipValue)) {
            return false;
        }

        break;
    case SoundPinType::String:
        if (!ProgramTableEntry(SoundGraphProgramAccess::Strings(program), reader.ReadU32LE(),
                               value.stringValue)) {
            return false;
        }

        break;
    case SoundPinType::WaveTable: {
        // 리터럴은 유한한 Float 배열 상수다.
        const SoundGraphArray* array = nullptr;
        if (!ProgramTableEntry(SoundGraphProgramAccess::Arrays(program), reader.ReadU32LE(),
                               array) ||
            (array != nullptr && !IsFiniteFloatArray(*array))) {
            return false;
        }

        value.arrayValue = array;
        break;
    }
    case SoundPinType::WaveTableBank:
        if (!ReadProgramBankSlot(reader.ReadU32LE(), program.WaveTableBankSlots(),
                                 value.intValue)) {
            return false;
        }

        break;
    default:
        if (IsSoundArrayType(value.type)) {
            const SoundGraphArray* array = nullptr;
            if (!ProgramTableEntry(SoundGraphProgramAccess::Arrays(program), reader.ReadU32LE(),
                                   array) ||
                (array != nullptr && array->type != value.type)) {
                return false;
            }

            value.arrayValue = array;
        }

        break;
    }

    return !reader.Failed();
}

// 배열 상수 하나를 읽는다(원소 번호는 program의 clip·String 표 주소로). 실패하면 false.
bool ReadProgramArray(ByteReader& reader, SoundGraphProgram& program, Array<SoundValue>& scratch,
                      SoundGraphArray& array) noexcept {
    const uint8 type = reader.ReadU8();
    const uint32 count = reader.ReadU32LE();
    if (reader.Failed() || type >= SoundPinTypeCount ||
        !IsSoundArrayType(static_cast<SoundPinType>(type)) || count > MaxSoundGraphArray ||
        !scratch.TryResize(count)) {
        return false;
    }

    array.type = static_cast<SoundPinType>(type);
    const SoundPinType element = SoundArrayElementType(array.type);
    for (SoundValue& value : scratch) {
        value = SoundValue::Of(element);
        switch (element) {
        case SoundPinType::Float: {
            const uint32 bits = reader.ReadU32LE();
            platform::MemoryCopy(&value.floatValue, &bits, sizeof(float));
            break;
        }
        case SoundPinType::Int:
            value.intValue = static_cast<int32>(reader.ReadU32LE());
            break;
        case SoundPinType::Bool:
            value.boolValue = reader.ReadU8() != 0;
            break;
        case SoundPinType::Time: {
            const uint64 bits = reader.ReadU64LE();
            platform::MemoryCopy(&value.timeValue, &bits, sizeof(double));
            break;
        }
        case SoundPinType::Clip:
            if (!ProgramTableEntry(SoundGraphProgramAccess::Clips(program), reader.ReadU32LE(),
                                   value.clipValue)) {
                return false;
            }

            break;
        case SoundPinType::WaveTableBank:
            if (!ReadProgramBankSlot(reader.ReadU32LE(), program.WaveTableBankSlots(),
                                     value.intValue)) {
                return false;
            }

            break;
        default:
            if (!ProgramTableEntry(SoundGraphProgramAccess::Strings(program), reader.ReadU32LE(),
                                   value.stringValue)) {
                return false;
            }

            break;
        }
    }

    if (reader.Failed() || !FillSoundGraphArray(array, scratch.View())) {
        return false;
    }

    if (array.type == SoundPinType::WaveTableBankArray) {
        StoreProgramBankSlots(array, scratch.View());
    }

    return true;
}

bool ReadProgramText(ByteReader& reader, StringView& text) noexcept {
    const uint16 length = reader.ReadU16LE();
    const Span<const uint8> bytes = reader.Take(length);
    if (reader.Failed()) {
        return false;
    }

    text = StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    return true;
}

} // namespace

Result<void> WriteSoundGraphProgram(const SoundGraphProgram& program, Array<uint8>& out) noexcept {
    out.Clear();
    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(ProgramMagic));
    writer.WriteU16LE(SoundGraphProgramFormatVersion);
    writer.WriteU16LE(0);
    writer.WriteU32LE(SoundGraphBlockFrames);
    writer.WriteU8(static_cast<uint8>(program.OutputFormat()));
    writer.WriteU32LE(static_cast<uint32>(program.Nodes().Size()));
    writer.WriteU32LE(static_cast<uint32>(program.PinSlots().Size()));
    writer.WriteU32LE(static_cast<uint32>(program.Slots().Size()));
    writer.WriteU32LE(static_cast<uint32>(program.Constants().Size()));
    writer.WriteU32LE(static_cast<uint32>(program.Inputs().Size()));
    writer.WriteU32LE(static_cast<uint32>(program.Clips().Size()));
    writer.WriteU32LE(static_cast<uint32>(program.Strings().Size()));
    writer.WriteU32LE(static_cast<uint32>(program.Arrays().Size()));
    writer.WriteU32LE(program.FinishedSlot());
    writer.WriteU32LE(static_cast<uint32>(program.ValueOutputs().Size()));
    writer.WriteU32LE(static_cast<uint32>(program.Addresses().Size()));
    writer.WriteU32LE(program.ModulatorSlots());
    writer.WriteU32LE(program.ModulationParameterSlots());
    writer.WriteU32LE(program.SignalBusSlots());
    writer.WriteU32LE(static_cast<uint32>(program.BeatClocks().Size()));
    writer.WriteU32LE(program.WaveTableBankSlots());
    writer.WriteU32LE(static_cast<uint32>(program.NodeKeys().Size()));
    for (uint32 channel = 0; channel < program.OutputChannels(); ++channel) {
        writer.WriteU32LE(program.OutputSlot(channel));
    }

    writer.WriteU64LE(program.ArenaBytes());
    for (const SoundGraphString& text : program.Strings()) {
        if (text.text.View().ByteCount() > MaxProgramStringBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        writer.WriteU32LE(static_cast<uint32>(text.text.View().ByteCount()));
        writer.WriteBytes(Span<const uint8>(reinterpret_cast<const uint8*>(text.text.View().Data()),
                                            text.text.View().ByteCount()));
    }

    for (const SoundGraphArray& array : program.Arrays()) {
        WriteProgramArray(writer, program, array);
    }

    for (const SoundGraphSlot& slot : program.Slots()) {
        writer.WriteU8(static_cast<uint8>(slot.type));
        writer.WriteU32LE(slot.offset);
    }

    for (const uint32 slot : program.PinSlots()) {
        writer.WriteU32LE(slot);
    }

    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        WriteProgramText(writer, node.type->id);
        writer.WriteU32LE(node.type->version);
        for (const int32 value : node.settings.ints) {
            writer.WriteU32LE(static_cast<uint32>(value));
        }

        for (const float value : node.settings.floats) {
            writer.WriteF32LE(value);
        }

        writer.WriteU32LE(node.firstPin);
        writer.WriteU32LE(node.inputCount);
        writer.WriteU32LE(node.outputCount);
        writer.WriteU32LE(node.sourceNode);
        writer.WriteU32LE(node.sharedGroup);
    }

    for (const Guid& key : program.NodeKeys()) {
        writer.WriteU64LE(key.high);
        writer.WriteU64LE(key.low);
    }

    for (const SoundGraphConstant& constant : program.Constants()) {
        writer.WriteU32LE(constant.slot);
        WriteProgramValue(writer, program, constant.value);
    }

    for (const SoundGraphInput& input : program.Inputs()) {
        if (input.name.View().ByteCount() > MaxProgramNameBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        WriteProgramText(writer, input.name.View());
        WriteProgramValue(writer, program, input.defaultValue);
        writer.WriteU32LE(input.slot);
    }

    for (const SoundGraphValueOutput& output : program.ValueOutputs()) {
        if (output.name.View().ByteCount() > MaxProgramNameBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        WriteProgramText(writer, output.name.View());
        writer.WriteU8(static_cast<uint8>(output.type));
        writer.WriteU32LE(output.slot);
    }

    for (const SoundGraphAddress& address : program.Addresses()) {
        if (address.name.View().ByteCount() > MaxProgramNameBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        WriteProgramText(writer, address.name.View());
        writer.WriteU8(static_cast<uint8>(address.type));
    }

    for (const String& clock : program.BeatClocks()) {
        if (clock.View().ByteCount() > MaxProgramNameBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        WriteProgramText(writer, clock.View());
    }

    return writer.Status();
}

Result<SharedPtr<const SoundGraphProgram>>
ReadSoundGraphProgram(Span<const uint8> bytes, Span<const SharedPtr<const SoundPcm>> clips,
                      Allocator& allocator) noexcept {
    using Read = Result<SharedPtr<const SoundGraphProgram>>;
    Array<SoundGraphClip> table(allocator);
    if (!table.TryReserve(clips.Size())) {
        return Read::Failure(ErrorCode::OutOfMemory);
    }

    for (const SharedPtr<const SoundPcm>& pcm : clips) {
        (void)table.TryPushBack(SoundGraphClip{pcm, SharedPtr<const SoundGraphClipInfo>(),
                                               SharedPtr<const SoundStreamData>()});
    }

    return ReadSoundGraphProgram(bytes, Span<const SoundGraphClip>(table.View()), allocator);
}

Result<SharedPtr<const SoundGraphProgram>> ReadSoundGraphProgram(Span<const uint8> bytes,
                                                                 Span<const SoundGraphClip> clips,
                                                                 Allocator& allocator) noexcept {
    using Read = Result<SharedPtr<const SoundGraphProgram>>;
    ByteReader reader(bytes);
    const Span<const uint8> magic = reader.Take(sizeof(ProgramMagic));
    if (reader.Failed() ||
        platform::MemoryCompare(magic.Data(), ProgramMagic, sizeof(ProgramMagic)) != 0) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    const uint16 version = reader.ReadU16LE();
    (void)reader.ReadU16LE();
    const uint32 blockFrames = reader.ReadU32LE();
    if (reader.Failed()) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    if (version != SoundGraphProgramFormatVersion || blockFrames != SoundGraphBlockFrames) {
        return Read::Failure(ErrorCode::Unsupported);
    }

    const uint8 format = reader.ReadU8();
    const uint32 nodeCount = reader.ReadU32LE();
    const uint32 pinCount = reader.ReadU32LE();
    const uint32 slotCount = reader.ReadU32LE();
    const uint32 constantCount = reader.ReadU32LE();
    const uint32 inputCount = reader.ReadU32LE();
    const uint32 clipCount = reader.ReadU32LE();
    const uint32 stringCount = reader.ReadU32LE();
    const uint32 arrayCount = reader.ReadU32LE();
    const uint32 finished = reader.ReadU32LE();
    const uint32 valueOutputCount = reader.ReadU32LE();
    const uint32 addressCount = reader.ReadU32LE();
    const uint32 modulatorSlots = reader.ReadU32LE();
    const uint32 parameterSlots = reader.ReadU32LE();
    const uint32 signalBusSlots = reader.ReadU32LE();
    const uint32 beatClockCount = reader.ReadU32LE();
    const uint32 waveTableBankSlots = reader.ReadU32LE();
    const uint32 nodeKeyCount = reader.ReadU32LE();
    if (reader.Failed() || format > LastProgramLayout || nodeCount > MaxSoundGraphNodes ||
        (nodeKeyCount != 0 && nodeKeyCount != nodeCount) ||
        waveTableBankSlots > MaxSoundGraphWaveTableBanks ||
        beatClockCount > MaxSoundGraphBeatClocks || valueOutputCount > MaxSoundGraphValueOutputs ||
        addressCount > MaxSoundGraphAddresses || modulatorSlots > MaxSoundGraphModulators ||
        parameterSlots > MaxSoundGraphModulationParameters ||
        signalBusSlots > MaxSoundGraphSignalBuses || inputCount > MaxSoundGraphInputs ||
        inputCount < SoundGraphBuiltinInputs || pinCount > nodeCount * 2 * MaxSoundNodePins ||
        slotCount > pinCount + inputCount + 2 || stringCount > bytes.Size() / sizeof(uint32) ||
        arrayCount > bytes.Size() / sizeof(uint32)) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    if (clipCount != clips.Size()) {
        return Read::Failure(ErrorCode::InvalidArgument);
    }

    const auto layout = static_cast<audio::ChannelLayout>(format);
    uint32 outputs[audio::MaxOutputChannels] = {};
    for (uint32 channel = 0; channel < audio::MaxOutputChannels; ++channel) {
        outputs[channel] = NoSoundSlot;
    }

    for (uint32 channel = 0; channel < audio::ChannelCount(layout); ++channel) {
        outputs[channel] = reader.ReadU32LE();
    }

    const uint64 arenaBytes = reader.ReadU64LE();
    auto made = SharedPtr<SoundGraphProgram>::TryMake(allocator, allocator);
    if (!made) {
        return Read::Failure(made.Error());
    }

    SoundGraphProgram& program = *made.Value().Get();
    SoundGraphProgramAccess::SetWaveTableBankSlots(program, waveTableBankSlots);
    Array<SoundGraphClip>& programClips = SoundGraphProgramAccess::Clips(program);
    Array<SoundGraphSlot>& slots = SoundGraphProgramAccess::Slots(program);
    Array<uint32>& pinSlots = SoundGraphProgramAccess::PinSlots(program);
    Array<SoundGraphNodeRecord>& nodes = SoundGraphProgramAccess::Nodes(program);
    Array<SoundGraphConstant>& constants = SoundGraphProgramAccess::Constants(program);
    Array<SoundGraphInput>& inputs = SoundGraphProgramAccess::Inputs(program);
    if (!programClips.TryResize(clipCount) || !slots.TryResize(slotCount) ||
        !pinSlots.TryResize(pinCount) || !nodes.TryResize(nodeCount) ||
        !constants.TryResize(constantCount) || !inputs.TryReserve(inputCount)) {
        return Read::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < clipCount; ++index) {
        if (!clips[index].HasSource()) {
            return Read::Failure(ErrorCode::InvalidArgument);
        }

        programClips[index] = clips[index];
    }

    // String·배열 상수 표(칸 값이 원소 주소라 크기를 먼저 정한다).
    Array<SoundGraphString>& strings = SoundGraphProgramAccess::Strings(program);
    Array<SoundGraphArray>& arrays = SoundGraphProgramAccess::Arrays(program);
    if (!strings.TryReserve(stringCount) || !arrays.TryReserve(arrayCount)) {
        return Read::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < stringCount; ++index) {
        const uint32 length = reader.ReadU32LE();
        const Span<const uint8> text = reader.Take(length);
        if (reader.Failed() || length > MaxProgramStringBytes) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        SoundGraphString value(allocator);
        if (!value.text.TryAssign(StringView(reinterpret_cast<const char*>(text.Data()), length)) ||
            !strings.TryPushBack(Move(value))) {
            return Read::Failure(ErrorCode::OutOfMemory);
        }
    }

    Array<SoundValue> scratch(allocator);
    for (uint32 index = 0; index < arrayCount; ++index) {
        SoundGraphArray array(allocator);
        if (!ReadProgramArray(reader, program, scratch, array)) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        if (!arrays.TryPushBack(Move(array))) {
            return Read::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (SoundGraphSlot& slot : slots) {
        const uint8 type = reader.ReadU8();
        slot.offset = reader.ReadU32LE();
        if (reader.Failed() || type >= SoundPinTypeCount) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        slot.type = static_cast<SoundPinType>(type);
        if (static_cast<uint64>(slot.offset) + SoundSlotBytes(slot.type) > arenaBytes) {
            return Read::Failure(ErrorCode::CorruptData);
        }
    }

    for (uint32& slot : pinSlots) {
        slot = reader.ReadU32LE();
        if (slot >= slotCount) {
            return Read::Failure(ErrorCode::CorruptData);
        }
    }

    // 공유 묶음 번호 정규형 검사(3.57.46절 f9b1): 묶음마다 첫 노드다.
    Array<uint32> sharedFirsts(allocator);
    for (SoundGraphNodeRecord& node : nodes) {
        StringView id;
        if (!ReadProgramText(reader, id)) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        const uint32 nodeVersion = reader.ReadU32LE();
        for (int32& value : node.settings.ints) {
            value = static_cast<int32>(reader.ReadU32LE());
        }

        for (float& value : node.settings.floats) {
            const uint32 bits = reader.ReadU32LE();
            platform::MemoryCopy(&value, &bits, sizeof(float));
        }

        node.firstPin = reader.ReadU32LE();
        node.inputCount = reader.ReadU32LE();
        node.outputCount = reader.ReadU32LE();
        node.sourceNode = reader.ReadU32LE();
        node.sharedGroup = reader.ReadU32LE();
        if (reader.Failed()) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        node.type = FindSoundNodeType(id);
        if (node.type == nullptr || nodeVersion > node.type->version) {
            return Read::Failure(ErrorCode::Unsupported);
        }

        // 핀 수·타입이 노드 설명과 같아야 한다(실행이 칸을 그 타입으로 읽는다).
        SoundNodeLayout described;
        if (!node.type->describe(node.settings, described) ||
            described.inputCount != node.inputCount || described.outputCount != node.outputCount ||
            static_cast<uint64>(node.firstPin) + node.inputCount + node.outputCount > pinCount) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        for (uint32 pin = 0; pin < node.inputCount + node.outputCount; ++pin) {
            const SoundPinType expected = pin < node.inputCount
                                              ? described.inputs[pin].type
                                              : described.outputs[pin - node.inputCount].type;
            if (slots[pinSlots[node.firstPin + pin]].type != expected) {
                return Read::Failure(ErrorCode::CorruptData);
            }
        }

        // 공유 칸 없는 종류는 묶음 없음, 있는 종류는 처음 나올 때 차례 번호이고 같은 번호는 같은
        // 종류·설정이다.
        const bool shared = node.type->sharedBytes != nullptr;
        const auto position = static_cast<usize>(&node - nodes.Data());
        if (!shared) {
            if (node.sharedGroup != NoSoundSlot) {
                return Read::Failure(ErrorCode::CorruptData);
            }
        } else if (node.sharedGroup == sharedFirsts.Size()) {
            if (!sharedFirsts.TryPushBack(static_cast<uint32>(position))) {
                return Read::Failure(ErrorCode::OutOfMemory);
            }
        } else if (node.sharedGroup > sharedFirsts.Size() ||
                   nodes[sharedFirsts[node.sharedGroup]].type != node.type ||
                   !SameSoundNodeSettings(nodes[sharedFirsts[node.sharedGroup]].settings,
                                          node.settings)) {
            return Read::Failure(ErrorCode::CorruptData);
        }
    }

    SoundGraphProgramAccess::SharedGroupCount(program) = static_cast<uint32>(sharedFirsts.Size());

    Array<Guid>& nodeKeys = SoundGraphProgramAccess::NodeKeys(program);
    if (!nodeKeys.TryResize(nodeKeyCount)) {
        return Read::Failure(ErrorCode::OutOfMemory);
    }

    for (Guid& key : nodeKeys) {
        key.high = reader.ReadU64LE();
        key.low = reader.ReadU64LE();
    }

    if (reader.Failed()) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    auto duplicate = FindDuplicateNodeKey(nodeKeys.View(), allocator);
    if (!duplicate || duplicate.Value() != NoSoundSlot) {
        return Read::Failure(duplicate ? ErrorCode::CorruptData : duplicate.Error());
    }

    for (SoundGraphConstant& constant : constants) {
        constant.slot = reader.ReadU32LE();
        if (reader.Failed() || constant.slot >= slotCount ||
            !ReadProgramValue(reader, program, constant.value) ||
            slots[constant.slot].type != constant.value.type) {
            return Read::Failure(ErrorCode::CorruptData);
        }
    }

    for (uint32 index = 0; index < inputCount; ++index) {
        SoundGraphInput input(allocator);
        StringView name;
        if (!ReadProgramText(reader, name) ||
            !ReadProgramValue(reader, program, input.defaultValue)) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        input.type = input.defaultValue.type;
        input.slot = reader.ReadU32LE();
        if (reader.Failed() || input.slot >= slotCount || slots[input.slot].type != input.type) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        if (!input.name.TryAssign(name) || !inputs.TryPushBack(Move(input))) {
            return Read::Failure(ErrorCode::OutOfMemory);
        }
    }

    Array<SoundGraphValueOutput>& valueOutputs = SoundGraphProgramAccess::ValueOutputs(program);
    if (!valueOutputs.TryReserve(valueOutputCount)) {
        return Read::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < valueOutputCount; ++index) {
        SoundGraphValueOutput output(allocator);
        StringView name;
        if (!ReadProgramText(reader, name)) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        const uint8 type = reader.ReadU8();
        output.slot = reader.ReadU32LE();
        if (reader.Failed() || type >= SoundPinTypeCount ||
            static_cast<SoundPinType>(type) == SoundPinType::Audio || output.slot >= slotCount ||
            slots[output.slot].type != static_cast<SoundPinType>(type)) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        output.type = static_cast<SoundPinType>(type);
        if (!output.name.TryAssign(name) || !valueOutputs.TryPushBack(Move(output))) {
            return Read::Failure(ErrorCode::OutOfMemory);
        }
    }

    Array<SoundGraphAddress>& addresses = SoundGraphProgramAccess::Addresses(program);
    if (!addresses.TryReserve(addressCount)) {
        return Read::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < addressCount; ++index) {
        SoundGraphAddress address(allocator);
        StringView name;
        if (!ReadProgramText(reader, name)) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        const uint8 type = reader.ReadU8();
        if (reader.Failed() || name.IsEmpty() || type >= SoundPinTypeCount ||
            !IsTransmitType(static_cast<SoundPinType>(type))) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        address.type = static_cast<SoundPinType>(type);
        if (!address.name.TryAssign(name) || !addresses.TryPushBack(Move(address))) {
            return Read::Failure(ErrorCode::OutOfMemory);
        }
    }

    Array<String>& beatClocks = SoundGraphProgramAccess::BeatClocks(program);
    if (!beatClocks.TryReserve(beatClockCount)) {
        return Read::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < beatClockCount; ++index) {
        StringView name;
        if (!ReadProgramText(reader, name) || name.IsEmpty()) {
            return Read::Failure(ErrorCode::CorruptData);
        }

        String clock(allocator);
        if (!clock.TryAssign(name) || !beatClocks.TryPushBack(Move(clock))) {
            return Read::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (uint32 channel = 0; channel < audio::ChannelCount(layout); ++channel) {
        if (outputs[channel] >= slotCount || slots[outputs[channel]].type != SoundPinType::Audio) {
            return Read::Failure(ErrorCode::CorruptData);
        }
    }

    if ((finished != NoSoundSlot &&
         (finished >= slotCount || slots[finished].type != SoundPinType::Trigger)) ||
        !reader.AtEnd()) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    SoundGraphProgramAccess::SetModulationSlots(program, modulatorSlots, parameterSlots,
                                                signalBusSlots);
    SoundGraphProgramAccess::SetShape(program, layout, outputs, finished,
                                      static_cast<usize>(arenaBytes));
    return Read::Success(SharedPtr<const SoundGraphProgram>(Move(made.Value())));
}

} // namespace rocks::soundgraph
