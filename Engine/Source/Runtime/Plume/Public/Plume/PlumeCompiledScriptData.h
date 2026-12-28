#pragma once

#include <Core/Containers/Array.h>
#include <Plume/PlumeCompiledExternalData.h>
#include <Plume/PlumeCompiledParameterData.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledScriptStats.h>
#include <Plume/PlumeCompiledTagData.h>
#include <Plume/PlumeCompiledUniformData.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeScriptRole.h>

// 읽은 컴파일 결과의 스크립트 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e3). bytecode는 형식 byte의 사본이라 형식 byte보다 오래 쓸 수
// 있다. 바이트 코드 자체 검사는 실행 쪽이 PlumeVmProgram::Load로 한다. 비활성 이미터의 스크립트는
// 비어 있다(bytecode·uniforms 빈 배열, role Function).
// - parameters·parameterLayout: 시스템 단계 스크립트의 인스턴스 매개변수와 그 데이터셋 1 열
//   layout(목록 차례로 AddVariable — 08.15.4절)이다. 매개변수가 있으면 프로그램 데이터셋이 둘이다.
//   다른 단계는 비어 있다.
// - ports·externals: 포트 원소와 외부 함수 선언이다(Docs/Design/Plume/09-DataPorts/
//   09.8-Pu8bPortCompile.ko.md 9.8.8절 — 형식 구역 PortBindings, 없으면 비어 있다).
// - compileTags: 컴파일 태그다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md
//   9.19.4절 — 형식 구역 CompileTags, 없으면 비어 있다). 값은 PlumeFindCompileTag로 찾는다.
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
    Array<PlumeCompiledParameterData> parameters;
    PlumeDataSetLayout parameterLayout;
    PlumeCompiledScriptStats stats;
    Array<PlumeCompiledPortData> ports;
    Array<PlumeCompiledExternalData> externals;
    Array<PlumeCompiledTagData> compileTags;
};

} // namespace rocks
