#include "RocksExportGoldenLibrary.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifyQueue.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendProfile.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ClothingAsset.h"
#include "ClothingAssetFactoryInterface.h"
#include "ClothingSystemEditorInterfaceModule.h"
#include "Curves/CurveFloat.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Modules/ModuleManager.h"
#include "PhysicalMaterials/PhysicalMaterialMask.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "PointWeightMap.h"
#include "Retargeter/IKRetargeter.h"
#include "Rig/IKRigDefinition.h"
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

	// protected 프로퍼티의 Index번째 원소다. 이름이나 타입이 다르면 멈춘다.
	template <class T>
	static T& EditProperty(UObject& Object, const TCHAR* Name, int32 Index)
	{
		FProperty* Property = Object.GetClass()->FindPropertyByName(Name);
		check(Property != nullptr && Index < Property->ArrayDim && Property->GetElementSize() == sizeof(T));
		return *Property->ContainerPtrToValuePtr<T>(&Object, Index);
	}

	static void SetAxis(UBlendSpace& BlendSpace, int32 Index, const TCHAR* Name, float Min, float Max, int32 GridNum, bool bWrap)
	{
		FBlendParameter& Axis = EditProperty<FBlendParameter>(BlendSpace, TEXT("BlendParameters"), Index);
		Axis.DisplayName = Name;
		Axis.Min = Min;
		Axis.Max = Max;
		Axis.GridNum = GridNum;
		Axis.bWrapInput = bWrap;
	}

	static void SetSmoothing(UBlendSpace& BlendSpace, int32 Index, EFilterInterpolationType Type, float Time)
	{
		BlendSpace.InterpolationParam[Index].InterpolationType = Type;
		BlendSpace.InterpolationParam[Index].InterpolationTime = Time;
	}

	static void AddBlendSample(UBlendSpace& BlendSpace, UAnimSequence& Clip, double X, double Y, float RateScale)
	{
		const int32 Index = BlendSpace.AddSample(&Clip, FVector(X, Y, 0.0));
		check(Index != INDEX_NONE);
		URocksExportGoldenLibrary::EditBlendSample(BlendSpace, Index).RateScale = RateScale;
	}

	// 재생 비교의 입력이다. FirstFrame부터 이 값을 넣는다.
	struct FBlendInputStep
	{
		int32 FirstFrame;
		FVector Input;
	};

	// Blend Space 하나를 고정 60 Hz로 진행하며(FAnimInstanceProxy::BlendSpaceAdvanceImmediate와 같은 방법) 재생 위치와 표본마다의
	// 가중을 남긴다. Rocks의 golden 시험이 이 값을 기준으로 쓴다(UnrealExchange 23.7절).
	static void LogBlend(UBlendSpace& BlendSpace, TConstArrayView<FBlendInputStep> Steps)
	{
		constexpr float DeltaSeconds = 1.0f / 60.0f;
		constexpr int32 FrameCount = 120;
		constexpr int32 LogInterval = 6;
		FBlendFilter Filter;
		BlendSpace.InitializeFilter(&Filter);
		TArray<FBlendSampleData> Samples;
		FMarkerTickRecord Markers;
		FAnimNotifyQueue Notifies;
		float Position = 0.0f;
		FVector Input = FVector::ZeroVector;
		for (int32 Frame = 0; Frame < FrameCount; ++Frame)
		{
			for (const FBlendInputStep& Step : Steps)
			{
				if (Step.FirstFrame == Frame)
				{
					Input = Step.Input;
				}
			}

			FAnimTickRecord Record(&BlendSpace, Input, Samples, Filter, true, 1.0f, false, false, 1.0f, Position, Markers);
			FDeltaTimeRecord Delta;
			Record.DeltaTimeRecord = &Delta;
			// 마커 이름을 받지 않는 생성자는 엔진이 내보내지 않는 기본 배열을 쓴다. 빈 배열은 뜻이 같다.
			const TArray<FName> NoMarkers;
			FAnimAssetTickContext Context(DeltaSeconds, ERootMotionMode::NoRootMotionExtraction, true, NoMarkers);
			BlendSpace.TickAssetPlayer(Record, Notifies, Context);
			if (Frame % LogInterval != LogInterval - 1)
			{
				continue;
			}

			TArray<float> Weights;
			Weights.SetNumZeroed(BlendSpace.GetBlendSamples().Num());
			for (const FBlendSampleData& Sample : Samples)
			{
				Weights[Sample.SampleDataIndex] = Sample.GetClampedWeight();
			}

			FString Text;
			for (const float Weight : Weights)
			{
				Text += FString::Printf(TEXT(" %.9g"), Weight);
			}

			UE_LOG(LogRocksExport, Display, TEXT("RXGOLDEN blend %s %d %.9g%s"), *BlendSpace.GetName(), Frame, Position, *Text);
		}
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

	// 시간은 그대로 두고 연결 방법만 바꾼다.
	Montage.CompositeSections[2].ChangeLinkMethod(EAnimLinkMethod::Proportional);
	Montage.Notifies[0].ChangeLinkMethod(EAnimLinkMethod::Relative);
	Montage.Notifies[0].ChangeSlotIndex(1);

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

FBlendSample& URocksExportGoldenLibrary::EditBlendSample(UBlendSpace& BlendSpace, int32 Index)
{
	return RocksExportGoldenPrivate::EditProperty<TArray<FBlendSample>>(BlendSpace, TEXT("SampleData"), 0)[Index];
}

void URocksExportGoldenLibrary::FillLineBlend(UBlendSpace1D& BlendSpace, UAnimSequence& Walk, UAnimSequence& Jog, UAnimSequence& Run)
{
	using namespace RocksExportGoldenPrivate;

	BlendSpace.SetSkeleton(Walk.GetSkeleton());
	SetAxis(BlendSpace, 0, TEXT("Speed"), 0.0f, 600.0f, 4, false);
	SetSmoothing(BlendSpace, 0, EFilterInterpolationType::BSIT_SpringDamper, 0.2f);
	BlendSpace.InterpolationParam[0].DampingRatio = 0.8f;
	BlendSpace.bScaleAnimation = true;
	BlendSpace.TargetWeightInterpolationSpeedPerSec = 4.0f;
	BlendSpace.bTargetWeightInterpolationEaseInOut = false;
	BlendSpace.NotifyTriggerMode = ENotifyTriggerMode::HighestWeightedAnimation;
	AddBlendSample(BlendSpace, Walk, 150.0, 0.0, 1.0f);
	AddBlendSample(BlendSpace, Jog, 350.0, 0.0, 1.25f);
	AddBlendSample(BlendSpace, Run, 600.0, 0.0, 1.0f);
	BlendSpace.ValidateSampleData();
	BlendSpace.ResampleData();
}

void URocksExportGoldenLibrary::FillPlaneBlend(UBlendSpace& BlendSpace, UAnimSequence& Walk, UAnimSequence& Jog, UAnimSequence& Run, bool bUseGrid)
{
	using namespace RocksExportGoldenPrivate;

	BlendSpace.SetSkeleton(Walk.GetSkeleton());
	SetAxis(BlendSpace, 0, TEXT("Direction"), -180.0f, 180.0f, 8, true);
	SetAxis(BlendSpace, 1, TEXT("Speed"), 0.0f, 300.0f, 4, false);
	SetSmoothing(BlendSpace, 0, EFilterInterpolationType::BSIT_ExponentialDecay, 0.15f);
	SetSmoothing(BlendSpace, 1, EFilterInterpolationType::BSIT_Average, 0.26f);
	EditProperty<TEnumAsByte<EBlendSpaceAxis>>(BlendSpace, TEXT("AxisToScaleAnimation"), 0) = BSA_Y;
	BlendSpace.bInterpolateUsingGrid = bUseGrid;
	AddBlendSample(BlendSpace, Walk, -180.0, 0.0, 1.0f);
	AddBlendSample(BlendSpace, Walk, 0.0, 0.0, 1.0f);
	AddBlendSample(BlendSpace, Walk, 180.0, 0.0, 1.0f);
	AddBlendSample(BlendSpace, Jog, -180.0, 300.0, 1.0f);
	AddBlendSample(BlendSpace, Run, 0.0, 300.0, 1.0f);
	AddBlendSample(BlendSpace, Jog, 180.0, 300.0, 1.0f);
	AddBlendSample(BlendSpace, Jog, 45.0, 120.0, 0.75f);
	BlendSpace.ValidateSampleData();
	BlendSpace.ResampleData();
}

bool URocksExportGoldenLibrary::SetClipFrames(UAnimSequence* Clip, int32 FrameCount)
{
	if (Clip == nullptr || FrameCount < 1)
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot set the length of %s to %d frames"), *GetPathNameSafe(Clip), FrameCount);
		return false;
	}

	Clip->GetController().SetNumberOfFrames(FFrameNumber(FrameCount), false);
	Clip->MarkPackageDirty();
	return Clip->GetDataModel()->GetNumberOfFrames() == FrameCount;
}

bool URocksExportGoldenLibrary::CreateBlendAssets(const FString& Folder, UAnimSequence* Walk, UAnimSequence* Jog, UAnimSequence* Run)
{
	using namespace RocksExportGoldenPrivate;

	if (Walk == nullptr || Jog == nullptr || Run == nullptr || Walk->GetSkeleton() == nullptr)
	{
		return false;
	}

	UBlendSpace1D* Line = CreateAsset<UBlendSpace1D>(Folder, TEXT("BS_GoldenLine"));
	FillLineBlend(*Line, *Walk, *Jog, *Run);
	UBlendSpace* Plane = CreateAsset<UBlendSpace>(Folder, TEXT("BS_GoldenPlane"));
	FillPlaneBlend(*Plane, *Walk, *Jog, *Run, false);
	UBlendSpace* Grid = CreateAsset<UBlendSpace>(Folder, TEXT("BS_GoldenGrid"));
	FillPlaneBlend(*Grid, *Walk, *Jog, *Run, true);

	// 1차원은 표본 바로 위에서 시작한다. 가중 완화의 첫 진행이 두 엔진에서 다르기 때문이다(AnimationBlend 7장).
	const FBlendInputStep LineSteps[] = {{0, FVector(150.0, 0.0, 0.0)}, {20, FVector(600.0, 0.0, 0.0)}, {75, FVector(250.0, 0.0, 0.0)}};
	const FBlendInputStep PlaneSteps[] = {{0, FVector(90.0, 150.0, 0.0)}, {25, FVector(-135.0, 280.0, 0.0)}, {75, FVector(10.0, 80.0, 0.0)}};
	LogBlend(*Line, LineSteps);
	LogBlend(*Plane, PlaneSteps);
	LogBlend(*Grid, PlaneSteps);
	return true;
}

bool URocksExportGoldenLibrary::CreateRetargetAssets(const FString& Folder, USkeletalMesh* Source, USkeletalMesh* Target)
{
	using namespace RocksExportGoldenPrivate;

	if (Source == nullptr || Target == nullptr)
	{
		return false;
	}

	UIKRigDefinition* SourceRig = CreateAsset<UIKRigDefinition>(Folder, TEXT("IK_GoldenTall"));
	UIKRigDefinition* TargetRig = CreateAsset<UIKRigDefinition>(Folder, TEXT("IK_GoldenShort"));
	UIKRetargeter* Retargeter = CreateAsset<UIKRetargeter>(Folder, TEXT("RTG_Golden"));
	if (!FillIkRig(*SourceRig, *Source) || !FillIkRig(*TargetRig, *Target) || !FillRetargeter(*Retargeter, *SourceRig, *TargetRig))
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot fill the rigs or the retargeter in %s"), *Folder);
		return false;
	}

	return true;
}

UPhysicalMaterialMask* URocksExportGoldenLibrary::CreateMaterialMask(const FString& Folder, const FString& Name)
{
	if (Folder.IsEmpty() || Name.IsEmpty())
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot create a physical material mask without a folder and a name"));
		return nullptr;
	}

	UPhysicalMaterialMask* Mask = RocksExportGoldenPrivate::CreateAsset<UPhysicalMaterialMask>(Folder, *Name);
	FillMaterialMask(*Mask);
	return Mask;
}

void URocksExportGoldenLibrary::FillMaterialMask(UPhysicalMaterialMask& Mask)
{
	static const FColor Colors[] = {FColor(255, 0, 0), FColor(0, 255, 0), FColor(0, 0, 255), FColor(0, 255, 255),
		FColor(255, 0, 255), FColor(255, 255, 0), FColor(255, 255, 255), FColor(0, 0, 0)};
	constexpr int32 Width = UE_ARRAY_COUNT(Colors);
	constexpr int32 Height = 2;
	TArray<FColor> Pixels;
	for (int32 Y = 0; Y < Height; ++Y)
	{
		for (int32 X = 0; X < Width; ++X)
		{
			Pixels.Add(Colors[Y == 0 ? X : Width - 1 - X]);
		}
	}

	// UE의 마스크 팩토리처럼 그림을 마스크와 같은 패키지에 둔다.
	UTexture2D* Texture = NewObject<UTexture2D>(Mask.GetOutermost(), *(Mask.GetName() + TEXT("_Mask")), RF_NoFlags);
	Texture->Source.Init(Width, Height, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
	Mask.UVChannelIndex = 1;
	Mask.AddressX = TA_Clamp;
	Mask.AddressY = TA_Mirror;
	Mask.SetMaskTexture(Texture, FString());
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
