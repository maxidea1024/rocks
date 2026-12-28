#include "Engine/SkeletalMesh.h"
#include "RetargetEditor/IKRetargeterController.h"
#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetProfile.h"
#include "Retargeter/RetargetOps/AdditivePoseOp.h"
#include "Retargeter/RetargetOps/AlignPoleVectorOp.h"
#include "Retargeter/RetargetOps/BlendToSourceOp.h"
#include "Retargeter/RetargetOps/CopyBasePoseOp.h"
#include "Retargeter/RetargetOps/CurveRemapOp.h"
#include "Retargeter/RetargetOps/FilterBoneOp.h"
#include "Retargeter/RetargetOps/FKChainsOp.h"
#include "Retargeter/RetargetOps/FloorConstraintOp.h"
#include "Retargeter/RetargetOps/IKChainsOp.h"
#include "Retargeter/RetargetOps/OffsetGoalsOp.h"
#include "Retargeter/RetargetOps/PelvisMotionOp.h"
#include "Retargeter/RetargetOps/PinBoneOp.h"
#include "Retargeter/RetargetOps/RetargetPoseOp.h"
#include "Retargeter/RetargetOps/RootMotionGeneratorOp.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "Retargeter/RetargetOps/ScaleGoalsOp.h"
#include "Retargeter/RetargetOps/ScaleSourceOp.h"
#include "Retargeter/RetargetOps/SpeedPlantingOp.h"
#include "Retargeter/RetargetOps/StretchChainOp.h"
#include "Retargeter/RetargetOps/StrideWarpingOp.h"
#include "Retargeter/RetargetOps/WeaponGoalsOp.h"
#include "Rig/IKRigDefinition.h"
#include "RocksExportGoldenLibrary.h"
#include "RocksReflectedMember.h"
#include "StructUtils/PropertyBag.h"

namespace RocksExportGoldenRetargetPrivate
{
	static const FName LeftArm(TEXT("LeftArm"));
	static const FName LeftLeg(TEXT("LeftLeg"));
	static const FName SpineChain(TEXT("Spine"));
	static const FName RunIk(TEXT("IK"));

	// 편집기처럼 op을 더하고 이름을 붙인다. 목표 op이면 Parent가 IK op의 이름이다. 거부되면 멈춘다.
	template <class T>
	static T& AddOp(const UIKRetargeterController& Controller, FName Name, FName Parent = NAME_None)
	{
		const int32 Index = Controller.AddRetargetOp(T::StaticStruct(), Parent);
		check(Index != INDEX_NONE);
		const FName Given = Controller.SetOpName(Name, Index);
		check(Given == Name);
		return *static_cast<T*>(Controller.GetRetargetOpByName(Name));
	}

	// 다음 op을 더하면 배열이 옮겨질 수 있어, 값은 op을 모두 더한 뒤에 넣는다.
	template <class T>
	static T& EditSettings(const UIKRetargeterController& Controller, FName Name)
	{
		FIKRetargetOpBase* Op = Controller.GetRetargetOpByName(Name);
		check(Op != nullptr && Op->GetSettingsType() == T::StaticStruct());
		return *static_cast<T*>(Op->GetSettings());
	}

	// 사슬의 줄이다. UE가 만든 줄이 없으면 bOutFailed가 참이 되고 버릴 줄을 돌려준다.
	template <class T>
	static T& FindRow(TArray<T>& Rows, FName Chain, bool& bOutFailed)
	{
		T* Found = Rows.FindByPredicate([Chain](const T& Row) { return Row.TargetChainName == Chain; });
		if (Found == nullptr)
		{
			bOutFailed = true;
			static T Unused;
			return Unused;
		}

		return *Found;
	}

	static void AddOps(const UIKRetargeterController& Controller)
	{
		AddOp<FIKRetargetScaleSourceOp>(Controller, TEXT("SourceScale"));
		AddOp<FIKRetargetPoseOp>(Controller, TEXT("Poses"));
		AddOp<FIKRetargetPelvisMotionOp>(Controller, TEXT("Pelvis"));
		AddOp<FIKRetargetFKChainsOp>(Controller, TEXT("FK"));
		AddOp<FIKRetargetRunIKRigOp>(Controller, RunIk);
		AddOp<FIKRetargetIKChainsOp>(Controller, TEXT("Goals"), RunIk);
		AddOp<FIKRetargetBlendToSourceOp>(Controller, TEXT("Blend"), RunIk);
		AddOp<FIKRetargetOffsetGoalsOp>(Controller, TEXT("Offset"), RunIk);
		AddOp<FIKRetargetScaleGoalsOp>(Controller, TEXT("Scale"), RunIk);
		AddOp<FIKRetargetStrideWarpingOp>(Controller, TEXT("Stride"), RunIk);
		AddOp<FIKRetargetSpeedPlantingOp>(Controller, TEXT("Plant"), RunIk);
		AddOp<FIKRetargetFloorConstraintOp>(Controller, TEXT("Floor"), RunIk);
		AddOp<FIKRetargetWeaponGoalOp>(Controller, TEXT("Weapon"), RunIk);
		AddOp<FIKRetargetStretchChainOp>(Controller, TEXT("Stretch"));
		AddOp<FIKRetargetAlignPoleVectorOp>(Controller, TEXT("Pole"));
		AddOp<FIKRetargetPinBoneOp>(Controller, TEXT("Pin"));
		AddOp<FIKRetargetCopyBasePoseOp>(Controller, TEXT("Copy"));
		AddOp<FIKRetargetFilterBoneOp>(Controller, TEXT("Filter"));
		AddOp<FIKRetargetAdditivePoseOp>(Controller, TEXT("Additive"));
		AddOp<FIKRetargetRootMotionOp>(Controller, TEXT("Root"));
		AddOp<FIKRetargetCurveRemapOp>(Controller, TEXT("Curves"));
	}

	static void FillPoseOps(const UIKRetargeterController& Controller, bool& bOutFailed)
	{
		FIKRetargetScaleSourceOpSettings& SourceScale = EditSettings<FIKRetargetScaleSourceOpSettings>(Controller, TEXT("SourceScale"));
		SourceScale.SourceScaleFactor = 1.25;
		SourceScale.ScalePivot = EScaleSourcePivot::Bone;
		SourceScale.ScalePivotBone.BoneName = TEXT("pelvis");
		SourceScale.bProjectScalePivotToFloor = true;

		FIKRetargetPoseOpSettings& Poses = EditSettings<FIKRetargetPoseOpSettings>(Controller, TEXT("Poses"));
		Poses.bOverrideSourcePose = true;
		Poses.SourcePoseToUse = TEXT("Bent");

		FIKRetargetPelvisMotionOpSettings& Pelvis = EditSettings<FIKRetargetPelvisMotionOpSettings>(Controller, TEXT("Pelvis"));
		Pelvis.RotationAlpha = 0.75;
		Pelvis.RotationOffsetLocal = FRotator(0.0, 10.0, 0.0);
		Pelvis.TranslationOffsetGlobal = FVector(0.0, 0.0, 1.5);
		Pelvis.LODThreshold = 2;

		FIKRetargetFKChainsOpSettings& Chains = EditSettings<FIKRetargetFKChainsOpSettings>(Controller, TEXT("FK"));
		FRetargetFKChainSettings& Arm = FindRow(Chains.ChainsToRetarget, LeftArm, bOutFailed);
		Arm.RotationMode = EFKChainRotationMode::OneToOne;
		Arm.TranslationMode = EFKChainTranslationMode::StretchBoneLengthUniformly;
		Arm.TranslationAlpha = 0.5;

		FRetargetStretchChainSettings& Stretch = FindRow(EditSettings<FIKRetargetStretchChainOpSettings>(Controller, TEXT("Stretch")).ChainsToStretch, LeftArm, bOutFailed);
		Stretch.bEnabled = true;
		Stretch.MatchSourceLength = 0.5;

		FRetargetPoleVectorSettings& Pole = FindRow(EditSettings<FIKRetargetAlignPoleVectorOpSettings>(Controller, TEXT("Pole")).ChainsToAlign, LeftLeg, bOutFailed);
		Pole.bEnabled = true;
		Pole.StaticAngularOffset = 10.0;

		FIKRetargetPinBoneOpSettings& Pin = EditSettings<FIKRetargetPinBoneOpSettings>(Controller, TEXT("Pin"));
		FPinBoneData& Pair = Pin.BonesToPin.AddDefaulted_GetRef();
		Pair.BoneToCopyFrom.BoneName = TEXT("lowerarm_l");
		Pair.BoneToCopyTo.BoneName = TEXT("upperarm_twist_01_l");
		Pin.TranslationMode = EPinBoneTranslationMode::CopyLocalPositionRelativeScaled;
		Pin.RotationMode = EPinBoneRotationMode::MaintainOffsetFromBoneToCopyFrom;
		Pin.LocalOffset = FTransform(FRotator(0.0, 0.0, 20.0), FVector(1.0, 0.0, 0.0), FVector(1.0, 1.5, 1.0));

		FIKRetargetCopyBasePoseOpSettings& Copy = EditSettings<FIKRetargetCopyBasePoseOpSettings>(Controller, TEXT("Copy"));
		Copy.CopyFromStart.BoneName = TEXT("neck_01");
		Copy.BonesToExclude.AddDefaulted_GetRef().BoneName = TEXT("head");

		FIKRetargetFilterBoneOpSettings& Filter = EditSettings<FIKRetargetFilterBoneOpSettings>(Controller, TEXT("Filter"));
		Filter.BonesToFilter.AddDefaulted_GetRef().TargetBone.BoneName = TEXT("head");
		Filter.FilterSettings.CutoffFrequency = 2.5;

		FIKRetargetAdditivePoseOpSettings& Additive = EditSettings<FIKRetargetAdditivePoseOpSettings>(Controller, TEXT("Additive"));
		Additive.PoseToApply = TEXT("Lean");
		Additive.Alpha = 0.25f;

		FIKRetargetRootMotionOpSettings& Root = EditSettings<FIKRetargetRootMotionOpSettings>(Controller, TEXT("Root"));
		Root.RootMotionSource = ERootMotionSource::GenerateFromTargetPelvis;
		Root.RootHeightSource = ERootMotionHeightSource::SnapToGround;
		Root.GlobalOffset.SetTranslation(FVector(0.0, 0.0, 0.5));

		FIKRetargetCurveRemapOpSettings& Curves = EditSettings<FIKRetargetCurveRemapOpSettings>(Controller, TEXT("Curves"));
		Curves.bCopyAllSourceCurves = false;
		FCurveRemapPair& Curve = Curves.CurvesToRemap.AddDefaulted_GetRef();
		Curve.SourceCurve = TEXT("Smile");
		Curve.TargetCurve = TEXT("Grin");
	}

	static void FillGoalOps(const UIKRetargeterController& Controller, bool& bOutFailed)
	{
		FindRow(EditSettings<FIKRetargetRunIKRigOpSettings>(Controller, RunIk).Chains, LeftArm, bOutFailed).ChainPositionAlpha = 0.5;

		// 팔의 IK는 목표 op이 끈다.
		TArray<FRetargetIKChainSettings>& Goals = EditSettings<FIKRetargetIKChainsOpSettings>(Controller, TEXT("Goals")).ChainsToRetarget;
		FindRow(Goals, LeftArm, bOutFailed).EnableIK = false;
		FRetargetIKChainSettings& Leg = FindRow(Goals, LeftLeg, bOutFailed);
		Leg.BlendToSource = 0.25;
		Leg.StaticOffset = FVector(0.0, 0.0, 2.0);
		Leg.StaticRotationOffset = FRotator(5.0, 0.0, 0.0);

		FindRow(EditSettings<FIKRetargetBlendToSourceOpSettings>(Controller, TEXT("Blend")).Chains, LeftLeg, bOutFailed).BlendToSource = 0.1;
		FindRow(EditSettings<FIKRetargetOffsetGoalsOpSettings>(Controller, TEXT("Offset")).Chains, LeftLeg, bOutFailed).LocalTranslationOffset = FVector(1.0, 2.0, 3.0);
		FindRow(EditSettings<FIKRetargetScaleGoalsOpSettings>(Controller, TEXT("Scale")).Chains, LeftLeg, bOutFailed).ScaleHorizontal = 1.1;

		FIKRetargetStrideWarpingOpSettings& Stride = EditSettings<FIKRetargetStrideWarpingOpSettings>(Controller, TEXT("Stride"));
		Stride.DirectionSource = EWarpingDirectionSource::Chain;
		Stride.DirectionChain = SpineChain;
		Stride.ForwardDirection = EBasicAxis::X;
		Stride.WarpForwards = 1.2;

		FIKRetargetSpeedPlantingOpSettings& Plant = EditSettings<FIKRetargetSpeedPlantingOpSettings>(Controller, TEXT("Plant"));
		Plant.BlendMethod = ESpeedPlantBlendMethod::MoveTowards;
		Plant.TimeToMaxSpeed = 0.4;
		FindRow(Plant.ChainsToSpeedPlant, LeftLeg, bOutFailed).SpeedCurveName = TEXT("LeftFootSpeed");

		FFloorConstraintChainSettings& Floor = FindRow(EditSettings<FIKRetargetFloorConstraintOpSettings>(Controller, TEXT("Floor")).ChainsToAffect, LeftLeg, bOutFailed);
		Floor.EnableFloorConstraint = true;
		Floor.bUseToes = true;
		Floor.Foot.HeelOffset = 6.0;
		Floor.Toes.Alpha = 0.5;
		FFloorConstraintToeDefinition& Toe = Floor.Toes.AllToes.AddDefaulted_GetRef();
		Toe.ToeBone.BoneName = TEXT("ball_l");
		Toe.Length = 5.0;
		Toe.YawOffset = -10.0;

		FIKRetargetWeaponGoalsOpSettings& Weapon = EditSettings<FIKRetargetWeaponGoalsOpSettings>(Controller, TEXT("Weapon"));
		Weapon.LeftHandBone.BoneName = TEXT("hand_l");
		Weapon.RightHandBone.BoneName = TEXT("hand_r");
		Weapon.bSuppressMissingBoneWarnings = true;
		Weapon.WeaponScale = 0.9;
	}

	// 프로필 둘이다. 앞의 것은 편집기가 하듯 에셋의 설정을 모두 담은 뒤 조금 바꾸고, 뒤의 것은 이름 없이 종류로 고른다.
	static void AddProfiles(UIKRetargeter& Retargeter, bool& bOutFailed)
	{
		FRetargetProfile Crouch;
		Crouch.FillProfileWithAssetSettings(&Retargeter);
		for (FRetargetOpProfile& Op : Crouch.RetargetOpProfiles)
		{
			if (FIKRetargetPelvisMotionOpSettings* Pelvis = Op.SettingsToApply.GetMutablePtr<FIKRetargetPelvisMotionOpSettings>())
			{
				Pelvis->TranslationOffsetGlobal.Z = -20.0;
			}
			else if (FIKRetargetFKChainsOpSettings* Chains = Op.SettingsToApply.GetMutablePtr<FIKRetargetFKChainsOpSettings>())
			{
				FindRow(Chains->ChainsToRetarget, LeftArm, bOutFailed).RotationAlpha = 0.5;
			}
		}

		// 짝은 op의 설정에 있다. 나머지 사슬의 줄이 없어 UE는 등뼈만 옮긴다.
		FIKRetargetFKChainsOpSettings Rows;
		for (const FRetargetOpProfile& Op : Crouch.RetargetOpProfiles)
		{
			if (const FIKRetargetFKChainsOpSettings* Chains = Op.SettingsToApply.GetPtr<FIKRetargetFKChainsOpSettings>())
			{
				Rows.ChainMapping = Chains->ChainMapping;
			}
		}

		FRetargetFKChainSettings& Spine = Rows.ChainsToRetarget.AddDefaulted_GetRef();
		Spine.TargetChainName = SpineChain;
		Spine.RotationMode = EFKChainRotationMode::MatchChain;
		FRetargetProfile Stiff;
		Stiff.RetargetOpProfiles.Emplace(NAME_None, FIKRetargetFKChainsOpSettings::StaticStruct(), &Rows);
		Stiff.bApplyTargetRetargetPose = true;
		Stiff.TargetRetargetPoseName = TEXT("Lean");

		TMap<FName, FRetargetProfile>& Profiles = RocksReflectedMember<TMap<FName, FRetargetProfile>>(Retargeter, TEXT("Profiles"));
		Profiles.Add(TEXT("Crouch"), MoveTemp(Crouch));
		Profiles.Add(TEXT("Stiff"), MoveTemp(Stiff));
		RocksReflectedMember<FName>(Retargeter, TEXT("CurrentProfile")) = TEXT("Stiff");
	}

	// 칸 하나의 바꿈을 더하고 글자로 값을 넣는다.
	static bool AddOverride(const UIKRetargeterController& Controller, FName Set, FName Op, const FString& Path, const TCHAR* Value)
	{
		if (!Controller.AddPropertyOverrideToOp(Set, Op, Path))
		{
			return false;
		}

		Controller.FindOpOverrides(Set, Op)->FindPropertyOverride(Path)->GetValueStringEditable() = Value;
		return true;
	}

	static void AddOverrideSets(UIKRetargeter& Retargeter, UIKRetargeterController& Controller, bool& bOutFailed)
	{
		FInstancedPropertyBag& Bag = Retargeter.GetVariables().Bag;
		Bag.AddProperty(TEXT("Armor"), EPropertyBagPropertyType::Float);
		Bag.AddProperty(TEXT("Lift"), EPropertyBagPropertyType::Struct, TBaseStructure<FVector>::Get());
		Bag.AddProperty(TEXT("Twist"), EPropertyBagPropertyType::Struct, TBaseStructure<FRotator>::Get());
		bOutFailed |= Bag.SetValueFloat(TEXT("Armor"), 0.25f) != EPropertyBagResult::Success;
		bOutFailed |= Bag.SetValueStruct(TEXT("Lift"), FVector(1.0, 2.0, 3.0)) != EPropertyBagResult::Success;
		bOutFailed |= Bag.SetValueStruct(TEXT("Twist"), FRotator(0.0, 90.0, 0.0)) != EPropertyBagResult::Success;

		const FName Armed(TEXT("Armed"));
		const FName Aim(TEXT("Aim"));
		bOutFailed |= Controller.AddNewRetargetOverrideSet(Armed) != Armed || Controller.AddNewRetargetOverrideSet(Aim) != Aim;
		bOutFailed |= !Controller.SetParentOverrideSet(Aim, Armed) || !Controller.SetOverrideSetActiveByDefault(Armed, true);

		const FName Pelvis(TEXT("Pelvis"));
		const FString Alpha(TEXT("RotationAlpha"));
		const FString Offset(TEXT("TranslationOffsetGlobal"));
		const FString Turn(TEXT("RotationOffsetLocal"));
		bOutFailed |= !AddOverride(Controller, Armed, Pelvis, Alpha, TEXT("1.0")) || !Controller.BindPropertyOverrideToVariable(TEXT("Armor"), Armed, Pelvis, Alpha);
		bOutFailed |= !AddOverride(Controller, Armed, Pelvis, Offset, TEXT("(X=0,Y=0,Z=0)")) || !Controller.BindPropertyOverrideToVariable(TEXT("Lift"), Armed, Pelvis, Offset);
		bOutFailed |= !AddOverride(Controller, Armed, Pelvis, Turn, TEXT("(Pitch=0,Yaw=0,Roll=0)")) || !Controller.BindPropertyOverrideToVariable(TEXT("Twist"), Armed, Pelvis, Turn);

		const int32 Arm = EditSettings<FIKRetargetFKChainsOpSettings>(Controller, TEXT("FK")).ChainsToRetarget.IndexOfByPredicate([](const FRetargetFKChainSettings& Row) { return Row.TargetChainName == LeftArm; });
		const FString Row = FString::Printf(TEXT("ChainsToRetarget[%d]->RotationAlpha"), Arm);
		bOutFailed |= !AddOverride(Controller, Armed, TEXT("FK"), Row, TEXT("0.5")) || !Controller.BindPropertyOverrideToCurve(TEXT("ArmCurve"), Armed, TEXT("FK"), Row);
		bOutFailed |= !AddOverride(Controller, Armed, TEXT("Root"), TEXT("bEnabled"), TEXT("False"));

		bOutFailed |= !AddOverride(Controller, Aim, TEXT("Poses"), TEXT("bOverrideTargetPose"), TEXT("True"));
		bOutFailed |= !AddOverride(Controller, Aim, TEXT("Poses"), TEXT("TargetPoseToUse"), TEXT("Lean"));
		bOutFailed |= !AddOverride(Controller, Aim, TEXT("FK"), FString::Printf(TEXT("ChainsToRetarget[%d]->RotationMode"), Arm), TEXT("CopyLocal"));
	}
}

bool URocksExportGoldenLibrary::FillRetargeter(UIKRetargeter& Retargeter, UIKRigDefinition& Source, UIKRigDefinition& Target)
{
	using namespace RocksExportGoldenRetargetPrivate;

	UIKRetargeterController* Controller = UIKRetargeterController::GetController(&Retargeter);
	if (Controller == nullptr)
	{
		return false;
	}

	Controller->SetIKRig(ERetargetSourceOrTarget::Source, &Source);
	Controller->SetIKRig(ERetargetSourceOrTarget::Target, &Target);

	// 새 pose는 만들자마자 고른 pose가 된다.
	bool bFailed = Controller->CreateRetargetPose(TEXT("Bent"), ERetargetSourceOrTarget::Source) != FName(TEXT("Bent"))
		|| Controller->CreateRetargetPose(TEXT("Lean"), ERetargetSourceOrTarget::Target) != FName(TEXT("Lean"));
	Controller->SetRotationOffsetForRetargetPoseBone(TEXT("upperarm_l"), FQuat(FRotator(0.0, 0.0, 30.0)), ERetargetSourceOrTarget::Source);
	Controller->SetRotationOffsetForRetargetPoseBone(TEXT("calf_l"), FQuat(FRotator(15.0, 0.0, 0.0)), ERetargetSourceOrTarget::Source);
	Controller->SetRootOffsetInRetargetPose(FVector(0.0, 0.0, -1.0), ERetargetSourceOrTarget::Source);
	Controller->SetRotationOffsetForRetargetPoseBone(TEXT("spine_01"), FQuat(FRotator(0.0, 5.0, 0.0)), ERetargetSourceOrTarget::Target);
	const FName DefaultPose = UIKRetargeter::GetDefaultPoseName();
	bFailed |= !Controller->SetCurrentRetargetPose(DefaultPose, ERetargetSourceOrTarget::Source) || !Controller->SetCurrentRetargetPose(DefaultPose, ERetargetSourceOrTarget::Target);

	AddOps(*Controller);
	FillPoseOps(*Controller, bFailed);
	FillGoalOps(*Controller, bFailed);
	AddProfiles(Retargeter, bFailed);
	AddOverrideSets(Retargeter, *Controller, bFailed);
	return !bFailed;
}
