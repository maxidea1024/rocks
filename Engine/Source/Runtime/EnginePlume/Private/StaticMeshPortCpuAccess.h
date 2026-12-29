#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct PlumeCompiledSystemData;

// function이 메시 정점(CPU 읽기)을 쓰는가다(UE FunctionNeedsCpuAccess 2506 — Docs/Design/Plume/
// 09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.4절 메시 검사의 목록). 안전 목록(IsValid,
// bounds·변환·속도, SetInstanceIndex, 소켓 함수 열여섯) 밖이면 참이다. 런타임 메시 검사만 쓴다
// (편집기 문제는 두지 않는다 — PUD359).
bool StaticMeshFunctionNeedsCpuAccess(StringView function) noexcept;

// 컴파일 결과의 모든 스크립트에서 포트 근원 source로 부르는 함수 가운데 CPU 읽기가 필요한 것이
// 있는가다(9.20.4절 메시 검사 4 — UE bAllowCPUAccess 검사의 "CPU 이미터가 쓰는 함수"). compiled가
// null이면 거짓이다.
bool StaticMeshPortCallsNeedCpuAccess(const PlumeCompiledSystemData* compiled,
                                      uint32 source) noexcept;

// 포트 근원 source로 UV 찾기 함수(GetTriangleCoordAtUV·GetTriangleCoordInAabb)를 부르는가다(UE
// UvMappingUsage — Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.5절 초기화
// 8). compiled가 null이면 거짓이다.
bool StaticMeshPortCallsUvLookup(const PlumeCompiledSystemData* compiled, uint32 source) noexcept;

} // namespace rocks
