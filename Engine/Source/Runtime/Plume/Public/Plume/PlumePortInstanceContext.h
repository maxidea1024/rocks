#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

class PlumePortDeferredCalls;
class PlumeSystemInstance;
struct PlumeBounds;
struct PlumeCompiledSystemData;

// 포트 실행 객체 호출 하나의 인스턴스 문맥이다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.2절).
// - instance: 시스템 인스턴스(나이·변환·시드·User 값을 읽는다).
// - compiled: 묶음의 컴파일 결과(이미터 이름 compiled->emitters[i].name — 이미터 의존 포트가 이미터
//   인스턴스를 찾는 길, PU8f ParticleReadPort).
// - source: 포트 근원 번호(compiled->portSources 차례).
// - emitterFixedBounds: 이 인스턴스의 이미터 실행 고정 경계 칸(이미터 slot 차례 —
//   Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.4절). 포트가 바꿀 수 있는
//   인스턴스 상태는 이 칸뿐이고, 쓰기는 시스템 스크립트 VM 함수(flag RequiresSerial)에서만 한다.
// - deferred: 무리 tick 밖으로 미룰 호출의 보관함(Docs/Design/Plume/09-DataPorts/
//   09.15-Pu8f4ExportPort.ko.md 9.15.5절). 뒤 tick(TickInstancePostSimulate)에서만 채우고 다른
//   호출에서는 null이다. 호출 동안만 유효하다(쥐지 않는다).
// - stepNumber·stepCount: 지금 step 번호와 그 프레임 step 수다(고정 틱·MultiTick — 고정 틱이 아니면
//   0·1, Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.8절). 마지막
//   step은 stepNumber + 1 == stepCount다.
// - warmingUp: warmup 전진 중이다(채널 쓰기·생성을 하지 않는다 — PUD599).
// 경고 글의 시스템 이름은 instance->SystemName()으로 쓸 때마다 읽는다(인스턴스가 다른 묶음으로
// 옮겨 갈 수 있다).
//
// 사용 예(InitInstance 안):
//   const float age = context.instance->Age();
//
// 수명: 값 타입이고 호출 동안만 유효하다(포인터를 쥐지 않는다). 예외: instance 포인터와
// emitterFixedBounds 칸은 인스턴스 수명 동안 주소가 바뀌지 않아(묶음을 옮겨도 인스턴스가 가진다)
// InitInstance부터 DestroyInstance까지 쥐어도 된다.
struct PlumePortInstanceContext {
    const PlumeSystemInstance* instance = nullptr;
    const PlumeCompiledSystemData* compiled = nullptr;
    uint32 source = 0;
    Span<PlumeBounds> emitterFixedBounds;
    PlumePortDeferredCalls* deferred = nullptr;
    int32 stepNumber = 0;
    int32 stepCount = 1;
    bool warmingUp = false;
};

} // namespace rocks
