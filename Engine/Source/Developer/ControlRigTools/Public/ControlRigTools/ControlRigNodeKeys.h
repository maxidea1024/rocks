#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// 컴파일러가 명령으로 바꾸는 노드들의 이름이다(Docs/Design/ControlRig 8.5절).
inline constexpr StringView ControlRigConstructionNodeKey = "Rig.Construction";
inline constexpr StringView ControlRigForwardNodeKey = "Rig.Forward";
inline constexpr StringView ControlRigBackwardNodeKey = "Rig.Backward";
inline constexpr StringView ControlRigInteractionNodeKey = "Rig.Interaction";
inline constexpr StringView ControlRigPostConstructionNodeKey = "Rig.PostConstruction";
inline constexpr StringView ControlRigPreForwardNodeKey = "Rig.PreForward";
inline constexpr StringView ControlRigPostForwardNodeKey = "Rig.PostForward";
inline constexpr StringView ControlRigConnectNodeKey = "Rig.Connect";
inline constexpr StringView ControlRigNamedEventNodeKey = "Rig.NamedEvent";
inline constexpr StringView ControlRigCallEventNodeKey = "Rig.CallEvent";
inline constexpr StringView ControlRigSequenceNodeKey = "Rig.Sequence";
inline constexpr StringView ControlRigBranchNodeKey = "Rig.Branch";
inline constexpr StringView ControlRigSwitchNodeKey = "Rig.Switch";
inline constexpr StringView ControlRigForLoopNodeKey = "Rig.ForLoop";
inline constexpr StringView ControlRigForEachNodeKey = "Rig.ForEach";
inline constexpr StringView ControlRigBreakNodeKey = "Rig.Break";
inline constexpr StringView ControlRigContinueNodeKey = "Rig.Continue";
inline constexpr StringView ControlRigIfNodeKey = "Rig.If";
inline constexpr StringView ControlRigSelectNodeKey = "Rig.Select";
inline constexpr StringView ControlRigConstantNodeKey = "Rig.Constant";
inline constexpr StringView ControlRigGetVariableNodeKey = "Rig.GetVariable";
inline constexpr StringView ControlRigSetVariableNodeKey = "Rig.SetVariable";
inline constexpr StringView ControlRigCallFunctionNodeKey = "Rig.CallFunction";
inline constexpr StringView ControlRigFunctionInputNodeKey = "Rig.FunctionInput";
inline constexpr StringView ControlRigFunctionOutputNodeKey = "Rig.FunctionOutput";

} // namespace rocks
