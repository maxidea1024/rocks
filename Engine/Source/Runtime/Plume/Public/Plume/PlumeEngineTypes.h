#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 엔진 상수 표가 쓰는 비내장 타입이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절
// 읽기 규칙 4).
// - enum PlumeExecutionState: UE ENiagaraExecutionState 값(PlumeExecutionState.h).
// - struct PlumeEmitterId{ID: int}: UE FNiagaraEmitterID.
//
// 사용 예:
//   if (auto registered = RegisterPlumeEngineTypes(); !registered) { /* OutOfMemory 등 */ }
//   auto state = PlumeTypeRegistry::Find(PlumeExecutionStateTypeName);
namespace rocks {

inline constexpr StringView PlumeExecutionStateTypeName = "PlumeExecutionState";
inline constexpr StringView PlumeEmitterIdTypeName = "PlumeEmitterId";

// 두 타입을 타입 등록표에 등록한다. 몇 번 불러도 같은 번호다(같은 정의 재등록). 오류:
// PlumeTypeRegistry::RegisterEnum·RegisterStruct 오류(OutOfMemory·CapacityExceeded, 같은 이름의
// 다른 정의가 먼저 있으면 AlreadyExists).
ROCKS_PLUME_API Result<void> RegisterPlumeEngineTypes() noexcept;

} // namespace rocks
