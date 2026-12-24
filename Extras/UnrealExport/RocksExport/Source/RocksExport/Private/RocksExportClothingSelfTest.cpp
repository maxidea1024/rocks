#include "ClothingAsset.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "MeshDescription.h"
#include "Misc/Paths.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "RocksAssetBody.h"
#include "RocksBundleWriter.h"
#include "RocksExportCommon.h"
#include "RocksExportGoldenLibrary.h"
#include "RocksExportSelfTest.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "RocksSkeletalMeshExtractor.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SkeletalMeshAttributes.h"
#include "UObject/Package.h"

namespace RocksExportClothingTestPrivate
{
	// 천을 붙일 원본(본 68개 튜토리얼 스킨 메시)과 임시 사본의 패키지다(저장하지 않는다).
	static const TCHAR* const MeshPath = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP");
	static const TCHAR* const CopyPackage = TEXT("/Temp/RocksExportSelfTest/SK_Cloth");
	static constexpr float PaintedDistance = 25.0f;
	static constexpr int32 MaxCloths = 2;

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

	// 덤프한 FGuid({A, B, C, D} — int32)가 Guid인가다.
	static bool SameGuid(const TSharedPtr<FJsonObject>& Json, const FGuid& Guid)
	{
		return int32(Json->GetNumberField(TEXT("A"))) == int32(Guid.A) && int32(Json->GetNumberField(TEXT("B"))) == int32(Guid.B)
			&& int32(Json->GetNumberField(TEXT("C"))) == int32(Guid.C) && int32(Json->GetNumberField(TEXT("D"))) == int32(Guid.D);
	}

	static bool HasDiagnostic(const FRocksAssetBody& Body, const TCHAR* Code, const TCHAR* Severity)
	{
		return Body.Diagnostics.ContainsByPredicate([&](const FRocksExportDiagnostic& Item) { return Item.Code == Code && Item.Severity == Severity; });
	}

	// 메시를 추출해 본문을 만든다. 묶음은 쓰지 않는다(Bundle이 소멸하며 staging을 지운다).
	static bool Extract(USkeletalMesh& Mesh, FRocksAssetBody& Body, FString& Error)
	{
		FRocksBundleWriter Bundle;
		return Bundle.Begin(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("RocksExportSelfTest/Clothing.rxbundle")), Error)
			&& FRocksSkeletalMeshExtractor::Extract(Mesh, Bundle, Body, Error);
	}

	static TArray<TSharedPtr<FJsonValue>> LodBindings(const FRocksAssetBody& Body, int32 Lod)
	{
		const TSharedPtr<FJsonObject> Data = Parse(Body.Data);
		return Data.IsValid() ? Data->GetArrayField(TEXT("lods"))[Lod]->AsObject()->GetArrayField(TEXT("clothBindings")) : TArray<TSharedPtr<FJsonValue>>();
	}

	// 원본 LOD 0의 묶음(또는 baked면 섹션) Section의 삼각형 수다. 추출이 쓴 번호를 메시에서 따로 센다.
	static int32 CountTriangles(USkeletalMesh& Mesh, bool bBaked, int32 Section)
	{
		if (bBaked)
		{
			const TArray<FSkelMeshSection>& Sections = Mesh.GetImportedModel()->LODModels[0].Sections;
			return Sections.IsValidIndex(Section) ? int32(Sections[Section].NumTriangles) : INDEX_NONE;
		}

		FMeshDescription Source;
		if (!Mesh.CloneMeshDescription(0, Source))
		{
			return INDEX_NONE;
		}

		int32 Rank = 0;
		for (const FPolygonGroupID Group : Source.PolygonGroups().GetElementIDs())
		{
			if (Rank++ == Section)
			{
				return Source.GetNumPolygonGroupTriangles(Group);
			}
		}

		return INDEX_NONE;
	}
}

void RocksExportSelfTest::RunClothingExtraction(TArray<FString>& Errors)
{
	using namespace RocksExportClothingTestPrivate;

	const USkeletalMesh* Original = LoadObject<USkeletalMesh>(nullptr, MeshPath);
	Expect(Errors, Original != nullptr, TEXT("cannot load the tutorial skeletal mesh"));
	if (Original == nullptr)
	{
		return;
	}

	USkeletalMesh* Mesh = DuplicateObject<USkeletalMesh>(Original, CreatePackage(CopyPackage), TEXT("SK_Cloth"));
	Mesh->SetFlags(RF_Public | RF_Standalone);
	const FSkeletalMeshModel* Model = Mesh->GetImportedModel();
	const int32 ClothCount = FMath::Min(MaxCloths, Model->LODModels[0].Sections.Num());
	// 천이 없는 메시의 바인딩은 빈 배열이다.
	{
		FRocksAssetBody Body;
		FString Error;
		Expect(Errors, Extract(*Mesh, Body, Error) && LodBindings(Body, 0).IsEmpty(), FString::Printf(TEXT("mesh without clothing: %s"), *Error));
	}

	// 섹션을 거꾸로 붙여 천 배열 순서와 섹션 순서를 다르게 한다(바인딩은 섹션 오름차순이어야 한다).
	TArray<UClothingAssetCommon*> Cloths;
	TArray<int32> Triangles;
	for (int32 Index = 0; Index < ClothCount; ++Index)
	{
		const int32 Section = ClothCount - 1 - Index;
		Triangles.Add(int32(Model->LODModels[0].Sections[Section].NumTriangles));
		UClothingAssetCommon* Cloth = Cast<UClothingAssetCommon>(URocksExportGoldenLibrary::CreateClothFromSection(Mesh, 0, Section, FString::Printf(TEXT("Cloth%d"), Index)));
		Expect(Errors, Cloth != nullptr && URocksExportGoldenLibrary::PaintClothMaxDistance(Cloth, TEXT("Drop"), PaintedDistance), TEXT("cannot create clothing"));
		if (Cloth == nullptr)
		{
			return;
		}

		Cloths.Add(Cloth);
	}

	// UE는 메시 설명을 처음 읽을 때 SourceModels 캐시를 채운다(설정 변경이 아니다). 앞 추출이 이미 읽었다.
	const FString Before = Dump(*Mesh);
	FRocksAssetBody Body;
	FString Error;
	Expect(Errors, Extract(*Mesh, Body, Error), FString::Printf(TEXT("clothing extraction: %s"), *Error));
	Expect(Errors, Dump(*Mesh) == Before, TEXT("clothing extraction changed the asset"));
	const TSharedPtr<FJsonObject> Settings = Parse(Body.Settings);
	const TSharedPtr<FJsonObject> Data = Parse(Body.Data);
	Expect(Errors, Settings.IsValid() && Data.IsValid(), TEXT("clothing JSON"));
	if (!Settings.IsValid() || !Data.IsValid())
	{
		return;
	}

	// 천 본문(20.1절 1번): 수, 설정 둘, 시뮬레이션 메시 정점 수, 칠한 map, GUID.
	const TArray<TSharedPtr<FJsonValue>>& Assets = Settings->GetArrayField(TEXT("MeshClothingAssets"));
	Expect(Errors, Assets.Num() == Cloths.Num(), FString::Printf(TEXT("%d clothing assets, expected %d"), Assets.Num(), Cloths.Num()));
	for (int32 Index = 0; Index < FMath::Min(Assets.Num(), Cloths.Num()); ++Index)
	{
		const TSharedPtr<FJsonObject> Properties = Assets[Index]->AsObject()->GetObjectField(TEXT("properties"));
		TSet<FString> Keys;
		for (const TSharedPtr<FJsonValue>& Config : Properties->GetArrayField(TEXT("ClothConfigs")))
		{
			Keys.Add(Config->AsObject()->GetStringField(TEXT("key")));
		}

		Expect(Errors, Keys.Contains(TEXT("ChaosClothConfig")) && Keys.Contains(TEXT("ChaosClothSharedSimConfig")), TEXT("clothing configs"));
		const TSharedPtr<FJsonObject> Lod = Properties->GetArrayField(TEXT("LodData"))[0]->AsObject();
		const FClothLODDataCommon& Expected = Cloths[Index]->LodData[0];
		Expect(Errors, Lod->GetObjectField(TEXT("PhysicalMeshData"))->GetArrayField(TEXT("Vertices")).Num() == Expected.PhysicalMeshData.Vertices.Num(), TEXT("simulation mesh vertices"));
		const TArray<TSharedPtr<FJsonValue>>& Maps = Lod->GetArrayField(TEXT("PointWeightMaps"));
		Expect(Errors, Maps.Num() == 1 && Maps[0]->AsObject()->GetArrayField(TEXT("Values")).Num() == Expected.PhysicalMeshData.Vertices.Num()
			&& Maps[0]->AsObject()->GetStringField(TEXT("Name")) == TEXT("Drop"), TEXT("painted weight map"));
		Expect(Errors, SameGuid(Properties->GetObjectField(TEXT("AssetGuid")), Cloths[Index]->GetAssetGuid()), TEXT("clothing guid"));
	}

	// 바인딩(20.1절 2·3번): 섹션 오름차순, GUID가 그 섹션에서 만든 천, 번호가 가리키는 묶음의 삼각형 수가 천 원본 섹션과 같다.
	const bool bBaked = Data->GetArrayField(TEXT("lods"))[0]->AsObject()->HasTypedField<EJson::Object>(TEXT("baked"));
	const TArray<TSharedPtr<FJsonValue>> Bindings = LodBindings(Body, 0);
	Expect(Errors, Bindings.Num() == Cloths.Num(), FString::Printf(TEXT("%d clothing bindings, expected %d"), Bindings.Num(), Cloths.Num()));
	int32 Last = INDEX_NONE;
	for (const TSharedPtr<FJsonValue>& Item : Bindings)
	{
		const TSharedPtr<FJsonObject> Binding = Item->AsObject();
		const int32 Section = int32(Binding->GetNumberField(TEXT("section")));
		const int32 Cloth = Cloths.IndexOfByPredicate([&Binding](const UClothingAssetCommon* Asset) { return SameGuid(Binding->GetObjectField(TEXT("assetGuid")), Asset->GetAssetGuid()); });
		Expect(Errors, Section > Last && Cloth != INDEX_NONE && int32(Binding->GetNumberField(TEXT("assetLod"))) == 0, TEXT("clothing binding"));
		Expect(Errors, Cloth != INDEX_NONE && CountTriangles(*Mesh, bBaked, Section) == Triangles[Cloth],
			FString::Printf(TEXT("clothing binding section %d has %d triangles, expected %d"), Section, CountTriangles(*Mesh, bBaked, Section), Cloth != INDEX_NONE ? Triangles[Cloth] : 0));
		Last = Section;
	}

	// 메시에 없는 천을 가리키는 바인딩은 버리고 알린다.
	FSkeletalMeshLODModel& LodModel = Mesh->GetImportedModel()->LODModels[0];
	FSkelMeshSourceSectionUserData& First = LodModel.UserSectionsData.FindChecked(LodModel.Sections[0].OriginalDataSectionIndex);
	const FGuid Saved = First.ClothingData.AssetGuid;
	First.ClothingData.AssetGuid = FGuid(1, 2, 3, 4);
	{
		FRocksAssetBody Dropped;
		Expect(Errors, Extract(*Mesh, Dropped, Error) && LodBindings(Dropped, 0).Num() == Cloths.Num() - 1
			&& HasDiagnostic(Dropped, TEXT("ClothBindingDropped"), RocksExport::SeverityWarning), TEXT("binding to missing clothing"));
	}

	First.ClothingData.AssetGuid = Saved;
	// 같은 슬롯의 빈 묶음은 섹션이 되지 않으므로 바인딩에 영향이 없고, 머티리얼 번호를 함께 쓰는 섹션은 갈 곳이 정해지지 않는다.
	if (!bBaked)
	{
		FMeshDescription* Source = Mesh->GetMeshDescription(0);
		Expect(Errors, Source != nullptr, TEXT("cannot open the mesh description"));
		if (Source != nullptr)
		{
			FSkeletalMeshAttributes Attributes(*Source);
			const TPolygonGroupAttributesRef<FName> Slots = Attributes.GetPolygonGroupMaterialSlotNames();
			const FName Slot = Slots[Source->PolygonGroups().GetFirstValidID()];
			Slots[Source->CreatePolygonGroup()] = Slot;
			Mesh->CommitMeshDescription(0);
			FRocksAssetBody WithEmpty;
			Expect(Errors, Extract(*Mesh, WithEmpty, Error) && LodBindings(WithEmpty, 0).Num() == Cloths.Num()
				&& !HasDiagnostic(WithEmpty, TEXT("ClothSectionUnmapped"), RocksExport::SeverityError), TEXT("empty polygon group"));
		}

		if (LodModel.Sections.Num() > 1)
		{
			const uint16 Material = LodModel.Sections[1].MaterialIndex;
			LodModel.Sections[1].MaterialIndex = LodModel.Sections[0].MaterialIndex;
			FRocksAssetBody Shared;
			Expect(Errors, Extract(*Mesh, Shared, Error) && LodBindings(Shared, 0).Num() == FMath::Max(Cloths.Num() - 2, 0)
				&& HasDiagnostic(Shared, TEXT("ClothSectionUnmapped"), RocksExport::SeverityError), TEXT("sections that share a material"));
			LodModel.Sections[1].MaterialIndex = Material;
		}
	}

	// 어느 묶음에도 대응하지 않는 섹션은 error다(원본 기록일 때).
	if (!bBaked)
	{
		LodModel.Sections[0].MaterialIndex = MAX_uint16;
		FRocksAssetBody Unmapped;
		Expect(Errors, Extract(*Mesh, Unmapped, Error) && LodBindings(Unmapped, 0).Num() == Cloths.Num() - 1
			&& HasDiagnostic(Unmapped, TEXT("ClothSectionUnmapped"), RocksExport::SeverityError), TEXT("binding without a polygon group"));
	}

	Mesh->ClearFlags(RF_Public | RF_Standalone);
	Mesh->MarkAsGarbage();
}
