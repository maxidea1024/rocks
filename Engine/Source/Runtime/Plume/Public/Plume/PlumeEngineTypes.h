#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 엔진 상수 표가 쓰는 비내장 타입이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절
// 읽기 규칙 4).
// - enum PlumeExecutionState: UE ENiagaraExecutionState 값(PlumeExecutionState.h).
// - enum PlumeExecutionStateSource: UE ENiagaraExecutionStateSource 값
//   (PlumeExecutionStateSource.h — System.·Emitter.ExecutionStateSource, 06.12.24절).
// - enum PlumeExecutionStateManagement: UE ENiagaraExecutionStateManagement 값
//   (PlumeExecutionStateManagement.h — Emitter State 규모 판정 반응, 06.12.24절).
// - struct PlumeEmitterId{ID: int}: UE FNiagaraEmitterID.
// - struct PlumeSpawnInfo{Count: int, InterpStartDt: float, IntervalDt: float, SpawnGroup: int}:
//   UE FNiagaraSpawnInfo — clearEachFrame(06.12.23절 PUD124). 이미터 생성 모듈이 쓰고 런타임이
//   생성 수를 모은다(8.5절).
// - struct PlumeRandInfo{Seed1, Seed2, Seed3: int}: UE FNiagaraRandInfo(Get Random Info 출력).
// - struct PlumeMeshTriCoordinate{Tri: int, BaryCoord: vec3}: UE FMeshTriCoordinate(메시 포트
// 삼각형
//   좌표, 09-DataPorts/09.20.8절). 기본값은 0이다(UE C++ 생성자의 Tri −1은 옮기지 않는다).
// 컴파일 상수(06-ScriptGraphAndCompile/06.12.11-Composition.ko.md)의 enum도 여기서 등록한다.
// - enum PlumeSimTarget: Emitter.SimulationTarget(UE ENiagaraSimTarget — Cpu 0·Gpu 1).
// - enum PlumeCompileUsage: Script.Usage(PlumeCompileUsage.h).
// - enum PlumeScriptContext: Script.Context(PlumeScriptContext.h).
// - enum PlumeFunctionDebugState: Function.DebugState(UE ENiagaraFunctionDebugState — NoDebug
// 0·Basic 1).
//   C++ enum은 호출 노드 속성이 쓰는 PlumeSchema의 PlumeFunctionDebugState이고, 여기는 값 상수만
//   둔다 (Plume은 PlumeSchema에 기대지 않는다).
// 렌더러 정보 포트(09-DataPorts/09.14-Pu8f3RendererInfoPorts.ko.md 9.14.2절) 출력 enum도 여기서
// 등록한다(값은 리플렉션 enum 값, 이름은 UE 항목 이름).
// - enum PlumeRendererSourceMode: UE ENiagaraRendererSourceDataMode(Particles 0·Emitter 1).
// - enum PlumeSpriteAlignment: UE ENiagaraSpriteAlignment.
// - enum PlumeSpriteFacing: UE ENiagaraSpriteFacingMode.
//
// 라이브러리 enum(PlumeLibraryEnums.h — 엔진 스크립트 라이브러리가 쓰는 enum)도 함께 등록한다.
// PlumeTypeRegistry::Find는 엔진 타입 이름을 처음 찾을 때 이 등록을 부른다.
//
// 사용 예:
//   if (auto registered = RegisterPlumeEngineTypes(); !registered) { /* OutOfMemory 등 */ }
//   auto state = PlumeTypeRegistry::Find(PlumeExecutionStateTypeName);
namespace rocks {

inline constexpr StringView PlumeExecutionStateTypeName = "PlumeExecutionState";
inline constexpr StringView PlumeExecutionStateSourceTypeName = "PlumeExecutionStateSource";
inline constexpr StringView PlumeExecutionStateManagementTypeName = "PlumeExecutionStateManagement";
inline constexpr StringView PlumeEmitterIdTypeName = "PlumeEmitterId";
inline constexpr StringView PlumeSpawnInfoTypeName = "PlumeSpawnInfo";
inline constexpr StringView PlumeRandInfoTypeName = "PlumeRandInfo";
inline constexpr StringView PlumeMeshTriCoordinateTypeName = "PlumeMeshTriCoordinate";
inline constexpr StringView PlumeSimTargetTypeName = "PlumeSimTarget";
inline constexpr StringView PlumeCompileUsageTypeName = "PlumeCompileUsage";
inline constexpr StringView PlumeScriptContextTypeName = "PlumeScriptContext";
inline constexpr StringView PlumeFunctionDebugStateTypeName = "PlumeFunctionDebugState";
inline constexpr StringView PlumeRendererSourceModeTypeName = "PlumeRendererSourceMode";
inline constexpr StringView PlumeSpriteAlignmentTypeName = "PlumeSpriteAlignment";
inline constexpr StringView PlumeSpriteFacingTypeName = "PlumeSpriteFacing";

// Function.DebugState 값이다. 모듈 디버그 그리기(PU17)가 켜지기 전에는 늘 NoDebug다.
inline constexpr int32 PlumeFunctionDebugStateNoDebug = 0;
inline constexpr int32 PlumeFunctionDebugStateBasic = 1;

// 위 타입을 타입 등록표에 등록한다. 몇 번 불러도 같은 번호다(같은 정의 재등록). 오류:
// PlumeTypeRegistry::RegisterEnum·RegisterStruct 오류(OutOfMemory·CapacityExceeded, 같은 이름의
// 다른 정의가 먼저 있으면 AlreadyExists).
ROCKS_PLUME_API Result<void> RegisterPlumeEngineTypes() noexcept;

} // namespace rocks
