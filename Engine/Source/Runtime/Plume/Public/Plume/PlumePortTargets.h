#pragma once

#include <Base/Types.h>

namespace rocks {

// 포트·포트 함수가 도는 시뮬레이션 대상 bit다(Docs/Design/Plume/09-DataPorts/
// 09.7-Pu8aPortFoundation.ko.md 9.7.2절, UE bSupportsCPU·bSupportsGPU·CanExecuteOnTarget).
enum class PlumePortTargets : uint8 {
    None = 0,
    Cpu = 1u << 0,
    Gpu = 1u << 1,
};

// 아는 bit 전부다.
inline constexpr uint8 PlumePortKnownTargets = 0x03;

constexpr PlumePortTargets operator|(PlumePortTargets left, PlumePortTargets right) noexcept {
    return static_cast<PlumePortTargets>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

constexpr PlumePortTargets operator&(PlumePortTargets left, PlumePortTargets right) noexcept {
    return static_cast<PlumePortTargets>(static_cast<uint8>(left) & static_cast<uint8>(right));
}

// value가 flags를 모두 가지는지다.
constexpr bool HasAllPlumePortTargets(PlumePortTargets value, PlumePortTargets flags) noexcept {
    return (value & flags) == flags;
}

} // namespace rocks
