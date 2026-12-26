#pragma once

#include <Base/Types.h>

namespace rocks {

class PlumeSystemInstance;
struct PlumeCompiledSystemData;

// 포트 실행 객체 호출 하나의 인스턴스 문맥이다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.2절).
// - instance: 시스템 인스턴스(나이·변환·시드·User 값을 읽는다).
// - compiled: 묶음의 컴파일 결과(이미터 이름 compiled->emitters[i].name — 이미터 의존 포트가 이미터
//   인스턴스를 찾는 길, PU8f ParticleReadPort).
// - source: 포트 근원 번호(compiled->portSources 차례).
//
// 사용 예(InitInstance 안):
//   const float age = context.instance->Age();
//
// 수명: 값 타입이고 호출 동안만 유효하다(포인터를 쥐지 않는다).
struct PlumePortInstanceContext {
    const PlumeSystemInstance* instance = nullptr;
    const PlumeCompiledSystemData* compiled = nullptr;
    uint32 source = 0;
};

} // namespace rocks
