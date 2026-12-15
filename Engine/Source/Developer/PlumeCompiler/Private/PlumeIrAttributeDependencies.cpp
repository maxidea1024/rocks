#include "PlumeCompilerAllocator.h"

#include <Core/Containers/Array.h>
#include <PlumeCompiler/PlumeIrAttributeDependencies.h>
#include <PlumeVm/PlumeVmProgram.h>

// 속성 다듬기 판정이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e2b).
namespace rocks {

namespace {

constexpr usize DependencyKindCount = 3;
constexpr int32 DependencyNoVariable = -1;

// 성분 종류마다 열 번호 → layout 변수 번호 표다.
struct DependencyColumns {
    explicit DependencyColumns(Allocator& allocator) noexcept
        : floats(allocator), ints(allocator), halves(allocator) {
    }

    Array<int32>& Of(PlumeVmComponentKind kind) noexcept {
        return kind == PlumeVmComponentKind::Float   ? floats
               : kind == PlumeVmComponentKind::Int32 ? ints
                                                     : halves;
    }

    Array<int32> floats;
    Array<int32> ints;
    Array<int32> halves;
};

bool DependencyFill(Array<int32>& table, uint32 count, uint32 start, uint32 span,
                    int32 variable) noexcept {
    if (table.Size() != count) {
        if (!table.TryResize(count)) {
            return false;
        }

        for (int32& entry : table) {
            entry = DependencyNoVariable;
        }
    }

    for (uint32 column = start; column < start + span; ++column) {
        table[column] = variable;
    }

    return true;
}

// 데이터셋 0 성분의 변수 번호다(열 밖이면 DependencyNoVariable).
int32 DependencyVariable(DependencyColumns& columns,
                         const PlumeIrInstruction& instruction) noexcept {
    const Array<int32>& table = columns.Of(instruction.componentKind);
    return instruction.immediate < table.Size() ? table[instruction.immediate]
                                                : DependencyNoVariable;
}

bool DependencyIsRoot(const PlumeIrScript& script, const PlumeIrInstruction& instruction,
                      DependencyColumns& columns, Span<const uint8> kept, bool& outside) noexcept {
    switch (instruction.kind) {
    case PlumeIrKind::Output: {
        if (instruction.dataSet != 0) {
            return true;
        }

        const int32 variable = DependencyVariable(columns, instruction);
        if (variable == DependencyNoVariable) {
            outside = true;
            return false;
        }

        return kept[static_cast<usize>(variable)] != 0;
    }

    case PlumeIrKind::AcquireIndex:
    case PlumeIrKind::UpdateId:
        return true;
    case PlumeIrKind::ExternalCall:
        return (script.External(instruction.immediate).flags & PlumeVmExternalPure) == 0;
    default:
        return false;
    }
}

// 스크립트 하나를 따라가 닿은 Input 속성을 kept에 더한다. 더했으면 grew가 참이다.
Result<void> DependencyReach(const PlumeIrScript& script, DependencyColumns& columns,
                             Span<uint8> kept, Allocator& allocator, bool& grew) noexcept {
    const Span<const PlumeIrInstruction> instructions = script.Instructions();
    Array<uint8> marked(allocator);
    Array<uint32> stack(allocator);
    if (!marked.TryResize(instructions.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& entry : marked) {
        entry = 0;
    }

    bool outside = false;
    for (usize index = 0; index < instructions.Size(); ++index) {
        if (!DependencyIsRoot(script, instructions[index], columns, kept, outside)) {
            continue;
        }

        marked[index] = 1;
        if (!stack.TryPushBack(static_cast<uint32>(index))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (outside) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    while (!stack.IsEmpty()) {
        const uint32 index = stack.TryPopBack().Value();
        for (const PlumeIrValue operand : script.Operands(instructions[index])) {
            if (!operand.IsValid() || operand.index >= instructions.Size() ||
                marked[operand.index] != 0) {
                continue;
            }

            marked[operand.index] = 1;
            if (!stack.TryPushBack(operand.index)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    for (usize index = 0; index < instructions.Size(); ++index) {
        const PlumeIrInstruction& instruction = instructions[index];
        if (marked[index] == 0 || instruction.kind != PlumeIrKind::Input ||
            instruction.dataSet != 0) {
            continue;
        }

        const int32 variable = DependencyVariable(columns, instruction);
        if (variable == DependencyNoVariable) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (kept[static_cast<usize>(variable)] == 0) {
            kept[static_cast<usize>(variable)] = 1;
            grew = true;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> MarkPlumeIrAttributeDependencies(Span<const PlumeIrScript* const> scripts,
                                              const PlumeDataSetLayout& layout,
                                              Span<uint8> kept) noexcept {
    if (kept.Size() != static_cast<usize>(layout.VariableCount())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = detail::PlumeCompilerAllocator();
    DependencyColumns columns(allocator);
    const uint32 counts[DependencyKindCount] = {
        layout.FloatComponentCount(), layout.Int32ComponentCount(), layout.HalfComponentCount()};
    for (int32 variable = 0; variable < layout.VariableCount(); ++variable) {
        const PlumeDataSetVariable placement = layout.Variable(variable);
        if (!DependencyFill(columns.floats, counts[0], placement.floatStart, placement.floatCount,
                            variable) ||
            !DependencyFill(columns.ints, counts[1], placement.int32Start, placement.int32Count,
                            variable) ||
            !DependencyFill(columns.halves, counts[2], placement.halfStart, placement.halfCount,
                            variable)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    bool grew = true;
    while (grew) {
        grew = false;
        for (const PlumeIrScript* script : scripts) {
            if (auto reached = DependencyReach(*script, columns, kept, allocator, grew); !reached) {
                return reached;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
