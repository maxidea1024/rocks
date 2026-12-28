#include "Engine/SkeletalMesh.h"
#include "Rig/IKRigDefinition.h"
#include "Rig/Solvers/IKRigBodyMoverSolver.h"
#include "Rig/Solvers/IKRigFullBodyIK.h"
#include "Rig/Solvers/IKRigLimbSolver.h"
#include "Rig/Solvers/IKRigPoleSolver.h"
#include "Rig/Solvers/IKRigSetTransform.h"
#include "Rig/Solvers/IKRigStretchLimb.h"
#include "RigEditor/IKRigController.h"
#include "RocksExportGoldenLibrary.h"

namespace RocksExportGoldenRigsPrivate
{
	static const FName HandGoal(TEXT("Hand"));
	static const FName FootGoal(TEXT("Foot"));
	static const FName KneeGoal(TEXT("Knee"));

	// 편집기가 하는 순서로 솔버 하나를 만든다: 더하기, 시작 본, 끝 본, 목표 연결. 하나라도 거부되면 bOutFailed가 참이 된다.
	// 끝 본은 무릎 솔버만 받는다. 팔다리 솔버의 끝 본은 연결한 목표의 본이 된다.
	template <class T>
	static T& AddSolver(const UIKRigController& Controller, const TCHAR* Struct, FName StartBone, FName EndBone, TConstArrayView<FName> Goals, bool& bOutFailed)
	{
		const int32 Index = Controller.AddSolver(FString(Struct));
		check(Index != INDEX_NONE);
		bOutFailed |= !StartBone.IsNone() && !Controller.SetStartBone(StartBone, Index);
		bOutFailed |= !EndBone.IsNone() && !Controller.SetEndBone(EndBone, Index);
		for (const FName Goal : Goals)
		{
			bOutFailed |= !Controller.ConnectGoalToSolver(Goal, Index);
		}

		return *reinterpret_cast<T*>(Controller.GetSolverStructAtIndex(Index)->GetMutableMemory());
	}

	static void AddLimbs(const UIKRigController& Controller, bool& bOutFailed)
	{
		FIKRigLimbSolverSettings& Limb = AddSolver<FIKRigLimbSolver>(Controller, TEXT("/Script/IKRig.IKRigLimbSolver"), TEXT("upperarm_l"), NAME_None, {HandGoal}, bOutFailed).Settings;
		Limb.ReachPrecision = 0.5f;
		Limb.HingeRotationAxis = EAxis::Z;
		Limb.MaxIterations = 20;
		Limb.bEnableLimit = true;
		Limb.MinRotationAngle = 25.0f;
		Limb.bAveragePull = false;
		Limb.PullDistribution = 0.25f;
		Limb.ReachStepAlpha = 0.75f;
		Limb.bEnableTwistCorrection = true;
		Limb.EndBoneForwardAxis = EAxis::X;

		FIKRigStretchLimbSolver& Stretch = AddSolver<FIKRigStretchLimbSolver>(Controller, TEXT("/Script/IKRig.IKRigStretchLimbSolver"), TEXT("thigh_l"), NAME_None, {FootGoal}, bOutFailed);
		Stretch.Settings.bEnableStretching = false;
		Stretch.Settings.MaximumStretchDistance = 12.5;
		Stretch.Settings.StretchStartPercent = 0.5;
		Stretch.Settings.RotationMode = EStretchLimbRotationMode::None;
		Stretch.Settings.RotateEndBoneWithGoal = 0.25;
		Stretch.Settings.Iterations = 4;
		Stretch.Settings.SquashMode = EStretchLimbSquashMode::Bulge;
		Stretch.Settings.SquashStrength = 30.0;
		bOutFailed |= !Controller.AddBoneSetting(TEXT("calf_l"), Controller.GetNumSolvers() - 1) || Stretch.AllBoneSettings.Num() != 1;
		if (!bOutFailed)
		{
			Stretch.AllBoneSettings[0].SquashDirection = FVector(1.0, 2.0, 3.0);
		}

		AddSolver<FIKRigPoleSolver>(Controller, TEXT("/Script/IKRig.IKRigPoleSolver"), TEXT("thigh_r"), TEXT("foot_r"), {KneeGoal}, bOutFailed).Settings.Alpha = 0.5f;
	}

	static void AddBody(const UIKRigController& Controller, bool& bOutFailed)
	{
		FIKRigBodyMoverSolver& Mover = AddSolver<FIKRigBodyMoverSolver>(Controller, TEXT("/Script/IKRig.IKRigBodyMoverSolver"), TEXT("pelvis"), NAME_None, {FootGoal, HandGoal}, bOutFailed);
		Mover.Settings.PositionAlpha = 0.9f;
		Mover.Settings.PositionPositiveX = 0.1f;
		Mover.Settings.PositionNegativeX = 0.2f;
		Mover.Settings.PositionPositiveY = 0.3f;
		Mover.Settings.PositionNegativeY = 0.4f;
		Mover.Settings.PositionPositiveZ = 0.5f;
		Mover.Settings.PositionNegativeZ = 0.6f;
		Mover.Settings.RotationAlpha = 0.8f;
		Mover.Settings.RotateXAlpha = 0.7f;
		Mover.Settings.RotateYAlpha = 0.65f;
		Mover.Settings.RotateZAlpha = 0.55f;
		bOutFailed |= Mover.AllGoalSettings.Num() != 2;
		if (!bOutFailed)
		{
			Mover.AllGoalSettings[1].InfluenceMultiplier = 2.5f;
		}

		FIKRigSetTransformSettings& Transform = AddSolver<FIKRigSetTransform>(Controller, TEXT("/Script/IKRig.IKRigSetTransform"), NAME_None, NAME_None, {HandGoal}, bOutFailed).Settings;
		Transform.PositionAlpha = 0.1f;
		Transform.RotationAlpha = 0.2f;
		Transform.Alpha = 0.3f;
		Transform.bPropagateToChildren = false;

		FIKRigFullBodyIKSolver& Body = AddSolver<FIKRigFullBodyIKSolver>(Controller, TEXT("/Script/IKRig.IKRigFullBodyIKSolver"), TEXT("pelvis"), NAME_None, {HandGoal, FootGoal}, bOutFailed);
		Body.Settings.Iterations = 40;
		Body.Settings.SubIterations = 3;
		Body.Settings.MassMultiplier = 2.0f;
		Body.Settings.bAllowStretch = true;
		Body.Settings.RootBehavior = EPBIKRootBehavior::PinToInput;
		Body.Settings.PrePullRootSettings.RotationAlpha = 0.15f;
		Body.Settings.PrePullRootSettings.RotationAlphaX = 0.25f;
		Body.Settings.PrePullRootSettings.PositionAlphaZ = 0.85f;
		Body.Settings.GlobalPullChainAlpha = 0.95f;
		Body.Settings.MaxAngle = 20.0f;
		Body.Settings.OverRelaxation = 1.5f;
		bOutFailed |= !Controller.AddBoneSetting(TEXT("lowerarm_l"), Controller.GetNumSolvers() - 1) || Body.AllBoneSettings.Num() != 1 || Body.AllGoalSettings.Num() != 2;
		if (!bOutFailed)
		{
			FIKRigFBIKGoalSettings& Goal = Body.AllGoalSettings[0];
			Goal.ChainDepth = 3;
			Goal.StrengthAlpha = 0.6f;
			Goal.PullChainAlpha = 0.7f;
			Goal.PinRotation = 0.8f;
			FIKRigFBIKBoneSettings& Bone = Body.AllBoneSettings[0];
			Bone.RotationStiffness = 0.1f;
			Bone.PositionStiffness = 0.2f;
			Bone.X = EPBIKLimitType::Limited;
			Bone.MinX = -10.0f;
			Bone.MaxX = 20.0f;
			Bone.Y = EPBIKLimitType::Locked;
			Bone.bUsePreferredAngles = true;
			Bone.PreferredAngles = FVector(5.0, 6.0, 7.0);
		}
	}
}

bool URocksExportGoldenLibrary::FillIkRig(UIKRigDefinition& Rig, USkeletalMesh& Mesh)
{
	using namespace RocksExportGoldenRigsPrivate;

	UIKRigController* Controller = UIKRigController::GetController(&Rig);
	if (Controller == nullptr || !Controller->SetSkeletalMesh(&Mesh))
	{
		return false;
	}

	bool bFailed = Controller->AddNewGoal(HandGoal, TEXT("hand_l")) != HandGoal || Controller->AddNewGoal(FootGoal, TEXT("foot_l")) != FootGoal
		|| Controller->AddNewGoal(KneeGoal, TEXT("calf_r")) != KneeGoal;
	if (bFailed)
	{
		return false;
	}

	Controller->GetGoal(HandGoal)->PreviewMode = EIKRigGoalPreviewMode::Absolute;
	Controller->GetGoal(FootGoal)->PositionAlpha = 0.8f;
	AddLimbs(*Controller, bFailed);
	AddBody(*Controller, bFailed);

	// 첫 솔버(두 뼈 IK)는 꺼 둔다.
	bFailed |= !Controller->SetSolverEnabled(0, false);
	bFailed |= !Controller->SetBoneExcluded(TEXT("upperarm_twist_01_l"), true) || !Controller->SetBoneExcluded(TEXT("thigh_twist_01_l"), true);
	bFailed |= !Controller->SetRetargetRoot(TEXT("pelvis")) || !Controller->SetRootMotionBone(TEXT("root"));

	struct FChain
	{
		const TCHAR* Name;
		const TCHAR* Start;
		const TCHAR* End;
		FName Goal;
	};

	const FChain Chains[] = {
		{TEXT("Spine"), TEXT("spine_01"), TEXT("spine_03"), NAME_None},
		{TEXT("Head"), TEXT("neck_01"), TEXT("head"), NAME_None},
		{TEXT("LeftArm"), TEXT("upperarm_l"), TEXT("hand_l"), HandGoal},
		{TEXT("RightArm"), TEXT("upperarm_r"), TEXT("hand_r"), NAME_None},
		{TEXT("LeftLeg"), TEXT("thigh_l"), TEXT("foot_l"), FootGoal},
		{TEXT("RightLeg"), TEXT("thigh_r"), TEXT("foot_r"), NAME_None},
	};
	for (const FChain& Chain : Chains)
	{
		bFailed |= Controller->AddRetargetChain(Chain.Name, Chain.Start, Chain.End, Chain.Goal) != FName(Chain.Name);
	}

	return !bFailed;
}
