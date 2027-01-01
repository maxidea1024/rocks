#pragma once

#include <Core/Containers/Array.h>
#include <Plume/PlumeCompiledCollectionData.h>
#include <Plume/PlumeCompiledCollectionParameterData.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledScriptPorts.h>
#include <Plume/PlumeCompiledStaticVariable.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeLiveConstant.h>
#include <PlumeCompiler/PlumeCompileMessage.h>
#include <PlumeCompiler/PlumeCompiledEmitter.h>
#include <PlumeCompiler/PlumeCompiledScript.h>

// 시스템 합성 결과다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e2
// 결과).
// - succeeded: 어느 단계에도 Error 메시지가 없으면 참이다.
// - messages: 이미터 검사 → 시스템 생성 → 시스템 갱신 → slot 순서로 입자 생성 → 입자 갱신
//   메시지다(단계 스크립트 결과의 messages에도 같은 것이 있다).
// - systemSpawn·systemUpdate: 시스템 단계 컴파일 결과다(이미터 검사 오류면 비어 있다).
// - instanceLayout: 인스턴스 데이터셋 layout이다(모은 인스턴스 속성 — 이름 순).
// - systemExecutionState: 인스턴스 layout의 System.ExecutionState(PlumeExecutionState 타입)
//   번호다. 없으면 -1이고 런타임은 Disabled로 본다(SystemStateNotWritten Warning).
// - liveConstants: rapidIteration이 참이면 모든 스크립트의 즉시 상수(처음 나온 순서), 거짓이면
//   비어 있다.
// 결합(스크립트 uniformSources·liveConstants·실행 상태 열)은 모든 단계가 성공했을 때만 한다.
// - emitters: 요청 slot 순서다(비활성 이미터는 스크립트 없이 자리만).
// - emitterOrder: 활성 이미터 slot의 실행 차례다(08.21.3절 — 의존 우선순위 오름차순, 같으면 slot
//   차례). 순환은 뒤 간선 하나만 무시한다(EmitterOrderCycle Warning).
// - staticVariables: 시스템 생성·갱신 스크립트의 static 변수 기록을 합친 것이다(System.·풀린 이미터
//   이름 — ASCII 대소문자 무시 순, 두 스크립트 값이 다르면 갱신 값과 StaticVariableScriptsDiffer
//   Warning — Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.2절). 형식 구역
//   StaticVariables가 담는다.
// - portBindings: 스크립트마다(ParameterLayouts 스크립트 차례 — 시스템 생성·갱신, 활성 이미터
//   slot 차례로 입자 생성·갱신·처리기) 합성 뒤 포트 원소·외부 함수 선언의 글 사본이다
//   (Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md 9.8.8절). 모든 단계가 성공했을 때만
//   채우고, 모든 스크립트가 원소 0이면 비어 있다(형식 구역 PortBindings가 없다).
// - portSources: 포트 근원 테이블이다(처음 쓰인 차례 — Docs/Design/Plume/09-DataPorts/
//   09.9-Pu8cPortCook.ko.md 9.9.2절, 형식 구역 PortSources). 원소의 source가 이 번호다.
//   portBindings와 함께 채우고 함께 비운다.
// - collections·collectionParameters: 읽은 매개변수 컬렉션과 그 매개변수다(Docs/Design/Plume/
//   12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.5절·12.11.7절 — 근원
//   Collection의 index·포트 근원 Collection의 이름이 가리킨다). 결합이 처음 만난 차례로 더하고,
//   형식 쓰기가 형식 순회 차례로 번호를 다시 매긴다. 이름은 컬렉션 철자다.
//
// 사용 예:
//   auto compiled = CompilePlumeSystem(request);
//   if (compiled && compiled.Value().succeeded) {
//       const PlumeCompiledScript& update = compiled.Value().emitters[0].particleUpdate;
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). Name은 요청 등록표 pool의 이름이다.
namespace rocks {

struct ROCKS_PLUMECOMPILER_API PlumeCompiledSystem {
    PlumeCompiledSystem() noexcept;
    PlumeCompiledSystem(PlumeCompiledSystem&& other) noexcept = default;
    PlumeCompiledSystem& operator=(PlumeCompiledSystem&& other) noexcept = default;
    PlumeCompiledSystem(const PlumeCompiledSystem&) = delete;
    PlumeCompiledSystem& operator=(const PlumeCompiledSystem&) = delete;

    bool succeeded = false;
    Array<PlumeCompileMessage> messages;
    PlumeCompiledScript systemSpawn;
    PlumeCompiledScript systemUpdate;
    PlumeDataSetLayout instanceLayout;
    int32 systemExecutionState = -1;
    Array<PlumeCompiledEmitter> emitters;
    Array<PlumeLiveConstant> liveConstants;
    Array<int32> emitterOrder;
    Array<PlumeCompiledStaticVariable> staticVariables;
    Array<PlumeCompiledScriptPorts> portBindings;
    Array<PlumeCompiledPortSourceData> portSources;
    Array<PlumeCompiledCollectionData> collections;
    Array<PlumeCompiledCollectionParameterData> collectionParameters;
};

} // namespace rocks
