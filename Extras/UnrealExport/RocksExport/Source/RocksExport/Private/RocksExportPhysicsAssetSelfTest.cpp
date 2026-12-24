#include "Dom/JsonObject.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "RocksAssetBody.h"
#include "RocksExportClosure.h"
#include "RocksExportCommon.h"
#include "RocksExportGoldenLibrary.h"
#include "RocksExportSelfTest.h"
#include "RocksJsonWriter.h"
#include "RocksPhysicsAssetExtractor.h"
#include "RocksPropertyDumper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

namespace RocksExportPhysicsAssetTestPrivate
{
	// 원본 물리 에셋과 임시 사본의 패키지다(저장하지 않는다).
	static const TCHAR* const AssetPath = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP_PhysicsAsset.TutorialTPP_PhysicsAsset");
	static const TCHAR* const CopyPackage = TEXT("/Temp/RocksExportSelfTest/PA_Copy");
	static const TCHAR* const ProfileName = TEXT("Loose");
	// 저장되는 기본 값·편집기가 고른 프로필의 값·프로필 값이다(셋이 달라야 어느 것을 읽었는지 보인다).
	static constexpr float DefaultStiffness = 11.0f;
	static constexpr float CurrentStiffness = 22.0f;
	static constexpr float ProfileStiffness = 33.0f;
	static constexpr int32 MinBodies = 3;

	static void Expect(TArray<FString>& Errors, bool bCondition, const FString& What)
	{
		if (!bCondition)
		{
			Errors.Add(What);
		}
	}

	static FString ToText(const TArray<uint8>& Bytes)
	{
		const FUTF8ToTCHAR Converted(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num());
		return FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	}

	static TSharedPtr<FJsonObject> Parse(const TArray<uint8>& Bytes)
	{
		TSharedPtr<FJsonObject> Object;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ToText(Bytes)), Object) ? Object : nullptr;
	}

	static FString Dump(UObject& Object)
	{
		FRocksPropertyDumper Dumper(&Object);
		FRocksJsonWriter Writer(FRocksJsonWriter::EStyle::Compact);
		Dumper.DumpObject(&Object, Writer);
		return ToText(Writer.Finish());
	}

	static TArray<FIntPoint> Pairs(const TSharedPtr<FJsonObject>& Data)
	{
		TArray<FIntPoint> Result;
		for (const TSharedPtr<FJsonValue>& Item : Data->GetArrayField(TEXT("collisionDisabledPairs")))
		{
			const TArray<TSharedPtr<FJsonValue>>& Pair = Item->AsArray();
			Result.Add(Pair.Num() == 2 ? FIntPoint(int32(Pair[0]->AsNumber()), int32(Pair[1]->AsNumber())) : FIntPoint(INDEX_NONE, INDEX_NONE));
		}

		return Result;
	}

	static float ConeStiffness(const TSharedPtr<FJsonObject>& Profile)
	{
		return float(Profile->GetObjectField(TEXT("ConeLimit"))->GetNumberField(TEXT("Stiffness")));
	}
}

void RocksExportSelfTest::RunPhysicsAssetExtraction(TArray<FString>& Errors)
{
	using namespace RocksExportPhysicsAssetTestPrivate;

	bool bInScope = false;
	Expect(Errors, RocksExchangeClassName(UPhysicsAsset::StaticClass(), bInScope) == TEXT("PhysicsAsset") && bInScope, TEXT("UPhysicsAsset is not in scope"));
	const UPhysicsAsset* Original = LoadObject<UPhysicsAsset>(nullptr, AssetPath);
	const bool bUsable = Original != nullptr && Original->SkeletalBodySetups.Num() >= MinBodies && !Original->ConstraintSetup.IsEmpty();
	Expect(Errors, bUsable, TEXT("cannot use the tutorial physics asset"));
	if (!bUsable)
	{
		return;
	}

	UPhysicsAsset* Asset = DuplicateObject<UPhysicsAsset>(Original, CreatePackage(CopyPackage), TEXT("PA_Copy"));
	Asset->SetFlags(RF_Public | RF_Standalone);
	const int32 Last = Asset->SkeletalBodySetups.Num() - 1;
	Asset->CollisionDisableTable.Empty();
	Expect(Errors, URocksExportGoldenLibrary::DisablePhysicsCollision(Asset, Last, 1) && URocksExportGoldenLibrary::DisablePhysicsCollision(Asset, 2, 0)
		&& URocksExportGoldenLibrary::DisablePhysicsCollision(Asset, 0, 1), TEXT("cannot disable collision"));
	TArray<FIntPoint> ExpectedPairs = {FIntPoint(0, 1), FIntPoint(0, 2)};
	ExpectedPairs.Add(FIntPoint(1, Last));

	UPhysicsConstraintTemplate* Constraint = Asset->ConstraintSetup[0];
	const FString DefaultText = FString::Printf(TEXT("(ConeLimit=(Stiffness=%f))"), DefaultStiffness);
	const FString CurrentText = FString::Printf(TEXT("(ProfileInstance=(ConeLimit=(Stiffness=%f)))"), CurrentStiffness);
	const FString ProfileText = FString::Printf(TEXT("((ProfileName=\"%s\",ProfileProperties=(ConeLimit=(Stiffness=%f))))"), ProfileName, ProfileStiffness);
	Expect(Errors, URocksExportGoldenLibrary::SetPropertyText(Constraint, TEXT("DefaultProfile"), DefaultText)
		&& URocksExportGoldenLibrary::SetPropertyText(Constraint, TEXT("DefaultInstance"), CurrentText)
		&& URocksExportGoldenLibrary::SetPropertyText(Constraint, TEXT("ProfileHandles"), ProfileText), TEXT("cannot set the constraint profiles"));

	const FString Before = Dump(*Asset);
	FRocksAssetBody Body;
	FRocksPhysicsAssetExtractor::Extract(*Asset, Body);
	Expect(Errors, Dump(*Asset) == Before, TEXT("physics asset extraction changed the asset"));
	Expect(Errors, Body.Diagnostics.IsEmpty(), TEXT("physics asset extraction reported a problem"));
	const TSharedPtr<FJsonObject> Settings = Parse(Body.Settings);
	const TSharedPtr<FJsonObject> Data = Parse(Body.Data);
	Expect(Errors, Settings.IsValid() && Data.IsValid(), TEXT("physics asset JSON"));
	if (!Settings.IsValid() || !Data.IsValid())
	{
		return;
	}

	const TArray<TSharedPtr<FJsonValue>>& Bodies = Settings->GetArrayField(TEXT("SkeletalBodySetups"));
	Expect(Errors, Bodies.Num() == Asset->SkeletalBodySetups.Num(), TEXT("physics asset body count"));
	for (int32 Index = 0; Index < FMath::Min(Bodies.Num(), Asset->SkeletalBodySetups.Num()); ++Index)
	{
		const TSharedPtr<FJsonObject> Properties = Bodies[Index]->AsObject()->GetObjectField(TEXT("properties"));
		Expect(Errors, Properties->GetStringField(TEXT("BoneName")) == Asset->SkeletalBodySetups[Index]->BoneName.ToString()
			&& Properties->HasTypedField<EJson::Object>(TEXT("AggGeom")) && Properties->HasTypedField<EJson::Object>(TEXT("DefaultInstance")), TEXT("physics asset body"));
	}

	const TArray<TSharedPtr<FJsonValue>>& Constraints = Settings->GetArrayField(TEXT("ConstraintSetup"));
	const TArray<TSharedPtr<FJsonValue>>& Defaults = Data->GetArrayField(TEXT("constraintDefaults"));
	Expect(Errors, Constraints.Num() == Asset->ConstraintSetup.Num() && Defaults.Num() == Constraints.Num(), TEXT("physics asset constraint count"));
	if (!Constraints.IsEmpty() && !Defaults.IsEmpty())
	{
		const TSharedPtr<FJsonObject> Properties = Constraints[0]->AsObject()->GetObjectField(TEXT("properties"));
		const TSharedPtr<FJsonObject> Instance = Properties->GetObjectField(TEXT("DefaultInstance"));
		Expect(Errors, Instance->GetStringField(TEXT("ConstraintBone1")) == Constraint->DefaultInstance.ConstraintBone1.ToString()
			&& Instance->HasTypedField<EJson::Object>(TEXT("Pos1")) && Instance->HasTypedField<EJson::Object>(TEXT("SecAxis2")), TEXT("physics asset constraint frame"));
		Expect(Errors, !Instance->HasField(TEXT("ProfileInstance")), TEXT("the edited constraint profile is written"));
		Expect(Errors, ConeStiffness(Defaults[0]->AsObject()) == DefaultStiffness, TEXT("constraint default profile"));
		const TArray<TSharedPtr<FJsonValue>>& Handles = Properties->GetArrayField(TEXT("ProfileHandles"));
		Expect(Errors, Handles.Num() == 1 && Handles[0]->AsObject()->GetStringField(TEXT("ProfileName")) == ProfileName
			&& ConeStiffness(Handles[0]->AsObject()->GetObjectField(TEXT("ProfileProperties"))) == ProfileStiffness, TEXT("constraint named profile"));
	}

	Expect(Errors, Pairs(Data) == ExpectedPairs, TEXT("disabled collision pairs"));

	// body를 가리키지 않는 쌍과 같은 번호 쌍은 버리고 알린다. 나머지는 그대로다.
	Asset->CollisionDisableTable.Add(FRigidBodyIndexPair(0, Last + 1), false);
	Asset->CollisionDisableTable.Add(FRigidBodyIndexPair(1, 1), false);
	FRocksAssetBody Dropped;
	FRocksPhysicsAssetExtractor::Extract(*Asset, Dropped);
	const TSharedPtr<FJsonObject> DroppedData = Parse(Dropped.Data);
	Expect(Errors, DroppedData.IsValid() && Pairs(DroppedData) == ExpectedPairs && Dropped.Diagnostics.Num() == 1
		&& Dropped.Diagnostics[0].Code == TEXT("CollisionPairDropped") && Dropped.Diagnostics[0].Severity == RocksExport::SeverityWarning, TEXT("unusable collision pairs"));

	Asset->ClearFlags(RF_Public | RF_Standalone);
	Asset->MarkAsGarbage();
}
