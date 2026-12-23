#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeCompiledScriptData.h>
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
};

} // namespace rocks
