#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledCollectionData.h>
#include <Plume/PlumeCompiledCollectionParameterData.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledStaticVariable.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeLiveConstant.h>

// 읽은 시스템 컴파일 결과다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e3, ReadPlumeCompiledSystemData가 채운다 — PU5 시뮬레이션이 쓴다). 형식 byte와 수명이
// 떨어져 있다(모든 byte·글은 사본).
// - systemSpawn·systemUpdate: 시스템 생성·갱신 스크립트(role SystemSpawn·SystemUpdate).
// - instanceLayout: 인스턴스 데이터셋(시스템·이미터 속성) 배치다.
// - systemExecutionState: instanceLayout의 System.ExecutionState 변수 번호다.
// - emitters: 시스템 slot 순서의 이미터다.
// - userNames: uniform 근원 User가 가리키는 User 매개변수 이름이다(처음 나온 순서).
// - liveConstants: 즉시 상수 값이다(rapidIteration 컴파일에서만 있다).
// - emitterOrder: 활성 이미터 slot의 실행 차례다(이벤트·의존 — 08.21.4절 EmitterOrder 구역).
// - staticVariables: 시스템 단계 static 변수 기록이다(ASCII 대소문자 무시 순 — 10.17.2절
//   StaticVariables 구역, 없으면 비어 있다). PlumeFindCompiledStaticVariable로 찾는다.
// - portSources: 포트 근원이다(처음 쓰인 차례 — Docs/Design/Plume/09-DataPorts/
//   09.9-Pu8cPortCook.ko.md 9.9.4절 PortSources 구역, 포트 원소가 없으면 비어 있다). 스크립트
//   ports의 source가 이 번호다.
// - collections·collectionParameters: 읽는 매개변수 컬렉션과 그 매개변수다(처음 쓴 차례 —
//   Docs/Design/Plume/12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.7절). 근원
//   Collection의 index가 collectionParameters 번호다.
//
// 사용 예:
//   PlumeCompiledSystemData data;
//   if (auto read = ReadPlumeCompiledSystemData(bytes, data); !read) { return read; }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct ROCKS_PLUME_API PlumeCompiledSystemData {
    PlumeCompiledSystemData() noexcept;
    PlumeCompiledSystemData(PlumeCompiledSystemData&& other) noexcept = default;
    PlumeCompiledSystemData& operator=(PlumeCompiledSystemData&& other) noexcept = default;
    PlumeCompiledSystemData(const PlumeCompiledSystemData&) = delete;
    PlumeCompiledSystemData& operator=(const PlumeCompiledSystemData&) = delete;

    PlumeCompiledScriptData systemSpawn;
    PlumeCompiledScriptData systemUpdate;
    PlumeDataSetLayout instanceLayout;
    int32 systemExecutionState = -1;
    Array<PlumeCompiledEmitterData> emitters;
    Array<String> userNames;
    Array<PlumeLiveConstant> liveConstants;
    Array<int32> emitterOrder;
    Array<PlumeCompiledStaticVariable> staticVariables;
    Array<PlumeCompiledPortSourceData> portSources;
    Array<PlumeCompiledCollectionData> collections;
    Array<PlumeCompiledCollectionParameterData> collectionParameters;
};

// data.staticVariables에서 이름이 name(ASCII 대소문자 무시)인 기록을 이진 탐색으로 찾는다. 없으면
// null이다. 타입은 부르는 쪽이 본다(UE GetCompiledStaticVariableValue는 이름·타입을 함께 비교).
// 수명: 돌려준 포인터는 data가 바뀌거나 없어질 때까지 유효하다.
ROCKS_PLUME_API const PlumeCompiledStaticVariable*
PlumeFindCompiledStaticVariable(const PlumeCompiledSystemData& data, StringView name) noexcept;

// 형식 스크립트 번호 script의 스크립트다(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md
// 9.9.4절 — ParameterLayouts·PortBindings 차례: 시스템 생성 0·갱신 1, 활성 이미터 slot 차례로 입자
// 생성·입자 갱신·이벤트 처리기 스크립트들·시뮬레이션 단계 스크립트들 — 08.32.9절). 포트 근원의
// script 칸을 푼다. 범위 밖이면 null이다.
// 사용 예:
//   const PlumeCompiledScriptData* origin = PlumeCompiledScriptAt(data, source.script);
//   const PlumeCompiledPortData& port = origin->ports[source.element];
// 수명: 돌려준 포인터는 data가 바뀌거나 없어질 때까지 유효하다.
ROCKS_PLUME_API const PlumeCompiledScriptData*
PlumeCompiledScriptAt(const PlumeCompiledSystemData& data, int32 script) noexcept;

} // namespace rocks
