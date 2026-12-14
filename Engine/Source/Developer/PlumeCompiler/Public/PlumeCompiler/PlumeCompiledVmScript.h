#pragma once

#include <Core/Containers/Array.h>

// VM 백엔드 결과다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.2절). bytecode는 PlumeVm
// 형식(7.10절)이고 PlumeVmProgram::Load로 읽는다. 나머지 칸은 편집기 Stats 탭·컴파일 결과 통계
// (4.6절 stats)가 쓰는 수다.
//
// 사용 예:
//   auto compiled = CompilePlumeIrToVm(script);
//   const uint32 registers = compiled.Value().registerCount;
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct ROCKS_PLUMECOMPILER_API PlumeCompiledVmScript {
    PlumeCompiledVmScript() noexcept;
    PlumeCompiledVmScript(PlumeCompiledVmScript&& other) noexcept = default;
    PlumeCompiledVmScript& operator=(PlumeCompiledVmScript&& other) noexcept = default;
    PlumeCompiledVmScript(const PlumeCompiledVmScript&) = delete;
    PlumeCompiledVmScript& operator=(const PlumeCompiledVmScript&) = delete;

    Array<uint8> bytecode;
    // done을 뺀 VM 명령 수.
    uint32 instructionCount = 0;
    uint32 registerCount = 0;
    // 프로그램 상수 slot 수(호출자 상수 제외).
    uint32 literalCount = 0;
    uint32 uniformCount = 0;
};

} // namespace rocks
