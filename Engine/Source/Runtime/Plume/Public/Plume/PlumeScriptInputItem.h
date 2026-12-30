#pragma once

#include <Base/Types.h>
#include <Plume/PlumeEngineValue.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeUniformSourceKind.h>

namespace rocks {

// 스크립트 입력 채우기 계획의 원소 하나다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.5절). uniform 하나 또는 매개변수 열 하나를 근원에서 채운다.
// - first: uniform이면 첫 slot, 매개변수면 parameterLayout 변수 번호.
// - count: 성분 수(uniform slot 수, 매개변수는 열의 float + int32 성분 수).
// - index: 근원 번호(엔진 상수·userNames·liveConstants·instanceLayout 변수 번호).
// - emitter: 엔진 값을 읽을 이미터 번호(근원 이미터, 없으면 스크립트 이미터, 시스템이면 −1).
// - engineValue: Engine 근원의 공급 종류.
// - type: 근원 값 타입(User 저장소 타입 비교와 layout offset 읽기에 쓴다).
// - previous: 이전 프레임 값 uniform이다(보간 생성 — 08.18.4절). Engine 근원은 이전 프레임 엔진
//   값에서, User·InstanceAttribute는 이미터가 가진 이전 uniform 사본의 짝 slot(pairFirst부터)에서
//   채운다.
struct PlumeScriptInputItem {
    PlumeUniformSourceKind kind = PlumeUniformSourceKind::Unbound;
    uint32 first = 0;
    uint32 count = 0;
    int32 index = -1;
    int32 emitter = -1;
    PlumeEngineValue engineValue = PlumeEngineValue::WorldDeltaTime;
    PlumeTypeId type;
    bool previous = false;
    uint32 pairFirst = 0;
};

} // namespace rocks
