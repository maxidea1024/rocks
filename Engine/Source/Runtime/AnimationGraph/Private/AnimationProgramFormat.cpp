#include <AnimationGraph/AnimationProgramFormat.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <Core/Encoding/ByteReader.h>
#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteWriter.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace {

// 'RAGP'다.
constexpr uint32 ProgramMagic = 0x50474152;
constexpr usize GuidBytes = 16;

// 원소 하나가 적어도 차지하는 byte다. 개수가 남은 byte보다 많은지 할당하기 전에 본다.
constexpr usize MinNodeTypeBytes = 8;
constexpr usize MinReferenceBytes = 1 + GuidBytes;
constexpr usize MinParameterBytes = 6;
constexpr usize MinConstantBytes = 2;
constexpr usize MinCommandBytes = 12;
constexpr usize MinPoseBytes = 29;
constexpr usize MinMachineBytes = 16;
constexpr usize MinStateBytes = 24;
constexpr usize MinTransitionBytes = 28;

class ProgramWriter {
public:
    ProgramWriter(const AnimationProgramTables& tables, NamePool& names, Array<uint8>& out) noexcept
        : tables_(tables), names_(names), writer_(out) {
    }

    Result<void> Write() noexcept {
        writer_.WriteU32LE(ProgramMagic);
        writer_.WriteU32LE(AnimationProgramFormatVersion);
        WriteCount(tables_.nodeTypes.Size());
        for (const AnimationProgramNodeType& type : tables_.nodeTypes) {
            WriteText(type.key);
            writer_.WriteU32LE(type.version);
        }

        WriteCount(tables_.references.Size());
        for (const AnimationReference& reference : tables_.references) {
            writer_.WriteU8(static_cast<uint8>(reference.kind));
            writer_.WriteU64LE(reference.asset.high);
            writer_.WriteU64LE(reference.asset.low);
        }

        WriteCount(tables_.parameters.Size());
        for (const AnimationProgramParameter& parameter : tables_.parameters) {
            WriteName(parameter.name);
            WriteValue(parameter.type, parameter.defaultValue);
        }

        WriteCount(tables_.constants.Size());
        for (const AnimationProgramConstant& constant : tables_.constants) {
            WriteValue(constant.type, constant.value);
        }

        WriteCount(tables_.commands.Size());
        for (const AnimationProgramCommand& command : tables_.commands) {
            writer_.WriteU32LE(command.nodeType);
            WriteRefs(command.inputs);
            WriteProperties(command.properties);
        }

        WriteCount(tables_.requiredCommands.Size());
        for (const uint32 command : tables_.requiredCommands) {
            writer_.WriteU32LE(command);
        }

        WriteCount(tables_.poses.Size());
        for (const AnimationProgramPose& pose : tables_.poses) {
            WritePose(pose);
        }

        WriteCount(tables_.machines.Size());
        for (const AnimationProgramMachine& machine : tables_.machines) {
            WriteMachine(machine);
        }

        return error_ == ErrorCode::None ? writer_.Status() : Result<void>::Failure(error_);
    }

private:
    void Fail(ErrorCode error) noexcept {
        error_ = error_ == ErrorCode::None ? error : error_;
    }

    // 표 하나의 범위를 꺼낸다. 벗어나면 실패를 적고 빈 Span이다.
    template <typename T>
    Span<const T> Slice(const Array<T>& table, AnimationProgramRange range) noexcept {
        if (range.count > table.Size() || range.first > table.Size() - range.count) {
            Fail(ErrorCode::InvalidArgument);
            return Span<const T>();
        }

        return Span<const T>(table.Data() + range.first, range.count);
    }

    void WriteCount(usize count) noexcept {
        if (count > AnimationMaxRequiredCommands) {
            Fail(ErrorCode::InvalidArgument);
        }

        writer_.WriteU32LE(static_cast<uint32>(count));
    }

    void WriteText(StringView text) noexcept {
        if (text.ByteCount() > AnimationMaxNameBytes) {
            Fail(ErrorCode::InvalidArgument);
            return;
        }

        writer_.WriteU32LE(static_cast<uint32>(text.ByteCount()));
        writer_.WriteBytes(
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    }

    void WriteName(Name name) noexcept {
        if (name.IsNone()) {
            WriteText(StringView());
            return;
        }

        auto lease = names_.Acquire(name);
        if (!lease) {
            Fail(lease.Error());
            return;
        }

        WriteText(lease.Value().View());
    }

    void WriteValue(AnimationValueType type, const AnimationGraphValue& value) noexcept {
        writer_.WriteU8(static_cast<uint8>(type));
        switch (type) {
        case AnimationValueType::Bool:
            writer_.WriteU8(value.boolValue ? 1 : 0);
            return;
        case AnimationValueType::Int:
            writer_.WriteU32LE(static_cast<uint32>(value.intValue));
            return;
        case AnimationValueType::Float:
        case AnimationValueType::Vec2:
        case AnimationValueType::Vec3: {
            const float components[] = {value.x, value.y, value.z};
            for (uint32 index = 0; index < AnimationValueComponentCount(type); ++index) {
                writer_.WriteF32LE(components[index]);
            }

            return;
        }
        case AnimationValueType::Name:
            WriteName(value.name);
            return;
        }
    }

    void WriteRefs(AnimationProgramRange range) noexcept {
        writer_.WriteU32LE(range.count);
        for (const AnimationValueRef ref : Slice(tables_.valueInputs, range)) {
            writer_.WriteU32LE(ref.bits);
        }
    }

    void WriteProperties(AnimationProgramRange range) noexcept {
        writer_.WriteU32LE(range.count);
        writer_.WriteBytes(Slice(tables_.properties, range));
    }

    void WritePose(const AnimationProgramPose& pose) noexcept {
        writer_.WriteU32LE(pose.nodeType);
        writer_.WriteU32LE(pose.poses.count);
        for (const uint32 input : Slice(tables_.poseInputs, pose.poses)) {
            writer_.WriteU32LE(input);
        }

        WriteRefs(pose.inputs);
        writer_.WriteU32LE(pose.required.first);
        writer_.WriteU32LE(pose.required.count);
        writer_.WriteU8(static_cast<uint8>(pose.space));
        writer_.WriteU32LE(pose.transition);
        WriteProperties(pose.properties);
    }

    void WriteCondition(const AnimationProgramCondition& condition) noexcept {
        writer_.WriteU32LE(condition.value.bits);
        writer_.WriteU32LE(condition.required.first);
        writer_.WriteU32LE(condition.required.count);
    }

    void WriteMachine(const AnimationProgramMachine& machine) noexcept {
        writer_.WriteU32LE(machine.pose);
        writer_.WriteU32LE(machine.entry);
        writer_.WriteU32LE(machine.states.count);
        for (const AnimationProgramState& state : Slice(tables_.states, machine.states)) {
            writer_.WriteU32LE(state.nodeType);
            WriteCondition(state.condition);
            writer_.WriteU32LE(state.outgoing.count);
            for (const uint32 transition : Slice(tables_.outgoing, state.outgoing)) {
                writer_.WriteU32LE(transition);
            }

            WriteProperties(state.properties);
        }

        writer_.WriteU32LE(machine.transitions.count);
        for (const AnimationProgramTransition& transition :
             Slice(tables_.transitions, machine.transitions)) {
            writer_.WriteU32LE(transition.nodeType);
            writer_.WriteU32LE(transition.target);
            WriteCondition(transition.condition);
            writer_.WriteU32LE(transition.input);
            WriteProperties(transition.properties);
        }
    }

    const AnimationProgramTables& tables_;
    NamePool& names_;
    ByteWriter writer_;
    ErrorCode error_ = ErrorCode::None;
};

class ProgramReader {
public:
    ProgramReader(Span<const uint8> bytes, NamePool& names, AnimationProgramTables& out) noexcept
        : reader_(bytes), names_(names), out_(out) {
    }

    Result<void> Read() noexcept {
        if (reader_.ReadU32LE() != ProgramMagic || reader_.Failed()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const uint32 version = reader_.ReadU32LE();
        if (!reader_.Failed() && version != AnimationProgramFormatVersion) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        ReadNodeTypes();
        ReadReferences();
        ReadParameters();
        ReadConstants();
        ReadCommands();
        ReadRequired();
        ReadPoses();
        ReadMachines();
        if (error_ == ErrorCode::None && !reader_.AtEnd()) {
            Fail(ErrorCode::CorruptData);
        }

        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

private:
    void Fail(ErrorCode error) noexcept {
        error_ = error_ == ErrorCode::None ? error : error_;
        reader_.MarkFailed();
    }

    bool Ok() noexcept {
        if (reader_.Failed()) {
            Fail(ErrorCode::CorruptData);
        }

        return error_ == ErrorCode::None;
    }

    // 원소 수를 읽는다. 상한이나 남은 byte를 넘으면 실패를 적고 0이다.
    uint32 ReadCount(uint32 limit, usize elementBytes) noexcept {
        const uint32 count = reader_.ReadU32LE();
        if (reader_.Failed() || count > limit || count > reader_.Remaining() / elementBytes) {
            Fail(ErrorCode::CorruptData);
            return 0;
        }

        return count;
    }

    template <typename T>
    void Push(Array<T>& table, const T& value) noexcept {
        if (!Ok()) {
            return;
        }

        if (auto added = table.TryPushBack(value); !added) {
            Fail(added.Error());
        }
    }

    StringView ReadText() noexcept {
        const uint32 size = reader_.ReadU32LE();
        if (size > AnimationMaxNameBytes) {
            Fail(ErrorCode::CorruptData);
            return StringView();
        }

        const Span<const uint8> bytes = reader_.Take(size);
        const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
        if (!Ok() || !text.IsValidUtf8()) {
            Fail(ErrorCode::CorruptData);
            return StringView();
        }

        return text;
    }

    Name ReadName() noexcept {
        const StringView text = ReadText();
        if (!Ok() || text.IsEmpty()) {
            return Name();
        }

        auto name = names_.TryIntern(text);
        if (!name) {
            // 글자는 이미 봤으므로 이름 규칙에 맞지 않는 byte이거나 pool의 오류다.
            Fail(name.Error() == ErrorCode::InvalidArgument ? ErrorCode::CorruptData
                                                            : name.Error());
            return Name();
        }

        return name.Value();
    }

    template <typename Enum>
    Enum ReadEnum(uint32 count) noexcept {
        const uint8 value = reader_.ReadU8();
        if (value >= count) {
            Fail(ErrorCode::CorruptData);
            return static_cast<Enum>(0);
        }

        return static_cast<Enum>(value);
    }

    void ReadValue(AnimationValueType& type, AnimationGraphValue& value) noexcept {
        type = ReadEnum<AnimationValueType>(AnimationValueTypeCount);
        switch (type) {
        case AnimationValueType::Bool:
            value.boolValue = ReadEnum<uint8>(2) != 0;
            return;
        case AnimationValueType::Int:
            value.intValue = static_cast<int32>(reader_.ReadU32LE());
            return;
        case AnimationValueType::Float:
        case AnimationValueType::Vec2:
        case AnimationValueType::Vec3: {
            float* const components[] = {&value.x, &value.y, &value.z};
            for (uint32 index = 0; index < AnimationValueComponentCount(type); ++index) {
                *components[index] = reader_.ReadF32LE();
                if (!platform::PlatformMath::IsFinite(*components[index])) {
                    Fail(ErrorCode::CorruptData);
                }
            }

            return;
        }
        case AnimationValueType::Name:
            value.name = ReadName();
            return;
        }
    }

    void ReadNodeTypes() noexcept {
        const uint32 count = ReadCount(AnimationMaxNodes, MinNodeTypeBytes);
        for (uint32 index = 0; index < count && Ok(); ++index) {
            AnimationProgramNodeType type;
            type.key = ReadText();
            type.version = reader_.ReadU32LE();
            Push(out_.nodeTypes, type);
        }
    }

    void ReadReferences() noexcept {
        const uint32 count = ReadCount(AnimationMaxNodes, MinReferenceBytes);
        for (uint32 index = 0; index < count && Ok(); ++index) {
            AnimationReference reference;
            reference.kind = ReadEnum<AnimationReferenceKind>(AnimationReferenceKindCount);
            reference.asset.high = reader_.ReadU64LE();
            reference.asset.low = reader_.ReadU64LE();
            Push(out_.references, reference);
        }
    }

    void ReadParameters() noexcept {
        const uint32 count = ReadCount(AnimationMaxParameters, MinParameterBytes);
        for (uint32 index = 0; index < count && Ok(); ++index) {
            AnimationProgramParameter parameter;
            parameter.name = ReadName();
            ReadValue(parameter.type, parameter.defaultValue);
            Push(out_.parameters, parameter);
        }
    }

    void ReadConstants() noexcept {
        const uint32 count = ReadCount(AnimationMaxNodes, MinConstantBytes);
        for (uint32 index = 0; index < count && Ok(); ++index) {
            AnimationProgramConstant constant;
            ReadValue(constant.type, constant.value);
            Push(out_.constants, constant);
        }
    }

    AnimationProgramRange ReadRefs() noexcept {
        AnimationProgramRange range;
        range.first = static_cast<uint32>(out_.valueInputs.Size());
        const uint32 count = ReadCount(AnimationMaxNodes, sizeof(uint32));
        for (uint32 index = 0; index < count && Ok(); ++index) {
            Push(out_.valueInputs, AnimationValueRef{reader_.ReadU32LE()});
        }

        range.count = count;
        return range;
    }

    AnimationProgramRange ReadProperties() noexcept {
        AnimationProgramRange range;
        range.first = static_cast<uint32>(out_.properties.Size());
        const uint32 count = ReadCount(NumericLimits<int32>::Max(), 1);
        const Span<const uint8> bytes = reader_.Take(count);
        if (!Ok()) {
            return AnimationProgramRange();
        }

        if (auto copied = out_.properties.TryAppend(bytes); !copied) {
            Fail(copied.Error());
            return AnimationProgramRange();
        }

        range.count = count;
        return range;
    }

    void ReadCommands() noexcept {
        const uint32 count = ReadCount(AnimationMaxNodes, MinCommandBytes);
        for (uint32 index = 0; index < count && Ok(); ++index) {
            AnimationProgramCommand command;
            command.nodeType = reader_.ReadU32LE();
            command.inputs = ReadRefs();
            command.properties = ReadProperties();
            Push(out_.commands, command);
        }
    }

    void ReadRequired() noexcept {
        const uint32 count = ReadCount(AnimationMaxRequiredCommands, sizeof(uint32));
        for (uint32 index = 0; index < count && Ok(); ++index) {
            Push(out_.requiredCommands, reader_.ReadU32LE());
        }
    }

    void ReadPoses() noexcept {
        const uint32 count = ReadCount(AnimationMaxNodes, MinPoseBytes);
        for (uint32 index = 0; index < count && Ok(); ++index) {
            AnimationProgramPose pose;
            pose.nodeType = reader_.ReadU32LE();
            pose.poses.first = static_cast<uint32>(out_.poseInputs.Size());
            pose.poses.count = ReadCount(AnimationMaxNodes, sizeof(uint32));
            for (uint32 input = 0; input < pose.poses.count && Ok(); ++input) {
                Push(out_.poseInputs, reader_.ReadU32LE());
            }

            pose.inputs = ReadRefs();
            pose.required.first = reader_.ReadU32LE();
            pose.required.count = reader_.ReadU32LE();
            pose.space = ReadEnum<AnimationPoseSpace>(AnimationPoseSpaceCount);
            pose.transition = reader_.ReadU32LE();
            pose.properties = ReadProperties();
            Push(out_.poses, pose);
        }
    }

    AnimationProgramCondition ReadCondition() noexcept {
        AnimationProgramCondition condition;
        condition.value.bits = reader_.ReadU32LE();
        condition.required.first = reader_.ReadU32LE();
        condition.required.count = reader_.ReadU32LE();
        return condition;
    }

    AnimationProgramState ReadState() noexcept {
        AnimationProgramState state;
        state.nodeType = reader_.ReadU32LE();
        state.condition = ReadCondition();
        state.outgoing.first = static_cast<uint32>(out_.outgoing.Size());
        state.outgoing.count = ReadCount(AnimationMaxNodes, sizeof(uint32));
        for (uint32 index = 0; index < state.outgoing.count && Ok(); ++index) {
            Push(out_.outgoing, reader_.ReadU32LE());
        }

        state.properties = ReadProperties();
        return state;
    }

    AnimationProgramTransition ReadTransition() noexcept {
        AnimationProgramTransition transition;
        transition.nodeType = reader_.ReadU32LE();
        transition.target = reader_.ReadU32LE();
        transition.condition = ReadCondition();
        transition.input = reader_.ReadU32LE();
        transition.properties = ReadProperties();
        return transition;
    }

    void ReadMachines() noexcept {
        const uint32 count = ReadCount(AnimationMaxNodes, MinMachineBytes);
        for (uint32 index = 0; index < count && Ok(); ++index) {
            AnimationProgramMachine machine;
            machine.pose = reader_.ReadU32LE();
            machine.entry = reader_.ReadU32LE();
            machine.states.first = static_cast<uint32>(out_.states.Size());
            machine.states.count = ReadCount(AnimationMaxNodes, MinStateBytes);
            for (uint32 state = 0; state < machine.states.count && Ok(); ++state) {
                Push(out_.states, ReadState());
            }

            machine.transitions.first = static_cast<uint32>(out_.transitions.Size());
            machine.transitions.count = ReadCount(AnimationMaxNodes, MinTransitionBytes);
            for (uint32 transition = 0; transition < machine.transitions.count && Ok();
                 ++transition) {
                Push(out_.transitions, ReadTransition());
            }

            Push(out_.machines, machine);
        }
    }

    ByteReader reader_;
    NamePool& names_;
    AnimationProgramTables& out_;
    ErrorCode error_ = ErrorCode::None;
};

void ClearTables(AnimationProgramTables& tables) noexcept {
    tables.nodeTypes.Clear();
    tables.references.Clear();
    tables.parameters.Clear();
    tables.constants.Clear();
    tables.commands.Clear();
    tables.requiredCommands.Clear();
    tables.poses.Clear();
    tables.machines.Clear();
    tables.states.Clear();
    tables.transitions.Clear();
    tables.valueInputs.Clear();
    tables.poseInputs.Clear();
    tables.outgoing.Clear();
    tables.properties.Clear();
}

} // namespace

Result<void> WriteAnimationProgram(const AnimationProgramTables& tables, NamePool& names,
                                   Array<uint8>& out) noexcept {
    out.Clear();
    auto written = ProgramWriter(tables, names, out).Write();
    if (!written) {
        out.Clear();
    }

    return written;
}

Result<void> ReadAnimationProgramTables(Span<const uint8> bytes, NamePool& names,
                                        AnimationProgramTables& out) noexcept {
    ClearTables(out);
    auto read = ProgramReader(bytes, names, out).Read();
    if (!read) {
        ClearTables(out);
    }

    return read;
}

} // namespace rocks
