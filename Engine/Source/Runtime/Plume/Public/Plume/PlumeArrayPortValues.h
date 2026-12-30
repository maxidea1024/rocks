#pragma once

#include <Base/Types.h>

namespace rocks {

// 원소 타입을 지운 배열 포트 읽기 배열이다(Docs/Design/Plume/09-DataPorts/
// 09.13-Pu8f2ArrayPorts.ko.md 9.13.6절). data는 원소 count개의 연속 저장소이고(원소 타입은 근원의
// 포트 class가 정한다 — PlumeArrayPortTraits), count가 0이면 null일 수 있다.
// 수명: 그 인스턴스의 다음 tick·SetUserPorts·재설정 전까지(인스턴스 데이터가 없으면 그 실행 객체가
// 살아 있는 동안) 유효하다. 쥐지 말고 바로 복사한다.
struct PlumeArrayPortValues {
    const void* data = nullptr;
    usize count = 0;
};

} // namespace rocks
