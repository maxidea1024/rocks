#include "PlumeVmChunk.h"
#include "PlumeVmExternalContextAccess.h"

#include <Base/NumericLimits.h>
#include <Core/Math/Float16.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>

// 폭과 무관한 명령(데이터셋 입출력·남김·행 번호·외부 함수·영속 ID·통계)이다
// (Docs/Design/Plume/07-PlumeVm.ko.md 7.5·7.6·7.12·7.14·7.15절). chunk의 유효 행만 다룬다.

namespace rocks::detail {

namespace {

constexpr uint32 KeepBit = 0x80000000u;
constexpr uint32 FloatExponentMask = 0x7F800000u;
constexpr uint16 HalfExponentMask = 0x7C00u;
constexpr uint32 MaxExternalOperands = PlumeVmMaxExternalOperands;

uint32 OperandStep(uint16 word) noexcept {
    return PlumeVmIsConstant(word) ? 0u : 1u;
}

// (row, site)가 지금 보고보다 앞서면 바꾼다(가장 작은 행, 같은 행이면 앞 명령).
void NoteNaN(PlumeVmChunkContext& context, uint32 site, uint16 dataSet, uint16 component,
             PlumeVmComponentKind kind, int32 row) noexcept {
    PlumeVmNaNReport& nan = context.nan;
    if (nan.found && (nan.row < row || (nan.row == row && nan.site <= site))) {
        return;
    }

    nan.found = true;
    nan.site = site;
    nan.dataSet = dataSet;
    nan.component = component;
    nan.kind = kind;
    nan.row = row;
}

void RunInput(PlumeVmChunkContext& context, const PlumeVmOpInfo& info,
              const uint16* words) noexcept {
    const PlumeVmDataSetBinding& binding = *context.dataSets[words[0]].binding;
    const uint16 component = words[1];
    uint32* out = PlumeVmRegister(context, words[2]);
    const usize first = static_cast<usize>(binding.inputOffset) +
                        (info.noAdvance ? 0u : static_cast<usize>(context.chunkStart));
    const usize step = info.noAdvance ? 0u : 1u;
    const usize rows = static_cast<usize>(context.rowCount);
    switch (info.component) {
    case PlumeVmComponentKind::Float: {
        const float* column = binding.inputFloat[component] + first;
        for (usize row = 0; row < rows; ++row) {
            out[row] = platform::BitCast<uint32>(column[row * step]);
        }

        break;
    }
    case PlumeVmComponentKind::Int32: {
        const int32* column = binding.inputInt32[component] + first;
        for (usize row = 0; row < rows; ++row) {
            out[row] = static_cast<uint32>(column[row * step]);
        }

        break;
    }
    case PlumeVmComponentKind::Half: {
        const uint16* column = binding.inputHalf[component] + first;
        for (usize row = 0; row < rows; ++row) {
            out[row] = platform::BitCast<uint32>(Float16::FromBits(column[row * step]).ToFloat());
        }

        break;
    }
    }

    for (usize row = rows; row < context.laneRows; ++row) {
        out[row] = 0;
    }
}

void RunAcquireIndex(PlumeVmChunkContext& context, const uint16* words) noexcept {
    PlumeVmChunkDataSet& state = context.dataSets[words[0]];
    const uint32* mask = PlumeVmOperand(context, words[1]);
    const uint32 step = OperandStep(words[1]);
    int32 kept = 0;
    for (int32 row = 0; row < context.rowCount; ++row) {
        if ((mask[static_cast<usize>(row) * step] & KeepBit) != 0) {
            state.keptRows[kept++] = row;
        }
    }

    state.keptCount = kept;
}

void RunOutput(PlumeVmChunkContext& context, const PlumeVmOpInfo& info, const uint16* words,
               uint32 site) noexcept {
    const uint16 dataSet = words[0];
    const uint16 component = words[1];
    const PlumeVmChunkDataSet& state = context.dataSets[dataSet];
    const PlumeVmDataSetBinding& binding = *state.binding;
    const uint32* value = PlumeVmOperand(context, words[2]);
    const uint32 step = OperandStep(words[2]);
    const usize base = static_cast<usize>(state.writeBase);
    switch (info.component) {
    case PlumeVmComponentKind::Float: {
        float* column = binding.outputFloat[component] + base;
        for (int32 kept = 0; kept < state.keptCount; ++kept) {
            const int32 row = state.keptRows[kept];
            const uint32 bits = value[static_cast<usize>(row) * step];
            column[kept] = platform::BitCast<float>(bits);
            if (context.checkNaN && (bits & FloatExponentMask) == FloatExponentMask) {
                NoteNaN(context, site, dataSet, component, info.component,
                        context.chunkStart + row);
            }
        }

        break;
    }
    case PlumeVmComponentKind::Int32: {
        int32* column = binding.outputInt32[component] + base;
        for (int32 kept = 0; kept < state.keptCount; ++kept) {
            column[kept] =
                static_cast<int32>(value[static_cast<usize>(state.keptRows[kept]) * step]);
        }

        break;
    }
    case PlumeVmComponentKind::Half: {
        uint16* column = binding.outputHalf[component] + base;
        for (int32 kept = 0; kept < state.keptCount; ++kept) {
            const int32 row = state.keptRows[kept];
            const float source = platform::BitCast<float>(value[static_cast<usize>(row) * step]);
            const uint16 bits = Float16::FromFloat(source).bits;
            column[kept] = bits;
            if (context.checkNaN && (bits & HalfExponentMask) == HalfExponentMask) {
                NoteNaN(context, site, dataSet, component, info.component,
                        context.chunkStart + row);
            }
        }

        break;
    }
    }
}

void RunExecIndex(PlumeVmChunkContext& context, const uint16* words) noexcept {
    uint32* out = PlumeVmRegister(context, words[0]);
    for (uint32 row = 0; row < context.laneRows; ++row) {
        out[row] = static_cast<uint32>(context.chunkStart) + row;
    }
}

ErrorCode RunExternal(PlumeVmChunkContext& context, const uint16* words, uint32 site) noexcept {
    const uint16 index = words[0];
    const PlumeVmExternalDecl decl = context.program->External(index);
    const PlumeVmBoundExternal& bound = context.externals[index];
    const uint16* operands = words + 1;
    const uint32* inputs[MaxExternalOperands];
    uint32 inputSteps[MaxExternalOperands];
    uint32* outputs[MaxExternalOperands];
    for (uint32 input = 0; input < decl.inputCount; ++input) {
        inputs[input] = PlumeVmOperand(context, operands[input]);
        inputSteps[input] = OperandStep(operands[input]);
    }

    for (uint32 output = 0; output < decl.outputCount; ++output) {
        const uint16 word = operands[decl.inputCount + output];
        outputs[output] =
            word == PlumeVmDiscardOperand ? context.discard : PlumeVmRegister(context, word);
        // 함수가 쓰지 않은 행·꼬리 lane이 앞 chunk 값을 물려받지 않게 0으로 시작한다(결과가 chunk
        // 분할·병렬과 무관해야 한다). 입력과 같은 register면 이미 이 chunk 값이라 지우지 않는다.
        bool aliasesInput = false;
        for (uint32 input = 0; input < decl.inputCount; ++input) {
            aliasesInput = aliasesInput || operands[input] == word;
        }

        if (!aliasesInput) {
            platform::MemorySet(outputs[output], 0,
                                static_cast<usize>(context.laneRows) * sizeof(uint32));
        }
    }

    PlumeVmExternalContextAccess::Fields fields;
    fields.inputs = inputs;
    fields.inputSteps = inputSteps;
    fields.outputs = outputs;
    fields.userData = bound.userData;
    fields.rowCount = context.rowCount;
    fields.startRow = context.chunkStart;
    fields.inputCount = decl.inputCount;
    fields.outputCount = decl.outputCount;
    fields.seed = context.seed;
    fields.site = site;
    fields.randomCounters =
        (decl.flags & PlumeVmExternalUsesRandomCounter) != 0 ? context.randomCounters : nullptr;
    PlumeVmExternalContext external;
    PlumeVmExternalContextAccess::Fill(external, fields);
    return bound.function(external);
}

// 행마다 (ID, 남음)을 실행 행 자리에 적는다. 표 갱신은 후처리가 행 순서로 한다(7.6절).
void RunUpdateId(PlumeVmChunkContext& context, const uint16* words) noexcept {
    PlumeVmChunkDataSet& state = context.dataSets[words[0]];
    const uint32* ids = PlumeVmOperand(context, words[1]);
    const uint32 step = OperandStep(words[1]);
    int32 kept = 0;
    for (int32 row = 0; row < context.rowCount; ++row) {
        const usize at = static_cast<usize>(context.chunkStart + row);
        state.updateIds[at] = static_cast<int32>(ids[static_cast<usize>(row) * step]);
        const bool alive = kept < state.keptCount && state.keptRows[kept] == row;
        state.updateKept[at] = alive ? 1 : 0;
        kept += alive ? 1 : 0;
    }
}

// 행 r은 실행 시작 free 목록의 끝에서 r번째 ID를 받는다(7.6절).
void RunAcquireId(PlumeVmChunkContext& context, const uint16* words) noexcept {
    const PlumeVmChunkDataSet& state = context.dataSets[words[0]];
    PlumeVmIdTable& table = *state.binding->ids;
    uint32* idOut = PlumeVmRegister(context, words[1]);
    uint32* tagOut = PlumeVmRegister(context, words[2]);
    for (int32 row = 0; row < context.rowCount; ++row) {
        const int32 executionRow = context.chunkStart + row;
        const int32 id =
            table.freeIds[static_cast<usize>(state.freeCountAtStart - 1 - executionRow)];
        idOut[row] = static_cast<uint32>(id);
        tagOut[row] = static_cast<uint32>(table.acquireTag);
        table.spawnedIds[static_cast<usize>(state.spawnedCountAtStart + executionRow)] = id;
    }

    for (uint32 row = static_cast<uint32>(context.rowCount); row < context.laneRows; ++row) {
        idOut[row] = 0;
        tagOut[row] = 0;
    }
}

void RunEnterStat(PlumeVmChunkContext& context, const uint16* words) noexcept {
    if (!context.collectStats) {
        return;
    }

    context.statScopes[context.statDepth] = words[0];
    context.statStart[context.statDepth] = platform::MonotonicNanoseconds();
    ++context.statDepth;
}

void RunExitStat(PlumeVmChunkContext& context) noexcept {
    if (!context.collectStats) {
        return;
    }

    --context.statDepth;
    const uint64 elapsed = platform::MonotonicNanoseconds() - context.statStart[context.statDepth];
    platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(
        &context.statNanoseconds[context.statScopes[context.statDepth]], elapsed);
}

} // namespace

int32 PlumeVmDivideInt(int32 a, int32 b) noexcept {
    if (b == 0) {
        return 0;
    }

    if (b == -1 && a == NumericLimits<int32>::Min()) {
        return NumericLimits<int32>::Max();
    }

    return a / b;
}

float PlumeVmHalfToFloat(uint32 slot) noexcept {
    return Float16::FromBits(static_cast<uint16>(slot & 0xFFFFu)).ToFloat();
}

ErrorCode RunPlumeVmSharedOp(PlumeVmChunkContext& context, uint32 offset) noexcept {
    const PlumeVmOpInfo& info = PlumeVmOpInfoOf(static_cast<PlumeVmOp>(context.code[offset]));
    const uint16* words = context.code + offset + 1;
    switch (info.form) {
    case PlumeVmOpForm::Input:
        RunInput(context, info, words);
        break;
    case PlumeVmOpForm::Output:
        RunOutput(context, info, words, offset);
        break;
    case PlumeVmOpForm::AcquireIndex:
        RunAcquireIndex(context, words);
        break;
    case PlumeVmOpForm::ExecIndex:
        RunExecIndex(context, words);
        break;
    case PlumeVmOpForm::External:
        return RunExternal(context, words, offset);
    case PlumeVmOpForm::UpdateId:
        RunUpdateId(context, words);
        break;
    case PlumeVmOpForm::AcquireId:
        RunAcquireId(context, words);
        break;
    case PlumeVmOpForm::EnterStat:
        RunEnterStat(context, words);
        break;
    case PlumeVmOpForm::ExitStat:
        RunExitStat(context);
        break;
    case PlumeVmOpForm::Compute:
    case PlumeVmOpForm::Done:
        break;
    }

    return ErrorCode::None;
}

} // namespace rocks::detail
