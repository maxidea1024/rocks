#pragma once

#include <Base/Types.h>

namespace rocks {

class PlumeEmitterInstance;
class PlumeSystemInstance;
struct PlumeBounds;

// 이미터 속성 포트의 인스턴스 데이터다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md
// 9.12.3절 — 서술 instanceDataSize). 묶음이 0으로 채운 블록에 InitInstance가 쓴다(trivially
// copyable — 해제할 자원이 없다).
// - emitter: 풀린 이미터 인스턴스(못 풀면 null). 결합 재설정마다 다시 푼다(ReInit이 이미터를 새로
//   만든다).
// - fixedBounds: 그 이미터의 실행 고정 경계 칸(못 풀면 null — 인스턴스 수명 동안 주소가 같다).
// - instance: 시스템 인스턴스(경고 글의 시스템 이름을 쓸 때 읽는다 — 묶음을 옮겨도 같은 주소).
// - slot: 이미터 slot(못 풀면 −1).
// - localSpace: 초기화 때 그 이미터의 공간(UE bLocalSpace).
// - reportedIllFormed: 잘못된 SetFixedBounds 경고를 이번 초기화에서 냈다.
struct PlumeEmitterPropertiesInstance {
    const PlumeEmitterInstance* emitter;
    PlumeBounds* fixedBounds;
    const PlumeSystemInstance* instance;
    int32 slot;
    bool localSpace;
    bool reportedIllFormed;
};

} // namespace rocks
