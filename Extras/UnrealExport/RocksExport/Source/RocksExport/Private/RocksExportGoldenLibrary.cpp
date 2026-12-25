#include "RocksExportGoldenLibrary.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendProfile.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ClothingAsset.h"
#include "ClothingAssetFactoryInterface.h"
#include "ClothingSystemEditorInterfaceModule.h"
#include "Curves/CurveFloat.h"
#include "Engine/SkeletalMesh.h"
#include "Modules/ModuleManager.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "PointWeightMap.h"
#include "RocksExportCommon.h"
#include "SkeletalMeshClothingSystemUtilities.h"

namespace RocksExportGoldenPrivate
{
	static FAnimSegment MakeSegment(UAnimSequence& Clip, float StartPosition, float EndTime, float PlayRate, int32 LoopCount)
	{
		FAnimSegment Segment;
		Segment.SetAnimReference(&Clip);
		Segment.StartPos = StartPosition;
		Segment.AnimStartTime = 0.0f;
		Segment.AnimEndTime = EndTime;
		Segment.AnimPlayRate = PlayRate;
		Segment.LoopingCount = LoopCount;
		return Segment;
	}

	static void AddSection(UAnimMontage& Montage, FName Name, float Time, FName Next)
	{
		FCompositeSection& Section = Montage.CompositeSections.AddDefaulted_GetRef();
		Section.SectionName = Name;
		Section.Link(&Montage, Time);
		Section.NextSectionName = Next;
	}

	static void AddEvent(UAnimMontage& Montage, FName Name, float Time, EMontageNotifyTickType::Type TickType)
	{
		FAnimNotifyEvent& Event = Montage.Notifies.AddDefaulted_GetRef();
		Event.NotifyName = Name;
		Event.Link(&Montage, Time);
		Event.MontageTickType = TickType;
		Event.TrackIndex = 0;
	}

	static const FName FastProfile(TEXT("RxFast"));
	static const FName SoftProfile(TEXT("RxSoft"));

	// 트랙마다 고르게 놓은 시간의 세그먼트 번호와 클립 시간을 로그로 남긴다. Rocks의 golden 시험이 이 값을 기준으로 쓴다
	// (UnrealExchange 21.7절).
	static void LogPositions(const UAnimMontage& Montage)
	{
		constexpr int32 SampleCount = 20;
		for (const FSlotAnimationTrack& Slot : Montage.SlotAnimTracks)
		{
			const FAnimTrack& Track = Slot.AnimTrack;
			for (int32 Sample = 0; Sample < SampleCount; ++Sample)
			{
				// 세그먼트 경계와 겹치지 않는 시간이다.
				const float Time = Track.GetLength() * (static_cast<float>(Sample) + 0.5f) / SampleCount;
				const int32 Index = Track.GetSegmentIndexAtTime(Time);
				float ClipTime = 0.0f;
				if (Track.AnimSegments.IsValidIndex(Index) && Track.AnimSegments[Index].GetAnimationData(Time, ClipTime) != nullptr)
				{
					UE_LOG(LogRocksExport, Display, TEXT("RXGOLDEN position %s %.9g %d %.9g"), *Slot.SlotName.ToString(), Time, Index, ClipTime);
				}
			}
		}
	}

	template <class T>
	static T* CreateAsset(const FString& Folder, const TCHAR* Name)
	{
		UPackage* Package = CreatePackage(*(Folder / Name));
		T* Asset = NewObject<T>(Package, Name, RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(Asset);
		Package->MarkPackageDirty();
		return Asset;
	}
}

void URocksExportGoldenLibrary::FillCurve(UCurveFloat& Curve)
{
	FRichCurve& Rich = Curve.FloatCurve;
	const FKeyHandle First = Rich.AddKey(0.0f, 0.0f);
	const FKeyHandle Second = Rich.AddKey(0.5f, 0.25f);
	Rich.AddKey(1.0f, 1.0f);
	FRichCurveKey& Key = Rich.GetKey(First);
	Key.InterpMode = RCIM_Cubic;
	Key.TangentMode = RCTM_Break;
	Key.TangentWeightMode = RCTWM_WeightedLeave;
	Key.LeaveTangent = 0.75f;
	Key.LeaveTangentWeight = 0.125f;
	Rich.GetKey(Second).InterpMode = RCIM_Constant;
	Rich.PreInfinityExtrap = RCCE_Linear;
	Rich.PostInfinityExtrap = RCCE_Constant;
	Rich.DefaultValue = 0.5f;
}

void URocksExportGoldenLibrary::FillMontage(UAnimMontage& Montage, UAnimSequence& Clip, UCurveFloat& Curve)
{
	using namespace RocksExportGoldenPrivate;

	const float Length = Clip.GetPlayLength();
	Montage.SetSkeleton(Clip.GetSkeleton());
	Montage.SlotAnimTracks.Reset();
	FSlotAnimationTrack& Body = Montage.SlotAnimTracks.AddDefaulted_GetRef();
	Body.SlotName = FAnimSlotGroup::DefaultSlotName;
	Body.AnimTrack.AnimSegments.Add(MakeSegment(Clip, 0.0f, Length, 1.0f, 2));
	Body.AnimTrack.AnimSegments.Add(MakeSegment(Clip, 2.0f * Length, 0.5f * Length, -1.0f, 1));
	FSlotAnimationTrack& Upper = Montage.SlotAnimTracks.AddDefaulted_GetRef();
	Upper.SlotName = TEXT("RxUpperBody");
	Upper.AnimTrack.AnimSegments.Add(MakeSegment(Clip, 0.0f, Length, 0.0f, 1));
	Montage.SetCompositeLength(2.5f * Length);

	Montage.CompositeSections.Reset();
	AddSection(Montage, TEXT("Start"), 0.0f, TEXT("Loop"));
	AddSection(Montage, TEXT("Loop"), Length, TEXT("Loop"));
	AddSection(Montage, TEXT("End"), 2.0f * Length, NAME_None);

	Montage.AnimNotifyTracks.Reset();
	Montage.AnimNotifyTracks.AddDefaulted_GetRef().TrackName = TEXT("1");
	AddEvent(Montage, TEXT("RxHit"), 0.5f * Length, EMontageNotifyTickType::Queued);
	AddEvent(Montage, TEXT("RxWindow"), Length, EMontageNotifyTickType::BranchingPoint);

	IAnimationDataController& Controller = Montage.GetController();
	const FAnimationCurveIdentifier CurveId(TEXT("RxCurve"), ERawCurveTrackTypes::RCT_Float);
	Controller.AddCurve(CurveId, AACF_DefaultCurve, false);
	Controller.SetCurveKeys(CurveId, {FRichCurveKey(0.0f, 0.0f), FRichCurveKey(Length, 1.0f)}, false);

	Montage.BlendIn.SetBlendTime(0.1f);
	Montage.BlendIn.SetBlendOption(EAlphaBlendOption::Custom);
	Montage.BlendIn.SetCustomCurve(&Curve);
	Montage.BlendOut.SetBlendTime(0.3f);
	Montage.BlendOut.SetBlendOption(EAlphaBlendOption::CubicInOut);
	Montage.BlendOutTriggerTime = 0.2f;
	Montage.RateScale = 1.5f;
	Montage.RefreshCacheData();
}

void URocksExportGoldenLibrary::AddBlendProfiles(USkeleton& Skeleton)
{
	using namespace RocksExportGoldenPrivate;

	const FReferenceSkeleton& Bones = Skeleton.GetReferenceSkeleton();
	const int32 Last = Bones.GetRawBoneNum() - 1;
	check(Last > 0);
	if (Skeleton.GetBlendProfile(FastProfile) == nullptr)
	{
		UBlendProfile* Fast = Skeleton.CreateNewBlendProfile(FastProfile);
		Fast->Mode = EBlendProfileMode::TimeFactor;
		Fast->SetBoneBlendScale(Last, 0.5f, false, true);
		Fast->SetBoneBlendScale(Bones.GetParentIndex(Last), 0.0f, false, true);
	}

	if (Skeleton.GetBlendProfile(SoftProfile) == nullptr)
	{
		UBlendProfile* Soft = Skeleton.CreateNewBlendProfile(SoftProfile);
		Soft->Mode = EBlendProfileMode::WeightFactor;
		Soft->SetBoneBlendScale(Last, 0.25f, false, true);
	}
}

void URocksExportGoldenLibrary::UseBlendProfiles(UAnimMontage& Montage, USkeleton& Skeleton)
{
	using namespace RocksExportGoldenPrivate;

	Montage.BlendProfileIn = Skeleton.GetBlendProfile(FastProfile);
	Montage.BlendModeOut = EMontageBlendMode::Inertialization;
	Montage.BlendProfileOut = Skeleton.GetBlendProfile(SoftProfile);
}

bool URocksExportGoldenLibrary::CreateMontageAssets(const FString& Folder, UAnimSequence* Clip)
{
	using namespace RocksExportGoldenPrivate;

	if (Clip == nullptr || Clip->GetSkeleton() == nullptr)
	{
		return false;
	}

	UCurveFloat* Curve = CreateAsset<UCurveFloat>(Folder, TEXT("C_GoldenBlend"));
	FillCurve(*Curve);
	UAnimMontage* Montage = CreateAsset<UAnimMontage>(Folder, TEXT("AM_Golden"));
	FillMontage(*Montage, *Clip, *Curve);
	USkeleton* Skeleton = Clip->GetSkeleton();
	AddBlendProfiles(*Skeleton);
	UseBlendProfiles(*Montage, *Skeleton);
	Skeleton->MarkPackageDirty();
	LogPositions(*Montage);
	return true;
}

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
