#include "RocksExportGoldenLibrary.h"

#include "ClothingAsset.h"
#include "ClothingAssetFactoryInterface.h"
#include "ClothingSystemEditorInterfaceModule.h"
#include "Engine/SkeletalMesh.h"
#include "Modules/ModuleManager.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "PointWeightMap.h"
#include "RocksExportCommon.h"
#include "SkeletalMeshClothingSystemUtilities.h"

UClothingAssetBase* URocksExportGoldenLibrary::CreateClothFromSection(USkeletalMesh* Mesh, int32 LodIndex, int32 SectionIndex, const FString& Name)
{
	FClothingSystemEditorInterfaceModule& Module = FModuleManager::LoadModuleChecked<FClothingSystemEditorInterfaceModule>("ClothingSystemEditorInterface");
	UClothingAssetFactoryBase* Factory = Module.GetClothingAssetFactory();
	if (Mesh == nullptr || Factory == nullptr)
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot create clothing '%s': no mesh or no clothing factory"), *Name);
		return nullptr;
	}

	FSkeletalMeshClothBuildParams Params;
	Params.AssetName = Name;
	Params.LodIndex = LodIndex;
	Params.SourceSection = SectionIndex;
	Params.bRemoveFromMesh = false;
	UClothingAssetBase* Cloth = Factory->CreateFromSkeletalMesh(Mesh, Params);
	if (Cloth == nullptr)
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot create clothing '%s' from LOD %d section %d of %s"), *Name, LodIndex, SectionIndex, *Mesh->GetPathName());
		return nullptr;
	}

	Mesh->AddClothingAsset(Cloth);
	FString Problem;
	if (!FSkeletalMeshClothingSystemUtilities::AssignClothingToSection(Mesh, Cloth, LodIndex, SectionIndex, 0, &Problem))
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot bind clothing '%s': %s"), *Name, *Problem);
		return nullptr;
	}

	Mesh->MarkPackageDirty();
	return Cloth;
}

bool URocksExportGoldenLibrary::PaintClothMaxDistance(UClothingAssetBase* Cloth, FName MapName, float MaxDistance)
{
	UClothingAssetCommon* Common = Cast<UClothingAssetCommon>(Cloth);
	if (Common == nullptr)
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot paint clothing: not a common clothing asset"));
		return false;
	}

	Common->Modify();
	for (FClothLODDataCommon& Lod : Common->LodData)
	{
		const TArray<FVector3f>& Vertices = Lod.PhysicalMeshData.Vertices;
		float Top = -MAX_flt;
		float Bottom = MAX_flt;
		for (const FVector3f& Vertex : Vertices)
		{
			Top = FMath::Max(Top, Vertex.Z);
			Bottom = FMath::Min(Bottom, Vertex.Z);
		}

		FPointWeightMap Map(Vertices.Num());
		Map.Name = MapName;
		Map.CurrentTarget = uint8(EWeightMapTargetCommon::MaxDistance);
		Map.bEnabled = true;
		for (int32 Index = 0; Top > Bottom && Index < Vertices.Num(); ++Index)
		{
			Map.Values[Index] = MaxDistance * (Top - Vertices[Index].Z) / (Top - Bottom);
		}

		Lod.PointWeightMaps = {MoveTemp(Map)};
	}

	Common->ApplyParameterMasks(true);
	Common->MarkPackageDirty();
	return true;
}

bool URocksExportGoldenLibrary::SetPropertyText(UObject* Object, FName Property, const FString& Value)
{
	FProperty* Found = Object != nullptr ? Object->GetClass()->FindPropertyByName(Property) : nullptr;
	if (Found == nullptr)
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot set '%s' of %s: no such property"), *Property.ToString(), *GetPathNameSafe(Object));
		return false;
	}

	Object->Modify();
	const TCHAR* End = Found->ImportText_InContainer(*Value, Object, Object, PPF_None);
	if (End == nullptr || *End != TEXT('\0'))
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot set '%s' of %s: bad value '%s'"), *Property.ToString(), *GetPathNameSafe(Object), *Value);
		return false;
	}

	Object->MarkPackageDirty();
	return true;
}

TArray<UObject*> URocksExportGoldenLibrary::GetPhysicsBodies(UPhysicsAsset* Asset)
{
	TArray<UObject*> Bodies;
	if (Asset == nullptr)
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot list physics bodies: no physics asset"));
		return Bodies;
	}

	for (USkeletalBodySetup* Body : Asset->SkeletalBodySetups)
	{
		Bodies.Add(Body);
	}

	return Bodies;
}

TArray<UObject*> URocksExportGoldenLibrary::GetPhysicsConstraints(UPhysicsAsset* Asset)
{
	TArray<UObject*> Constraints;
	if (Asset == nullptr)
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot list physics constraints: no physics asset"));
		return Constraints;
	}

	for (UPhysicsConstraintTemplate* Constraint : Asset->ConstraintSetup)
	{
		Constraints.Add(Constraint);
	}

	return Constraints;
}

bool URocksExportGoldenLibrary::DisablePhysicsCollision(UPhysicsAsset* Asset, int32 First, int32 Second)
{
	if (Asset == nullptr || First == Second || !Asset->SkeletalBodySetups.IsValidIndex(First) || !Asset->SkeletalBodySetups.IsValidIndex(Second))
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot disable collision between bodies %d and %d of %s"), First, Second, *GetPathNameSafe(Asset));
		return false;
	}

	Asset->Modify();
	Asset->DisableCollision(First, Second);
	Asset->MarkPackageDirty();
	return true;
}
