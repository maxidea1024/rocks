#pragma once

#include <Base/Types.h>

namespace rocks {

// 포트가 이미터에 낸 생성 항목 하나다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.7절 — UE DI가 이미터 spawn info에 붙이는 항목). 이미터가 스크립트
// 생성 뒤, 이벤트 생성 앞에 목록 차례로 생성 실행 하나씩 돈다.
// - source: 낸 포트 근원 번호(compiled.portSources)다.
// - element: 원소 번호다(원소마다 항목). −1이면 포트의 원소를 합친 항목이다.
// - count: 낼 때는 바라는 수, 실행 뒤에는 생성 스크립트가 남긴 수다.
// - spawnGroup: 생성 실행의 Engine.SpawnGroup이다.
// - start: 실행 뒤 첫 입자 행이다.
struct PlumePortSpawnEntry {
    uint32 source = 0;
    int32 element = -1;
    int32 count = 0;
    int32 spawnGroup = 0;
    int32 start = 0;
};

} // namespace rocks
