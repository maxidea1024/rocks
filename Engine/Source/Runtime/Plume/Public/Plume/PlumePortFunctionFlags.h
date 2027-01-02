#pragma once

#include <Base/Types.h>

namespace rocks {

// 포트 함수 성질 bit다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.2절).
// - Member: 포트를 입력으로 받는다(UE bMemberFunction). 서술에는 늘 켠다(PUD247).
// - RequiresExecPin: 부수 효과가 있어 맵 사슬 순서를 지킨다(외부 함수 순수 마커가 꺼진다).
// - RequiresSerial: 여러 worker에서 동시에 불리면 안 된다(VM 실행을 한 스레드로 — PUD248).
// - Read·Write: 시뮬레이션 단계 쓰기 대상 판정(PU10).
// - Hidden: 메뉴에 안 나온다. SoftDeprecated: 메뉴에 안 나오고 노드 Info 진단.
// - Experimental: 노드에 실험 문구. CompileTagGenerator: 컴파일 태그를 만든다(PUO19).
// - UsesRandomCounter: 행 난수 카운터를 쓴다(외부 함수 flag PlumeVmExternalUsesRandomCounter로
//   옮긴다 — 09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.6절, UE Context.GetRandCounters).
// - VariadicInputs·VariadicOutputs: 서술 인자 말고 그 방향의 이름 핀을 더 받는다(UE
//   FNiagaraFunctionSignature VariadicInput·VariadicOutput — Docs/Design/Plume/
//   12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.3절). 핀은 고정 핀 뒤, 노드 핀
//   차례이고 타입은 서술 variadicTypes 안이다.
enum class PlumePortFunctionFlags : uint16 {
    None = 0,
    Member = 1u << 0,
    RequiresExecPin = 1u << 1,
    RequiresSerial = 1u << 2,
    Read = 1u << 3,
    Write = 1u << 4,
    Hidden = 1u << 5,
    SoftDeprecated = 1u << 6,
    Experimental = 1u << 7,
    CompileTagGenerator = 1u << 8,
    UsesRandomCounter = 1u << 9,
    VariadicInputs = 1u << 10,
    VariadicOutputs = 1u << 11,
};

// 아는 bit 전부다.
inline constexpr uint16 PlumePortKnownFunctionFlags = 0x0FFF;

constexpr PlumePortFunctionFlags operator|(PlumePortFunctionFlags left,
                                           PlumePortFunctionFlags right) noexcept {
    return static_cast<PlumePortFunctionFlags>(static_cast<uint16>(left) |
                                               static_cast<uint16>(right));
}

constexpr PlumePortFunctionFlags operator&(PlumePortFunctionFlags left,
                                           PlumePortFunctionFlags right) noexcept {
    return static_cast<PlumePortFunctionFlags>(static_cast<uint16>(left) &
                                               static_cast<uint16>(right));
}

// value에 flag가 켜져 있는지다.
constexpr bool HasPlumePortFunctionFlag(PlumePortFunctionFlags value,
                                        PlumePortFunctionFlags flag) noexcept {
    return (value & flag) != PlumePortFunctionFlags::None;
}

} // namespace rocks
