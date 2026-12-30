#pragma once

#include <Base/Types.h>
#include <Core/Text/String.h>
#include <Plume/PlumeDataSetLayout.h>

// 읽은 컴파일 결과의 이벤트 생성기 하나다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md
// 8.21.4절 EventGenerators 구역). 이미터마다 이름 바이트 차례다.
// - name: 이벤트 이름(WriteEvent eventType)이다. 비지 않는다.
// - layout: payload 배치(WriteEvent variables 차례 — 변수 하나 이상)다. 런타임 이벤트 버퍼의
//   열 배치다.
// - spawnDataSet·updateDataSet: 그 이미터 입자 생성(보간 생성이면 link 결과)·갱신 스크립트
//   프로그램에서 이 이벤트를 쓰는 데이터셋 번호다(1부터, -1은 그 스크립트가 쓰지 않음 — 둘 다
//   -1은 아니다).
//
// 사용 예:
//   for (const PlumeCompiledEventGeneratorData& generator : emitter.eventGenerators) {
//       AllocateEventBuffer(generator.layout);
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct ROCKS_PLUME_API PlumeCompiledEventGeneratorData {
    PlumeCompiledEventGeneratorData() noexcept;
    PlumeCompiledEventGeneratorData(PlumeCompiledEventGeneratorData&& other) noexcept = default;
    PlumeCompiledEventGeneratorData&
    operator=(PlumeCompiledEventGeneratorData&& other) noexcept = default;
    PlumeCompiledEventGeneratorData(const PlumeCompiledEventGeneratorData&) = delete;
    PlumeCompiledEventGeneratorData& operator=(const PlumeCompiledEventGeneratorData&) = delete;

    String name;
    PlumeDataSetLayout layout;
    int32 spawnDataSet = -1;
    int32 updateDataSet = -1;
};

} // namespace rocks
