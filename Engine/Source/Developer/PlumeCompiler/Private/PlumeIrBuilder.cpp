#include <PlumeCompiler/PlumeIrBuilder.h>

#include <Base/NumericLimits.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <PlumeCompiler/PlumeIrSignature.h>

#include "PlumeCompilerAllocator.h"
#include "PlumeCompilerLog.h"

namespace rocks {

namespace {

constexpr uint32 IrBoolTrueBits = NumericLimits<uint32>::Max();
constexpr uint32 IrComponentKindCount = 3;

// 성분 형의 IR 값 형이다(float·half → Float, int32 → Int).
PlumeIrType IrComponentType(PlumeVmComponentKind kind) noexcept {
    return kind == PlumeVmComponentKind::Int32 ? PlumeIrType::Int : PlumeIrType::Float;
}

// (dataSet, 형, 성분, noAdvance, Bool 읽기) 열쇠다.
uint64 IrComponentKey(uint16 dataSet, PlumeVmComponentKind kind, uint16 component, bool noAdvance,
                      bool asBool = false) noexcept {
    return (static_cast<uint64>(dataSet) << 32) | (static_cast<uint64>(kind) << 24) |
           (static_cast<uint64>(asBool ? 1 : 0) << 17) |
           (static_cast<uint64>(noAdvance ? 1 : 0) << 16) | component;
}

// 공통식 hash다(종류·형·연산·immediate·피연산자 — 같은 명령은 같은 hash).
uint64 IrSharedHash(const PlumeIrInstruction& instruction,
                    Span<const PlumeIrValue> operands) noexcept {
    uint64 hash =
        HashCombine(static_cast<uint64>(instruction.kind), static_cast<uint64>(instruction.type));
    hash = HashCombine(hash, static_cast<uint64>(instruction.op));
    hash = HashCombine(hash, instruction.immediate);
    for (const PlumeIrValue operand : operands) {
        hash = HashCombine(hash, operand.index);
    }

    return hash;
}

// (여러 출력 명령 번호, 출력 번호) 열쇠다.
uint64 IrProjectionKey(uint32 multi, uint32 output) noexcept {
    return (static_cast<uint64>(multi) << 32) | output;
}

} // namespace

PlumeIrBuilder::PlumeIrBuilder() noexcept
    : inputs_(detail::PlumeCompilerAllocator()), outputs_(detail::PlumeCompilerAllocator()),
      projections_(detail::PlumeCompilerAllocator()), shared_(detail::PlumeCompilerAllocator()),
      sameHash_(detail::PlumeCompilerAllocator()),
      dataSetStates_(detail::PlumeCompilerAllocator()) {
}

bool PlumeIrBuilder::CheckName(StringView name, const char* emptyReason,
                               const char* longReason) noexcept {
    if (name.IsEmpty() || !name.IsValidUtf8()) {
        return Fail(ErrorCode::InvalidArgument, emptyReason);
    }

    if (name.ByteCount() > PlumeIrMaxNameBytes) {
        return Fail(ErrorCode::CapacityExceeded, longReason);
    }

    return true;
}

bool PlumeIrBuilder::Fail(ErrorCode error, const char* reason) noexcept {
    if (error_ == ErrorCode::None) {
        error_ = error;
        reason_ = reason;
        errorInstruction_ = static_cast<uint32>(script_.instructions_.Size());
    }

    return false;
}

bool PlumeIrBuilder::IsValueInstruction(PlumeIrValue value) const noexcept {
    if (!value.IsValid() || value.index >= script_.instructions_.Size()) {
        return false;
    }

    switch (script_.instructions_[value.index].kind) {
    case PlumeIrKind::Constant:
    case PlumeIrKind::Uniform:
    case PlumeIrKind::Compute:
    case PlumeIrKind::Input:
    case PlumeIrKind::ExecIndex:
    case PlumeIrKind::Project:
        return true;
    case PlumeIrKind::ExternalCall:
    case PlumeIrKind::AcquireId:
    case PlumeIrKind::AcquireIndex:
    case PlumeIrKind::Output:
    case PlumeIrKind::UpdateId:
    case PlumeIrKind::EnterStat:
    case PlumeIrKind::ExitStat:
        return false;
    }

    return false;
}

PlumeIrValue PlumeIrBuilder::Append(const PlumeIrInstruction& instruction,
                                    Span<const PlumeIrValue> operands) noexcept {
    if (error_ != ErrorCode::None) {
        return {};
    }

    PlumeIrInstruction stored = instruction;
    stored.firstOperand = static_cast<uint32>(script_.operands_.Size());
    stored.operandCount = static_cast<uint32>(operands.Size());
    if (!script_.operands_.TryAppend(operands) || !script_.instructions_.TryPushBack(stored)) {
        Fail(ErrorCode::OutOfMemory, "out of memory");
        return {};
    }

    return PlumeIrValue{static_cast<uint32>(script_.instructions_.Size() - 1)};
}

bool PlumeIrBuilder::SameInstruction(uint32 index, const PlumeIrInstruction& instruction,
                                     Span<const PlumeIrValue> operands) const noexcept {
    const PlumeIrInstruction& stored = script_.instructions_[index];
    if (stored.kind != instruction.kind || stored.type != instruction.type ||
        stored.op != instruction.op || stored.immediate != instruction.immediate ||
        stored.operandCount != operands.Size()) {
        return false;
    }

    const Span<const PlumeIrValue> storedOperands = script_.Operands(stored);
    for (usize operand = 0; operand < operands.Size(); ++operand) {
        if (storedOperands[operand].index != operands[operand].index) {
            return false;
        }
    }

    return true;
}

PlumeIrValue PlumeIrBuilder::AppendShared(const PlumeIrInstruction& instruction,
                                          Span<const PlumeIrValue> operands) noexcept {
    if (error_ != ErrorCode::None) {
        return {};
    }

    const uint64 hash = IrSharedHash(instruction, operands);
    const uint32* head = shared_.Find(hash);
    for (uint32 link = head != nullptr ? *head + 1 : 0; link != 0; link = sameHash_[link - 1]) {
        if (SameInstruction(link - 1, instruction, operands)) {
            return PlumeIrValue{link - 1};
        }
    }

    const PlumeIrValue value = Append(instruction, operands);
    if (!value.IsValid()) {
        return value;
    }

    // 같은 hash의 앞 명령을 잇고 이 명령을 머리로 둔다.
    const uint32 previous = head != nullptr ? *head + 1 : 0;
    if (!sameHash_.TryResize(value.index + 1) || !shared_.InsertOrAssign(hash, value.index)) {
        Fail(ErrorCode::OutOfMemory, "out of memory");
        return {};
    }

    sameHash_[value.index] = previous;
    return value;
}

bool PlumeIrBuilder::CheckComponent(uint16 dataSet, PlumeVmComponentKind kind, uint16 component,
                                    bool output) noexcept {
    if (dataSet >= script_.dataSets_.Size()) {
        return Fail(ErrorCode::InvalidArgument, "data set is not declared");
    }

    if (static_cast<uint32>(kind) >= IrComponentKindCount) {
        return Fail(ErrorCode::InvalidArgument, "component kind is not valid");
    }

    const PlumeVmDataSetLayout& layout = script_.dataSets_[dataSet];
    const uint16 count = output ? layout.outputs[static_cast<uint32>(kind)]
                                : layout.inputs[static_cast<uint32>(kind)];
    if (component >= count) {
        return Fail(ErrorCode::InvalidArgument, "component is outside the data set layout");
    }

    return true;
}

Result<void> PlumeIrBuilder::AppendName(StringView name, uint32& offset) noexcept {
    offset = static_cast<uint32>(script_.names_.Size());
    return script_.names_.TryAppend(Span<const char>(name.Data(), name.ByteCount()));
}

uint16 PlumeIrBuilder::AddDataSet(const PlumeVmDataSetLayout& layout) noexcept {
    const uint16 index = static_cast<uint16>(script_.dataSets_.Size());
    if (error_ != ErrorCode::None) {
        return index;
    }

    if (script_.dataSets_.Size() >= PlumeVmMaxDataSets) {
        Fail(ErrorCode::CapacityExceeded, "too many data sets");
        return index;
    }

    if (!script_.dataSets_.TryPushBack(layout) || !dataSetStates_.TryPushBack(DataSetState{})) {
        Fail(ErrorCode::OutOfMemory, "out of memory");
    }

    return index;
}

void PlumeIrBuilder::ExtendInputs(uint16 dataSet, PlumeVmComponentKind kind,
                                  uint16 count) noexcept {
    if (error_ != ErrorCode::None) {
        return;
    }

    if (dataSet >= script_.dataSets_.Size()) {
        Fail(ErrorCode::InvalidArgument, "data set is not declared");
        return;
    }

    if (static_cast<uint32>(kind) >= IrComponentKindCount) {
        Fail(ErrorCode::InvalidArgument, "component kind is not valid");
        return;
    }

    uint16& inputs = script_.dataSets_[dataSet].inputs[static_cast<uint32>(kind)];
    if (static_cast<uint32>(inputs) + count > NumericLimits<uint16>::Max()) {
        Fail(ErrorCode::CapacityExceeded, "too many data set inputs");
        return;
    }

    inputs = static_cast<uint16>(inputs + count);
}

uint32 PlumeIrBuilder::AddUniform(PlumeIrType type) noexcept {
    const uint32 index = static_cast<uint32>(script_.uniforms_.Size());
    if (error_ != ErrorCode::None) {
        return index;
    }

    if (index >= PlumeIrMaxUniforms) {
        Fail(ErrorCode::CapacityExceeded, "too many uniforms");
        return index;
    }

    if (!script_.uniforms_.TryPushBack(type)) {
        Fail(ErrorCode::OutOfMemory, "out of memory");
    }

    return index;
}

uint32 PlumeIrBuilder::AddExternal(uint16 portSlot, StringView name, Span<const PlumeIrType> inputs,
                                   Span<const PlumeIrType> outputs, uint8 flags) noexcept {
    const uint32 index = static_cast<uint32>(script_.externals_.Size());
    if (error_ != ErrorCode::None) {
        return index;
    }

    if (!CheckName(name, "external function name is empty or not UTF-8",
                   "external function name is too long")) {
        return index;
    }

    if ((flags & ~PlumeVmExternalKnownFlags) != 0) {
        Fail(ErrorCode::InvalidArgument, "external function flags are not valid");
        return index;
    }

    if (index >= PlumeVmMaxExternals || inputs.Size() > PlumeIrMaxExternalArity ||
        outputs.Size() > PlumeIrMaxExternalArity) {
        Fail(ErrorCode::CapacityExceeded, "too many external functions or operands");
        return index;
    }

    PlumeIrScript::ExternalEntry entry{};
    entry.portSlot = portSlot;
    entry.flags = flags;
    entry.nameBytes = static_cast<uint32>(name.ByteCount());
    entry.firstType = static_cast<uint32>(script_.externalTypes_.Size());
    entry.inputCount = static_cast<uint32>(inputs.Size());
    entry.outputCount = static_cast<uint32>(outputs.Size());
    if (!AppendName(name, entry.nameOffset) || !script_.externalTypes_.TryAppend(inputs) ||
        !script_.externalTypes_.TryAppend(outputs) || !script_.externals_.TryPushBack(entry)) {
        Fail(ErrorCode::OutOfMemory, "out of memory");
    }

    return index;
}

uint32 PlumeIrBuilder::AddStatScope(StringView name) noexcept {
    const uint32 index = static_cast<uint32>(script_.scopes_.Size());
    if (error_ != ErrorCode::None) {
        return index;
    }

    if (!CheckName(name, "stat scope name is empty or not UTF-8", "stat scope name is too long")) {
        return index;
    }

    if (index >= PlumeVmMaxStatScopes) {
        Fail(ErrorCode::CapacityExceeded, "too many stat scopes");
        return index;
    }

    PlumeIrScript::ScopeEntry entry{};
    entry.nameBytes = static_cast<uint32>(name.ByteCount());
    if (!AppendName(name, entry.nameOffset) || !script_.scopes_.TryPushBack(entry)) {
        Fail(ErrorCode::OutOfMemory, "out of memory");
    }

    return index;
}

PlumeIrValue PlumeIrBuilder::Constant(PlumeIrType type, uint32 bits) noexcept {
    if (type == PlumeIrType::Bool && bits != 0 && bits != IrBoolTrueBits) {
        Fail(ErrorCode::InvalidArgument, "bool constant is not a mask");
        return {};
    }

    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::Constant;
    instruction.type = type;
    instruction.immediate = bits;
    return AppendShared(instruction, {});
}

PlumeIrValue PlumeIrBuilder::ConstantFloat(float value) noexcept {
    return Constant(PlumeIrType::Float, platform::BitCast<uint32>(value));
}

PlumeIrValue PlumeIrBuilder::ConstantInt(int32 value) noexcept {
    return Constant(PlumeIrType::Int, static_cast<uint32>(value));
}

PlumeIrValue PlumeIrBuilder::ConstantBool(bool value) noexcept {
    return Constant(PlumeIrType::Bool, value ? IrBoolTrueBits : 0u);
}

PlumeIrValue PlumeIrBuilder::Uniform(uint32 index) noexcept {
    if (index >= script_.uniforms_.Size()) {
        Fail(ErrorCode::InvalidArgument, "uniform is not declared");
        return {};
    }

    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::Uniform;
    instruction.type = script_.uniforms_[index];
    instruction.immediate = index;
    return AppendShared(instruction, {});
}

PlumeIrValue PlumeIrBuilder::Compute(PlumeVmOp op, Span<const PlumeIrValue> operands) noexcept {
    if (error_ != ErrorCode::None) {
        return {};
    }

    PlumeIrSignature signature;
    if (static_cast<uint16>(op) >= PlumeVmOpCount || !PlumeIrComputeSignature(op, signature)) {
        Fail(ErrorCode::InvalidArgument, "op is not a compute op");
        return {};
    }

    if (operands.Size() != signature.inputCount) {
        Fail(ErrorCode::InvalidArgument, "operand count differs from the op signature");
        return {};
    }

    for (PlumeIrValue operand : operands) {
        if (!IsValueInstruction(operand)) {
            Fail(ErrorCode::InvalidArgument, "operand is not a defined value");
            return {};
        }
    }

    PlumeIrType result = signature.result;
    if (signature.generic) {
        const PlumeIrType chosen = TypeOf(operands[1]);
        if (TypeOf(operands[0]) != PlumeIrType::Bool || TypeOf(operands[2]) != chosen) {
            Fail(ErrorCode::InvalidArgument, "select operand types differ");
            return {};
        }

        result = chosen;
    } else {
        for (usize index = 0; index < operands.Size(); ++index) {
            if (TypeOf(operands[index]) != signature.inputs[index]) {
                Fail(ErrorCode::InvalidArgument, "operand type differs from the op signature");
                return {};
            }
        }
    }

    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::Compute;
    instruction.op = op;
    instruction.type = result;
    // 난수는 명령 자리(site)마다 다른 수열이라 합치지 않는다(7.13절).
    if (op == PlumeVmOp::Random || op == PlumeVmOp::RandomI) {
        return Append(instruction, operands);
    }

    return AppendShared(instruction, operands);
}

PlumeIrValue PlumeIrBuilder::Input(uint16 dataSet, PlumeVmComponentKind kind, uint16 component,
                                   bool noAdvance) noexcept {
    return AppendInput(dataSet, kind, component, noAdvance, IrComponentType(kind));
}

PlumeIrValue PlumeIrBuilder::InputBool(uint16 dataSet, uint16 component, bool noAdvance) noexcept {
    return AppendInput(dataSet, PlumeVmComponentKind::Int32, component, noAdvance,
                       PlumeIrType::Bool);
}

PlumeIrValue PlumeIrBuilder::AppendInput(uint16 dataSet, PlumeVmComponentKind kind,
                                         uint16 component, bool noAdvance,
                                         PlumeIrType type) noexcept {
    if (error_ != ErrorCode::None || !CheckComponent(dataSet, kind, component, false)) {
        return {};
    }

    const uint64 key =
        IrComponentKey(dataSet, kind, component, noAdvance, type == PlumeIrType::Bool);
    if (const uint32* existing = inputs_.Find(key)) {
        return PlumeIrValue{*existing};
    }

    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::Input;
    instruction.type = type;
    instruction.dataSet = dataSet;
    instruction.componentKind = kind;
    instruction.immediate = component;
    instruction.noAdvance = noAdvance;
    const PlumeIrValue value = Append(instruction, {});
    if (value.IsValid() && !inputs_.Insert(key, value.index)) {
        Fail(ErrorCode::OutOfMemory, "out of memory");
        return {};
    }

    return value;
}

PlumeIrValue PlumeIrBuilder::ExecIndex() noexcept {
    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::ExecIndex;
    instruction.type = PlumeIrType::Int;
    return AppendShared(instruction, {});
}

PlumeIrValue PlumeIrBuilder::ExternalCall(uint32 external,
                                          Span<const PlumeIrValue> inputs) noexcept {
    if (error_ != ErrorCode::None) {
        return {};
    }

    if (external >= script_.externals_.Size()) {
        Fail(ErrorCode::InvalidArgument, "external function is not declared");
        return {};
    }

    const PlumeIrExternal declared = script_.External(external);
    if (inputs.Size() != declared.inputs.Size()) {
        Fail(ErrorCode::InvalidArgument, "external call input count differs from its declaration");
        return {};
    }

    for (usize index = 0; index < inputs.Size(); ++index) {
        if (!IsValueInstruction(inputs[index]) || TypeOf(inputs[index]) != declared.inputs[index]) {
            Fail(ErrorCode::InvalidArgument, "external call input differs from its declaration");
            return {};
        }
    }

    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::ExternalCall;
    instruction.immediate = external;
    return Append(instruction, inputs);
}

PlumeIrValue PlumeIrBuilder::AcquireId(uint16 dataSet) noexcept {
    if (error_ != ErrorCode::None) {
        return {};
    }

    if (dataSet >= script_.dataSets_.Size()) {
        Fail(ErrorCode::InvalidArgument, "data set is not declared");
        return {};
    }

    if (dataSetStates_[dataSet].acquiredId) {
        Fail(ErrorCode::InvalidArgument, "data set already acquires ids");
        return {};
    }

    dataSetStates_[dataSet].acquiredId = true;
    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::AcquireId;
    instruction.dataSet = dataSet;
    return Append(instruction, {});
}

PlumeIrValue PlumeIrBuilder::Project(PlumeIrValue multi, uint32 output) noexcept {
    if (error_ != ErrorCode::None) {
        return {};
    }

    if (!multi.IsValid() || multi.index >= script_.instructions_.Size()) {
        Fail(ErrorCode::InvalidArgument, "projected instruction is not defined");
        return {};
    }

    const PlumeIrInstruction& source = script_.instructions_[multi.index];
    PlumeIrType type = PlumeIrType::Int;
    if (source.kind == PlumeIrKind::ExternalCall) {
        const PlumeIrExternal declared = script_.External(source.immediate);
        if (output >= declared.outputs.Size()) {
            Fail(ErrorCode::InvalidArgument, "projection is outside the outputs");
            return {};
        }

        type = declared.outputs[output];
    } else if (source.kind == PlumeIrKind::AcquireId) {
        if (output >= PlumeIrAcquireIdOutputCount) {
            Fail(ErrorCode::InvalidArgument, "projection is outside the outputs");
            return {};
        }
    } else {
        Fail(ErrorCode::InvalidArgument, "projected instruction has no outputs");
        return {};
    }

    const uint64 key = IrProjectionKey(multi.index, output);
    if (const uint32* existing = projections_.Find(key)) {
        return PlumeIrValue{*existing};
    }

    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::Project;
    instruction.type = type;
    instruction.immediate = output;
    const PlumeIrValue operands[] = {multi};
    const PlumeIrValue value = Append(instruction, Span<const PlumeIrValue>(operands, 1));
    if (value.IsValid() && !projections_.Insert(key, value.index)) {
        Fail(ErrorCode::OutOfMemory, "out of memory");
        return {};
    }

    return value;
}

void PlumeIrBuilder::AcquireIndex(uint16 dataSet, PlumeIrValue mask) noexcept {
    if (error_ != ErrorCode::None) {
        return;
    }

    if (dataSet >= script_.dataSets_.Size()) {
        Fail(ErrorCode::InvalidArgument, "data set is not declared");
        return;
    }

    if (!IsValueInstruction(mask) || TypeOf(mask) != PlumeIrType::Bool) {
        Fail(ErrorCode::InvalidArgument, "acquire index mask is not a bool value");
        return;
    }

    if (dataSetStates_[dataSet].acquired) {
        Fail(ErrorCode::InvalidArgument, "data set already acquires an index");
        return;
    }

    dataSetStates_[dataSet].acquired = true;
    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::AcquireIndex;
    instruction.dataSet = dataSet;
    const PlumeIrValue operands[] = {mask};
    Append(instruction, Span<const PlumeIrValue>(operands, 1));
}

void PlumeIrBuilder::Output(uint16 dataSet, PlumeVmComponentKind kind, uint16 component,
                            PlumeIrValue value) noexcept {
    if (error_ != ErrorCode::None || !CheckComponent(dataSet, kind, component, true)) {
        return;
    }

    if (!dataSetStates_[dataSet].acquired) {
        Fail(ErrorCode::InvalidArgument, "output comes before the data set acquire index");
        return;
    }

    const PlumeIrType valueType = TypeOf(value);
    const bool boolToInt32 = kind == PlumeVmComponentKind::Int32 && valueType == PlumeIrType::Bool;
    if (!IsValueInstruction(value) || (valueType != IrComponentType(kind) && !boolToInt32)) {
        Fail(ErrorCode::InvalidArgument, "output value type differs from the component");
        return;
    }

    const uint64 key = IrComponentKey(dataSet, kind, component, false);
    if (outputs_.Contains(key)) {
        Fail(ErrorCode::InvalidArgument, "component is written twice");
        return;
    }

    if (!outputs_.Insert(key, static_cast<uint32>(script_.instructions_.Size()))) {
        Fail(ErrorCode::OutOfMemory, "out of memory");
        return;
    }

    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::Output;
    instruction.dataSet = dataSet;
    instruction.componentKind = kind;
    instruction.immediate = component;
    const PlumeIrValue operands[] = {value};
    Append(instruction, Span<const PlumeIrValue>(operands, 1));
}

void PlumeIrBuilder::UpdateId(uint16 dataSet, PlumeIrValue id) noexcept {
    if (error_ != ErrorCode::None) {
        return;
    }

    if (dataSet >= script_.dataSets_.Size()) {
        Fail(ErrorCode::InvalidArgument, "data set is not declared");
        return;
    }

    DataSetState& state = dataSetStates_[dataSet];
    if (!state.acquired) {
        Fail(ErrorCode::InvalidArgument, "id update comes before the data set acquire index");
        return;
    }

    if (state.updatedId) {
        Fail(ErrorCode::InvalidArgument, "data set already updates ids");
        return;
    }

    if (!IsValueInstruction(id) || TypeOf(id) != PlumeIrType::Int) {
        Fail(ErrorCode::InvalidArgument, "id value is not an int value");
        return;
    }

    state.updatedId = true;
    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::UpdateId;
    instruction.dataSet = dataSet;
    const PlumeIrValue operands[] = {id};
    Append(instruction, Span<const PlumeIrValue>(operands, 1));
}

void PlumeIrBuilder::EnterStat(uint32 scope) noexcept {
    if (error_ != ErrorCode::None) {
        return;
    }

    if (scope >= script_.scopes_.Size()) {
        Fail(ErrorCode::InvalidArgument, "stat scope is not declared");
        return;
    }

    ++statDepth_;
    maxStatDepth_ = statDepth_ > maxStatDepth_ ? statDepth_ : maxStatDepth_;
    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::EnterStat;
    instruction.immediate = scope;
    Append(instruction, {});
}

void PlumeIrBuilder::ExitStat() noexcept {
    if (error_ != ErrorCode::None) {
        return;
    }

    if (statDepth_ == 0) {
        Fail(ErrorCode::InvalidArgument, "stat scope exit without an enter");
        return;
    }

    --statDepth_;
    PlumeIrInstruction instruction;
    instruction.kind = PlumeIrKind::ExitStat;
    Append(instruction, {});
}

PlumeIrType PlumeIrBuilder::TypeOf(PlumeIrValue value) const noexcept {
    if (!IsValueInstruction(value)) {
        return PlumeIrType::Float;
    }

    return script_.instructions_[value.index].type;
}

bool PlumeIrBuilder::ConstantBits(PlumeIrValue value, uint32& bits) const noexcept {
    if (!value.IsValid() || value.index >= script_.instructions_.Size() ||
        script_.instructions_[value.index].kind != PlumeIrKind::Constant) {
        return false;
    }

    bits = script_.instructions_[value.index].immediate;
    return true;
}

Result<PlumeIrScript> PlumeIrBuilder::Finish() noexcept {
    if (error_ == ErrorCode::None && statDepth_ != 0) {
        Fail(ErrorCode::InvalidArgument, "stat scope is not closed");
    }

    if (error_ == ErrorCode::None && maxStatDepth_ > PlumeVmMaxStatDepth) {
        Fail(ErrorCode::InvalidArgument, "stat scopes nest too deep");
    }

    if (error_ != ErrorCode::None) {
        Log::Error(LogPlumeCompiler,
                   "Plume IR builder rejected the script after {Count} instructions: {Reason}",
                   errorInstruction_, reason_);
        const ErrorCode error = error_;
        *this = PlumeIrBuilder();
        return Result<PlumeIrScript>::Failure(error);
    }

    PlumeIrScript script = Move(script_);
    *this = PlumeIrBuilder();
    return Result<PlumeIrScript>::Success(Move(script));
}

} // namespace rocks
