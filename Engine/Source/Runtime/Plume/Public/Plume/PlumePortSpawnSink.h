#pragma once

#include <Plume/PlumePortSpawnEntry.h>

namespace rocks {

// 이미터가 포트 생성 실행을 돌 때 그 항목을 낸 포트에 알리는 곳이다(Docs/Design/Plume/
// 12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.7절). 묶음이 이미터 tick 앞에 두고
// tick 뒤 뗀다. 이미터는 실행 앞에 항목(실제로 만들 수를 count에 적은 사본)을, 실행 뒤에 null을
// 준다.
//
// 스레드: 이미터 tick 스레드에서 부른다(실행 전후 — VM 실행 중이 아니다).
class PlumePortSpawnSink {
public:
    virtual void BeginPortSpawnRun(const PlumePortSpawnEntry* entry) noexcept = 0;

protected:
    ~PlumePortSpawnSink() noexcept = default;
};

} // namespace rocks
