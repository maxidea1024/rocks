#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>

#include <Platform/Fatal.h>
#include <Platform/Memory.h>

#include "PlumeVmExternalContextAccess.h"

// 외부 함수 맥락 접근자와 7.13절 해시·난수 기준 식이다(Docs/Design/Plume/07-PlumeVm.ko.md).

namespace rocks {

namespace {

// 외부 함수 Random01의 stream이 site 위 bit를 차지한다(code word 번호 < 2²⁰).
constexpr uint32 ExternalStreamShift = 20;
constexpr float RandomUnit = 1.0f / 16777216.0f; // 2^-24

} // namespace

uint32 PlumeVmHash(uint32 value) noexcept {
    value ^= value >> 16;
    value *= 0x7FEB352Du;
    value ^= value >> 15;
    value *= 0x846CA68Bu;
    value ^= value >> 16;
    return value;
}

float PlumeVmRandom01(uint32 seed, uint32 row, uint32 site) noexcept {
    const uint32 hash = PlumeVmHash(PlumeVmHash(PlumeVmHash(seed) ^ row) ^ site);
    return static_cast<float>(hash >> 8) * RandomUnit;
}

float PlumeVmExternalContext::InputFloat(uint32 input, int32 row) const noexcept {
    return platform::BitCast<float>(InputInt(input, row));
}

int32 PlumeVmExternalContext::InputInt(uint32 input, int32 row) const noexcept {
    return static_cast<int32>(inputs_[input][static_cast<usize>(row) * inputSteps_[input]]);
}

void PlumeVmExternalContext::SetOutputFloat(uint32 output, int32 row, float value) const noexcept {
    outputs_[output][row] = platform::BitCast<uint32>(value);
}

void PlumeVmExternalContext::SetOutputInt(uint32 output, int32 row, int32 value) const noexcept {
    outputs_[output][row] = static_cast<uint32>(value);
}

float PlumeVmExternalContext::Random01(int32 row, uint32 stream) const noexcept {
    return PlumeVmRandom01(seed_, static_cast<uint32>(startRow_ + row),
                           site_ + (stream << ExternalStreamShift));
}

int32 PlumeVmExternalContext::NextRandomCounter(int32 row) const noexcept {
    if (randomCounters_ == nullptr) {
        platform::Fatal("PlumeVm external function used the row random counter without declaring "
                        "PlumeVmExternalUsesRandomCounter");
    }

    // 실행 행 번호로 센다(PUD344 — chunk 안 자리로 세는 UE와 달리 chunk 분할과 무관하다).
    return randomCounters_[startRow_ + row]++;
}

ErrorCode PlumeVmCallRows(const PlumeVmExternalContext& context, int32 firstRow, int32 rowCount,
                          const PlumeVmBoundExternal& bound) noexcept {
    PlumeVmExternalContextAccess::Fields fields = PlumeVmExternalContextAccess::Read(context);
    if (bound.function == nullptr || rowCount <= 0 || firstRow < 0 ||
        firstRow > fields.rowCount - rowCount) {
        return ErrorCode::InvalidArgument;
    }

    // 입력은 행마다 step(상수 0·register 1) slot씩 나아가고 출력은 1 slot씩 나아간다.
    const uint32* inputs[PlumeVmMaxExternalOperands];
    uint32* outputs[PlumeVmMaxExternalOperands];
    for (uint32 input = 0; input < fields.inputCount; ++input) {
        inputs[input] =
            fields.inputs[input] + static_cast<usize>(firstRow) * fields.inputSteps[input];
    }

    for (uint32 output = 0; output < fields.outputCount; ++output) {
        outputs[output] = fields.outputs[output] + firstRow;
    }

    fields.inputs = inputs;
    fields.outputs = outputs;
    fields.userData = bound.userData;
    fields.rowCount = rowCount;
    fields.startRow += firstRow;
    PlumeVmExternalContext rows;
    PlumeVmExternalContextAccess::Fill(rows, fields);
    return bound.function(rows);
}

} // namespace rocks
