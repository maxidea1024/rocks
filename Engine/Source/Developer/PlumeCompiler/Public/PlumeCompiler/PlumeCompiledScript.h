#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeDataSetLayout.h>
#include <PlumeCompiler/PlumeCompileMessage.h>
#include <PlumeCompiler/PlumeCompiledUniform.h>
#include <PlumeCompiler/PlumeCompiledVmScript.h>
#include <PlumeCompiler/PlumeIrOptimizeStats.h>
#include <PlumeCompiler/PlumeIrScript.h>
#include <PlumeCompiler/PlumeMissingAttribute.h>
#include <Plume/PlumeUniformSource.h>

// 단계 스크립트 컴파일 결과다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절).
// - succeeded: Error 메시지가 없으면 참이다. 거짓이면 ir·vm은 비어 있다.
// - particleLayout: 데이터셋 0(입자) layout이다. 요청 attributes 순서 뒤에 이 스크립트가 새로 쓴
//   속성을 이름 순으로 붙인다. 입력·출력이 같은 layout이다.
// - uniforms: 호출자 상수 표(처음 읽은 순서).
// - uniformSources: uniforms 순서의 값 근원이다. 시스템 합성(CompilePlumeSystem)만 채우고
//   CompilePlumeScript 혼자면 비어 있다(06.12.11 PU4e2 uniform 근원 결합).
// - optimizeStats: 요청 optimize가 참이고 성공했을 때의 IR 최적화 통계(6.12.9절 PU4d1).
// - attributesRead·attributesWritten: 읽은(맵 쓰기에서 찾지 못한)·쓴 입자 속성 이름(이름 순).
// - attributesMissing: 요청 deferMissingAttributes 참인 갱신 단계가 읽었지만 속성에도 쓰기에도
//   없는 입자 속성(이름 순 — 같은 이름은 처음 낮춘 읽기의 타입·기본값, 6.12.13절 PU4f1b)이다.
//
// 사용 예:
//   auto compiled = CompilePlumeScript(request);
//   if (compiled && compiled.Value().succeeded) {
//       PlumeVmProgram::Load(compiled.Value().vm.bytecode.View(), program, rejection);
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). Name은 요청 등록표 pool의 이름이다.
namespace rocks {

struct ROCKS_PLUMECOMPILER_API PlumeCompiledScript {
    PlumeCompiledScript() noexcept;
    PlumeCompiledScript(PlumeCompiledScript&& other) noexcept = default;
    PlumeCompiledScript& operator=(PlumeCompiledScript&& other) noexcept = default;
    PlumeCompiledScript(const PlumeCompiledScript&) = delete;
    PlumeCompiledScript& operator=(const PlumeCompiledScript&) = delete;

    bool succeeded = false;
    PlumeIrScript ir;
    PlumeCompiledVmScript vm;
    PlumeIrOptimizeStats optimizeStats;
    PlumeDataSetLayout particleLayout;
    Array<PlumeCompiledUniform> uniforms;
    Array<PlumeUniformSource> uniformSources;
    Array<Name> attributesRead;
    Array<Name> attributesWritten;
    Array<PlumeMissingAttribute> attributesMissing;
    Array<PlumeCompileMessage> messages;
};

} // namespace rocks
