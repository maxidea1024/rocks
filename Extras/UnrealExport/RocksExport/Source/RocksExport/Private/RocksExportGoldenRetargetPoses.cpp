#include "AnimationRuntime.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "RetargetEditor/IKRetargeterController.h"
#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetProcessor.h"
#include "Retargeter/IKRetargetProfile.h"
#include "Retargeter/RetargetOps/IKChainsOp.h"
#include "Rig/IKRigDefinition.h"
#include "Rig/Solvers/IKRigFullBodyIK.h"
#include "Rig/Solvers/IKRigLimbSolver.h"
#include "Rig/Solvers/IKRigPoleSolver.h"
#include "RigEditor/IKRigController.h"
#include "RocksExportCommon.h"
#include "RocksExportGoldenLibrary.h"
#include "StructUtils/PropertyBag.h"

namespace RocksExportGoldenRetargetPosesPrivate
{
	// 켤 op과 솔버를 바꿔 가며 같은 움직임을 옮긴다. op 이름은 FillRetargeter가 붙인 것이고 Poses는 늘 켠다. Solver는 대상
	// rig에서 켤 솔버 하나의 번호고, INDEX_NONE이면 아무것도 켜지 않는다.
	struct FRun
	{
		FString Name;
		TArray<FName> Ops;
		int32 Solver = INDEX_NONE;
		// 이 run 동안만 솔버의 설정을 바꾼다. 받는 것은 솔버의 struct다.
		TFunction<void(uint8*)> Edit;
		// 켤 프로필이나 오버라이드 묶음 하나다(FillRetargeter가 만든 것). None이면 아무것도 켜지 않는다.
		FName Profile;
	};

	// run의 프로필을 UE에 넘기는 값이다. 게임이 주는 커브와 변수도 담는다.
	struct FChoice
	{
		TOptional<FRetargetProfile> Profile;
		TArray<FName> Sets;
		FInstancedPropertyBag Variables;
		TMap<FName, float> Curves;
	};

	// 본 하나를 축 둘레로 흔든다. 각도(도) = Centre + Amplitude * sin(프레임 각도 + Phase).
	struct FSwing
	{
		const TCHAR* Bone;
		FVector Axis;
		double Centre;
		double Amplitude;
		double Phase;
	};

	static constexpr int32 FrameCount = 12;
	static constexpr double FrameSeconds = 1.0 / 30.0;
	static constexpr int32 SampleFrames[] = {5, 11};
	static constexpr int32 TimedRuns = 2000;
	// FillIkRig가 만드는 차례다.
	static const FName GoalNames[] = {TEXT("Hand"), TEXT("Foot"), TEXT("Knee")};

	static TArray<FRun> MakeRuns(int32 SolverCount)
	{
		TArray<FRun> Runs;
		Runs.Add({TEXT("Move"), {TEXT("Pelvis"), TEXT("FK")}});
		for (const TCHAR* Op : {TEXT("SourceScale"), TEXT("Stretch"), TEXT("Pole"), TEXT("Pin"), TEXT("Copy"), TEXT("Filter"), TEXT("Additive"), TEXT("Root")})
		{
			Runs.Add({Op, {TEXT("Pelvis"), TEXT("FK"), Op}});
		}

		Runs.Add({TEXT("Ik"), {TEXT("Pelvis"), TEXT("FK"), TEXT("IK"), TEXT("Goals")}});
		for (const TCHAR* Op : {TEXT("Blend"), TEXT("Offset"), TEXT("Scale"), TEXT("Stride"), TEXT("Plant"), TEXT("Floor"), TEXT("Weapon")})
		{
			Runs.Add({Op, {TEXT("Pelvis"), TEXT("FK"), TEXT("IK"), TEXT("Goals"), Op}});
		}

		for (int32 Solver = 0; Solver < SolverCount; ++Solver)
		{
			Runs.Add({FString::Printf(TEXT("Solver%d"), Solver), {TEXT("Pelvis"), TEXT("FK"), TEXT("IK"), TEXT("Goals")}, Solver});
		}

		// 프로필은 설정 전체를, 오버라이드 묶음은 칸 하나씩을 바꾼다. Aim은 부모 Armed도 켠다.
		Runs.Add({TEXT("Crouch"), {TEXT("Pelvis"), TEXT("FK"), TEXT("IK"), TEXT("Goals"), TEXT("Plant")}, INDEX_NONE, {}, TEXT("Crouch")});
		Runs.Add({TEXT("Stiff"), {TEXT("Pelvis"), TEXT("FK")}, INDEX_NONE, {}, TEXT("Stiff")});
		Runs.Add({TEXT("Armed"), {TEXT("Pelvis"), TEXT("FK"), TEXT("Root")}, INDEX_NONE, {}, TEXT("Armed")});
		Runs.Add({TEXT("Aimed"), {TEXT("Pelvis"), TEXT("FK")}, INDEX_NONE, {}, TEXT("Aim")});

		// Rocks가 일부러 UE와 다르게 푸는 설정을 뺀 것이다. 나머지는 UE와 같은 결과여야 한다(ExchangeRetargetGoldenProject.cpp가
		// 같은 값을 바꾼다).
		const TArray<FName> Ik = {TEXT("Pelvis"), TEXT("FK"), TEXT("IK"), TEXT("Goals")};
		Runs.Add({TEXT("Twistless"), Ik, 0, [](uint8* Memory) { reinterpret_cast<FIKRigLimbSolver*>(Memory)->Settings.bEnableTwistCorrection = false; }});
		// 무릎의 목표는 어느 사슬에도 없어 제자리에 머문다. 손의 목표를 보게 해 다리를 돌린다.
		Runs.Add({TEXT("Aim"), Ik, 2, [](uint8* Memory)
		{
			FIKRigPoleSolverSettings& Settings = reinterpret_cast<FIKRigPoleSolver*>(Memory)->Settings;
			Settings.AimAtGoal = GoalNames[0];
			Settings.Alpha = 1.0f;
		}});
		auto GetBone = [](uint8* Memory) -> FIKRigFBIKBoneSettings& { return reinterpret_cast<FIKRigFullBodyIKSolver*>(Memory)->AllBoneSettings[0]; };
		// UE는 하나만 잠근 축을 막지 않는다.
		Runs.Add({TEXT("Unlocked"), Ik, 5, [GetBone](uint8* Memory) { GetBone(Memory).Y = EPBIKLimitType::Free; }});
		// Stride가 손을 어깨 쪽으로 눌러야 선호 각도로 굽는다.
		TArray<FName> Squashed = Ik;
		Squashed.Add(TEXT("Stride"));
		Runs.Add({TEXT("Bend"), Squashed, 5, [GetBone](uint8* Memory)
		{
			FIKRigFBIKBoneSettings& Bone = GetBone(Memory);
			Bone.X = EPBIKLimitType::Free;
			Bone.Y = EPBIKLimitType::Free;
			Bone.PreferredAngles = FVector(30.0, -40.0, 60.0);
		}});

		return Runs;
	}

	static TArray<TArray<FTransform>> MakeSourcePoses(const USkeletalMesh& Mesh)
	{
		const FSwing Swings[] = {
			{TEXT("pelvis"), FVector::UpVector, 0.0, 6.0, 0.4},
			{TEXT("spine_02"), FVector::UpVector, 0.0, 8.0, 0.0},
			{TEXT("neck_01"), FVector::ForwardVector, 5.0, 10.0, 0.7},
			{TEXT("upperarm_l"), FVector::RightVector, 40.0, 12.0, 0.0},
			{TEXT("upperarm_r"), FVector::RightVector, -40.0, 12.0, PI},
			{TEXT("lowerarm_l"), FVector::UpVector, 30.0, 15.0, 0.5},
			{TEXT("lowerarm_r"), FVector::UpVector, -30.0, 15.0, 1.5},
			{TEXT("thigh_l"), FVector::ForwardVector, 0.0, 25.0, 0.0},
			{TEXT("thigh_r"), FVector::ForwardVector, 0.0, 25.0, PI},
			{TEXT("calf_l"), FVector::ForwardVector, -20.0, 15.0, 1.0},
			{TEXT("calf_r"), FVector::ForwardVector, -20.0, 15.0, 1.0 + PI},
			{TEXT("foot_l"), FVector::RightVector, 0.0, 10.0, 0.3},
		};
		const FReferenceSkeleton& Skeleton = Mesh.GetRefSkeleton();
		TArray<TArray<FTransform>> Poses;
		for (int32 Frame = 0; Frame < FrameCount; ++Frame)
		{
			const double Angle = 2.0 * PI * Frame / 20.0;
			TArray<FTransform> Local = Skeleton.GetRefBonePose();
			for (const FSwing& Swing : Swings)
			{
				const int32 Bone = Skeleton.FindBoneIndex(Swing.Bone);
				check(Bone != INDEX_NONE);
				const double Degrees = Swing.Centre + Swing.Amplitude * FMath::Sin(Angle + Swing.Phase);
				Local[Bone].SetRotation((Local[Bone].GetRotation() * FQuat(Swing.Axis, FMath::DegreesToRadians(Degrees))).GetNormalized());
			}

			Local[Skeleton.FindBoneIndex(TEXT("root"))].AddToTranslation(FVector(0.0, 4.0 * Frame, 0.0));
			Local[Skeleton.FindBoneIndex(TEXT("pelvis"))].AddToTranslation(FVector(0.0, 0.0, -4.0 + 2.0 * FMath::Cos(2.0 * Angle)));
			FAnimationRuntime::FillUpComponentSpaceTransforms(Skeleton, Local, Poses.AddDefaulted_GetRef());
		}

		return Poses;
	}

	static void AppendLine(const TCHAR* Kind, int32 Frame, int32 Index, const FVector& T, const FQuat& Q, FString& Out)
	{
		Out += FString::Printf(TEXT("%s %d %d %.5f %.5f %.5f %.7f %.7f %.7f %.7f\n"), Kind, Frame, Index, T.X, T.Y, T.Z, Q.X, Q.Y, Q.Z, Q.W);
	}

	static void AppendPose(const TCHAR* Kind, int32 Frame, const TArray<FTransform>& Pose, FString& Out)
	{
		for (int32 Bone = 0; Bone < Pose.Num(); ++Bone)
		{
			AppendLine(Kind, Frame, Bone, Pose[Bone].GetTranslation(), Pose[Bone].GetRotation(), Out);
		}
	}

	// op들이 정한 목표다. 세기를 섞기 전의 자리다.
	static void AppendGoals(int32 Frame, const FIKRetargetProcessor& Processor, FString& Out)
	{
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(GoalNames); ++Index)
		{
			const FIKRigGoal* Goal = Processor.GetIKRigGoalContainer().FindGoalByName(GoalNames[Index]);
			check(Goal != nullptr && Goal->PositionSpace == EIKRigGoalSpace::Component && Goal->RotationSpace == EIKRigGoalSpace::Component);
			AppendLine(TEXT("goal"), Frame, Index, Goal->Position, Goal->Rotation.Quaternion(), Out);
		}
	}

	static void Initialize(FIKRetargetProcessor& Processor, const UIKRetargeter& Retargeter, const USkeletalMesh& Source, const USkeletalMesh& Target, const FChoice& Choice)
	{
		FRetargetInitParameters Params;
		Params.SourceSkeletalMesh = &Source;
		Params.TargetSkeletalMesh = &Target;
		Params.RetargeterAsset = &Retargeter;
		Params.CustomProfile = Choice.Profile.GetPtrOrNull();
		Processor.Initialize(Params);
	}

	// UE의 프로필은 op의 켜짐도 가진다. run이 켠 op만 켜고, 에셋처럼(WriteRetargetPoses) 팔의 IK도 켠다.
	static FChoice MakeChoice(const FRun& Settings, UIKRetargeter& Retargeter)
	{
		FChoice Choice;
		Choice.Variables = Retargeter.GetVariables().Bag;
		if (const FRetargetProfile* Profile = Retargeter.GetProfileByName(Settings.Profile))
		{
			Choice.Profile = *Profile;
			for (FRetargetOpProfile& Op : Choice.Profile->RetargetOpProfiles)
			{
				const FName Name = Op.OpToApplySettingsTo;
				Op.SettingsToApply.GetMutable<FIKRetargetOpSettingsBase>().bEnabled = Name.IsNone() || Name == TEXT("Poses") || Settings.Ops.Contains(Name);
				if (FIKRetargetIKChainsOpSettings* Goals = Op.SettingsToApply.GetMutablePtr<FIKRetargetIKChainsOpSettings>())
				{
					for (FRetargetIKChainSettings& Row : Goals->ChainsToRetarget)
					{
						Row.EnableIK = Row.EnableIK || Row.TargetChainName == TEXT("LeftArm");
					}
				}
			}
		}
		else if (!Settings.Profile.IsNone())
		{
			check(Retargeter.GetOverrideSets().Contains(Settings.Profile));
			Choice.Sets.Add(Settings.Profile);
			const EPropertyBagResult Set = Choice.Variables.SetValueFloat(TEXT("Armor"), 0.6f);
			check(Set == EPropertyBagResult::Success);
			Choice.Curves.Add(TEXT("ArmCurve"), 0.8f);
		}

		return Choice;
	}

	// 애니메이션 노드(FAnimNode_RetargetPoseFromMesh)처럼 원본의 크기를 준 뒤에 돌린다.
	static const TArray<FTransform>& Run(FIKRetargetProcessor& Processor, TArray<FTransform> Source, FChoice& Choice)
	{
		Processor.ApplySourceScaleToPose(Source);
		FRetargetRunParameters Params;
		Params.SourceGlobalPose = &Source;
		Params.DeltaTime = static_cast<float>(FrameSeconds);
		Params.LOD = 0;
		Params.Profile = Choice.Profile.GetPtrOrNull();
		Params.OverrideSetsToApply = Choice.Sets;
		Params.Variables = &Choice.Variables;
		Params.BoundCurveValues = &Choice.Curves;
		return Processor.RunRetargeter(Params);
	}

	static bool AppendRun(const FRun& Settings, UIKRetargeterController& Controller, UIKRigController& Rig, UIKRetargeter& Retargeter, const USkeletalMesh& Source, const USkeletalMesh& Target,
		const TArray<TArray<FTransform>>& Poses, FString& Out)
	{
		FInstancedStruct* Edited = Settings.Edit ? Rig.GetSolverStructAtIndex(Settings.Solver) : nullptr;
		const FInstancedStruct Kept = Edited != nullptr ? *Edited : FInstancedStruct();
		ON_SCOPE_EXIT
		{
			if (Edited != nullptr)
			{
				*Edited = Kept;
			}
		};
		if (Edited != nullptr)
		{
			Settings.Edit(Edited->GetMutableMemory());
		}

		for (int32 Op = 0; Op < Controller.GetNumRetargetOps(); ++Op)
		{
			const FName Name = Controller.GetOpName(Op);
			Controller.SetRetargetOpEnabled(Op, Name == TEXT("Poses") || Settings.Ops.Contains(Name));
		}

		for (int32 Solver = 0; Solver < Rig.GetNumSolvers(); ++Solver)
		{
			Rig.SetSolverEnabled(Solver, Solver == Settings.Solver);
		}

		FChoice Choice = MakeChoice(Settings, Retargeter);
		FIKRetargetProcessor Processor;
		Initialize(Processor, Retargeter, Source, Target, Choice);
		if (!Processor.IsInitialized())
		{
			UE_LOG(LogRocksExport, Error, TEXT("cannot initialize the retargeter for the run '%s'"), *Settings.Name);
			return false;
		}

		Out += FString::Printf(TEXT("run %s %d %s %s\n"), *Settings.Name, Settings.Solver, *FString::JoinBy(Settings.Ops, TEXT(","), [](FName Name) { return Name.ToString(); }),
			*Settings.Profile.ToString());
		for (int32 Frame = 0; Frame < FrameCount; ++Frame)
		{
			const TArray<FTransform>& Result = Run(Processor, Poses[Frame], Choice);
			if (!MakeArrayView(SampleFrames).Contains(Frame))
			{
				continue;
			}

			AppendPose(TEXT("target"), Frame, Result, Out);
			if (Settings.Ops.Contains(TEXT("IK")))
			{
				AppendGoals(Frame, Processor, Out);
			}
		}

		const double Start = FPlatformTime::Seconds();
		for (int32 Index = 0; Index < TimedRuns; ++Index)
		{
			Run(Processor, Poses[Index % FrameCount], Choice);
		}

		UE_LOG(LogRocksExport, Display, TEXT("RXGOLDEN retarget %s %.2f us"), *Settings.Name, (FPlatformTime::Seconds() - Start) * 1.0e6 / TimedRuns);
		return true;
	}
}

bool URocksExportGoldenLibrary::WriteRetargetPoses(UIKRetargeter* Retargeter, USkeletalMesh* Source, USkeletalMesh* Target, const FString& File)
{
	using namespace RocksExportGoldenRetargetPosesPrivate;

	UIKRetargeterController* Controller = UIKRetargeterController::GetController(Retargeter);
	UIKRigController* Rig = Controller != nullptr ? UIKRigController::GetController(Retargeter->GetIKRigWriteable(ERetargetSourceOrTarget::Target)) : nullptr;
	FIKRetargetIKChainsOp* Goals = Controller != nullptr ? static_cast<FIKRetargetIKChainsOp*>(Controller->GetRetargetOpByName(TEXT("Goals"))) : nullptr;
	if (Rig == nullptr || Goals == nullptr || Source == nullptr || Target == nullptr)
	{
		return false;
	}

	// 손의 목표도 보려고 팔의 IK를 켠다.
	FRetargetIKChainSettings* Arm = Goals->Settings.ChainsToRetarget.FindByPredicate([](const FRetargetIKChainSettings& Row) { return Row.TargetChainName == TEXT("LeftArm"); });
	if (Arm == nullptr)
	{
		return false;
	}

	const bool bWasArmEnabled = Arm->EnableIK;
	Arm->EnableIK = true;
	TArray<bool> WasSolverEnabled;
	for (int32 Solver = 0; Solver < Rig->GetNumSolvers(); ++Solver)
	{
		WasSolverEnabled.Add(Rig->GetSolverEnabled(Solver));
	}

	TArray<bool> WasEnabled;
	for (int32 Op = 0; Op < Controller->GetNumRetargetOps(); ++Op)
	{
		WasEnabled.Add(Controller->GetRetargetOpEnabled(Op));
	}

	const TArray<TArray<FTransform>> Poses = MakeSourcePoses(*Source);
	FString Text;
	for (int32 Frame = 0; Frame < FrameCount; ++Frame)
	{
		AppendPose(TEXT("source"), Frame, Poses[Frame], Text);
	}

	bool bWritten = true;
	for (const FRun& Settings : MakeRuns(Rig->GetNumSolvers()))
	{
		bWritten = bWritten && AppendRun(Settings, *Controller, *Rig, *Retargeter, *Source, *Target, Poses, Text);
	}

	for (int32 Op = 0; Op < WasEnabled.Num(); ++Op)
	{
		Controller->SetRetargetOpEnabled(Op, WasEnabled[Op]);
	}

	for (int32 Solver = 0; Solver < WasSolverEnabled.Num(); ++Solver)
	{
		Rig->SetSolverEnabled(Solver, WasSolverEnabled[Solver]);
	}

	Arm->EnableIK = bWasArmEnabled;
	return bWritten && FFileHelper::SaveStringToFile(Text, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
