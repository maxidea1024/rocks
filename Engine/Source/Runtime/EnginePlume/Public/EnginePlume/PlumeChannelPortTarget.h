#pragma once

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Plume/PlumeChannelLayout.h>
#include <Plume/PlumeChannelWritePhase.h>

namespace rocks {

// 효과 채널 포트가 찾은 채널 자료 자리다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.4절 — PlumeChannelSubsystem::FindForPort).
// - handler·data: 처리기 차례 번호와 자료 번호다(ResolveData로 자료를 얻는다 — 처리기가 다시
//   만들어지면 StaleHandle).
// - layout: 찾을 때의 채널 layout이다(포트가 가변 핀을 변수 자리로 풀 때 쓴다).
// - keepPrevious·enforce·finalPhase: 채널 자산 칸(이전 프레임 남기기·tick 순서 강제·마지막 쓰기
//   단계)이다.
//
// 사용 예:
//   auto target = channels->FindForPort(channel, context);
//   if (target) { PlumeChannelData* data = channels->ResolveData(target.Value().handler,
//                                                                 target.Value().data).Value(); }
//
// 수명: 값 타입이다. layout은 공유 소유다.
struct PlumeChannelPortTarget {
    uint64 handler = 0;
    uint32 data = 0;
    SharedPtr<const PlumeChannelLayout> layout;
    bool keepPrevious = true;
    bool enforce = false;
    PlumeChannelWritePhase finalPhase = PlumeChannelWritePhase::Physics;
};

} // namespace rocks
