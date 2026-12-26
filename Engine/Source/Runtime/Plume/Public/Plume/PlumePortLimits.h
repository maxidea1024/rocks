#pragma once

#include <Base/Types.h>

// 데이터 포트 수·크기 상한이다(Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md 9.8.3절).
// 컴파일(ScriptTooLarge)과 결과 형식 읽기(CorruptData — PU8b2)가 같은 원소 수 상한을 쓴다.
namespace rocks {

// 단계 스크립트 하나의 포트 원소 수 상한이다.
inline constexpr uint32 PlumeMaxScriptPorts = 1024;

// 포트 클래스 하나의 인스턴스 데이터 크기 상한이다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.2절 — 넘는 서술은 등록이 InvalidArgument).
inline constexpr uint32 PlumePortMaxInstanceDataSize = 64 * 1024;

// 포트 인스턴스 데이터 정렬이다(블록 시작과 근원마다의 offset — 9.10.4절).
inline constexpr uint32 PlumePortInstanceDataAlignment = 16;

} // namespace rocks
