#include <Base/NumericLimits.h>
#include <ControlRig/RigProgramFile.h>
#include <ControlRig/RigProgramLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>

namespace rocks {

namespace {

// 'RRGP'다.
constexpr uint32 ProgramMagic = 0x50475252;

// 이름과 노드의 키의 길이 상한(byte)이다. 이름 pool의 상한보다 작지 않다.
constexpr uint32 MaxTextBytes = 4096;

// 항목 하나가 적어도 차지하는 byte다. 개수가 남은 byte보다 많은지 할당하기 전에 본다.
constexpr usize NodeTypeBytes = 8;
constexpr usize NameBytes = 4;
constexpr usize ConstantBytes = 10;
constexpr usize WorkBytes = 2;
constexpr usize VariableBytes = 11;
constexpr usize NodeBytes = 9;
constexpr usize CopyBytes = 10;
constexpr usize JumpBytes = 8;
constexpr usize LoopBytes = 16;
constexpr usize InstructionBytes = 16;
constexpr usize EventBytes = 9;

using Limits = RigProgramLimits;

class ProgramWriter {
public:
    ProgramWriter(const RigProgramTables& tables, NamePool& names, Array<uint8>& out) noexcept
        : tables_(tables), names_(names), writer_(out), types_(out.GetAllocator()),
          typeNodes_(out.GetAllocator()) {
    }

    Result<void> Write() noexcept {
        if (auto found = FindNodeTypes(); !found) {
            return found;
        }

        writer_.WriteU32LE(ProgramMagic);
        writer_.WriteU32LE(RigProgramFormatVersion);
        WriteNodeTypes();
        WriteValues();
        WriteNodes();
        WriteFlow();
        return error_ == ErrorCode::None ? writer_.Status() : Result<void>::Failure(error_);
    }

private:
    void Fail(ErrorCode error) noexcept {
        error_ = error_ == ErrorCode::None ? error : error_;
    }

    template <typename T>
    void WriteCount(Span<const T> table, uint32 limit) noexcept {
        if (table.Size() > limit) {
            Fail(ErrorCode::CapacityExceeded);
        }

        writer_.WriteU32LE(static_cast<uint32>(table.Size()));
    }

    void WriteBytes(Span<const uint8> bytes) noexcept {
        if (bytes.Size() > NumericLimits<uint32>::Max()) {
            Fail(ErrorCode::CapacityExceeded);
            return;
        }

        writer_.WriteU32LE(static_cast<uint32>(bytes.Size()));
        writer_.WriteBytes(bytes);
    }

    void WriteText(StringView text) noexcept {
        if (text.ByteCount() > MaxTextBytes) {
            Fail(ErrorCode::CapacityExceeded);
        }

        WriteBytes(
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

    template <typename Enum>
    void WriteEnum(Enum value) noexcept {
        writer_.WriteU8(static_cast<uint8>(value));
    }

    void WriteType(RigValueType type, bool isArray) noexcept {
        WriteEnum(type);
        writer_.WriteU8(isArray ? 1 : 0);
    }

    // 키와 버전이 같은 노드는 종류를 한 번만 적는다.
    Result<void> FindNodeTypes() noexcept {
        for (uint32 node = 0; node < tables_.nodes.Size(); ++node) {
            const StringView key = tables_.nodes[node].key;
            const uint32* const found = types_.Find(key);
            if (found != nullptr) {
                if (tables_.nodes[typeNodes_[*found]].version != tables_.nodes[node].version) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                continue;
            }

            auto inserted = types_.Insert(key, static_cast<uint32>(typeNodes_.Size()));
            if (!inserted) {
                return Result<void>::Failure(inserted.Error());
            }

            if (auto added = typeNodes_.TryPushBack(node); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    void WriteNodeTypes() noexcept {
        WriteCount(Span<const uint32>(typeNodes_.View()), Limits::Nodes);
        for (const uint32 node : typeNodes_) {
            WriteText(tables_.nodes[node].key);
            writer_.WriteU32LE(tables_.nodes[node].version);
        }
    }

    void WriteValues() noexcept {
        WriteCount(tables_.names, Limits::Names);
        for (const Name name : tables_.names) {
            WriteName(name);
        }

        WriteCount(tables_.numbers, Limits::Numbers);
        for (const double number : tables_.numbers) {
            writer_.WriteF64LE(number);
        }

        WriteCount(tables_.constants, Limits::Constants);
        for (const RigProgramConstant& constant : tables_.constants) {
            WriteType(constant.type, constant.isArray);
            writer_.WriteU32LE(constant.count);
            writer_.WriteU32LE(constant.firstNumber);
        }

        WriteCount(tables_.works, Limits::Works);
        for (const RigProgramWork& work : tables_.works) {
            WriteType(work.type, work.isArray);
        }

        WriteCount(tables_.variables, Limits::Variables);
        for (const RigProgramVariable& variable : tables_.variables) {
            WriteName(variable.name);
            WriteType(variable.type, variable.isArray);
            writer_.WriteU8(variable.isPublic ? 1 : 0);
            writer_.WriteU32LE(variable.initial);
        }
    }

    void WriteNodes() noexcept {
        WriteCount(tables_.nodes, Limits::Nodes);
        for (const RigProgramNode& node : tables_.nodes) {
            writer_.WriteU32LE(*types_.Find(node.key));
            WriteEnum(node.anyType);
            WriteBytes(node.properties);
        }

        WriteCount(tables_.operands, Limits::Operands);
        for (const RigOperand operand : tables_.operands) {
            writer_.WriteU32LE(operand.bits);
        }

        WriteCount(tables_.copies, Limits::Copies);
        for (const RigProgramCopy& copy : tables_.copies) {
            writer_.WriteU32LE(copy.source.bits);
            writer_.WriteU32LE(copy.target.bits);
            WriteEnum(copy.sourceComponent);
            WriteEnum(copy.targetComponent);
        }
    }

    void WriteFlow() noexcept {
        WriteCount(tables_.jumps, Limits::Jumps);
        for (const RigProgramJump& jump : tables_.jumps) {
            writer_.WriteU32LE(static_cast<uint32>(jump.value));
            writer_.WriteU32LE(jump.target);
        }

        WriteCount(tables_.loops, Limits::Loops);
        for (const RigProgramLoop& loop : tables_.loops) {
            writer_.WriteU32LE(loop.source.bits);
            writer_.WriteU32LE(loop.index.bits);
            writer_.WriteU32LE(loop.ratio.bits);
            writer_.WriteU32LE(loop.element.bits);
        }

        WriteCount(tables_.instructions, Limits::Instructions);
        for (const RigInstruction& instruction : tables_.instructions) {
            writer_.WriteU32LE(static_cast<uint32>(instruction.opcode));
            writer_.WriteU32LE(instruction.first);
            writer_.WriteU32LE(instruction.second);
            writer_.WriteU32LE(instruction.third);
        }

        WriteCount(tables_.events, Limits::Events);
        for (const RigProgramEvent& event : tables_.events) {
            WriteEnum(event.event);
            WriteName(event.name);
            writer_.WriteU32LE(event.firstInstruction);
        }
    }

    const RigProgramTables& tables_;
    NamePool& names_;
    ByteWriter writer_;
    HashMap<StringView, uint32> types_;
    // 종류마다 그것을 쓰는 첫 노드다.
    Array<uint32> typeNodes_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace

class RigProgramFileReader {
public:
    RigProgramFileReader(Span<const uint8> bytes, NamePool& names, RigProgramFile& out) noexcept
        : reader_(bytes), names_(names), out_(out), types_(out.nodes_.GetAllocator()) {
    }

    Result<void> Read() noexcept {
        if (reader_.ReadU32LE() != ProgramMagic || reader_.Failed()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const uint32 version = reader_.ReadU32LE();
        if (!reader_.Failed() && version != RigProgramFormatVersion) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        ReadNodeTypes();
        ReadValues();
        ReadNodes();
        ReadFlow();
        if (error_ == ErrorCode::None && !reader_.AtEnd()) {
            Fail(ErrorCode::CorruptData);
        }

        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

private:
    struct NodeType {
        StringView key;
        uint32 version = 0;
    };

    void Fail(ErrorCode error) noexcept {
        error_ = error_ == ErrorCode::None ? error : error_;
        reader_.MarkFailed();
    }

    // 개수를 읽고 항목마다 read를 불러 table에 더한다. 개수가 상한이나 남은 byte를 넘으면 실패다.
    template <typename T, typename ReadItem>
    void ReadTable(Array<T>& table, uint32 limit, usize itemBytes, ReadItem&& read) noexcept {
        const uint32 count = reader_.ReadU32LE();
        if (reader_.Failed() || count > limit || count > reader_.Remaining() / itemBytes) {
            Fail(ErrorCode::CorruptData);
            return;
        }

        if (auto reserved = table.TryReserve(count); !reserved) {
            Fail(reserved.Error());
            return;
        }

        for (uint32 index = 0; index < count; ++index) {
            const T item = read();
            if (reader_.Failed()) {
                Fail(ErrorCode::CorruptData);
                return;
            }

            (void)table.TryPushBack(item);
        }
    }

    Span<const uint8> ReadBytes() noexcept {
        const uint32 size = reader_.ReadU32LE();
        return reader_.Take(size);
    }

    StringView ReadText() noexcept {
        const Span<const uint8> bytes = ReadBytes();
        const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
        if (reader_.Failed() || bytes.Size() > MaxTextBytes || !text.IsValidUtf8()) {
            Fail(ErrorCode::CorruptData);
            return StringView();
        }

        return text;
    }

    Name ReadName() noexcept {
        const StringView text = ReadText();
        if (text.IsEmpty()) {
            return Name();
        }

        auto name = names_.TryIntern(text);
        if (!name) {
            // 이름 규칙에 맞지 않는 글자는 파일의 잘못이다.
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
            return Enum();
        }

        return static_cast<Enum>(value);
    }

    bool ReadBool() noexcept {
        const uint8 value = reader_.ReadU8();
        if (value > 1) {
            Fail(ErrorCode::CorruptData);
        }

        return value == 1;
    }

    RigValueType ReadType() noexcept {
        return ReadEnum<RigValueType>(RigValueTypeCount);
    }

    RigOperand ReadOperand() noexcept {
        return RigOperand{reader_.ReadU32LE()};
    }

    void ReadNodeTypes() noexcept {
        ReadTable(types_, Limits::Nodes, NodeTypeBytes, [this]() noexcept {
            NodeType type;
            type.key = ReadText();
            type.version = reader_.ReadU32LE();
            return type;
        });
    }

    void ReadValues() noexcept {
        ReadTable(out_.names_, Limits::Names, NameBytes, [this]() noexcept { return ReadName(); });
        ReadTable(out_.numbers_, Limits::Numbers, sizeof(double),
                  [this]() noexcept { return reader_.ReadF64LE(); });
        ReadTable(out_.constants_, Limits::Constants, ConstantBytes, [this]() noexcept {
            RigProgramConstant constant;
            constant.type = ReadType();
            constant.isArray = ReadBool();
            constant.count = reader_.ReadU32LE();
            constant.firstNumber = reader_.ReadU32LE();
            return constant;
        });
        ReadTable(out_.works_, Limits::Works, WorkBytes, [this]() noexcept {
            RigProgramWork work;
            work.type = ReadType();
            work.isArray = ReadBool();
            return work;
        });
        ReadTable(out_.variables_, Limits::Variables, VariableBytes, [this]() noexcept {
            RigProgramVariable variable;
            variable.name = ReadName();
            variable.type = ReadType();
            variable.isArray = ReadBool();
            variable.isPublic = ReadBool();
            variable.initial = reader_.ReadU32LE();
            return variable;
        });
    }

    void ReadNodes() noexcept {
        ReadTable(out_.nodes_, Limits::Nodes, NodeBytes, [this]() noexcept {
            RigProgramNode node;
            const uint32 type = reader_.ReadU32LE();
            if (type < types_.Size()) {
                node.key = types_[type].key;
                node.version = types_[type].version;
            } else {
                Fail(ErrorCode::CorruptData);
            }

            node.anyType = ReadType();
            node.properties = ReadBytes();
            return node;
        });
        ReadTable(out_.operands_, Limits::Operands, sizeof(uint32),
                  [this]() noexcept { return ReadOperand(); });
        ReadTable(out_.copies_, Limits::Copies, CopyBytes, [this]() noexcept {
            RigProgramCopy copy;
            copy.source = ReadOperand();
            copy.target = ReadOperand();
            copy.sourceComponent = ReadEnum<RigValueComponent>(RigValueComponentCount);
            copy.targetComponent = ReadEnum<RigValueComponent>(RigValueComponentCount);
            return copy;
        });
    }

    void ReadFlow() noexcept {
        ReadTable(out_.jumps_, Limits::Jumps, JumpBytes, [this]() noexcept {
            RigProgramJump jump;
            jump.value = static_cast<int32>(reader_.ReadU32LE());
            jump.target = reader_.ReadU32LE();
            return jump;
        });
        ReadTable(out_.loops_, Limits::Loops, LoopBytes, [this]() noexcept {
            RigProgramLoop loop;
            loop.source = ReadOperand();
            loop.index = ReadOperand();
            loop.ratio = ReadOperand();
            loop.element = ReadOperand();
            return loop;
        });
        ReadTable(out_.instructions_, Limits::Instructions, InstructionBytes, [this]() noexcept {
            RigInstruction instruction;
            const uint32 opcode = reader_.ReadU32LE();
            if (opcode < RigOpcodeCount) {
                instruction.opcode = static_cast<RigOpcode>(opcode);
            } else {
                Fail(ErrorCode::CorruptData);
            }

            instruction.first = reader_.ReadU32LE();
            instruction.second = reader_.ReadU32LE();
            instruction.third = reader_.ReadU32LE();
            return instruction;
        });
        ReadTable(out_.events_, Limits::Events, EventBytes, [this]() noexcept {
            RigProgramEvent event;
            event.event = ReadEnum<RigEvent>(RigEventCount);
            event.name = ReadName();
            event.firstInstruction = reader_.ReadU32LE();
            return event;
        });
    }

    ByteReader reader_;
    NamePool& names_;
    RigProgramFile& out_;
    Array<NodeType> types_;
    ErrorCode error_ = ErrorCode::None;
};

Result<void> WriteRigProgram(const RigProgramTables& tables, NamePool& names,
                             Array<uint8>& out) noexcept {
    out.Clear();
    return ProgramWriter(tables, names, out).Write();
}

RigProgramFile::RigProgramFile(Allocator& allocator) noexcept
    : instructions_(allocator), operands_(allocator), constants_(allocator), numbers_(allocator),
      names_(allocator), works_(allocator), variables_(allocator), nodes_(allocator),
      copies_(allocator), jumps_(allocator), loops_(allocator), events_(allocator) {
}

Result<void> RigProgramFile::Read(Span<const uint8> bytes, NamePool& names) noexcept {
    Clear();
    auto read = RigProgramFileReader(bytes, names, *this).Read();
    if (!read) {
        Clear();
    }

    return read;
}

RigProgramTables RigProgramFile::Tables() const noexcept {
    RigProgramTables tables;
    tables.instructions = instructions_.View();
    tables.operands = operands_.View();
    tables.constants = constants_.View();
    tables.numbers = numbers_.View();
    tables.names = names_.View();
    tables.works = works_.View();
    tables.variables = variables_.View();
    tables.nodes = nodes_.View();
    tables.copies = copies_.View();
    tables.jumps = jumps_.View();
    tables.loops = loops_.View();
    tables.events = events_.View();
    return tables;
}

void RigProgramFile::Clear() noexcept {
    instructions_.Clear();
    operands_.Clear();
    constants_.Clear();
    numbers_.Clear();
    names_.Clear();
    works_.Clear();
    variables_.Clear();
    nodes_.Clear();
    copies_.Clear();
    jumps_.Clear();
    loops_.Clear();
    events_.Clear();
}

Result<SharedPtr<const RigProgram>> LoadRigProgram(Span<const uint8> bytes,
                                                   const RigNodeRegistry& registry, NamePool& names,
                                                   Allocator& allocator) noexcept {
    using Loaded = Result<SharedPtr<const RigProgram>>;
    RigProgramFile file(allocator);
    if (auto read = file.Read(bytes, names); !read) {
        return Loaded::Failure(read.Error());
    }

    auto program = SharedPtr<RigProgram>::TryMake(allocator, allocator);
    if (!program) {
        return Loaded::Failure(program.Error());
    }

    auto linked = program.Value()->Link(file.Tables(), registry, names);
    return linked ? Loaded::Success(Move(program.Value())) : Loaded::Failure(linked.Error());
}

} // namespace rocks
