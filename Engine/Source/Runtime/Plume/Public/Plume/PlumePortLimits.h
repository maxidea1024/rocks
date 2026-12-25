#pragma once

#include <Base/Types.h>

// 데이터 포트 수 상한이다(Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md 9.8.3절).
// 컴파일(ScriptTooLarge)과 결과 형식 읽기(CorruptData — PU8b2)가 같은 값을 쓴다.
namespace rocks {

// 단계 스크립트 하나의 포트 원소 수 상한이다.
inline constexpr uint32 PlumeMaxScriptPorts = 1024;

} // namespace rocks
