#pragma once

#include "CollisionQueryPortResult.h"
#include "CollisionQueryPortTrace.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

class CollisionQueryPortRuntime;
class PlumeSystemInstance;

// CollisionQueryPort 인스턴스 하나의 값이다(UE CQDIPerInstanceData — Docs/Design/Plume/
// 09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md 9.22.5절). InitInstance가 묶음의 블록에 만들고
// DestroyInstance가 없앤다.
// - queued: 이번 step의 비동기 함수가 쌓은 질의다(번호 = 자리 + 1).
// - pending: 지난 step이 쌓았고 아직 돌지 않은 질의다(hasPending이 참일 때).
// - results: 돈 질의의 결과다(자리 = 번호 − 1). 다음 돌리기까지 남는다.
// - instance: World·LWC tile·경고 글의 시스템 이름을 찾는다(인스턴스 수명 동안 주소가 그대로다).
// - runtime: 이 데이터를 만든 실행 객체다(VM 함수가 경고·스레드 검사에 쓴다).
// 스레드: tick·프레임 끝·VM(RequiresSerial — 한 스레드)이 같은 스레드에서 바꾼다.
struct CollisionQueryPortInstanceData {
    explicit CollisionQueryPortInstanceData(Allocator& allocator) noexcept
        : queued(allocator), pending(allocator), results(allocator) {
    }

    Array<CollisionQueryPortTrace> queued;
    Array<CollisionQueryPortTrace> pending;
    Array<CollisionQueryPortResult> results;
    bool hasPending = false;
    const PlumeSystemInstance* instance = nullptr;
    const CollisionQueryPortRuntime* runtime = nullptr;
};

static_assert(alignof(CollisionQueryPortInstanceData) <= 16,
              "port instance data is 16 byte aligned");

} // namespace rocks
