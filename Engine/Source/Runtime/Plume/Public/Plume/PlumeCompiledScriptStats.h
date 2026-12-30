#pragma once

#include <Base/Types.h>

// 컴파일한 스크립트 하나의 통계다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e3 Stats 구역). 컴파일러 PlumeCompiledVmScript의 수와 같고,
// bytecodeBytes는 바이트 코드 길이다(읽을 때 바이트 코드 길이와 다르면 CorruptData).
//
// 사용 예:
//   Log::Info(LogPlume, "{Count} instructions", data.systemSpawn.stats.instructionCount);
namespace rocks {

struct PlumeCompiledScriptStats {
    uint32 instructionCount = 0;
    uint32 registerCount = 0;
    uint32 literalCount = 0;
    uint32 uniformCount = 0;
    uint32 bytecodeBytes = 0;
};

} // namespace rocks
