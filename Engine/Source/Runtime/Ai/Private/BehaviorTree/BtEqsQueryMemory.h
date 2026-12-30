#pragma once

#include <Ai/Eqs/EnvQueryTypes.h>

namespace rocks {

// 질의를 내는 behavior tree 노드(RunEqs service·task)의 node memory다(UE FBTEQSServiceMemory·
// FBTEnvQueryTaskMemory — Docs/Design/AiRuntime 13.7절). 끝나지 않은 질의 id다(없으면
// EnvQueryInvalidId). service의 tick 간격은 기반 special memory에 따로 있다.
struct BtEqsQueryMemory {
    int32 requestId = EnvQueryInvalidId;
};

} // namespace rocks
