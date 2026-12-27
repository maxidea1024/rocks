#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Rig/IKRigDefinition.h"
#include "RocksAssetBody.h"
#include "RocksExportClosure.h"
#include "RocksExportGoldenLibrary.h"
#include "RocksExportSelfTest.h"
#include "RocksIkRigExtractor.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

namespace RocksExportIkRigTestPrivate
{
	// 사람 모양 엔진 메시다. rig는 임시 패키지에 만들고 저장하지 않는다.
	static const TCHAR* const MeshPath = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP");
	static const TCHAR* const RigPackage = TEXT("/Temp/RocksExportSelfTest/IK_Rig");

	static void Expect(TArray<FString>& Errors, bool bCondition, const FString& What)
	{
		if (!bCondition)
		{
			Errors.Add(What);
		}
	}

	static TSharedPtr<FJsonObject> Parse(const TArray<uint8>& Bytes)
	{
		const FUTF8ToTCHAR Converted(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num());
		TSharedPtr<FJsonObject> Object;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::ConstructFromPtrSize(Converted.Get(), Converted.Length())), Object) ? Object : nullptr;
	}

	static bool IsNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, double Value)
	{
		double Found = 0.0;
		return Object->TryGetNumberField(Key, Found) && FMath::IsNearlyEqual(Found, Value, 1.0e-6);
	}

	static bool IsText(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, const TCHAR* Value)
	{
		FString Found;
		return Object->TryGetStringField(Key, Found) && Found == Value;
	}

	static bool IsFlag(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, bool bValue)
	{
		bool bFound = !bValue;
		return Object->TryGetBoolField(Key, bFound) && bFound == bValue;
	}

	static TArray<TSharedPtr<FJsonObject>> Objects(const TSharedPtr<FJsonObject>& Owner, const TCHAR* Key)
	{
		TArray<TSharedPtr<FJsonObject>> Result;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (Owner->TryGetArrayField(Key, Items))
		{
			for (const TSharedPtr<FJsonValue>& Item : *Items)
			{
				Result.Add(Item->AsObject());
			}
		}

		return Result;
	}

	// 여섯 솔버의 종류와 순서, 구조마다의 값, 목표와 본별 설정을 본다.
	static void CheckSolvers(const TSharedPtr<FJsonObject>& Data, TArray<FString>& Errors)
	{
		static const TCHAR* const Types[] = {
			TEXT("/Script/IKRig.IKRigLimbSolver"),
			TEXT("/Script/IKRig.IKRigStretchLimbSolver"),
			TEXT("/Script/IKRig.IKRigPoleSolver"),
			TEXT("/Script/IKRig.IKRigBodyMoverSolver"),
			TEXT("/Script/IKRig.IKRigSetTransform"),
			TEXT("/Script/IKRig.IKRigFullBodyIKSolver"),
		};
		const TArray<TSharedPtr<FJsonObject>> Solvers = Objects(Data, TEXT("solvers"));
		Expect(Errors, Solvers.Num() == UE_ARRAY_COUNT(Types), TEXT("IK rig solver count"));
		if (Solvers.Num() != UE_ARRAY_COUNT(Types))
		{
			return;
		}

		TArray<TSharedPtr<FJsonObject>> Properties;
		TArray<TSharedPtr<FJsonObject>> Settings;
		for (int32 Index = 0; Index < Solvers.Num(); ++Index)
		{
			Properties.Add(Solvers[Index]->GetObjectField(TEXT("properties")));
			Settings.Add(Properties[Index]->GetObjectField(TEXT("Settings")));
			Expect(Errors, IsText(Solvers[Index], TEXT("type"), Types[Index]) && IsFlag(Properties[Index], TEXT("bIsEnabled"), Index != 0), FString::Printf(TEXT("IK rig solver %d"), Index));
		}

		Expect(Errors, IsText(Settings[0], TEXT("StartBone"), TEXT("upperarm_l")) && IsText(Settings[0], TEXT("GoalName"), TEXT("Hand")) && IsText(Settings[0], TEXT("HingeRotationAxis"), TEXT("Z"))
			&& IsNumber(Settings[0], TEXT("MaxIterations"), 20.0) && IsFlag(Settings[0], TEXT("bEnableLimit"), true), TEXT("limb solver settings"));
		const TArray<TSharedPtr<FJsonObject>> StretchBones = Objects(Properties[1], TEXT("AllBoneSettings"));
		Expect(Errors, IsText(Settings[1], TEXT("Goal"), TEXT("Foot")) && IsText(Settings[1], TEXT("SquashMode"), TEXT("Bulge")) && IsText(Settings[1], TEXT("RotationMode"), TEXT("None"))
			&& IsNumber(Settings[1], TEXT("MaximumStretchDistance"), 12.5) && StretchBones.Num() == 1 && IsText(StretchBones[0], TEXT("Bone"), TEXT("calf_l"))
			&& IsNumber(StretchBones[0]->GetObjectField(TEXT("SquashDirection")), TEXT("Z"), 3.0), TEXT("stretch limb solver settings"));
		Expect(Errors, IsText(Settings[2], TEXT("AimAtGoal"), TEXT("Knee")) && IsText(Settings[2], TEXT("EndBone"), TEXT("foot_r")) && IsNumber(Settings[2], TEXT("Alpha"), 0.5), TEXT("pole solver settings"));
		const TArray<TSharedPtr<FJsonObject>> MoverGoals = Objects(Properties[3], TEXT("AllGoalSettings"));
		Expect(Errors, IsText(Settings[3], TEXT("StartBone"), TEXT("pelvis")) && IsNumber(Settings[3], TEXT("PositionNegativeZ"), 0.6) && MoverGoals.Num() == 2
			&& IsText(MoverGoals[1], TEXT("Goal"), TEXT("Hand")) && IsText(MoverGoals[1], TEXT("BoneName"), TEXT("hand_l")) && IsNumber(MoverGoals[1], TEXT("InfluenceMultiplier"), 2.5), TEXT("body mover settings"));
		Expect(Errors, IsText(Settings[4], TEXT("Goal"), TEXT("Hand")) && IsText(Settings[4], TEXT("BoneToAffect"), TEXT("hand_l")) && IsFlag(Settings[4], TEXT("bPropagateToChildren"), false), TEXT("set transform settings"));
		const TArray<TSharedPtr<FJsonObject>> BodyGoals = Objects(Properties[5], TEXT("AllGoalSettings"));
		const TArray<TSharedPtr<FJsonObject>> BodyBones = Objects(Properties[5], TEXT("AllBoneSettings"));
		Expect(Errors, IsText(Settings[5], TEXT("RootBehavior"), TEXT("PinToInput")) && IsNumber(Settings[5]->GetObjectField(TEXT("PrePullRootSettings")), TEXT("PositionAlphaZ"), 0.85)
			&& BodyGoals.Num() == 2 && IsNumber(BodyGoals[0], TEXT("ChainDepth"), 3.0) && BodyBones.Num() == 1 && IsText(BodyBones[0], TEXT("Bone"), TEXT("lowerarm_l"))
			&& IsText(BodyBones[0], TEXT("X"), TEXT("Limited")) && IsText(BodyBones[0], TEXT("Y"), TEXT("Locked")) && IsNumber(BodyBones[0], TEXT("MaxX"), 20.0), TEXT("full body solver settings"));
	}

	static void CheckRig(const TSharedPtr<FJsonObject>& Settings, const TSharedPtr<FJsonObject>& Data, TArray<FString>& Errors)
	{
		for (const TCHAR* Key : {TEXT("Skeleton"), TEXT("Goals"), TEXT("SolverStack"), TEXT("RetargetDefinition"), TEXT("Controller"), TEXT("Solvers")})
		{
			Expect(Errors, !Settings->HasField(Key), FString::Printf(TEXT("IK rig settings hold %s"), Key));
		}

		const TSharedPtr<FJsonObject>* Mesh = nullptr;
		Expect(Errors, Settings->TryGetObjectField(TEXT("PreviewSkeletalMesh"), Mesh) && IsText(*Mesh, TEXT("objectPath"), MeshPath), TEXT("IK rig preview mesh"));

		const TArray<TSharedPtr<FJsonObject>> Goals = Objects(Data, TEXT("goals"));
		Expect(Errors, Goals.Num() == 3 && IsText(Goals[0], TEXT("GoalName"), TEXT("Hand")) && IsText(Goals[0], TEXT("BoneName"), TEXT("hand_l")) && IsText(Goals[0], TEXT("PreviewMode"), TEXT("Absolute"))
			&& !Goals[0]->HasField(TEXT("CurrentTransform")) && !Goals[0]->HasField(TEXT("InitialTransform")), TEXT("IK rig goals"));

		TArray<FString> Excluded;
		Expect(Errors, Data->TryGetStringArrayField(TEXT("excludedBones"), Excluded) && Excluded == TArray<FString>({TEXT("upperarm_twist_01_l"), TEXT("thigh_twist_01_l")}), TEXT("IK rig excluded bones"));
		Expect(Errors, IsText(Data, TEXT("pelvisBone"), TEXT("pelvis")) && IsText(Data, TEXT("rootBone"), TEXT("root")), TEXT("IK rig root bones"));

		const TArray<TSharedPtr<FJsonObject>> Chains = Objects(Data, TEXT("chains"));
		Expect(Errors, Chains.Num() == 6 && IsText(Chains[2], TEXT("ChainName"), TEXT("LeftArm")) && IsText(Chains[2]->GetObjectField(TEXT("StartBone")), TEXT("BoneName"), TEXT("upperarm_l"))
			&& IsText(Chains[2]->GetObjectField(TEXT("EndBone")), TEXT("BoneName"), TEXT("hand_l")) && IsText(Chains[2], TEXT("IKGoalName"), TEXT("Hand"))
			&& IsText(Chains[0], TEXT("IKGoalName"), TEXT("None")), TEXT("IK rig chains"));
	}
}

void RocksExportSelfTest::RunIkRigExtraction(TArray<FString>& Errors)
{
	using namespace RocksExportIkRigTestPrivate;

	bool bInScope = false;
	Expect(Errors, RocksExchangeClassName(UIKRigDefinition::StaticClass(), bInScope) == TEXT("IKRigDefinition") && bInScope, TEXT("UIKRigDefinition is not in scope"));

	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, MeshPath);
	Expect(Errors, Mesh != nullptr, TEXT("cannot load the tutorial mesh"));
	if (Mesh == nullptr)
	{
		return;
	}

	UPackage* Package = CreatePackage(RigPackage);
	UIKRigDefinition* Empty = NewObject<UIKRigDefinition>(Package, TEXT("IK_Empty"), RF_Public);
	UIKRigDefinition* Rig = NewObject<UIKRigDefinition>(Package, TEXT("IK_Rig"), RF_Public);
	Expect(Errors, URocksExportGoldenLibrary::FillIkRig(*Rig, *Mesh), TEXT("cannot fill the IK rig"));

	FRocksAssetBody EmptyBody;
	FRocksAssetBody Body;
	FRocksAssetBody Again;
	FRocksIkRigExtractor::Extract(*Empty, EmptyBody);
	FRocksIkRigExtractor::Extract(*Rig, Body);
	FRocksIkRigExtractor::Extract(*Rig, Again);
	Expect(Errors, Body.Data == Again.Data && Body.Settings == Again.Settings, TEXT("IK rig extraction is not deterministic"));
	Expect(Errors, Body.Diagnostics.IsEmpty() && Body.References.Num() == 1 && Body.References[0].Path == MeshPath && !Body.References[0].bHard, TEXT("IK rig references"));

	const TSharedPtr<FJsonObject> EmptyData = Parse(EmptyBody.Data);
	const TSharedPtr<FJsonObject> Data = Parse(Body.Data);
	const TSharedPtr<FJsonObject> Settings = Parse(Body.Settings);
	const bool bParsed = EmptyData.IsValid() && Data.IsValid() && Settings.IsValid();
	Expect(Errors, bParsed, TEXT("IK rig JSON"));
	if (!bParsed)
	{
		return;
	}

	CheckRig(Settings, Data, Errors);
	CheckSolvers(Data, Errors);
	Expect(Errors, Objects(EmptyData, TEXT("goals")).IsEmpty() && Objects(EmptyData, TEXT("solvers")).IsEmpty() && Objects(EmptyData, TEXT("chains")).IsEmpty()
		&& IsText(EmptyData, TEXT("pelvisBone"), TEXT("None")) && IsText(EmptyData, TEXT("rootBone"), TEXT("None")), TEXT("empty IK rig"));
}
