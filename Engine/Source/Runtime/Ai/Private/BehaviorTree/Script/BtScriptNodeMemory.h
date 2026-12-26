#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// 스크립트 노드의 node memory다(Docs/Design/AiRuntime 14.4절): BT instance의 노드 객체와, 객체를
// 빌리지 못한 Error를 남겼는지(memory마다 한 번). task는 tick 카운트다운을 더해 쓴다.
struct BtScriptNodeMemory {
    ObjectHandle instance;
    bool missingReported = false;
};

} // namespace rocks
