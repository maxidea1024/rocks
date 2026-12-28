#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "LandscapeGrassType.h"
#include "Materials/MaterialInterface.h"
#include "RocksAssetBody.h"
#include "RocksExportClosure.h"
#include "RocksExportSelfTest.h"
#include "RocksGrassTypeExtractor.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

namespace RocksExportGrassTypeTestPrivate
{
	static const TCHAR* const MeshPath = TEXT("/Engine/BasicShapes/Cube.Cube");
	static const TCHAR* const MaterialPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");
	static const TCHAR* const TestPackage = TEXT("/Temp/RocksExportSelfTest/GT_Test");
	// 플랫폼별 값과 품질 수준별 값이 달라야 어느 것을 읽었는지 보인다.
	static constexpr float PlatformDensity = 250.0f;
	static constexpr float QualityDensity = 300.0f;
	static constexpr float EpicDensity = 500.0f;
	static constexpr int32 EpicLevel = 3;
	static constexpr int32 EndDistance = 3500;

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

	static bool HasHardReference(const FRocksAssetBody& Body, const FString& Path)
	{
		return Body.References.ContainsByPredicate([&Path](const FRocksPropertyDumper::FReference& Item) { return Item.Path == Path && Item.bHard; });
	}

	// 엔진 설정이 bQuality일 때 추출한 data.usesQualityLevels가 같은지다(설정은 되돌린다).
	static bool ReportsQualityLevels(ULandscapeGrassType& GrassType, bool bQuality)
	{
		TGuardValue<bool> Guard(GEngine->UseGrassVarityPerQualityLevels, bQuality);
		FRocksAssetBody Body;
		FRocksGrassTypeExtractor::Extract(GrassType, Body);
		const TSharedPtr<FJsonObject> Data = Parse(Body.Data);
		return Data.IsValid() && Data->HasTypedField<EJson::Boolean>(TEXT("usesQualityLevels")) && Data->GetBoolField(TEXT("usesQualityLevels")) == bQuality;
	}
}

void RocksExportSelfTest::RunGrassTypeExtraction(TArray<FString>& Errors)
{
	using namespace RocksExportGrassTypeTestPrivate;

	bool bInScope = false;
	Expect(Errors, RocksExchangeClassName(ULandscapeGrassType::StaticClass(), bInScope) == TEXT("LandscapeGrassType") && bInScope, TEXT("ULandscapeGrassType is not in scope"));
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, MeshPath);
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, MaterialPath);
	Expect(Errors, Mesh != nullptr && Material != nullptr && GEngine != nullptr, TEXT("cannot load the engine cube and its material"));
	if (Mesh == nullptr || Material == nullptr || GEngine == nullptr)
	{
		return;
	}

	ULandscapeGrassType* GrassType = NewObject<ULandscapeGrassType>(CreatePackage(TestPackage), TEXT("GT_Test"), RF_Public | RF_Standalone);
	FGrassVariety& Edited = GrassType->GrassVarieties.AddDefaulted_GetRef();
	Edited.GrassMesh = Mesh;
	Edited.OverrideMaterials = {nullptr, Material};
	Edited.GrassDensity.Default = PlatformDensity;
	Edited.GrassDensityQuality.Default = QualityDensity;
	Edited.GrassDensityQuality.PerQuality.Add(EpicLevel, EpicDensity);
	Edited.EndCullDistance.Default = EndDistance;
	Edited.Scaling = EGrassScaling::LockXY;
	Edited.ScaleZ = FFloatInterval(0.25f, 4.0f);
	GrassType->GrassVarieties.AddDefaulted();
	GrassType->bEnableDensityScaling = false;

	const FString Before = Dump(*GrassType);
	FRocksAssetBody Body;
	FRocksGrassTypeExtractor::Extract(*GrassType, Body);
	Expect(Errors, Dump(*GrassType) == Before, TEXT("grass type extraction changed the asset"));
	Expect(Errors, Body.Diagnostics.IsEmpty(), TEXT("grass type extraction reported a problem"));
	Expect(Errors, HasHardReference(Body, MeshPath) && HasHardReference(Body, MaterialPath), TEXT("grass type references"));
	Expect(Errors, ReportsQualityLevels(*GrassType, false) && ReportsQualityLevels(*GrassType, true), TEXT("grass type quality level setting"));

	const TSharedPtr<FJsonObject> Settings = Parse(Body.Settings);
	Expect(Errors, Settings.IsValid(), TEXT("grass type JSON"));
	const TArray<TSharedPtr<FJsonValue>>* Varieties = nullptr;
	if (Settings.IsValid())
	{
		Expect(Errors, Settings->HasTypedField<EJson::Boolean>(TEXT("bEnableDensityScaling")) && !Settings->GetBoolField(TEXT("bEnableDensityScaling")), TEXT("grass type density scaling"));
		Expect(Errors, !Settings->HasField(TEXT("GrassMesh")) && !Settings->HasField(TEXT("GrassMesh_DEPRECATED")), TEXT("deprecated grass type fields are written"));
		Settings->TryGetArrayField(TEXT("GrassVarieties"), Varieties);
	}

	const bool bTwo = Varieties != nullptr && Varieties->Num() == 2;
	Expect(Errors, bTwo, TEXT("grass variety count"));
	if (bTwo)
	{
		const TSharedPtr<FJsonObject> First = (*Varieties)[0]->AsObject();
		Expect(Errors, First->GetObjectField(TEXT("GrassMesh"))->GetStringField(TEXT("objectPath")) == MeshPath, TEXT("grass variety mesh"));
		const TArray<TSharedPtr<FJsonValue>>& Materials = First->GetArrayField(TEXT("OverrideMaterials"));
		Expect(Errors, Materials.Num() == 2 && Materials[0]->IsNull() && Materials[1]->AsObject()->GetStringField(TEXT("objectPath")) == MaterialPath, TEXT("grass variety materials"));
		Expect(Errors, First->GetObjectField(TEXT("GrassDensity"))->GetNumberField(TEXT("Default")) == PlatformDensity, TEXT("grass variety density"));
		const TSharedPtr<FJsonObject> Quality = First->GetObjectField(TEXT("GrassDensityQuality"));
		const TArray<TSharedPtr<FJsonValue>>& Levels = Quality->GetArrayField(TEXT("PerQuality"));
		Expect(Errors, Quality->GetNumberField(TEXT("Default")) == QualityDensity && Levels.Num() == 1 && Levels[0]->AsObject()->GetNumberField(TEXT("key")) == EpicLevel
			&& Levels[0]->AsObject()->GetNumberField(TEXT("value")) == EpicDensity, TEXT("grass variety quality density"));
		Expect(Errors, First->GetObjectField(TEXT("EndCullDistance"))->GetNumberField(TEXT("Default")) == EndDistance, TEXT("grass variety distance"));
		Expect(Errors, First->GetStringField(TEXT("Scaling")) == TEXT("LockXY") && First->GetObjectField(TEXT("ScaleZ"))->GetNumberField(TEXT("Max")) == 4.0, TEXT("grass variety scale"));
		Expect(Errors, (*Varieties)[1]->AsObject()->HasTypedField<EJson::Null>(TEXT("GrassMesh")), TEXT("grass variety without a mesh"));
	}

	GrassType->ClearFlags(RF_Public | RF_Standalone);
	GrassType->MarkAsGarbage();
}
