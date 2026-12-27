#include "Engine/SkeletalMesh.h"
#include "RetargetEditor/IKRetargeterController.h"
#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetProfile.h"
#include "Rig/IKRigDefinition.h"
#include "RocksAssetBody.h"
#include "RocksExportClosure.h"
#include "RocksExportGoldenLibrary.h"
#include "RocksExportSelfTest.h"
#include "RocksExportSelfTestJson.h"
#include "RocksIkRetargeterExtractor.h"
#include "RocksReflectedMember.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/Package.h"

namespace RocksExportIkRetargeterTestPrivate
{
	using namespace RocksExportSelfTestJson;

	// 사람 모양 엔진 메시다. 에셋은 임시 패키지에 만들고 저장하지 않는다.
	static const TCHAR* const MeshPath = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP");
	static const TCHAR* const PackageRoot = TEXT("/Temp/RocksExportSelfTest/");

	template <class T>
	static T* MakeAsset(const TCHAR* Name)
	{
		return NewObject<T>(CreatePackage(*(FString(PackageRoot) + Name)), Name, RF_Public);
	}

	// Key의 글자가 Value인 항목이다. 없으면 null이다.
	static TSharedPtr<FJsonObject> Find(const TArray<TSharedPtr<FJsonObject>>& Items, const TCHAR* Key, const TCHAR* Value)
	{
		const TSharedPtr<FJsonObject>* Found = Items.FindByPredicate([Key, Value](const TSharedPtr<FJsonObject>& Item) { return IsText(Item, Key, Value); });
		return Found != nullptr ? *Found : nullptr;
	}

	static TSharedPtr<FJsonObject> FindOp(const TSharedPtr<FJsonObject>& Data, const TCHAR* Name)
	{
		for (const TSharedPtr<FJsonObject>& Op : Objects(Data, TEXT("ops")))
		{
			if (IsText(Op->GetObjectField(TEXT("properties")), TEXT("Name"), Name))
			{
				return Op;
			}
		}

		return nullptr;
	}

	static TSharedPtr<FJsonObject> OpSettings(const TSharedPtr<FJsonObject>& Data, const TCHAR* Name)
	{
		const TSharedPtr<FJsonObject> Op = FindOp(Data, Name);
		return Op.IsValid() ? Op->GetObjectField(TEXT("properties"))->GetObjectField(TEXT("Settings")) : MakeShared<FJsonObject>();
	}

	static void CheckPoses(const TSharedPtr<FJsonObject>& Data, TArray<FString>& Errors)
	{
		const TArray<TSharedPtr<FJsonObject>> Sources = Objects(Data, TEXT("sourcePoses"));
		const TArray<TSharedPtr<FJsonObject>> Targets = Objects(Data, TEXT("targetPoses"));
		const TSharedPtr<FJsonObject> Bent = Find(Sources, TEXT("name"), TEXT("Bent"));
		Expect(Errors, Sources.Num() == 2 && Targets.Num() == 2 && Bent.IsValid() && Find(Targets, TEXT("name"), TEXT("Lean")).IsValid(), TEXT("retargeter poses"));
		if (Bent.IsValid())
		{
			// 이름 차례다.
			const TArray<TSharedPtr<FJsonObject>> Bones = Objects(Bent, TEXT("bones"));
			Expect(Errors, IsNumber(Bent->GetObjectField(TEXT("RootTranslationOffset")), TEXT("Z"), -1.0) && Bones.Num() == 2 && IsText(Bones[0], TEXT("name"), TEXT("calf_l"))
				&& IsText(Bones[1], TEXT("name"), TEXT("upperarm_l")) && !IsNumber(Bones[1]->GetObjectField(TEXT("rotation")), TEXT("W"), 1.0), TEXT("retargeter pose bones"));
		}

		Expect(Errors, IsText(Data, TEXT("sourcePose"), TEXT("Default Pose")) && IsText(Data, TEXT("targetPose"), TEXT("Default Pose")), TEXT("retargeter current poses"));
	}

	static void CheckOps(const TSharedPtr<FJsonObject>& Data, TArray<FString>& Errors)
	{
		const TArray<TSharedPtr<FJsonObject>> Ops = Objects(Data, TEXT("ops"));
		Expect(Errors, Ops.Num() == 21, TEXT("retargeter op count"));
		TSet<FString> Types;
		int32 Children = 0;
		for (const TSharedPtr<FJsonObject>& Op : Ops)
		{
			Types.Add(Op->GetStringField(TEXT("type")));
			Children += IsText(Op->GetObjectField(TEXT("properties")), TEXT("ParentOpName"), TEXT("IK")) ? 1 : 0;
		}

		Expect(Errors, Types.Num() == Ops.Num() && Children == 8, TEXT("retargeter op types and parents"));

		const TSharedPtr<FJsonObject> Ik = FindOp(Data, TEXT("IK"));
		const TArray<TSharedPtr<FJsonObject>> Goals = Ik.IsValid() ? Objects(Ik, TEXT("goals")) : TArray<TSharedPtr<FJsonObject>>();
		Expect(Errors, Ik.IsValid() && IsText(Ik, TEXT("type"), TEXT("/Script/IKRig.IKRetargetRunIKRigOp")) && Goals.Num() == 2 && IsText(Goals[1], TEXT("chain"), TEXT("LeftLeg"))
			&& IsNumber(Goals[1], TEXT("PositionAlpha"), 0.8) && IsNumber(Goals[1], TEXT("RotationAlpha"), 1.0), TEXT("retargeter IK goals"));

		const TSharedPtr<FJsonObject> Fk = OpSettings(Data, TEXT("FK"));
		const TSharedPtr<FJsonObject> Arm = Find(Objects(Fk, TEXT("ChainsToRetarget")), TEXT("TargetChainName"), TEXT("LeftArm"));
		const TSharedPtr<FJsonObject>* Mapping = nullptr;
		Expect(Errors, Arm.IsValid() && IsText(Arm, TEXT("RotationMode"), TEXT("OneToOne")) && Fk->TryGetObjectField(TEXT("ChainMapping"), Mapping) && Objects(*Mapping, TEXT("ChainMap")).Num() == 6
			&& IsText(Objects(*Mapping, TEXT("ChainMap"))[0], TEXT("SourceChainName"), *Objects(*Mapping, TEXT("ChainMap"))[0]->GetStringField(TEXT("TargetChainName"))), TEXT("retargeter FK op"));

		const TSharedPtr<FJsonObject> Pelvis = OpSettings(Data, TEXT("Pelvis"));
		Expect(Errors, IsNumber(Pelvis, TEXT("RotationAlpha"), 0.75) && IsNumber(Pelvis, TEXT("LODThreshold"), 2.0) && IsFlag(Pelvis, TEXT("bEnabled"), true)
			&& !Pelvis->HasField(TEXT("OwningOpName")) && !Pelvis->HasField(TEXT("RotationOffset_DEPRECATED")), TEXT("retargeter pelvis op"));

		const TSharedPtr<FJsonObject> Floor = Find(Objects(OpSettings(Data, TEXT("Floor")), TEXT("ChainsToAffect")), TEXT("TargetChainName"), TEXT("LeftLeg"));
		Expect(Errors, Floor.IsValid() && IsFlag(Floor, TEXT("bUseToes"), true) && Objects(Floor->GetObjectField(TEXT("Toes")), TEXT("AllToes")).Num() == 1, TEXT("retargeter floor op"));
	}

	static void CheckProfiles(const TSharedPtr<FJsonObject>& Data, TArray<FString>& Errors)
	{
		const TArray<TSharedPtr<FJsonObject>> Profiles = Objects(Data, TEXT("profiles"));
		Expect(Errors, Profiles.Num() == 2 && IsText(Data, TEXT("currentProfile"), TEXT("Stiff")), TEXT("retargeter profile count"));
		if (Profiles.Num() == 2)
		{
			const TArray<TSharedPtr<FJsonObject>> Every = Objects(Profiles[0], TEXT("ops"));
			const TArray<TSharedPtr<FJsonObject>> Few = Objects(Profiles[1], TEXT("ops"));
			const TSharedPtr<FJsonObject> Pelvis = Find(Every, TEXT("op"), TEXT("Pelvis"));
			Expect(Errors, IsText(Profiles[0], TEXT("name"), TEXT("Crouch")) && Every.Num() == 21 && Pelvis.IsValid()
				&& IsNumber(Pelvis->GetObjectField(TEXT("settings"))->GetObjectField(TEXT("TranslationOffsetGlobal")), TEXT("Z"), -20.0), TEXT("retargeter full profile"));
			Expect(Errors, Few.Num() == 1 && Objects(Few[0]->GetObjectField(TEXT("settings"))->GetObjectField(TEXT("ChainMapping")), TEXT("ChainMap")).Num() == 6 && IsText(Few[0], TEXT("op"), TEXT("None")) && IsText(Few[0], TEXT("type"), TEXT("/Script/IKRig.IKRetargetFKChainsOpSettings"))
				&& IsFlag(Profiles[1], TEXT("bApplyTargetRetargetPose"), true) && IsText(Profiles[1], TEXT("TargetRetargetPoseName"), TEXT("Lean")), TEXT("retargeter typed profile"));
		}
	}

	static void CheckOverrides(const TSharedPtr<FJsonObject>& Data, TArray<FString>& Errors)
	{
		const TArray<TSharedPtr<FJsonObject>> Sets = Objects(Data, TEXT("overrideSets"));
		Expect(Errors, Sets.Num() == 2, TEXT("retargeter override set count"));
		if (Sets.Num() != 2)
		{
			return;
		}

		const TArray<TSharedPtr<FJsonObject>> Ops = Objects(Sets[0], TEXT("ops"));
		Expect(Errors, IsText(Sets[0], TEXT("Name"), TEXT("Armed")) && IsFlag(Sets[0], TEXT("bActiveByDefault"), true) && IsText(Sets[1], TEXT("ParentName"), TEXT("Armed")) && Ops.Num() == 3, TEXT("retargeter override sets"));
		if (Ops.Num() != 3)
		{
			return;
		}

		const TArray<TSharedPtr<FJsonObject>> Pelvis = Objects(Ops[0], TEXT("changes"));
		const TArray<TSharedPtr<FJsonObject>> Chains = Objects(Ops[1], TEXT("changes"));
		Expect(Errors, Pelvis.Num() == 3 && IsNumber(Pelvis[0], TEXT("value"), 1.0) && IsText(Pelvis[0], TEXT("variable"), TEXT("Armor")) && IsText(Pelvis[0], TEXT("curve"), TEXT("None"))
			&& IsNumber(Pelvis[1]->GetObjectField(TEXT("value")), TEXT("X"), 0.0) && IsNumber(Pelvis[2]->GetObjectField(TEXT("value")), TEXT("Yaw"), 0.0), TEXT("retargeter pelvis overrides"));
		const TArray<TSharedPtr<FJsonObject>> Path = Chains.Num() == 1 ? Objects(Chains[0], TEXT("path")) : TArray<TSharedPtr<FJsonObject>>();
		Expect(Errors, Path.Num() == 2 && IsText(Path[0], TEXT("name"), TEXT("ChainsToRetarget")) && Path[0]->HasField(TEXT("index")) && IsText(Path[1], TEXT("name"), TEXT("RotationAlpha"))
			&& !Path[1]->HasField(TEXT("index")) && IsText(Chains[0], TEXT("curve"), TEXT("ArmCurve")) && IsNumber(Chains[0], TEXT("value"), 0.5), TEXT("retargeter chain override"));

		const TArray<TSharedPtr<FJsonObject>> Variables = Objects(Data, TEXT("variables"));
		Expect(Errors, Variables.Num() == 3 && IsText(Variables[0], TEXT("type"), TEXT("Float")) && IsText(Variables[0], TEXT("struct"), TEXT("")) && IsNumber(Variables[0], TEXT("value"), 0.25)
			&& IsText(Variables[1], TEXT("type"), TEXT("Struct")) && IsText(Variables[1], TEXT("struct"), TEXT("/Script/CoreUObject.Vector"))
			&& IsNumber(Variables[2]->GetObjectField(TEXT("value")), TEXT("Yaw"), 90.0), TEXT("retargeter variables"));
	}

	// 5.6 전의 프로필이 가진 칸은 op의 설정에 합쳐진다. 프로필에 항목이 없던 op은 에셋의 설정에 합친다.
	static void CheckDeprecated(UIKRetargeter& Retargeter, TArray<FString>& Errors)
	{
		FRetargetProfile Old;
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Old.bApplyRootSettings = true;
		Old.RootSettings.RotationAlpha = 0.125f;
		Old.bApplyChainSettings = true;
		FTargetChainSettings Arm;
		Arm.FK.RotationAlpha = 0.375f;
		Old.ChainSettings.Add(TEXT("LeftArm"), Arm);
		// 켜지 않은 칸은 쓰지 않는다.
		Old.GlobalSettings.WarpForwards = 3.0;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		TMap<FName, FRetargetProfile>& Profiles = RocksReflectedMember<TMap<FName, FRetargetProfile>>(Retargeter, TEXT("Profiles"));
		Profiles.Add(TEXT("Old"), MoveTemp(Old));

		FRocksAssetBody Body;
		FRocksIkRetargeterExtractor::Extract(Retargeter, Body);
		Profiles.Remove(TEXT("Old"));
		const TSharedPtr<FJsonObject> Data = Parse(Body.Data);
		const TSharedPtr<FJsonObject> Profile = Data.IsValid() ? Find(Objects(Data, TEXT("profiles")), TEXT("name"), TEXT("Old")) : nullptr;
		const TArray<TSharedPtr<FJsonObject>> Ops = Profile.IsValid() ? Objects(Profile, TEXT("ops")) : TArray<TSharedPtr<FJsonObject>>();
		const TSharedPtr<FJsonObject> Pelvis = Find(Ops, TEXT("op"), TEXT("Pelvis"));
		const TSharedPtr<FJsonObject> Fk = Find(Ops, TEXT("op"), TEXT("FK"));
		const TSharedPtr<FJsonObject> Row = Fk.IsValid() ? Find(Objects(Fk->GetObjectField(TEXT("settings")), TEXT("ChainsToRetarget")), TEXT("TargetChainName"), TEXT("LeftArm")) : nullptr;
		Expect(Errors, Ops.Num() == 5 && Pelvis.IsValid() && IsNumber(Pelvis->GetObjectField(TEXT("settings")), TEXT("RotationAlpha"), 0.125) && Row.IsValid() && IsNumber(Row, TEXT("RotationAlpha"), 0.375)
			&& IsFlag(Profile, TEXT("bApplyTargetRetargetPose"), false) && IsText(Profile, TEXT("TargetRetargetPoseName"), TEXT("None")), TEXT("deprecated retargeter profile"));
	}

	// 읽을 수 없는 바꿈은 값 없이, 객체 변수는 종류만 쓴다. 가리키는 에셋은 의존에 들지 않는다.
	static void CheckBroken(UIKRetargeter& Retargeter, USkeletalMesh& Mesh, int32 ReferenceCount, TArray<FString>& Errors)
	{
		const UIKRetargeterController* Controller = UIKRetargeterController::GetController(&Retargeter);
		const FName Aim(TEXT("Aim"));
		const FName Chains(TEXT("FK"));
		Controller->AddPropertyOverrideToOp(Aim, Chains, TEXT("NoSuchSetting"));
		Controller->AddPropertyOverrideToOp(Aim, Chains, TEXT("LODThreshold"));
		Controller->FindOpOverrides(Aim, Chains)->FindPropertyOverride(TEXT("LODThreshold"))->GetValueStringEditable() = TEXT("?");
		FInstancedPropertyBag& Bag = Retargeter.GetVariables().Bag;
		Bag.AddProperty(TEXT("Shape"), EPropertyBagPropertyType::Object, UObject::StaticClass());
		Bag.SetValueObject(TEXT("Shape"), &Mesh);

		FRocksAssetBody Body;
		FRocksIkRetargeterExtractor::Extract(Retargeter, Body);
		const TSharedPtr<FJsonObject> Data = Parse(Body.Data);
		Expect(Errors, Data.IsValid(), TEXT("broken retargeter JSON"));
		if (!Data.IsValid())
		{
			return;
		}

		const TArray<TSharedPtr<FJsonObject>> Sets = Objects(Data, TEXT("overrideSets"));
		const TSharedPtr<FJsonObject> Op = Sets.Num() == 2 ? Find(Objects(Sets[1], TEXT("ops")), TEXT("op"), TEXT("FK")) : nullptr;
		const TArray<TSharedPtr<FJsonObject>> Changes = Op.IsValid() ? Objects(Op, TEXT("changes")) : TArray<TSharedPtr<FJsonObject>>();
		Expect(Errors, Changes.Num() == 3 && Changes[0]->HasField(TEXT("value")) && !Changes[1]->HasField(TEXT("value")) && !Changes[2]->HasField(TEXT("value")), TEXT("broken retargeter overrides"));
		const TSharedPtr<FJsonObject> Shape = Find(Objects(Data, TEXT("variables")), TEXT("name"), TEXT("Shape"));
		Expect(Errors, Shape.IsValid() && IsText(Shape, TEXT("type"), TEXT("Object")) && !Shape->HasField(TEXT("value")) && Body.References.Num() == ReferenceCount, TEXT("retargeter object variable"));
	}
}

void RocksExportSelfTest::RunIkRetargeterExtraction(TArray<FString>& Errors)
{
	using namespace RocksExportIkRetargeterTestPrivate;

	bool bInScope = false;
	Expect(Errors, RocksExchangeClassName(UIKRetargeter::StaticClass(), bInScope) == TEXT("IKRetargeter") && bInScope, TEXT("UIKRetargeter is not in scope"));

	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, MeshPath);
	Expect(Errors, Mesh != nullptr, TEXT("cannot load the tutorial mesh"));
	if (Mesh == nullptr)
	{
		return;
	}

	UIKRigDefinition* Source = MakeAsset<UIKRigDefinition>(TEXT("IK_RetargetSource"));
	UIKRigDefinition* Target = MakeAsset<UIKRigDefinition>(TEXT("IK_RetargetTarget"));
	UIKRetargeter* Empty = MakeAsset<UIKRetargeter>(TEXT("RTG_Empty"));
	UIKRetargeter* Retargeter = MakeAsset<UIKRetargeter>(TEXT("RTG_Full"));
	Expect(Errors, URocksExportGoldenLibrary::FillIkRig(*Source, *Mesh) && URocksExportGoldenLibrary::FillIkRig(*Target, *Mesh), TEXT("cannot fill the retargeter rigs"));
	Expect(Errors, URocksExportGoldenLibrary::FillRetargeter(*Retargeter, *Source, *Target), TEXT("cannot fill the retargeter"));

	FRocksAssetBody EmptyBody;
	FRocksAssetBody Body;
	FRocksAssetBody Again;
	FRocksIkRetargeterExtractor::Extract(*Empty, EmptyBody);
	FRocksIkRetargeterExtractor::Extract(*Retargeter, Body);
	FRocksIkRetargeterExtractor::Extract(*Retargeter, Again);
	Expect(Errors, Body.Data == Again.Data && Body.Settings == Again.Settings, TEXT("retargeter extraction is not deterministic"));

	// 메시는 soft, rig 둘은 hard다.
	int32 HardCount = 0;
	for (const FRocksPropertyDumper::FReference& Reference : Body.References)
	{
		HardCount += Reference.bHard ? 1 : 0;
	}

	Expect(Errors, Body.References.Num() == 3 && HardCount == 2 && EmptyBody.References.IsEmpty(), TEXT("retargeter references"));

	const TSharedPtr<FJsonObject> EmptyData = Parse(EmptyBody.Data);
	const TSharedPtr<FJsonObject> Data = Parse(Body.Data);
	const TSharedPtr<FJsonObject> Settings = Parse(Body.Settings);
	const bool bParsed = EmptyData.IsValid() && Data.IsValid() && Settings.IsValid();
	Expect(Errors, bParsed, TEXT("retargeter JSON"));
	if (!bParsed)
	{
		return;
	}

	for (const TCHAR* Key : {TEXT("RetargetOps"), TEXT("Profiles"), TEXT("OverrideSets"), TEXT("Variables"), TEXT("SourceRetargetPoses"), TEXT("Controller"), TEXT("ChainSettings")})
	{
		Expect(Errors, !Settings->HasField(Key), FString::Printf(TEXT("retargeter settings hold %s"), Key));
	}

	Expect(Errors, Settings->HasField(TEXT("SourceIKRigAsset")) && Settings->HasField(TEXT("TargetPreviewMesh")), TEXT("retargeter settings"));
	Expect(Errors, Objects(EmptyData, TEXT("ops")).IsEmpty() && Objects(EmptyData, TEXT("profiles")).IsEmpty() && Objects(EmptyData, TEXT("variables")).IsEmpty(), TEXT("empty retargeter"));
	CheckPoses(Data, Errors);
	CheckOps(Data, Errors);
	CheckProfiles(Data, Errors);
	CheckOverrides(Data, Errors);
	CheckDeprecated(*Retargeter, Errors);
	CheckBroken(*Retargeter, *Mesh, Body.References.Num(), Errors);
}
