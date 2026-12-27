#include "RocksBlendSpaceExtractor.h"

#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "BlendSpaceAnalysis.h"
#include "RocksAssetBody.h"
#include "RocksExportCommon.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"

namespace RocksBlendSpaceExtractorPrivate
{
	// Rocks로 옮기는 축은 둘까지다. UE의 셋째 축은 저장만 하고 재생에 쓰지 않는다.
	static constexpr int32 PlaneAxisCount = 2;
	static constexpr int32 VectorAxisCount = 3;

	// UE가 재생할 때 쓰는 한 장의 클립 시간(초)이다. 클립이 없거나 번호가 클립 밖이면 0이다.
	static float SingleFrameTime(const FBlendSample& Sample)
	{
		// 범위는 UE의 검사(UBlendSpace::IsSingleFrameBlendingIndexInBounds)와 같다.
		const IAnimationDataModel* Model = Sample.Animation != nullptr ? Sample.Animation->GetDataModel() : nullptr;
		const bool bInRange = Model != nullptr && Sample.FrameIndexToSample <= uint32(Model->GetNumberOfFrames());
		return bInRange ? Sample.Animation->GetTimeAtFrame(int32(Sample.FrameIndexToSample)) : 0.0f;
	}

	// 표본 하나를 쓴다. 쓰지 않는 축의 값이 0이 아니면 참이다.
	static bool WriteSample(const FBlendSample& Sample, int32 AxisCount, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		Writer.BeginObject();
		Writer.Key(TEXT("clip"));
		Dumper.DumpObjectReference(Sample.Animation, Writer);
		Writer.Key(TEXT("position"));
		Writer.BeginArray();
		bool bDropped = false;
		for (int32 Axis = 0; Axis < VectorAxisCount; ++Axis)
		{
			if (Axis < AxisCount)
			{
				Writer.Double(Sample.SampleValue[Axis]);
			}
			else if (Sample.SampleValue[Axis] != 0.0)
			{
				bDropped = true;
			}
		}

		Writer.EndArray();
		Writer.Key(TEXT("rateScale"));
		Writer.Float(Sample.RateScale);
		Writer.Key(TEXT("singleFrameTime"));
		if (Sample.bUseSingleFrameForBlending)
		{
			Writer.Float(SingleFrameTime(Sample));
		}
		else
		{
			Writer.Null();
		}

		Writer.Key(TEXT("mirror"));
		Writer.Bool(Sample.bMirror);
		Writer.Key(TEXT("valid"));
		Writer.Bool(Sample.bIsValid != 0);
		Writer.Key(TEXT("includeInAnalyzeAll"));
		Writer.Bool(Sample.bIncludeInAnalyseAll != 0);
		Writer.EndObject();
		return bDropped;
	}

	// UE가 표본을 고칠 때마다 정하는 바탕 클립(UBlendSpace::UpdatePreviewBasePose)이다.
	static const UAnimSequence* DefaultPreviewBasePose(const UBlendSpace& BlendSpace)
	{
		if (BlendSpace.IsValidAdditive())
		{
			for (const FBlendSample& Sample : BlendSpace.GetBlendSamples())
			{
				if (Sample.Animation != nullptr && Sample.Animation->RefPoseSeq != nullptr)
				{
					return Sample.Animation->RefPoseSeq;
				}
			}
		}

		return nullptr;
	}

	template <typename EnumType>
	static void WriteEnum(const TCHAR* Key, EnumType Value, FRocksJsonWriter& Writer)
	{
		Writer.Key(Key);
		Writer.String(StaticEnum<EnumType>()->GetNameStringByValue(int64(Value)));
	}

	// 고른 것(본이나 소켓) 하나만 쓴다. 고르지 않은 쪽에는 옛 이름이 남아 있을 수 있다.
	static void WriteTarget(const TCHAR* BoneKey, const TCHAR* SocketKey, const FBoneSocketTarget& Target, FRocksJsonWriter& Writer)
	{
		Writer.Key(Target.bUseSocket ? SocketKey : BoneKey);
		Writer.String((Target.bUseSocket ? Target.SocketReference.SocketName : Target.BoneReference.BoneName).ToString());
	}

	// 두 설정 클래스에 함께 있는 값이다.
	template <typename PropertiesType>
	static void WriteAnalysisRange(const PropertiesType& Properties, FRocksJsonWriter& Writer)
	{
		WriteTarget(TEXT("bone"), TEXT("socket"), Properties.BoneSocket, Writer);
		WriteEnum(TEXT("space"), Properties.Space, Writer);
		WriteTarget(TEXT("spaceBone"), TEXT("spaceSocket"), Properties.SpaceBoneSocket, Writer);
		Writer.Key(TEXT("startFraction"));
		Writer.Float(Properties.StartTimeFraction);
		Writer.Key(TEXT("endFraction"));
		Writer.Float(Properties.EndTimeFraction);
	}

	// 축 하나의 분석 설정을 쓴다. 재지 않는 축이면 null이다. 플러그인의 설정 클래스는 함수 이름만 쓴다.
	static void WriteAnalysis(const UAnalysisProperties* Properties, FRocksJsonWriter& Writer)
	{
		if (Properties == nullptr || Properties->Function.IsEmpty() || Properties->Function == TEXT("None"))
		{
			Writer.Null();
			return;
		}

		Writer.BeginObject();
		Writer.Key(TEXT("function"));
		Writer.String(Properties->Function);
		if (const ULinearAnalysisProperties* Linear = Cast<ULinearAnalysisProperties>(Properties))
		{
			WriteAnalysisRange(*Linear, Writer);
			WriteEnum(TEXT("axis"), Linear->FunctionAxis, Writer);
		}
		else if (const UEulerAnalysisProperties* Euler = Cast<UEulerAnalysisProperties>(Properties))
		{
			WriteAnalysisRange(*Euler, Writer);
			WriteEnum(TEXT("angle"), Euler->FunctionAxis, Writer);
			WriteEnum(TEXT("boneForward"), Euler->BoneFacingAxis, Writer);
			WriteEnum(TEXT("boneRight"), Euler->BoneRightAxis, Writer);
			WriteEnum(TEXT("characterForward"), Euler->CharacterFacingAxis, Writer);
			WriteEnum(TEXT("characterUp"), Euler->CharacterUpAxis, Writer);
			WriteEnum(TEXT("yawFrom"), Euler->EulerCalculationMethod, Writer);
		}

		Writer.EndObject();
	}
}

bool FRocksBlendSpaceExtractor::IsBlendSpaceClass(const FString& ClassName)
{
	for (const TCHAR* Name : {TEXT("BlendSpace"), TEXT("BlendSpace1D"), TEXT("AimOffsetBlendSpace"), TEXT("AimOffsetBlendSpace1D")})
	{
		if (ClassName.Equals(Name, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}

	return false;
}

void FRocksBlendSpaceExtractor::Extract(UBlendSpace& BlendSpace, FRocksAssetBody& OutBody)
{
	using namespace RocksBlendSpaceExtractorPrivate;

	FRocksPropertyDumper Dumper(&BlendSpace);
	for (const TCHAR* Name : {TEXT("SampleData"), TEXT("GridSamples"), TEXT("BlendSpaceData"), TEXT("DimensionIndices"), TEXT("SampleIndexWithMarkers"),
			TEXT("AnimLength"), TEXT("bContainsRotationOffsetMeshSpaceSamples"), TEXT("AnalysisProperties")})
	{
		const FProperty* Property = FindFProperty<FProperty>(UBlendSpace::StaticClass(), Name);
		check(Property != nullptr);
		Dumper.ExcludeProperty(Property);
	}

	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	Dumper.DumpObject(&BlendSpace, Settings);
	OutBody.Settings = Settings.FinishFragment();

	const int32 AxisCount = BlendSpace.IsA<UBlendSpace1D>() ? 1 : PlaneAxisCount;
	int32 Dropped = 0;
	FRocksJsonWriter Data(FRocksJsonWriter::EStyle::Pretty, 1);
	Data.BeginObject();
	Data.Key(TEXT("axisCount"));
	Data.Int(AxisCount);
	Data.Key(TEXT("samples"));
	Data.BeginArray();
	for (const FBlendSample& Sample : BlendSpace.GetBlendSamples())
	{
		Dropped += WriteSample(Sample, AxisCount, Dumper, Data) ? 1 : 0;
	}

	Data.EndArray();
	Data.Key(TEXT("previewBaseClip"));
	Dumper.DumpObjectReference(BlendSpace.PreviewBasePose.Get() != DefaultPreviewBasePose(BlendSpace) ? BlendSpace.PreviewBasePose.Get() : nullptr, Data);
	Data.Key(TEXT("analysis"));
	Data.BeginArray();
	for (int32 Axis = 0; Axis < AxisCount; ++Axis)
	{
		WriteAnalysis(BlendSpace.AnalysisProperties[Axis], Data);
	}

	Data.EndArray();
	Data.EndObject();
	OutBody.Data = Data.FinishFragment();
	OutBody.References = Dumper.GetReferences();

	if (Dropped > 0)
	{
		OutBody.Diagnostics.Add({TEXT("BlendSampleAxisDropped"), RocksExport::SeverityWarning,
			FString::Printf(TEXT("%d samples have a value on an axis that this class does not use; the value is not exported"), Dropped)});
	}
}
