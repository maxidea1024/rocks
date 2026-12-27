#pragma once

#include <Meta/TypeSchema.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

// 시스템 인스턴스 User 포트 근원 하나의 실행 상태다(PlumeSystemInstance::UserPortData —
// Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md 9.13.6절).
// - runtime: 포트 데이터가 있으면 초기화 기록(그 데이터를 만든 실행 객체), 없으면 지금 표의 실행
//   객체다(null이 아니다).
// - data: 그 근원의 인스턴스 데이터(포트 데이터가 없거나 class의 instanceDataSize가 0이면 null).
// - objectType: 근원 포트 class(compiled portSources 근원 타입의 서술 objectType).
// 수명: 값 타입이고 그 인스턴스의 다음 tick·SetUserPorts·재설정 전까지 유효하다.
struct PlumeUserPortView {
    const PlumePortRuntime* runtime = nullptr;
    const void* data = nullptr;
    TypeId objectType;
};

} // namespace rocks
