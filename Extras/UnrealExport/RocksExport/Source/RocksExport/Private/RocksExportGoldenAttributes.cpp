#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/AttributeCurve.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "Animation/Skeleton.h"
#include "RocksExportCommon.h"
#include "RocksExportGoldenLibrary.h"

namespace RocksExportGoldenAttributesPrivate
{
	// 값을 재는 자리의 수다. 키 위와 키 사이, 첫 키의 앞과 끝 키의 뒤가 모두 든다.
	static constexpr int32 SampleCount = 9;

	template <typename AttributeType, typename ValueType>
	struct TKey
	{
		float Time;
		ValueType Value;
	};

	static FString Describe(float Value)
	{
		return FString::Printf(TEXT("%.9g"), Value);
	}

	static FString Describe(int32 Value)
	{
		return FString::FromInt(Value);
	}

	static FString Describe(const FString& Value)
	{
		return Value;
	}

	static FString Describe(const FVector& Value)
	{
		return FString::Printf(TEXT("%.9g %.9g %.9g"), Value.X, Value.Y, Value.Z);
	}

	static FString Describe(const FQuat& Value)
	{
		return FString::Printf(TEXT("%.9g %.9g %.9g %.9g"), Value.X, Value.Y, Value.Z, Value.W);
	}

	static FString Describe(const FTransform& Value)
	{
		return Describe(Value.GetTranslation()) + TEXT(" ") + Describe(Value.GetRotation()) + TEXT(" ") + Describe(Value.GetScale3D());
	}

	// 속성 하나를 더하고, UE가 클립의 처음부터 끝까지 낸 값을 로그로 남긴다.
	template <typename AttributeType, typename ValueType>
	static bool AddAttribute(UAnimSequence& Clip, FName Bone, FName Name, std::initializer_list<TKey<AttributeType, ValueType>> Keys)
	{
		const FAnimationAttributeIdentifier Identifier = UAnimationAttributeIdentifierExtensions::CreateAttributeIdentifier(&Clip, Name, Bone, AttributeType::StaticStruct());
		TArray<float> Times;
		TArray<AttributeType> Values;
		for (const TKey<AttributeType, ValueType>& Key : Keys)
		{
			Times.Add(Key.Time);
			Values.AddDefaulted_GetRef().Value = Key.Value;
		}

		IAnimationDataController& Controller = Clip.GetController();
		if (!Identifier.IsValid() || !Controller.AddAttribute(Identifier, false)
			|| !Controller.SetTypedAttributeKeys<AttributeType>(Identifier, MakeArrayView(Times), MakeArrayView(Values), false))
		{
			UE_LOG(LogRocksExport, Error, TEXT("cannot add the attribute %s of %s to %s"), *Name.ToString(), *Bone.ToString(), *Clip.GetName());
			return false;
		}

		const FAnimatedBoneAttribute* Attribute = Clip.GetDataModel()->GetAttributes().FindByPredicate([&Identifier](const FAnimatedBoneAttribute& Item)
		{
			return Item.Identifier == Identifier;
		});
		if (Attribute == nullptr)
		{
			UE_LOG(LogRocksExport, Error, TEXT("the attribute %s of %s was not kept"), *Name.ToString(), *Bone.ToString());
			return false;
		}

		for (int32 Sample = 0; Sample < SampleCount; ++Sample)
		{
			const float Time = Clip.GetPlayLength() * Sample / (SampleCount - 1);
			UE_LOG(LogRocksExport, Display, TEXT("RXGOLDEN attribute %s %s %.9g %s"), *Bone.ToString(), *Name.ToString(), Time, *Describe(Attribute->Curve.Evaluate<AttributeType>(Time).Value));
		}

		return true;
	}
}

bool URocksExportGoldenLibrary::AddClipAttributes(UAnimSequence* Clip)
{
	using namespace RocksExportGoldenAttributesPrivate;

	const USkeleton* Skeleton = Clip != nullptr ? Clip->GetSkeleton() : nullptr;
	if (Skeleton == nullptr || Skeleton->GetReferenceSkeleton().GetRawBoneNum() < 2)
	{
		UE_LOG(LogRocksExport, Error, TEXT("cannot add attributes to %s"), *GetPathNameSafe(Clip));
		return false;
	}

	const FReferenceSkeleton& Bones = Skeleton->GetReferenceSkeleton();
	const FName First = Bones.GetBoneName(0);
	const FName Last = Bones.GetBoneName(Bones.GetRawBoneNum() - 1);
	const FQuat Quarter(FVector(1.0, 2.0, -0.5).GetSafeNormal(), FMath::DegreesToRadians(100.0));
	const FQuat Back(FVector(0.0, 1.0, 1.0).GetSafeNormal(), FMath::DegreesToRadians(-70.0));
	// 하나씩 알리면 앞에서 시작한 압축을 기다리다가 멈춘다. 다 더한 뒤 한 번만 알린다.
	const IAnimationDataController::FScopedBracket Bracket(Clip->GetController(), FText::FromString(TEXT("Add the golden attributes")), false);
	const bool bIsWhole = AddAttribute<FIntegerAnimationAttribute, int32>(*Clip, First, TEXT("Step"), {{0.0f, -3}, {0.4f, 5}, {0.8f, 12}})
		&& AddAttribute<FStringAnimationAttribute, FString>(*Clip, First, TEXT("Note"), {{0.0f, TEXT("left")}, {0.55f, TEXT("right")}})
		&& AddAttribute<FFloatAnimationAttribute, float>(*Clip, First, TEXT("Weight"), {{0.1f, 0.25f}, {0.6f, -2.0f}, {0.9f, 4.0f}})
		&& AddAttribute<FVectorAnimationAttribute, FVector>(*Clip, Last, TEXT("Aim"), {{0.0f, FVector(1.0, 2.0, 3.0)}, {1.0f, FVector(-4.0, 8.0, 0.5)}})
		// 앞 키와 부호가 반대인 회전이다. 짧은 쪽으로 돌아야 한다.
		&& AddAttribute<FQuaternionAnimationAttribute, FQuat>(*Clip, Last, TEXT("Turn"), {{0.0f, FQuat::Identity}, {0.5f, Quarter}, {1.0f, FQuat(-Back.X, -Back.Y, -Back.Z, -Back.W)}})
		&& AddAttribute<FTransformAnimationAttribute, FTransform>(*Clip, Last, TEXT("Grip"),
			{{0.2f, FTransform(FQuat::Identity, FVector(1.0, 0.0, 0.0))}, {0.7f, FTransform(Quarter, FVector(4.0, -6.0, 2.0), FVector(2.0, 1.0, 0.5))}});
	Clip->MarkPackageDirty();
	return bIsWhole;
}
