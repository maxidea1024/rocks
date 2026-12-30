#include "RocksSkeletalMeshExtractor.h"

#include "Animation/AnimCurveMetadata.h"
#include "Animation/MorphTarget.h"
#include "ClothingAsset.h"
#include "Engine/SkeletalMesh.h"
#include "MeshDescription.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "RocksAssetBody.h"
#include "RocksExportCommon.h"
#include "RocksJsonWriter.h"
#include "RocksMeshDescriptionWriter.h"
#include "RocksPropertyDumper.h"
#include "RocksSkeletonExtractor.h"
#include "SkeletalMeshAttributes.h"

namespace RocksSkeletalMeshExtractorPrivate
{
	// 섹션 번호가 가리키는 LOD 기록이다(20.1절 3번 — Rocks가 그 LOD를 빌드하는 기록).
	enum class ELodRecord : uint8
	{
		None,
		Source,
		Baked,
	};

	// 원본 다각형 묶음 하나다. Index는 기록의 묶음 번호(Compact 뒤 번호 = 앞 번호 순위), Id는 메시 설명의 원래 묶음 번호다.
	// 빈 묶음(Triangles 0)은 번호는 차지하지만 UE 섹션이 되지 않는다.
	struct FSourceGroup
	{
		int32 Index = 0;
		int32 Id = 0;
		int32 Triangles = 0;
		FName Slot;
	};

	// 원본 다각형 묶음 목록이다. Compact 전의 메시 설명을 준다(UE 빌드는 원래 번호를 쓴다).
	static TArray<FSourceGroup> SourceGroups(const FMeshDescription& Source)
	{
		const FSkeletalMeshConstAttributes Attributes(Source);
		const TPolygonGroupAttributesConstRef<FName> Slots = Attributes.GetPolygonGroupMaterialSlotNames();
		TArray<FSourceGroup> Groups;
		for (const FPolygonGroupID Group : Source.PolygonGroups().GetElementIDs())
		{
			Groups.Add({Groups.Num(), Group.GetValue(), Source.GetNumPolygonGroupTriangles(Group), Slots.IsValid() ? Slots[Group] : FName(NAME_None)});
		}

		return Groups;
	}

	// 묶음마다 UE 빌드가 섹션에 주는 머티리얼 번호다. UE FLODUtilities::AdjustImportDataFaceMaterialIndex
	// (LODUtilities.cpp)와 같은 규칙이다: LOD 0이고 슬롯이나 묶음이 둘 이상이면 이름으로 메시 슬롯 번호를 찾고, 그 밖의
	// LOD는 묶음 번호 그대로다(메시 슬롯은 LODMaterialMap이 따로 고른다).
	static TArray<int32> GroupMaterialIndices(const USkeletalMesh& Mesh, int32 Lod, const TArray<FSourceGroup>& Groups)
	{
		TArray<int32> Identity;
		for (const FSourceGroup& Group : Groups)
		{
			Identity.Add(Group.Id);
		}

		const TArray<FSkeletalMaterial>& Materials = Mesh.GetMaterials();
		if (Lod != 0 || (Materials.Num() <= 1 && Groups.Num() <= 1))
		{
			return Identity;
		}

		TArray<int32> Remap;
		bool bFound = false;
		for (const FSourceGroup& Group : Groups)
		{
			const int32 Slot = Materials.IndexOfByPredicate([&Group](const FSkeletalMaterial& Material) { return Material.ImportedMaterialSlotName == Group.Slot; });
			bFound |= Slot != INDEX_NONE;
			// UE는 슬롯을 하나도 찾기 전에 슬롯 없는 묶음을 만나면 번호를 바꾸지 않는다.
			if (!bFound)
			{
				return Identity;
			}

			Remap.Add(Slot != INDEX_NONE ? Slot : Group.Index);
		}

		TArray<int32> Result;
		for (const FSourceGroup& Group : Groups)
		{
			// UE는 면의 원래 번호로 표를 읽고, 표 밖 번호의 면이 있으면 아무것도 바꾸지 않는다(빈 묶음에는 면이 없다).
			if (!Remap.IsValidIndex(Group.Id) && Group.Triangles > 0)
			{
				return Identity;
			}

			Result.Add(Remap.IsValidIndex(Group.Id) ? Remap[Group.Id] : Group.Id);
		}

		return Result;
	}

	// 섹션 바인딩 하나다(data.lods[i].clothBindings 원소).
	struct FClothBinding
	{
		int32 Section = 0;
		FGuid AssetGuid;
		int32 AssetLod = 0;
	};

	// 천 바인딩(20.1절 2·3번)을 모은다. 정본은 UserSectionsData(원본 섹션 번호가 키)이고 지금 LOD 모델에 있는 부모
	// 섹션만 본다 — 재임포트·축소로 없어진 섹션의 옛 값과 본 수 때문에 나뉜 자식 섹션은 UE도 천을 그리지 않는다.
	static TArray<FClothBinding> CollectClothBindings(const USkeletalMesh& Mesh, int32 Lod, ELodRecord Kind, const TArray<FSourceGroup>& Groups, FRocksAssetBody& Body)
	{
		TArray<FClothBinding> Bindings;
		const FSkeletalMeshModel* Model = Mesh.GetImportedModel();
		if (Kind == ELodRecord::None || Model == nullptr || !Model->LODModels.IsValidIndex(Lod))
		{
			return Bindings;
		}

		const FSkeletalMeshLODModel& LodModel = Model->LODModels[Lod];
		const TArray<int32> GroupMaterials = Kind == ELodRecord::Source ? GroupMaterialIndices(Mesh, Lod, Groups) : TArray<int32>();
		for (int32 Index = 0; Index < LodModel.Sections.Num(); ++Index)
		{
			const FSkelMeshSection& Section = LodModel.Sections[Index];
			const FSkelMeshSourceSectionUserData* UserData = LodModel.UserSectionsData.Find(Section.OriginalDataSectionIndex);
			if (Section.ChunkedParentSectionIndex != INDEX_NONE || UserData == nullptr || !UserData->HasClothingData())
			{
				continue;
			}

			// UE가 그리지 않는 바인딩: 메시에 없는 천, 천의 LodMap과 어긋난 LOD. 버리고 알린다.
			const FClothingSectionData& Clothing = UserData->ClothingData;
			const UClothingAssetCommon* Cloth = Cast<UClothingAssetCommon>(Mesh.GetClothingAsset(Clothing.AssetGuid));
			if (Cloth == nullptr || !Cloth->LodMap.IsValidIndex(Lod) || Cloth->LodMap[Lod] != Clothing.AssetLodIndex || !Cloth->LodData.IsValidIndex(Clothing.AssetLodIndex))
			{
				Body.Diagnostics.Add({TEXT("ClothBindingDropped"), RocksExport::SeverityWarning,
					FString::Printf(TEXT("LOD %d section %d refers to clothing data that this mesh does not have at that LOD"), Lod, Index)});
				continue;
			}

			int32 Target = Index;
			if (Kind == ELodRecord::Source)
			{
				Target = INDEX_NONE;
				int32 Matches = 0;
				for (int32 Group = 0; Group < Groups.Num(); ++Group)
				{
					if (Groups[Group].Triangles > 0 && GroupMaterials[Group] == Section.MaterialIndex)
					{
						Target = Groups[Group].Index;
						++Matches;
					}
				}

				// 같은 머티리얼의 묶음이 여럿이거나 없음, 같은 머티리얼의 섹션이 둘 이상: 천이 놓일 곳이 정해지지 않는다.
				// 뒤의 것은 UE가 로드 때 슬롯 수를 넘는 번호를 고친 LOD에서 생긴다(ValidateAllLodMaterialIndexes).
				const bool bShared = LodModel.Sections.ContainsByPredicate([&Section](const FSkelMeshSection& Other) {
					return &Other != &Section && Other.ChunkedParentSectionIndex == INDEX_NONE && Other.MaterialIndex == Section.MaterialIndex;
				});
				if (Matches != 1 || bShared)
				{
					Body.Diagnostics.Add({TEXT("ClothSectionUnmapped"), RocksExport::SeverityError,
						FString::Printf(TEXT("LOD %d section %d has clothing but its material %d matches %d polygon groups%s"), Lod, Index, Section.MaterialIndex, Matches,
							bShared ? TEXT(" (another section uses the same material)") : TEXT(""))});
					continue;
				}
			}

			Bindings.Add({Target, Clothing.AssetGuid, Clothing.AssetLodIndex});
		}

		Bindings.Sort([](const FClothBinding& Left, const FClothBinding& Right) { return Left.Section < Right.Section; });
		return Bindings;
	}

	static void WriteClothBindings(const TArray<FClothBinding>& Bindings, FRocksJsonWriter& Writer)
	{
		Writer.BeginArray();
		for (const FClothBinding& Binding : Bindings)
		{
			Writer.BeginObject();
			Writer.Key(TEXT("section"));
			Writer.Int(Binding.Section);
			// 천 덤프의 AssetGuid와 같은 모양이다(FGuid 칸은 int32 — 상위 비트가 켜지면 음수).
			Writer.Key(TEXT("assetGuid"));
			Writer.BeginObject();
			Writer.Key(TEXT("A"));
			Writer.Int(int32(Binding.AssetGuid.A));
			Writer.Key(TEXT("B"));
			Writer.Int(int32(Binding.AssetGuid.B));
			Writer.Key(TEXT("C"));
			Writer.Int(int32(Binding.AssetGuid.C));
			Writer.Key(TEXT("D"));
			Writer.Int(int32(Binding.AssetGuid.D));
			Writer.EndObject();
			Writer.Key(TEXT("assetLod"));
			Writer.Int(Binding.AssetLod);
			Writer.EndObject();
		}

		Writer.EndArray();
	}

	// 생성 LOD의 LOD 모델(6.2절 baked)을 쓴다. 없으면 진단과 null이고 bOutWritten이 거짓이다.
	static bool WriteBaked(USkeletalMesh& Mesh, int32 Lod, FRocksBundleWriter& Bundle, FRocksJsonWriter& Writer, FRocksAssetBody& Body, bool& bOutWritten, FString& OutError)
	{
		bOutWritten = false;
		const FSkeletalMeshModel* Model = Mesh.GetImportedModel();
		if (Model == nullptr || !Model->LODModels.IsValidIndex(Lod))
		{
			Body.Diagnostics.Add({TEXT("BakedUnavailable"), RocksExport::SeverityWarning, FString::Printf(TEXT("LOD %d is generated but has no LOD model"), Lod)});
			Writer.Null();
			return true;
		}

		const FSkeletalMeshLODModel& LodModel = Model->LODModels[Lod];
		const TArray<FSkeletalMaterial>& Materials = Mesh.GetMaterials();
		TArray<FName> SlotNames;
		for (const FSkelMeshSection& Section : LodModel.Sections)
		{
			SlotNames.Add(Materials.IsValidIndex(Section.MaterialIndex) ? Materials[Section.MaterialIndex].ImportedMaterialSlotName : FName(NAME_None));
		}

		TArray<const UMorphTarget*> Morphs;
		for (const TObjectPtr<UMorphTarget>& Morph : Mesh.GetMorphTargets())
		{
			Morphs.Add(Morph.Get());
		}

		Morphs.Sort([](const UMorphTarget& Left, const UMorphTarget& Right) { return FRocksJsonWriter::CompareUtf8(Left.GetName(), Right.GetName()) < 0; });
		FRocksMeshSourceRecord Record;
		FString Problem;
		if (!FRocksMeshDescriptionWriter::FromSkeletalLodModel(LodModel, SlotNames, Morphs, Lod, Record, Body.Diagnostics, Problem))
		{
			Body.Diagnostics.Add({TEXT("BakedUnavailable"), RocksExport::SeverityWarning, FString::Printf(TEXT("LOD %d: %s"), Lod, *Problem)});
			Writer.Null();
			return true;
		}

		bOutWritten = true;
		return FRocksMeshDescriptionWriter::Write(Record, Bundle, Writer, OutError);
	}

	static bool WriteLod(USkeletalMesh& Mesh, int32 Lod, FRocksBundleWriter& Bundle, FRocksJsonWriter& Writer, FRocksAssetBody& Body, FString& OutError)
	{
		const bool bHasSource = Mesh.HasMeshDescription(Lod);
		Writer.BeginObject();
		Writer.Key(TEXT("hasSource"));
		Writer.Bool(bHasSource);
		Writer.Key(TEXT("source"));
		FMeshDescription Source;
		TArray<FSourceGroup> Groups;
		ELodRecord Kind = ELodRecord::None;
		if (bHasSource && Mesh.CloneMeshDescription(Lod, Source))
		{
			Groups = SourceGroups(Source);
			FRocksMeshDescriptionWriter::Compact(Source);
			FRocksMeshSourceRecord Record;
			FString Problem;
			if (!FRocksMeshDescriptionWriter::FromMeshDescription(Source, Record, Body.Diagnostics, Problem))
			{
				Body.Diagnostics.Add({TEXT("MeshSourceUnavailable"), RocksExport::SeverityError, FString::Printf(TEXT("LOD %d source: %s"), Lod, *Problem)});
				Writer.Null();
			}
			else if (!FRocksMeshDescriptionWriter::Write(Record, Bundle, Writer, OutError))
			{
				return false;
			}
			else
			{
				Kind = ELodRecord::Source;
			}
		}
		else
		{
			// 원본이 있다는데 사본을 얻지 못하면 error다(5.4절 6번과 같은 규칙 — 6.3절 9번).
			if (bHasSource)
			{
				Body.Diagnostics.Add({TEXT("MeshSourceUnavailable"), RocksExport::SeverityError,
					FString::Printf(TEXT("LOD %d source: the mesh description could not be read"), Lod)});
			}

			Writer.Null();
		}

		// UE가 만든 LOD다: 원본이 없거나(SkeletalMesh.h GetMeshDescription이 nullptr) 원본에 축소를 적용한다
		// (inline reduction — SkeletalMesh.cpp IsReductionActive). 그때 렌더 기준은 LOD 모델이므로 baked로 쓴다(6.3절 10번).
		const bool bGenerated = !bHasSource || Mesh.IsReductionActive(Lod);
		Writer.Key(TEXT("generated"));
		Writer.Bool(bGenerated);
		Writer.Key(TEXT("baked"));
		bool bBaked = false;
		if (!bGenerated)
		{
			Writer.Null();
		}
		else if (!WriteBaked(Mesh, Lod, Bundle, Writer, Body, bBaked, OutError))
		{
			return false;
		}

		// Rocks는 baked가 있으면 그것을(IsSkeletalMeshLodGenerated), 없으면 source를 빌드하므로 섹션 번호도 그 기록의 묶음 번호다.
		Kind = bBaked ? ELodRecord::Baked : Kind;
		Writer.Key(TEXT("clothBindings"));
		WriteClothBindings(CollectClothBindings(Mesh, Lod, Kind, Groups, Body), Writer);
		Writer.EndObject();
		return true;
	}
}

bool FRocksSkeletalMeshExtractor::Extract(USkeletalMesh& Mesh, FRocksBundleWriter& Bundle, FRocksAssetBody& OutBody, FString& OutError)
{
	FRocksJsonWriter Data(FRocksJsonWriter::EStyle::Pretty, 1);
	Data.BeginObject();
	Data.Key(TEXT("bones"));
	FRocksSkeletonExtractor::WriteBones(Mesh.GetRefSkeleton(), nullptr, Data);
	Data.Key(TEXT("lods"));
	Data.BeginArray();
	for (int32 Lod = 0; Lod < Mesh.GetLODNum(); ++Lod)
	{
		if (!RocksSkeletalMeshExtractorPrivate::WriteLod(Mesh, Lod, Bundle, Data, OutBody, OutError))
		{
			OutError = FString::Printf(TEXT("%s: %s"), *Mesh.GetPathName(), *OutError);
			return false;
		}
	}

	Data.EndArray();

	// 머티리얼 슬롯: USkeletalMesh::Materials는 transient UPROPERTY(에셋 Serialize가 따로 저장)라 settings 덤프에 들지
	// 않으므로 FSkeletalMaterial마다 구조체 덤프로 따로 쓴다(6.3절 13번 — 정적 메시 BodySetup과 같은 방식).
	FRocksPropertyDumper MaterialsDumper(&Mesh);
	Data.Key(TEXT("materials"));
	Data.BeginArray();
	for (const FSkeletalMaterial& Material : Mesh.GetMaterials())
	{
		MaterialsDumper.DumpStruct(FSkeletalMaterial::StaticStruct(), &Material, Data);
	}

	Data.EndArray();
	Data.Key(TEXT("curves"));
	FRocksSkeletonExtractor::WriteCurves(Mesh.GetAssetUserData<UAnimCurveMetaData>(), Data);
	Data.EndObject();
	OutBody.Data = Data.FinishFragment();

	// settings는 LOD를 읽은 뒤 덤프한다. UE는 메시 설명을 처음 읽을 때 SourceModels의 캐시(삼각형·정점 수, bounds,
	// 가중치 프로필·morph 이름 등)를 채우므로, 먼저 덤프하면 같은 에셋이 이미 읽혔는지에 따라 bytes가 달라진다(6.3절).
	FRocksPropertyDumper Dumper(&Mesh);
	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	Dumper.DumpObject(&Mesh, Settings);
	OutBody.Settings = Settings.FinishFragment();
	OutBody.References = Dumper.GetReferences();
	// 같은 경로는 의존을 합칠 때 하나가 된다(Hard 우선 — RocksExporter MergeReferences).
	OutBody.References.Append(MaterialsDumper.GetReferences());
	return true;
}
