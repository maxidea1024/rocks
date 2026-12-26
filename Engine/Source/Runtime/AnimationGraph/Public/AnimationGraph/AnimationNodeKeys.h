#pragma once

#include <Core/Text/StringView.h>

// 컴파일러와 실행기가 이름으로 알아보는 엔진 노드의 키다(Docs/Design/AnimationGraph 13.5절).
namespace rocks {

inline constexpr StringView AnimationOutputNodeKey = "Animation.Output";
inline constexpr StringView AnimationReferencePoseNodeKey = "Animation.ReferencePose";
inline constexpr StringView AnimationAdditiveIdentityNodeKey = "Animation.AdditiveIdentity";
inline constexpr StringView AnimationClipNodeKey = "Animation.Clip";
inline constexpr StringView AnimationPlayRandomNodeKey = "Animation.PlayRandom";
inline constexpr StringView AnimationBlendNodeKey = "Animation.Blend";
inline constexpr StringView AnimationTwoWayBlendNodeKey = "Animation.TwoWayBlend";
inline constexpr StringView AnimationMultiBlendNodeKey = "Animation.MultiBlend";
inline constexpr StringView AnimationSelectByBoolNodeKey = "Animation.SelectByBool";
inline constexpr StringView AnimationSelectByIntNodeKey = "Animation.SelectByInt";
inline constexpr StringView AnimationSelectByNameNodeKey = "Animation.SelectByName";
inline constexpr StringView AnimationLayeredBlendNodeKey = "Animation.LayeredBlend";
inline constexpr StringView AnimationMakeAdditiveNodeKey = "Animation.MakeAdditive";
inline constexpr StringView AnimationMakeMeshAdditiveNodeKey = "Animation.MakeMeshAdditive";
inline constexpr StringView AnimationClipSampleNodeKey = "Animation.ClipSample";
inline constexpr StringView AnimationBlendSampleNodeKey = "Animation.BlendSample";
inline constexpr StringView AnimationPoseCurveNodeKey = "Animation.PoseCurve";
inline constexpr StringView AnimationApplyAdditiveNodeKey = "Animation.ApplyAdditive";
inline constexpr StringView AnimationModifyCurvesNodeKey = "Animation.ModifyCurves";
inline constexpr StringView AnimationRemoveCurvesNodeKey = "Animation.RemoveCurves";
inline constexpr StringView AnimationInertializeNodeKey = "Animation.Inertialize";
inline constexpr StringView AnimationSyncNodeKey = "Animation.Sync";
inline constexpr StringView AnimationSlotNodeKey = "Animation.Slot";
inline constexpr StringView AnimationSavePoseNodeKey = "Animation.SavePose";
inline constexpr StringView AnimationUsePoseNodeKey = "Animation.UsePose";
inline constexpr StringView AnimationInputPoseNodeKey = "Animation.InputPose";
inline constexpr StringView AnimationCallGraphNodeKey = "Animation.CallGraph";
inline constexpr StringView AnimationLayerNodeKey = "Animation.Layer";
inline constexpr StringView AnimationStateMachineNodeKey = "Animation.StateMachine";
inline constexpr StringView AnimationStateNodeKey = "Animation.State";
inline constexpr StringView AnimationStateJunctionNodeKey = "Animation.StateJunction";
inline constexpr StringView AnimationStateAliasNodeKey = "Animation.StateAlias";
inline constexpr StringView AnimationStateEntryNodeKey = "Animation.StateEntry";
inline constexpr StringView AnimationStateTransitionNodeKey = "Animation.StateTransition";
inline constexpr StringView AnimationConditionOutputNodeKey = "Animation.ConditionOutput";
inline constexpr StringView AnimationStateSecondsNodeKey = "Animation.StateSeconds";
inline constexpr StringView AnimationStateWeightNodeKey = "Animation.StateWeight";
inline constexpr StringView AnimationStateRemainingSecondsNodeKey =
    "Animation.StateRemainingSeconds";
inline constexpr StringView AnimationStateRemainingFractionNodeKey =
    "Animation.StateRemainingFraction";
inline constexpr StringView AnimationTransitionRequestedNodeKey = "Animation.TransitionRequested";
inline constexpr StringView AnimationSyncBetweenMarkersNodeKey = "Animation.SyncBetweenMarkers";
inline constexpr StringView AnimationSyncMarkerPassedNodeKey = "Animation.SyncMarkerPassed";
inline constexpr StringView AnimationSyncMarkerTimeNodeKey = "Animation.SyncMarkerTime";
inline constexpr StringView AnimationTransitionSourceNodeKey = "Animation.TransitionSource";
inline constexpr StringView AnimationTransitionTargetNodeKey = "Animation.TransitionTarget";
inline constexpr StringView AnimationTransitionSecondsNodeKey = "Animation.TransitionSeconds";
inline constexpr StringView AnimationTransitionDurationNodeKey = "Animation.TransitionDuration";
inline constexpr StringView AnimationTransitionFractionNodeKey = "Animation.TransitionFraction";
inline constexpr StringView AnimationTransitionAlphaNodeKey = "Animation.TransitionAlpha";

} // namespace rocks
