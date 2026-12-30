#include <PlumeCompiler/PlumeVmBackend.h>

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <PlumeCompiler/PlumeIrBuilder.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>

#include "PlumeCompilerAllocator.h"
#include "PlumeCompilerLog.h"

namespace rocks {

namespace {

constexpr uint32 BackendNoUse = NumericLimits<uint32>::Max();

bool BackendIsEffect(PlumeIrKind kind) noexcept {
    switch (kind) {
    case PlumeIrKind::ExternalCall:
    case PlumeIrKind::AcquireId:
    case PlumeIrKind::AcquireIndex:
    case PlumeIrKind::Output:
    case PlumeIrKind::UpdateId:
    case PlumeIrKind::EnterStat:
    case PlumeIrKind::ExitStat:
        return true;
    case PlumeIrKind::Constant:
    case PlumeIrKind::Uniform:
    case PlumeIrKind::Compute:
    case PlumeIrKind::Input:
    case PlumeIrKind::ExecIndex:
    case PlumeIrKind::Project:
        return false;
    }

    return false;
}

PlumeVmOp BackendInputOp(PlumeVmComponentKind kind, bool noAdvance) noexcept {
    switch (kind) {
    case PlumeVmComponentKind::Float:
        return noAdvance ? PlumeVmOp::InputDataNoAdvanceFloat : PlumeVmOp::InputDataFloat;
    case PlumeVmComponentKind::Int32:
        return noAdvance ? PlumeVmOp::InputDataNoAdvanceInt32 : PlumeVmOp::InputDataInt32;
    case PlumeVmComponentKind::Half:
        return noAdvance ? PlumeVmOp::InputDataNoAdvanceHalf : PlumeVmOp::InputDataHalf;
    }

    return PlumeVmOp::InputDataFloat;
}

PlumeVmOp BackendOutputOp(PlumeVmComponentKind kind) noexcept {
    switch (kind) {
    case PlumeVmComponentKind::Float:
        return PlumeVmOp::OutputDataFloat;
    case PlumeVmComponentKind::Int32:
        return PlumeVmOp::OutputDataInt32;
    case PlumeVmComponentKind::Half:
        return PlumeVmOp::OutputDataHalf;
    }

    return PlumeVmOp::OutputDataFloat;
}

// (여러 출력 명령 번호, 출력 번호) 열쇠다.
uint64 BackendProjectionKey(uint32 multi, uint32 output) noexcept {
    return (static_cast<uint64>(multi) << 32) | output;
}

// register 배정기다. 돌려받은 register는 최소 heap에 두어 가장 작은 번호부터 다시 준다.
class BackendRegisters {
public:
    explicit BackendRegisters(Allocator& allocator) noexcept : free_(allocator) {
    }

    Result<uint16> Acquire() noexcept {
        if (!free_.IsEmpty()) {
            const uint16 smallest = free_[0];
            const uint16 last = free_.Last();
            static_cast<void>(free_.TryPopBack());
            if (!free_.IsEmpty()) {
                SiftDown(last);
            }

            return Result<uint16>::Success(smallest);
        }

        if (next_ >= PlumeVmMaxRegisters) {
            return Result<uint16>::Failure(ErrorCode::CapacityExceeded);
        }

        return Result<uint16>::Success(static_cast<uint16>(next_++));
    }

    Result<void> Release(uint16 reg) noexcept {
        if (auto pushed = free_.TryPushBack(reg); !pushed) {
            return pushed;
        }

        usize index = free_.Size() - 1;
        while (index > 0) {
            const usize parent = (index - 1) / 2;
            if (free_[parent] <= reg) {
                break;
            }

            free_[index] = free_[parent];
            index = parent;
        }

        free_[index] = reg;
        return Result<void>::Success();
    }

    uint32 Count() const noexcept {
        return next_;
    }

private:
    // 뿌리 자리에 value를 넣고 아래로 내린다.
    void SiftDown(uint16 value) noexcept {
        const usize size = free_.Size();
        usize index = 0;
        while (true) {
            const usize left = index * 2 + 1;
            if (left >= size) {
                break;
            }

            const usize right = left + 1;
            const usize child = right < size && free_[right] < free_[left] ? right : left;
            if (value <= free_[child]) {
                break;
            }

            free_[index] = free_[child];
            index = child;
        }

        free_[index] = value;
    }

    Array<uint16> free_;
    uint32 next_ = 0;
};

class VmBackend {
public:
    explicit VmBackend(const PlumeIrScript& script) noexcept
        : script_(script), live_(detail::PlumeCompilerAllocator()),
          lastUse_(detail::PlumeCompilerAllocator()), words_(detail::PlumeCompilerAllocator()),
          projections_(detail::PlumeCompilerAllocator()),
          literals_(detail::PlumeCompilerAllocator()), registers_(detail::PlumeCompilerAllocator()),
          emitted_(detail::PlumeCompilerAllocator()),
          temporaries_(detail::PlumeCompilerAllocator()) {
    }

    Result<PlumeCompiledVmScript> Run() noexcept {
        if (auto prepared = Prepare(); !prepared) {
            return Result<PlumeCompiledVmScript>::Failure(prepared.Error());
        }

        Declare();
        const Span<const PlumeIrInstruction> instructions = script_.Instructions();
        for (uint32 index = 0; index < instructions.Size(); ++index) {
            if (!live_[index]) {
                continue;
            }

            if (auto emitted = EmitInstruction(index, instructions[index]); !emitted) {
                if (emitted.Error() == ErrorCode::CapacityExceeded) {
                    Log::Error(LogPlumeCompiler,
                               "Plume VM backend ran out of registers at IR instruction {Index} "
                               "(limit {Limit})",
                               index, PlumeVmMaxRegisters);
                }

                return Result<PlumeCompiledVmScript>::Failure(emitted.Error());
            }
        }

        if (auto emitted = Emit(PlumeVmOp::Done); !emitted) {
            return Result<PlumeCompiledVmScript>::Failure(emitted.Error());
        }

        if (auto checked = CheckFormatLimits(); !checked) {
            return Result<PlumeCompiledVmScript>::Failure(checked.Error());
        }

        builder_.SetRegisterCount(static_cast<uint16>(registers_.Count()));
        PlumeCompiledVmScript compiled;
        if (auto finished = builder_.Finish(compiled.bytecode); !finished) {
            return Result<PlumeCompiledVmScript>::Failure(finished.Error());
        }

        // done은 VM 명령 수에 넣지 않는다.
        compiled.instructionCount = instructionCount_ - 1;
        compiled.registerCount = registers_.Count();
        compiled.literalCount = static_cast<uint32>(literals_.Count());
        compiled.uniformCount = static_cast<uint32>(script_.Uniforms().Size());
        return Result<PlumeCompiledVmScript>::Success(Move(compiled));
    }

private:
    // 형식 칸 상한(7.10절)을 조립기 Finish 전에 확인한다. 넘으면 어느 칸인지 Error 로그를 남긴다.
    Result<void> CheckFormatLimits() const noexcept {
        // 두 상한 안이면 상수와 uniform 합은 형식 상한 안이다.
        static_assert(PlumeVmBuilderMaxLiterals + PlumeIrMaxUniforms <= PlumeVmMaxConstants);
        const usize literalCount = literals_.Count();
        if (literalCount > PlumeVmBuilderMaxLiterals) {
            Log::Error(LogPlumeCompiler,
                       "Plume VM backend needs {Count} literal constants (limit {Limit})",
                       literalCount, PlumeVmBuilderMaxLiterals);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (codeWords_ > PlumeVmMaxCodeWords) {
            Log::Error(LogPlumeCompiler,
                       "Plume VM backend needs {Count} code words (limit {Limit})", codeWords_,
                       PlumeVmMaxCodeWords);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        return Result<void>::Success();
    }

    // 산 값 표시, 마지막 사용, 산 Project 목록을 만든다.
    Result<void> Prepare() noexcept {
        const Span<const PlumeIrInstruction> instructions = script_.Instructions();
        const usize count = instructions.Size();
        if (!live_.TryResize(count) || !lastUse_.TryResize(count) || !words_.TryResize(count)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < count; ++index) {
            live_[index] = false;
            lastUse_[index] = BackendNoUse;
            words_[index] = PlumeVmDiscardOperand;
        }

        for (usize index = count; index-- > 0;) {
            const PlumeIrInstruction& instruction = instructions[index];
            if (BackendIsEffect(instruction.kind)) {
                live_[index] = true;
            }

            if (!live_[index]) {
                continue;
            }

            for (PlumeIrValue operand : script_.Operands(instruction)) {
                live_[operand.index] = true;
            }
        }

        for (usize index = 0; index < count; ++index) {
            const PlumeIrInstruction& instruction = instructions[index];
            if (!live_[index]) {
                continue;
            }

            if (instruction.kind == PlumeIrKind::Project) {
                const uint64 key = BackendProjectionKey(script_.Operands(instruction)[0].index,
                                                        instruction.immediate);
                if (!projections_.Insert(key, static_cast<uint32>(index))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                // Project의 피연산자는 register 사용이 아니다(출력 register는 여러 출력 명령이
                // 준다).
                continue;
            }

            for (PlumeIrValue operand : script_.Operands(instruction)) {
                lastUse_[operand.index] = static_cast<uint32>(index);
            }
        }

        return Result<void>::Success();
    }

    void Declare() noexcept {
        for (const PlumeVmDataSetLayout& layout : script_.DataSets()) {
            builder_.AddDataSet(layout);
        }

        for (uint32 index = 0; index < script_.ExternalCount(); ++index) {
            const PlumeIrExternal external = script_.External(index);
            builder_.AddExternal(external.portSlot, external.name,
                                 static_cast<uint8>(external.inputs.Size()),
                                 static_cast<uint8>(external.outputs.Size()), external.flags);
        }

        for (uint32 index = 0; index < script_.StatScopeCount(); ++index) {
            builder_.AddStatScope(script_.StatScope(index));
        }

        // IR 조립기가 uniform 수를 PlumeIrMaxUniforms(< 2^16) 안으로 막는다.
        builder_.SetUniformCount(static_cast<uint16>(script_.Uniforms().Size()));
    }

    // 같은 bit 상수는 한 slot을 같이 쓴다.
    Result<uint16> LiteralWord(uint32 bits) noexcept {
        if (const uint16* existing = literals_.Find(bits)) {
            return Result<uint16>::Success(*existing);
        }

        const uint16 word = builder_.LiteralBits(bits);
        if (auto inserted = literals_.Insert(bits, word); !inserted) {
            return Result<uint16>::Failure(inserted.Error());
        }

        return Result<uint16>::Success(word);
    }

    static bool IsRegister(uint16 word) noexcept {
        return word != PlumeVmDiscardOperand && (word & PlumeVmConstantBit) == 0;
    }

    // index 명령에서 마지막으로 쓰인 피연산자 register를 돌려준다(같은 값은 한 번).
    Result<void> ReleaseDying(uint32 index, Span<const PlumeIrValue> operands) noexcept {
        for (usize position = 0; position < operands.Size(); ++position) {
            const uint32 value = operands[position].index;
            bool repeated = false;
            for (usize earlier = 0; earlier < position; ++earlier) {
                repeated = repeated || operands[earlier].index == value;
            }

            if (repeated || lastUse_[value] != index || !IsRegister(words_[value])) {
                continue;
            }

            if (auto released = registers_.Release(words_[value]); !released) {
                return released;
            }
        }

        return Result<void>::Success();
    }

    Result<uint16> NewRegister(uint32 value) noexcept {
        auto reg = registers_.Acquire();
        if (reg) {
            words_[value] = reg.Value();
        }

        return reg;
    }

    // multi 명령 output번 출력의 산 Project 값 번호다(없으면 BackendNoUse).
    uint32 FindProjection(uint32 multi, uint32 output) const noexcept {
        const uint32* value = projections_.Find(BackendProjectionKey(multi, output));
        return value != nullptr ? *value : BackendNoUse;
    }

    // emitted_를 피연산자로 VM 명령 하나를 내고 word 수(opcode 포함)를 센다.
    Result<void> Emit(PlumeVmOp op) noexcept {
        builder_.Emit(op, emitted_.View());
        ++instructionCount_;
        codeWords_ += 1 + emitted_.Size();
        emitted_.Clear();
        return Result<void>::Success();
    }

    Result<void> PushWord(uint16 word) noexcept {
        return emitted_.TryPushBack(word);
    }

    Result<void> PushOperands(Span<const PlumeIrValue> operands) noexcept {
        for (PlumeIrValue operand : operands) {
            if (auto pushed = PushWord(words_[operand.index]); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 여러 출력 명령의 출력 register를 받아 emitted_에 붙인다. 산 출력이 없을 때 discard가 참이면
    // 버림 word, 거짓이면 임시 register다(temporaries_에 남겨 명령 뒤 ReleaseTemporaries가
    // 돌려준다).
    Result<void> PushMultiOutputs(uint32 index, uint32 outputCount, bool discard) noexcept {
        temporaries_.Clear();
        for (uint32 output = 0; output < outputCount; ++output) {
            const uint32 projection = FindProjection(index, output);
            uint16 word = PlumeVmDiscardOperand;
            if (projection != BackendNoUse) {
                auto reg = NewRegister(projection);
                if (!reg) {
                    return Result<void>::Failure(reg.Error());
                }

                word = reg.Value();
            } else if (!discard) {
                auto reg = registers_.Acquire();
                if (!reg) {
                    return Result<void>::Failure(reg.Error());
                }

                word = reg.Value();
                if (auto kept = temporaries_.TryPushBack(word); !kept) {
                    return kept;
                }
            }

            if (auto pushed = PushWord(word); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReleaseTemporaries() noexcept {
        for (uint16 temporary : temporaries_) {
            if (auto released = registers_.Release(temporary); !released) {
                return released;
            }
        }

        temporaries_.Clear();
        return Result<void>::Success();
    }

    Result<void> EmitInstruction(uint32 index, const PlumeIrInstruction& instruction) noexcept {
        const Span<const PlumeIrValue> operands = script_.Operands(instruction);
        emitted_.Clear();
        switch (instruction.kind) {
        case PlumeIrKind::Constant: {
            auto word = LiteralWord(instruction.immediate);
            if (!word) {
                return Result<void>::Failure(word.Error());
            }

            words_[index] = word.Value();
            return Result<void>::Success();
        }
        case PlumeIrKind::Uniform:
            // IR 조립기가 uniform 번호를 PlumeIrMaxUniforms(VM 조립기 Uniform 상한) 안으로 막는다.
            words_[index] = builder_.Uniform(static_cast<uint16>(instruction.immediate));
            return Result<void>::Success();
        case PlumeIrKind::Project:
            return Result<void>::Success();
        case PlumeIrKind::Compute: {
            if (auto pushed = PushOperands(operands); !pushed) {
                return pushed;
            }

            // 계산은 행마다 입력을 읽은 뒤 쓰므로 여기서 끝나는 입력 register를 결과에 다시 쓸 수
            // 있다.
            if (auto released = ReleaseDying(index, operands); !released) {
                return released;
            }

            auto reg = NewRegister(index);
            if (!reg) {
                return Result<void>::Failure(reg.Error());
            }

            if (auto pushed = PushWord(reg.Value()); !pushed) {
                return pushed;
            }

            return Emit(instruction.op);
        }
        case PlumeIrKind::Input: {
            auto reg = NewRegister(index);
            if (!reg) {
                return Result<void>::Failure(reg.Error());
            }

            const uint16 words[] = {instruction.dataSet, static_cast<uint16>(instruction.immediate),
                                    reg.Value()};
            if (auto pushed = emitted_.TryAppend(Span<const uint16>(words, 3)); !pushed) {
                return pushed;
            }

            return Emit(BackendInputOp(instruction.componentKind, instruction.noAdvance));
        }
        case PlumeIrKind::ExecIndex: {
            auto reg = NewRegister(index);
            if (!reg) {
                return Result<void>::Failure(reg.Error());
            }

            if (auto pushed = PushWord(reg.Value()); !pushed) {
                return pushed;
            }

            return Emit(PlumeVmOp::ExecIndex);
        }
        case PlumeIrKind::ExternalCall: {
            if (auto pushed = PushWord(static_cast<uint16>(instruction.immediate)); !pushed) {
                return pushed;
            }

            if (auto pushed = PushOperands(operands); !pushed) {
                return pushed;
            }

            // 외부 함수 출력은 입력과 겹치지 않게 입력 register를 돌려주기 전에 받는다. 쓰지 않는
            // 출력은 버림 word다.
            const uint32 outputs =
                static_cast<uint32>(script_.External(instruction.immediate).outputs.Size());
            if (auto pushed = PushMultiOutputs(index, outputs, true); !pushed) {
                return pushed;
            }

            if (auto released = ReleaseDying(index, operands); !released) {
                return released;
            }

            return Emit(PlumeVmOp::ExternalFuncCall);
        }
        case PlumeIrKind::AcquireId: {
            if (auto pushed = PushWord(instruction.dataSet); !pushed) {
                return pushed;
            }

            // acquire_id 출력 자리는 register만 받으므로 쓰지 않는 출력도 임시 register를 준다.
            if (auto pushed = PushMultiOutputs(index, PlumeIrAcquireIdOutputCount, false);
                !pushed) {
                return pushed;
            }

            if (auto emitted = Emit(PlumeVmOp::AcquireId); !emitted) {
                return emitted;
            }

            return ReleaseTemporaries();
        }
        case PlumeIrKind::AcquireIndex:
        case PlumeIrKind::UpdateId: {
            const uint16 words[] = {instruction.dataSet, words_[operands[0].index]};
            if (auto pushed = emitted_.TryAppend(Span<const uint16>(words, 2)); !pushed) {
                return pushed;
            }

            if (auto released = ReleaseDying(index, operands); !released) {
                return released;
            }

            return Emit(instruction.kind == PlumeIrKind::AcquireIndex ? PlumeVmOp::AcquireIndex
                                                                      : PlumeVmOp::UpdateId);
        }
        case PlumeIrKind::Output: {
            const uint16 words[] = {instruction.dataSet, static_cast<uint16>(instruction.immediate),
                                    words_[operands[0].index]};
            if (auto pushed = emitted_.TryAppend(Span<const uint16>(words, 3)); !pushed) {
                return pushed;
            }

            if (auto released = ReleaseDying(index, operands); !released) {
                return released;
            }

            return Emit(BackendOutputOp(instruction.componentKind));
        }
        case PlumeIrKind::EnterStat: {
            if (auto pushed = PushWord(static_cast<uint16>(instruction.immediate)); !pushed) {
                return pushed;
            }

            return Emit(PlumeVmOp::EnterStatScope);
        }
        case PlumeIrKind::ExitStat:
            return Emit(PlumeVmOp::ExitStatScope);
        }

        return Result<void>::Success();
    }

    const PlumeIrScript& script_;
    Array<bool> live_;
    Array<uint32> lastUse_;
    Array<uint16> words_;
    // 열쇠(BackendProjectionKey) → 산 Project 값 번호.
    HashMap<uint64, uint32> projections_;
    // 상수 bit → 피연산자 word.
    HashMap<uint32, uint16> literals_;
    BackendRegisters registers_;
    Array<uint16> emitted_;
    Array<uint16> temporaries_;
    PlumeVmProgramBuilder builder_;
    uint32 instructionCount_ = 0;
    usize codeWords_ = 0;
};

} // namespace

Result<PlumeCompiledVmScript> CompilePlumeIrToVm(const PlumeIrScript& script) noexcept {
    VmBackend backend(script);
    return backend.Run();
}

} // namespace rocks
