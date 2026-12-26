#pragma once

#include <TraceCapture/TraceChannel.h>
#include <TraceCapture/TraceEventType.h>

// StateTree trace의 채널과 형 객체다(배치는 StateTreeTraceLayout). StateTreeTraceTypes.cpp가
// 정의하고 기록기가 쓴다.
namespace rocks::state_tree_trace {

extern TraceChannel Channel;
extern TraceChannel DataChannel;
extern TraceEventType AssetType;
extern TraceEventType StateType;
extern TraceEventType NodeType;
extern TraceEventType TransitionType;
extern TraceEventType InstanceType;
extern TraceEventType EventType;
extern TraceEventType PathType;
extern TraceEventType MessageType;
extern TraceEventType NodeDataType;

} // namespace rocks::state_tree_trace
