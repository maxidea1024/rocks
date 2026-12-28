#include "Dom/JsonObject.h"
#include "Engine/SkeletalMeshLODSettings.h"
#include "RocksAssetBody.h"
#include "RocksExportClosure.h"
#include "RocksExportGoldenLibrary.h"
#include "RocksExportSelfTest.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "RocksSkeletalMeshLodSettingsExtractor.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

namespace RocksExportLodSettingsTestPrivate
{
	// 저장하지 않는 임시 에셋이다.
	static const TCHAR* const AssetPackage = TEXT("/Temp/RocksExportSelfTest/LS_Shared");
	static const TCHAR* const ClipPath = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Walk_Fwd.Tutorial_Walk_Fwd");
	// LOD 둘이다. LOD 1은 클립의 pose를 굽고 본 하나를 남긴다. 숫자는 float로 정확한 값이다.
	static const TCHAR* const GroupsFormat = TEXT("((ScreenSize=(Default=1.0)),(ScreenSize=(Default=0.375),LODHysteresis=0.0625,BoneFilterActionOption=Keep,")
		TEXT("BoneList=((bExcludeSelf=True,BoneName=\"hand_l\")),SectionsToPrioritize=(3),BakePose=\"%s\",ReductionSettings=(NumOfTrianglesPercentage=0.125)))");
	static constexpr double LodScreenSize = 0.375;
	static constexpr double LodHysteresis = 0.0625;
	static constexpr double LodTriangles = 0.125;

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

	static FString Dump(UObject& Object)
	{
		FRocksPropertyDumper Dumper(&Object);
		FRocksJsonWriter Writer(FRocksJsonWriter::EStyle::Compact);
		Dumper.DumpObject(&Object, Writer);
		return ToText(Writer.Finish());
	}

	static void CheckLod(TArray<FString>& Errors, const TSharedPtr<FJsonObject>& Lod)
	{
		Expect(Errors, Lod->GetObjectField(TEXT("ScreenSize"))->GetNumberField(TEXT("Default")) == LodScreenSize
			&& Lod->GetNumberField(TEXT("LODHysteresis")) == LodHysteresis
			&& Lod->GetObjectField(TEXT("ReductionSettings"))->GetNumberField(TEXT("NumOfTrianglesPercentage")) == LodTriangles, TEXT("LOD settings values"));
		Expect(Errors, Lod->GetStringField(TEXT("BoneFilterActionOption")) == TEXT("Keep"), TEXT("LOD settings bone filter"));
		const TArray<TSharedPtr<FJsonValue>>& Bones = Lod->GetArrayField(TEXT("BoneList"));
		Expect(Errors, Bones.Num() == 1 && Bones[0]->AsObject()->GetStringField(TEXT("BoneName")) == TEXT("hand_l")
			&& Bones[0]->AsObject()->GetBoolField(TEXT("bExcludeSelf")), TEXT("LOD settings bones"));
		const TArray<TSharedPtr<FJsonValue>>& Sections = Lod->GetArrayField(TEXT("SectionsToPrioritize"));
		Expect(Errors, Sections.Num() == 1 && Sections[0]->AsNumber() == 3.0, TEXT("LOD settings sections"));
		const TSharedPtr<FJsonObject>* Pose = nullptr;
		Expect(Errors, Lod->TryGetObjectField(TEXT("BakePose"), Pose) && (*Pose)->GetStringField(TEXT("objectPath")) == ClipPath, TEXT("LOD settings bake pose"));
	}
}

void RocksExportSelfTest::RunSkeletalMeshLodSettingsExtraction(TArray<FString>& Errors)
{
	using namespace RocksExportLodSettingsTestPrivate;

	bool bInScope = false;
	Expect(Errors, RocksExchangeClassName(USkeletalMeshLODSettings::StaticClass(), bInScope) == TEXT("SkeletalMeshLODSettings") && bInScope,
		TEXT("USkeletalMeshLODSettings is not in scope"));

	USkeletalMeshLODSettings* Asset = NewObject<USkeletalMeshLODSettings>(CreatePackage(AssetPackage), TEXT("LS_Shared"), RF_Public | RF_Standalone);
	const bool bMade = URocksExportGoldenLibrary::SetPropertyText(Asset, TEXT("LODGroups"), FString::Printf(GroupsFormat, ClipPath))
		&& URocksExportGoldenLibrary::SetPropertyText(Asset, TEXT("MinLod"), TEXT("(Default=1)"));
	Expect(Errors, bMade && Asset->GetNumberOfSettings() == 2 && Asset->GetSettingsForLODLevel(1).BakePose != nullptr, TEXT("cannot fill the LOD settings asset"));

	const FString Before = Dump(*Asset);
	FRocksAssetBody Body;
	FRocksSkeletalMeshLodSettingsExtractor::Extract(*Asset, Body);
	FRocksAssetBody Again;
	FRocksSkeletalMeshLodSettingsExtractor::Extract(*Asset, Again);
	Expect(Errors, Dump(*Asset) == Before, TEXT("LOD settings extraction changed the asset"));
	Expect(Errors, Body.Settings == Again.Settings && Body.Data == Again.Data, TEXT("LOD settings extraction is not deterministic"));
	Expect(Errors, Body.Diagnostics.IsEmpty(), TEXT("LOD settings extraction reported a problem"));
	Expect(Errors, Body.References.Num() == 1, TEXT("LOD settings references"));

	TSharedPtr<FJsonObject> Settings;
	const bool bParsed = FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ToText(Body.Settings)), Settings) && Settings.IsValid();
	Expect(Errors, bParsed, TEXT("LOD settings JSON"));
	if (bParsed)
	{
		Expect(Errors, Settings->GetObjectField(TEXT("MinLod"))->GetNumberField(TEXT("Default")) == 1.0, TEXT("LOD settings minimum LOD"));
		const TArray<TSharedPtr<FJsonValue>>& Lods = Settings->GetArrayField(TEXT("LODGroups"));
		Expect(Errors, Lods.Num() == 2, TEXT("LOD settings count"));
		if (Lods.Num() == 2)
		{
			CheckLod(Errors, Lods[1]->AsObject());
		}
	}

	Asset->ClearFlags(RF_Public | RF_Standalone);
	Asset->MarkAsGarbage();
}
