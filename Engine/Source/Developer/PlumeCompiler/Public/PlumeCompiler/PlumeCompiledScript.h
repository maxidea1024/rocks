#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeUniformSource.h>
#include <PlumeCompiler/PlumeCompileMessage.h>
#include <PlumeCompiler/PlumeCompileTag.h>
#include <PlumeCompiler/PlumeCompiledExternal.h>
#include <PlumeCompiler/PlumeCompiledParameter.h>
#include <PlumeCompiler/PlumeCompiledPort.h>
#include <PlumeCompiler/PlumeCompiledScriptEvent.h>
#include <PlumeCompiler/PlumeCompiledUniform.h>
#include <PlumeCompiler/PlumeCompiledVmScript.h>
#include <PlumeCompiler/PlumeIrOptimizeStats.h>
#include <PlumeCompiler/PlumeIrScript.h>
#include <PlumeCompiler/PlumeLinkSlotEntry.h>
#include <PlumeCompiler/PlumeMissingAttribute.h>
#include <PlumeCompiler/PlumeStaticVariableWrite.h>

// 단계 스크립트 컴파일 결과다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절).
// - role: 요청 역할이다. 보간 생성 link 결과는 ParticleSpawnInterpolated다(08.18.3절).
// - succeeded: Error 메시지가 없으면 참이다. 거짓이면 ir·vm은 비어 있다.
// - particleLayout: 데이터셋 0(입자) layout이다. 요청 attributes 순서 뒤에 이 스크립트가 새로 쓴
//   속성을 이름 순으로 붙인다. 입력·출력이 같은 layout이다.
// - uniforms: 호출자 상수 표(처음 읽은 순서).
// - uniformSources: uniforms 순서의 값 근원이다. 시스템 합성(CompilePlumeSystem)만 채우고
//   CompilePlumeScript 혼자면 비어 있다(06.12.11 PU4e2 uniform 근원 결합).
// - parameters: 시스템 단계(SystemSpawn·SystemUpdate) 스크립트의 인스턴스 매개변수(데이터셋 1
//   입력 열 — 처음 읽은 순서, 8.15절 PUD130)다. 있으면 ir·vm 데이터셋이 둘이고 데이터셋 1 입력
//   수가 매개변수 성분 수와 같다. 다른 단계는 비어 있다.
// - parameterSources: parameters 순서의 값 근원(Engine·User·Unbound)이다. uniformSources와 같이
//   시스템 합성만 채운다.
// - optimizeStats: 요청 optimize가 참이고 성공했을 때의 IR 최적화 통계(6.12.9절 PU4d1).
// - attributesRead·attributesWritten: 읽은(맵 쓰기에서 찾지 못한)·쓴 입자 속성 이름(이름 순).
// - attributesMissing: 요청 deferMissingAttributes 참인 갱신 단계가 읽었지만 속성에도 쓰기에도
//   없는 입자 속성(이름 순 — 같은 이름은 처음 낮춘 읽기의 타입·기본값, 6.12.13절 PU4f1b)이다.
// - attributesChainWritten: 입자 생성 단계가 맵 사슬 쓰기로 쓴 속성 이름(이름 순 — 입구·binding이
//   정한 값은 빼고, 다듬기가 버린 속성도 뺀다)이다. 합성이 갱신 요청 spawnWrittenAttributes로
//   넘긴다(06.12.20절 PUD116 규칙 7). 다른 단계는 비어 있다.
// - linkSlots: link 문맥(요청 spawnLink Spawn·Update) 번역이 낸 link 자리 uniform(08.18.3절)이다.
//   None 문맥과 link 결과는 비어 있다.
// - compileTags·compileTagsEditorOnly: Plume.OutputTag가 남긴 컴파일 태그(editorOnly가 고른다 —
//   06.12.20절 PUD118)와 태그 생성 포트 함수가 남긴 태그(Docs/Design/Plume/09-DataPorts/
//   09.19-Pu8g2DebugDrawPort.ko.md 9.19.3절)다. 처음 남긴 차례이고 같은 이름·타입은 마지막 값이다.
//   계산 값은 앞의 같은 태그를 지운다(PUD338).
// - compileTagsErased·compileTagsEditorOnlyErased: 계산 값이 지운 태그의 이름·타입(값·근원은
//   빈다)이다. 보간 생성 link가 생성 쪽 태그에 적용한다.
// - eventsWritten: 입자 생성·갱신 스크립트의 Plume.WriteEvent 이벤트(데이터셋 번호 차례 — 1부터,
//   08.21.3절)다. 보간 생성 link 결과는 생성 쪽 뒤에 갱신 쪽을 다시 매긴 번호로 붙인다.
// - eventsRead: 처리기 스크립트(ParticleEvent)의 Plume.ReadEvent 이벤트다(0개 또는 1개 — 있으면
//   데이터셋 1).
// - writesAlive: 커밋이 남김 mask(DataInstance.Alive)를 쓴 값으로 정했다(입자를 죽일 수 있다 —
//   시뮬레이션 단계 결과 정보 writesAlive, 08.32.6절). 형식에 쓰지 않는다.
// - staticVariablesWritten: 커밋한 맵 사슬이 주 데이터셋 이름(시스템·이미터 단계는 System.·
//   풀린 이미터 이름, 입자 단계는 Particles.)에 static 타입 쓰기로 쓴 값이다(이름 byte 차례,
//   이름마다 하나 — 10.17.2절). 한 이름에 값이 둘 이상이면 StaticVariableInconsistent Error다.
// - ports·externals: 데이터 포트 원소 테이블과 IR 외부 함수 선언 테이블이다
//   (Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md 9.8.3·9.8.6절). externals는 ir 외부
//   함수 선언과 같은 차례·같은 수이고 externals[i].port == ir.External(i).portSlot이다. 실패하면
//   둘 다 빈다. 보간 생성 link 결과는 합친 테이블이다(9.8.7절).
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

    PlumeScriptRole role = PlumeScriptRole::Function;
    bool succeeded = false;
    bool writesAlive = false;
    PlumeIrScript ir;
    PlumeCompiledVmScript vm;
    PlumeIrOptimizeStats optimizeStats;
    PlumeDataSetLayout particleLayout;
    Array<PlumeCompiledUniform> uniforms;
    Array<PlumeUniformSource> uniformSources;
    Array<PlumeCompiledParameter> parameters;
    Array<PlumeUniformSource> parameterSources;
    Array<Name> attributesRead;
    Array<Name> attributesWritten;
    Array<PlumeMissingAttribute> attributesMissing;
    Array<Name> attributesChainWritten;
    Array<PlumeCompileTag> compileTags;
    Array<PlumeCompileTag> compileTagsEditorOnly;
    Array<PlumeCompileTag> compileTagsErased;
    Array<PlumeCompileTag> compileTagsEditorOnlyErased;
    Array<PlumeCompileMessage> messages;
    Array<PlumeLinkSlotEntry> linkSlots;
    Array<PlumeCompiledScriptEvent> eventsWritten;
    Array<PlumeCompiledScriptEvent> eventsRead;
    Array<PlumeStaticVariableWrite> staticVariablesWritten;
    Array<PlumeCompiledPort> ports;
    Array<PlumeCompiledExternal> externals;
};

} // namespace rocks
