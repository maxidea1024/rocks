#include <SoundGraph/SoundGraphProgramFormat.h>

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

    static Array<SoundGraphConstant>& Constants(SoundGraphProgram& program) noexcept {
        return program.constants_;
    }

    static Array<SoundGraphInput>& Inputs(SoundGraphProgram& program) noexcept {
        return program.inputs_;
    }

    static Array<SoundGraphClip>& Clips(SoundGraphProgram& program) noexcept {
        return program.clips_;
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

bool IsProgramValueType(SoundPinType type) noexcept {
    return type == SoundPinType::Float || type == SoundPinType::Int || type == SoundPinType::Bool ||
           type == SoundPinType::Time || type == SoundPinType::Clip;
}

uint32 ProgramClipIndex(const SoundGraphProgram& program, const SoundGraphClip* clip) noexcept {
    const Span<const SoundGraphClip> clips = program.Clips();
    for (usize index = 0; index < clips.Size(); ++index) {
        if (&clips[index] == clip) {
            return static_cast<uint32>(index);
        }
    }

    return NoProgramClip;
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
    default:
        break;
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
    case SoundPinType::Clip: {
        const uint32 index = reader.ReadU32LE();
        Array<SoundGraphClip>& clips = SoundGraphProgramAccess::Clips(program);
        if (index != NoProgramClip && index >= clips.Size()) {
            return false;
        }

        value.clipValue = index == NoProgramClip ? nullptr : &clips[index];
        break;
    }
    default:
        break;
    }

    return !reader.Failed();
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
    writer.WriteU32LE(program.FinishedSlot());
    for (uint32 channel = 0; channel < program.OutputChannels(); ++channel) {
        writer.WriteU32LE(program.OutputSlot(channel));
    }

    writer.WriteU64LE(program.ArenaBytes());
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

    return writer.Status();
}

Result<SharedPtr<const SoundGraphProgram>>
ReadSoundGraphProgram(Span<const uint8> bytes, Span<const SharedPtr<const SoundPcm>> clips,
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
    const uint32 finished = reader.ReadU32LE();
    if (reader.Failed() || format > LastProgramLayout || nodeCount > MaxSoundGraphNodes ||
        inputCount > MaxSoundGraphInputs || inputCount < SoundGraphBuiltinInputs ||
        pinCount > nodeCount * 2 * MaxSoundNodePins || slotCount > pinCount + inputCount + 2) {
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
        if (!clips[index]) {
            return Read::Failure(ErrorCode::InvalidArgument);
        }

        programClips[index] = SoundGraphClip{clips[index]};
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

    SoundGraphProgramAccess::SetShape(program, layout, outputs, finished,
                                      static_cast<usize>(arenaBytes));
    return Read::Success(SharedPtr<const SoundGraphProgram>(Move(made.Value())));
}

} // namespace rocks::soundgraph
