#include <PlumeCompiler/PlumeIrOptimize.h>

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Move.h>
#include <PlumeCompiler/PlumeIrBuilder.h>
#include <PlumeCompiler/PlumeIrSignature.h>
#include <PlumeCompiler/PlumeVmBackend.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>

#include "PlumeCompilerAllocator.h"
#include "PlumeCompilerLog.h"

// IR 최적화다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md PU4d1).
namespace rocks {

namespace {

constexpr uint32 OptimizeNone = NumericLimits<uint32>::Max();
constexpr uint32 OptimizeBoolTrueBits = NumericLimits<uint32>::Max();
// 접기 실행 한 번의 성분 종류마다 출력 수 상한이다(데이터셋 layout 칸이 uint16).
constexpr uint32 OptimizeMaxOutputs = NumericLimits<uint16>::Max();
constexpr uint32 OptimizeFloatKind = static_cast<uint32>(PlumeVmComponentKind::Float);
constexpr uint32 OptimizeInt32Kind = static_cast<uint32>(PlumeVmComponentKind::Int32);
constexpr int32 OptimizeFoldRows = 1;

// 순수 계산인가(같은 입력이면 같은 값 — 난수는 명령 자리마다 다른 수열이다).
bool OptimizeIsPure(PlumeVmOp op) noexcept {
    return op != PlumeVmOp::Random && op != PlumeVmOp::RandomI;
}

// 최적화 상태다(명령 번호마다). 분류는 고정점까지 되풀이하고 다시 짓기는 한 번이다.
// - constant: 상수 값(Constant 또는 피연산자가 모두 상수인 순수 계산).
// - chosen: 상수 조건 select가 고른 값 번호(아니면 OptimizeNone — 늘 별칭이 아닌 번호).
// - known: 접어 bit를 아는 상수 계산(bits에 값). blocked: 리터럴 한도로 접지 않는 경계 값.
// - forced: 내는 상수 계산(blocked와 그 피연산자 사슬 가운데 bit를 모르는 것).
// - boundary: 내는 명령이 (별칭을 따라) 쓰는 상수 계산.
struct OptimizeState {
    explicit OptimizeState(Allocator& allocator) noexcept
        : constant(allocator), chosen(allocator), known(allocator), blocked(allocator),
          forced(allocator), boundary(allocator), bits(allocator), folds(allocator),
          literals(allocator) {
    }

    Array<bool> constant;
    Array<uint32> chosen;
    Array<bool> known;
    Array<bool> blocked;
    Array<bool> forced;
    Array<bool> boundary;
    Array<uint32> bits;
    // 이번에 접을 경계 값 번호(명령 순서).
    Array<uint32> folds;
    // 결과 IR이 쓸 수 있는 서로 다른 상수 bit(원 Constant 전부 + 받아들인 접은 값).
    HashSet<uint32> literals;
    uint32 aliased = 0;
};

uint32 OptimizeResolve(const OptimizeState& state, PlumeIrValue value) noexcept {
    const uint32 chosen = state.chosen[value.index];
    return chosen == OptimizeNone ? value.index : chosen;
}

// 다시 짓기가 내는 명령인가(별칭과 접는 상수 값은 내지 않는다).
bool OptimizeEmits(const OptimizeState& state, usize index) noexcept {
    return state.chosen[index] == OptimizeNone && (!state.constant[index] || state.forced[index]);
}

Result<void> OptimizeStart(const PlumeIrScript& script, OptimizeState& state) noexcept {
    const usize count = script.Instructions().Size();
    if (!state.constant.TryResize(count) || !state.chosen.TryResize(count) ||
        !state.known.TryResize(count) || !state.blocked.TryResize(count) ||
        !state.forced.TryResize(count) || !state.boundary.TryResize(count) ||
        !state.bits.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < count; ++index) {
        const PlumeIrInstruction& instruction = script.Instructions()[index];
        state.known[index] = false;
        state.blocked[index] = false;
        state.bits[index] = 0;
        if (instruction.kind == PlumeIrKind::Constant &&
            !state.literals.Add(instruction.immediate)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 값 bit를 아는가(Constant 또는 접은 값).
bool OptimizeKnownBits(const PlumeIrScript& script, const OptimizeState& state, uint32 index,
                       uint32& bits) noexcept {
    const PlumeIrInstruction& instruction = script.Instructions()[index];
    if (instruction.kind == PlumeIrKind::Constant) {
        bits = instruction.immediate;
        return true;
    }

    bits = state.bits[index];
    return state.known[index];
}

// 상수·별칭을 다시 정한다.
void OptimizeClassify(const PlumeIrScript& script, OptimizeState& state) noexcept {
    const Span<const PlumeIrInstruction> instructions = script.Instructions();
    state.aliased = 0;
    for (usize index = 0; index < instructions.Size(); ++index) {
        const PlumeIrInstruction& instruction = instructions[index];
        state.constant[index] = instruction.kind == PlumeIrKind::Constant;
        state.chosen[index] = OptimizeNone;
        if (instruction.kind != PlumeIrKind::Compute) {
            continue;
        }

        const Span<const PlumeIrValue> operands = script.Operands(instruction);
        uint32 condition = 0;
        // 조건이 mask 상수면 고른 피연산자의 별칭이다(Bool은 mask — 7.12절).
        if (instruction.op == PlumeVmOp::Select &&
            OptimizeKnownBits(script, state, OptimizeResolve(state, operands[0]), condition) &&
            (condition == OptimizeBoolTrueBits || condition == 0)) {
            const PlumeIrValue picked =
                condition == OptimizeBoolTrueBits ? operands[1] : operands[2];
            const uint32 target = OptimizeResolve(state, picked);
            state.chosen[index] = target;
            state.constant[index] = state.constant[target];
            ++state.aliased;
            continue;
        }

        bool allConstant = OptimizeIsPure(instruction.op);
        for (const PlumeIrValue operand : operands) {
            allConstant = allConstant && state.constant[OptimizeResolve(state, operand)];
        }

        state.constant[index] = allConstant;
    }
}

// 내는 상수 계산(forced)과 경계를 정하고, 이번에 접을 값(folds)을 모은다. forced는 접지 않는
// 경계 값에서 시작해 bit를 모르는 상수 계산 피연산자로 거꾸로 번진다(피연산자는 앞 번호다).
Result<void> OptimizeMarkBoundary(const PlumeIrScript& script, OptimizeState& state) noexcept {
    const Span<const PlumeIrInstruction> instructions = script.Instructions();
    for (usize index = 0; index < instructions.Size(); ++index) {
        state.forced[index] =
            state.blocked[index] && state.constant[index] && state.chosen[index] == OptimizeNone;
    }

    for (usize index = instructions.Size(); index > 0; --index) {
        const usize current = index - 1;
        if (!state.forced[current]) {
            continue;
        }

        for (const PlumeIrValue operand : script.Operands(instructions[current])) {
            const uint32 target = OptimizeResolve(state, operand);
            state.forced[target] =
                state.forced[target] || (state.constant[target] && !state.known[target] &&
                                         instructions[target].kind == PlumeIrKind::Compute);
        }
    }

    for (usize index = 0; index < instructions.Size(); ++index) {
        state.boundary[index] = false;
    }

    for (usize index = 0; index < instructions.Size(); ++index) {
        if (!OptimizeEmits(state, index)) {
            continue;
        }

        for (const PlumeIrValue operand : script.Operands(instructions[index])) {
            const uint32 target = OptimizeResolve(state, operand);
            state.boundary[target] =
                state.boundary[target] || (state.constant[target] && !state.forced[target] &&
                                           instructions[target].kind == PlumeIrKind::Compute);
        }
    }

    state.folds.Clear();
    for (usize index = 0; index < instructions.Size(); ++index) {
        if (state.boundary[index] && !state.known[index] && !state.blocked[index] &&
            !state.folds.TryPushBack(static_cast<uint32>(index))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 접을 값의 출력 성분 종류다(Float는 float 열, Int·Bool은 int32 열 — Bool은 mask bit 그대로).
uint32 OptimizeOutputKind(PlumeIrType type) noexcept {
    return type == PlumeIrType::Float ? OptimizeFloatKind : OptimizeInt32Kind;
}

// folds[begin, end)를 출력하는 IR을 만들어 한 행 실행하고 bit를 state.bits에 둔다.
Result<void> OptimizeEvaluate(const PlumeIrScript& script, OptimizeState& state, usize begin,
                              usize end) noexcept {
    Allocator& allocator = detail::PlumeCompilerAllocator();
    const Span<const PlumeIrInstruction> instructions = script.Instructions();
    Array<uint32> slots(allocator);
    uint32 counts[3] = {};
    if (!slots.TryResize(instructions.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize fold = begin; fold < end; ++fold) {
        const uint32 index = state.folds[fold];
        const uint32 kind = OptimizeOutputKind(instructions[index].type);
        slots[index] = counts[kind]++;
    }

    PlumeVmDataSetLayout layout;
    layout.outputs[OptimizeFloatKind] = static_cast<uint16>(counts[OptimizeFloatKind]);
    layout.outputs[OptimizeInt32Kind] = static_cast<uint16>(counts[OptimizeInt32Kind]);
    PlumeIrBuilder builder;
    const uint16 dataSet = builder.AddDataSet(layout);
    builder.AcquireIndex(dataSet, builder.ConstantBool(true));
    // 상수 값만 옮기고 접을 값은 만든 바로 뒤에 내보낸다(동시에 산 register를 줄인다).
    Array<PlumeIrValue> values(allocator);
    if (!values.TryResize(instructions.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize next = begin;
    for (usize index = 0; index < instructions.Size() && next < end; ++index) {
        if (!state.constant[index] || state.chosen[index] != OptimizeNone) {
            continue;
        }

        const PlumeIrInstruction& instruction = instructions[index];
        if (instruction.kind == PlumeIrKind::Constant) {
            values[index] = builder.Constant(instruction.type, instruction.immediate);
            continue;
        }

        PlumeIrValue operands[PlumeIrMaxComputeInputs];
        const Span<const PlumeIrValue> source = script.Operands(instruction);
        for (usize operand = 0; operand < source.Size(); ++operand) {
            operands[operand] = values[OptimizeResolve(state, source[operand])];
        }

        values[index] =
            builder.Compute(instruction.op, Span<const PlumeIrValue>(operands, source.Size()));
        if (state.folds[next] == index) {
            const uint32 kind = OptimizeOutputKind(instruction.type);
            builder.Output(dataSet, static_cast<PlumeVmComponentKind>(kind),
                           static_cast<uint16>(slots[index]), values[index]);
            ++next;
        }
    }

    auto ir = builder.Finish();
    if (!ir) {
        return Result<void>::Failure(ir.Error());
    }

    auto vm = CompilePlumeIrToVm(ir.Value());
    if (!vm) {
        return Result<void>::Failure(vm.Error());
    }

    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (auto loaded = PlumeVmProgram::Load(vm.Value().bytecode.View(), program, rejection);
        !loaded) {
        Log::Error(LogPlumeCompiler,
                   "Plume IR optimizer fold program was rejected by the VM (load error {Error} "
                   "at code word {Offset})",
                   static_cast<uint32>(rejection.error), rejection.offset);
        return Result<void>::Failure(loaded.Error());
    }

    // 출력은 uint32 저장소로 받아 bit를 그대로 읽는다(float 값 복사가 NaN payload를 바꾸지 않게).
    Array<uint32> floatBits(allocator);
    Array<uint32> intBits(allocator);
    Array<float*> floatColumns(allocator);
    Array<int32*> intColumns(allocator);
    if (!floatBits.TryResize(counts[OptimizeFloatKind]) ||
        !intBits.TryResize(counts[OptimizeInt32Kind]) ||
        !floatColumns.TryResize(counts[OptimizeFloatKind]) ||
        !intColumns.TryResize(counts[OptimizeInt32Kind])) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize column = 0; column < floatBits.Size(); ++column) {
        floatColumns[column] = reinterpret_cast<float*>(&floatBits[column]);
    }

    for (usize column = 0; column < intBits.Size(); ++column) {
        intColumns[column] = reinterpret_cast<int32*>(&intBits[column]);
    }

    PlumeVmDataSetBinding binding;
    binding.inputRowCount = OptimizeFoldRows;
    binding.outputFloat = Span<float* const>(floatColumns.Data(), floatColumns.Size());
    binding.outputInt32 = Span<int32* const>(intColumns.Data(), intColumns.Size());
    binding.outputCapacity = OptimizeFoldRows;
    PlumeVmExecuteArgs args;
    args.rowCount = OptimizeFoldRows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.options.width = PlumeVmWidth::Scalar;
    if (auto executed = ExecutePlumeVm(program, args); !executed) {
        Log::Error(LogPlumeCompiler, "Plume IR optimizer fold program failed to run");
        return Result<void>::Failure(executed.Error());
    }

    for (usize fold = begin; fold < end; ++fold) {
        const uint32 index = state.folds[fold];
        state.bits[index] = OptimizeOutputKind(instructions[index].type) == OptimizeFloatKind
                                ? floatBits[slots[index]]
                                : intBits[slots[index]];
    }

    return Result<void>::Success();
}

// folds를 성분 종류마다 OptimizeMaxOutputs개씩 나눠 실행하고, 명령 순서로 받아들인다. 새 bit가
// 리터럴 한도(PlumeVmBuilderMaxLiterals)를 넘게 하는 값은 접지 않는다(PUD79).
Result<void> OptimizeFold(const PlumeIrScript& script, OptimizeState& state,
                          PlumeIrOptimizeStats& stats) noexcept {
    usize begin = 0;
    while (begin < state.folds.Size()) {
        uint32 counts[3] = {};
        usize end = begin;
        while (end < state.folds.Size()) {
            const uint32 kind = OptimizeOutputKind(script.Instructions()[state.folds[end]].type);
            if (counts[kind] == OptimizeMaxOutputs) {
                break;
            }

            ++counts[kind];
            ++end;
        }

        if (auto evaluated = OptimizeEvaluate(script, state, begin, end); !evaluated) {
            return evaluated;
        }

        ++stats.foldRuns;
        begin = end;
    }

    for (const uint32 index : state.folds) {
        const uint32 bits = state.bits[index];
        if (state.literals.Contains(bits) || state.literals.Count() < PlumeVmBuilderMaxLiterals) {
            if (!state.literals.Add(bits)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            state.known[index] = true;
            ++stats.foldedValues;
            continue;
        }

        state.blocked[index] = true;
        ++stats.unfoldedValues;
    }

    return Result<void>::Success();
}

// 피연산자를 새 조립기 값으로 바꾼다. 접는 상수 값은 쓰는 곳에서 Constant로 낸다(조립기가 같은
// bit를 합친다 — 6.12.9절 PU4d1 3).
PlumeIrValue OptimizeOperand(const PlumeIrScript& script, const OptimizeState& state,
                             const Array<PlumeIrValue>& values, PlumeIrBuilder& builder,
                             PlumeIrValue value) noexcept {
    const uint32 target = OptimizeResolve(state, value);
    uint32 bits = 0;
    if (!state.constant[target] || state.forced[target] ||
        !OptimizeKnownBits(script, state, target, bits)) {
        return values[target];
    }

    return builder.Constant(script.Instructions()[target].type, bits);
}

// 한 명령을 새 조립기에 옮긴다(피연산자는 OptimizeOperand로 바꾼다).
PlumeIrValue OptimizeCopy(const PlumeIrScript& script, const PlumeIrInstruction& instruction,
                          const OptimizeState& state, const Array<PlumeIrValue>& values,
                          PlumeIrBuilder& builder) noexcept {
    const Span<const PlumeIrValue> source = script.Operands(instruction);
    PlumeIrValue mapped[PlumeIrMaxExternalArity];
    for (usize operand = 0; operand < source.Size() && operand < PlumeIrMaxExternalArity;
         ++operand) {
        mapped[operand] = OptimizeOperand(script, state, values, builder, source[operand]);
    }

    const PlumeIrValue first = source.IsEmpty() ? PlumeIrValue{} : mapped[0];

    switch (instruction.kind) {
    case PlumeIrKind::Constant:
        return builder.Constant(instruction.type, instruction.immediate);
    case PlumeIrKind::Uniform:
        return builder.Uniform(instruction.immediate);
    case PlumeIrKind::Compute:
        return builder.Compute(instruction.op, Span<const PlumeIrValue>(mapped, source.Size()));
    case PlumeIrKind::Input:
        return instruction.type == PlumeIrType::Bool
                   ? builder.InputBool(instruction.dataSet,
                                       static_cast<uint16>(instruction.immediate),
                                       instruction.noAdvance)
                   : builder.Input(instruction.dataSet, instruction.componentKind,
                                   static_cast<uint16>(instruction.immediate),
                                   instruction.noAdvance);
    case PlumeIrKind::ExecIndex:
        return builder.ExecIndex();
    case PlumeIrKind::ExternalCall:
        // 입력 수는 조립기가 PlumeIrMaxExternalArity로 막았다.
        return builder.ExternalCall(instruction.immediate,
                                    Span<const PlumeIrValue>(mapped, source.Size()));
    case PlumeIrKind::AcquireId:
        return builder.AcquireId(instruction.dataSet);
    case PlumeIrKind::Project:
        return builder.Project(first, instruction.immediate);
    case PlumeIrKind::AcquireIndex:
        builder.AcquireIndex(instruction.dataSet, first);
        return {};
    case PlumeIrKind::Output:
        builder.Output(instruction.dataSet, instruction.componentKind,
                       static_cast<uint16>(instruction.immediate), first);
        return {};
    case PlumeIrKind::UpdateId:
        builder.UpdateId(instruction.dataSet, first);
        return {};
    case PlumeIrKind::EnterStat:
        builder.EnterStat(instruction.immediate);
        return {};
    case PlumeIrKind::ExitStat:
        builder.ExitStat();
        return {};
    }

    return {};
}

// 분류·접은 값으로 새 IR을 짓는다.
Result<PlumeIrScript> OptimizeRebuild(const PlumeIrScript& script,
                                      const OptimizeState& state) noexcept {
    PlumeIrBuilder builder;
    for (const PlumeVmDataSetLayout& layout : script.DataSets()) {
        builder.AddDataSet(layout);
    }

    for (const PlumeIrType type : script.Uniforms()) {
        builder.AddUniform(type);
    }

    for (uint32 external = 0; external < script.ExternalCount(); ++external) {
        const PlumeIrExternal declared = script.External(external);
        builder.AddExternal(declared.portSlot, declared.name, declared.inputs, declared.outputs,
                            declared.flags);
    }

    for (uint32 scope = 0; scope < script.StatScopeCount(); ++scope) {
        builder.AddStatScope(script.StatScope(scope));
    }

    const Span<const PlumeIrInstruction> instructions = script.Instructions();
    Array<PlumeIrValue> values(detail::PlumeCompilerAllocator());
    if (!values.TryResize(instructions.Size())) {
        return Result<PlumeIrScript>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < instructions.Size(); ++index) {
        // 별칭은 고른 값을, 접는 상수 값은 쓰는 곳에서 낸 Constant를 쓰므로 명령을 내지 않는다.
        if (OptimizeEmits(state, index)) {
            values[index] = OptimizeCopy(script, instructions[index], state, values, builder);
        }
    }

    return builder.Finish();
}

} // namespace

Result<PlumeIrScript> OptimizePlumeIr(const PlumeIrScript& script,
                                      PlumeIrOptimizeStats& stats) noexcept {
    stats = PlumeIrOptimizeStats{};
    OptimizeState state(detail::PlumeCompilerAllocator());
    if (auto started = OptimizeStart(script, state); !started) {
        return Result<PlumeIrScript>::Failure(started.Error());
    }

    // 분류 → 경계 → 접기를 고정점까지 되풀이한다. 접은 조건은 다음 분류에서 별칭을 만들고 별칭은
    // 경계를 바꾼다. 되풀이마다 known·blocked가 늘거나 끝나므로 끝난다.
    while (true) {
        OptimizeClassify(script, state);
        if (auto marked = OptimizeMarkBoundary(script, state); !marked) {
            return Result<PlumeIrScript>::Failure(marked.Error());
        }

        if (state.folds.IsEmpty()) {
            break;
        }

        if (auto folded = OptimizeFold(script, state, stats); !folded) {
            return Result<PlumeIrScript>::Failure(folded.Error());
        }
    }

    const Span<const PlumeIrInstruction> instructions = script.Instructions();
    stats.aliasedSelects = state.aliased;
    for (usize index = 0; index < instructions.Size(); ++index) {
        const bool dropped = state.constant[index] && state.chosen[index] == OptimizeNone &&
                             !state.boundary[index] && !state.forced[index] &&
                             instructions[index].kind == PlumeIrKind::Compute;
        stats.droppedValues += dropped ? 1u : 0u;
    }

    auto rebuilt = OptimizeRebuild(script, state);
    if (!rebuilt) {
        return rebuilt;
    }

    const uint32 originalCount = static_cast<uint32>(instructions.Size());
    const uint32 finalCount = static_cast<uint32>(rebuilt.Value().Instructions().Size());
    stats.removedInstructions = originalCount > finalCount ? originalCount - finalCount : 0;
    return rebuilt;
}

} // namespace rocks
