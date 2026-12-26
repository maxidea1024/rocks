#pragma once

#include <Base/Types.h>
#include <StateTree/Debugger/StateTreeDebugEventKind.h>
#include <StateTree/Debugger/StateTreeDebugEventType.h>
#include <StateTree/Debugger/StateTreeDebugPhase.h>
#include <StateTree/Debugger/StateTreeTraceLayout.h>
#include <StateTree/StateTreeTypes.h>
#include <StateTreeDebug/StateTreeRecordedText.h>

namespace rocks {

// 기록된 실행 사건 하나다. 칸의 뜻은 StateTreeDebugEvent와 같다. 파일에서 읽은 enum은 모르는 값일
// 수 있다(더 새 엔진의 기록).
struct StateTreeRecordedEvent {
    StateTreeDebugEventKind kind = StateTreeDebugEventKind::Instance;
    StateTreeDebugEventType type = StateTreeDebugEventType::Unset;
    StateTreeDebugPhase phase = StateTreeDebugPhase::Unset;
    StateTreeRunStatus status = StateTreeRunStatus::Unset;
    StateTreeTransitionPriority priority = StateTreeTransitionPriority::None;
    // 노드 값의 기록이다. Written이면 text가 JSON이다.
    StateTreeTraceValueResult value = StateTreeTraceValueResult::None;
    StateTreeStateHandle state;
    StateTreeStateHandle target;
    StateTreeIndex16 node;
    StateTreeIndex16 transition;
    float score = 0.0f;
    // 번호들의 에셋이다(StateTreeRecordedAsset::number).
    uint32 asset = 0;
    // 활성 경로의 자리다(ActiveStates — StateTreeTimeline::PathOf).
    uint32 pathBegin = 0;
    uint32 pathCount = 0;
    // 노드 사건이면 값의 JSON, EventSent·EventConsumed면 태그다.
    StateTreeRecordedText text;
    // 아래 둘은 EventSent·EventConsumed만 쓴다.
    StateTreeRecordedText origin;
    StateTreeRecordedText payloadType;
    uint64 tick = 0;
    double worldTime = 0.0;
};

} // namespace rocks
