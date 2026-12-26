#pragma once

#include <Base/Types.h>
#include <Plume/PlumeScriptRole.h>

namespace rocks {

// 포트 함수 roles bit 하나다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.2절).
constexpr uint32 PlumePortRoleBit(PlumeScriptRole role) noexcept {
    return 1u << static_cast<uint32>(role);
}

// 서술 roles에 쓸 수 있는 bit다(보이는 단계 자리 — 숨은 자리·단계가 아닌 자리는 등록 오류).
inline constexpr uint32 PlumePortAllowedRoleBits =
    PlumePortRoleBit(PlumeScriptRole::ParticleSpawn) |
    PlumePortRoleBit(PlumeScriptRole::ParticleUpdate) |
    PlumePortRoleBit(PlumeScriptRole::ParticleEvent) |
    PlumePortRoleBit(PlumeScriptRole::ParticleSimulationStage) |
    PlumePortRoleBit(PlumeScriptRole::EmitterSpawn) |
    PlumePortRoleBit(PlumeScriptRole::EmitterUpdate) |
    PlumePortRoleBit(PlumeScriptRole::SystemSpawn) |
    PlumePortRoleBit(PlumeScriptRole::SystemUpdate);

// 컴파일 자리 role에서 roles 함수를 부를 수 있는지다(UE IsSupportedUsageContextForBitmask와 동치
// 자리 규칙 — NiagaraScript.h:997). roles 0은 모두 허용이다. 보간 생성은 입자 생성 bit로 본다.
// GPU 합본(ParticleGpuCompute)은 합본에 든 단계마다 따로 판정하므로(PU9) 여기서는 거짓이다.
// 단계가 아닌 자리(Function·Module·DynamicInput)도 거짓이다.
ROCKS_PLUME_API bool PlumePortRoleAllowed(uint32 roles, PlumeScriptRole role) noexcept;

} // namespace rocks
