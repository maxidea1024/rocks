#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>

#include <Platform/Memory.h>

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

} // namespace rocks
