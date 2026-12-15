#pragma once

#include <Core/Containers/Array.h>
#include <Plume/PlumeCompiledScriptStats.h>
#include <Plume/PlumeCompiledUniformData.h>
#include <Plume/PlumeScriptRole.h>

// 읽은 컴파일 결과의 스크립트 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e3). bytecode는 형식 byte의 사본이라 형식 byte보다 오래 쓸 수
// 있다. 바이트 코드 자체 검사는 실행 쪽이 PlumeVmProgram::Load로 한다. 비활성 이미터의 스크립트는
// 비어 있다(bytecode·uniforms 빈 배열, role Function).
//
// 사용 예:
//   PlumeVmProgram program;
//   PlumeVmLoadRejection rejection;
//   auto loaded = PlumeVmProgram::Load(data.systemSpawn.bytecode.View(), program, rejection);
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct ROCKS_PLUME_API PlumeCompiledScriptData {
    PlumeCompiledScriptData() noexcept;
    PlumeCompiledScriptData(PlumeCompiledScriptData&& other) noexcept = default;
    PlumeCompiledScriptData& operator=(PlumeCompiledScriptData&& other) noexcept = default;
    PlumeCompiledScriptData(const PlumeCompiledScriptData&) = delete;
    PlumeCompiledScriptData& operator=(const PlumeCompiledScriptData&) = delete;

    PlumeScriptRole role = PlumeScriptRole::Function;
    Array<uint8> bytecode;
    Array<PlumeCompiledUniformData> uniforms;
    PlumeCompiledScriptStats stats;
};

} // namespace rocks
