#include "RocksAnimMontageExtractor.h"

#include "Algo/StableSort.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimMontage.h"
#include "RocksAnimationDataWriter.h"
#include "RocksAssetBody.h"
#include "RocksExportClosure.h"
#include "RocksExportCommon.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"

namespace RocksAnimMontageExtractorPrivate
{
	// 배율 0인 세그먼트의 수다(21.4절).
	struct FZeroRates
	{
		int32 Replaced = 0;
		int32 Clips = 0;
	};

	// UE가 재생하는 속도(FAnimSegment::GetValidPlayRate)를 내는 세그먼트 배율이다. UE는 클립 배율과의 곱이 0에 가까우면
	// 1로 재생하므로, 그때는 클립 배율과 곱해 1이 되는 값으로 바꾼다. 클립 배율이 0에 가까우면 그런 값이 없어 그대로
	// 두고 센다.
	static float PlayRate(const FAnimSegment& Segment, FZeroRates& Zero)
	{
		const UAnimSequenceBase* Clip = Segment.GetAnimReference();
		const float ClipRate = Clip != nullptr ? Clip->RateScale : 1.0f;
		if (!FMath::IsNearlyZero(ClipRate * Segment.AnimPlayRate))
		{
			return Segment.AnimPlayRate;
		}

		if (FMath::IsNearlyZero(ClipRate))
		{
			++Zero.Clips;
			return Segment.AnimPlayRate;
		}

		++Zero.Replaced;
		return 1.0f / ClipRate;
	}

	static void WriteSegment(const FAnimSegment& Segment, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer, FZeroRates& Zero)
	{
		const UAnimSequenceBase* Clip = Segment.GetAnimReference();
		const float Rate = PlayRate(Segment, Zero);
		Writer.BeginObject();
		Writer.Key(TEXT("clip"));
		Dumper.DumpObjectReference(Clip, Writer);
		Writer.Key(TEXT("class"));
		if (Clip != nullptr)
		{
			bool bInScope = false;
			Writer.String(RocksExchangeClassName(Clip->GetClass(), bInScope));
		}
		else
		{
			Writer.Null();
		}

		Writer.Key(TEXT("clipStartTime"));
		Writer.Float(Segment.AnimStartTime);
		Writer.Key(TEXT("clipEndTime"));
		Writer.Float(Segment.AnimEndTime);
		Writer.Key(TEXT("playRate"));
		Writer.Float(Rate);
		Writer.Key(TEXT("loopCount"));
		Writer.Int(Segment.LoopingCount);
		Writer.EndObject();
	}

	static void WriteSections(const UAnimMontage& Montage, FRocksJsonWriter& Writer)
	{
		TArray<const FCompositeSection*> Sections;
		for (const FCompositeSection& Section : Montage.CompositeSections)
		{
			Sections.Add(&Section);
		}

		Algo::StableSortBy(Sections, [](const FCompositeSection* Section) { return Section->GetTime(); });
		Writer.Key(TEXT("sections"));
		Writer.BeginArray();
		for (const FCompositeSection* Section : Sections)
		{
			Writer.BeginObject();
			Writer.Key(TEXT("name"));
			Writer.String(Section->SectionName.ToString());
			Writer.Key(TEXT("startTime"));
			Writer.Float(Section->GetTime());
			Writer.Key(TEXT("nextSection"));
			if (Section->NextSectionName.IsNone())
			{
				Writer.Null();
			}
			else
			{
				Writer.String(Section->NextSectionName.ToString());
			}

			Writer.Key(TEXT("metadataCount"));
			Writer.Int(Section->MetaData.Num());
			FRocksAnimationDataWriter::WriteLink(Montage, *Section, Writer);
			Writer.EndObject();
		}

		Writer.EndArray();
	}
}

void FRocksAnimMontageExtractor::Extract(UAnimMontage& Montage, FRocksAssetBody& OutBody)
{
	using namespace RocksAnimMontageExtractorPrivate;

	FRocksPropertyDumper Dumper(&Montage);
	for (const TCHAR* Name : {TEXT("SlotAnimTracks"), TEXT("CompositeSections"), TEXT("Notifies"), TEXT("AnimNotifyTracks"), TEXT("RawCurveData"),
			TEXT("DataModelInterface"), TEXT("DataModel")})
	{
		const FProperty* Property = FindFProperty<FProperty>(UAnimMontage::StaticClass(), Name);
		check(Property != nullptr);
		Dumper.ExcludeProperty(Property);
	}

	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	Dumper.DumpObject(&Montage, Settings);
	OutBody.Settings = Settings.FinishFragment();

	FZeroRates Zero;
	FRocksJsonWriter Data(FRocksJsonWriter::EStyle::Pretty, 1);
	Data.BeginObject();
	Data.Key(TEXT("slotTracks"));
	Data.BeginArray();
	for (const FSlotAnimationTrack& Track : Montage.SlotAnimTracks)
	{
		Data.BeginObject();
		Data.Key(TEXT("slot"));
		Data.String(Track.SlotName.ToString());
		Data.Key(TEXT("segments"));
		Data.BeginArray();
		for (const FAnimSegment& Segment : Track.AnimTrack.AnimSegments)
		{
			WriteSegment(Segment, Dumper, Data, Zero);
		}

		Data.EndArray();
		Data.EndObject();
	}

	Data.EndArray();
	WriteSections(Montage, Data);
	FRocksAnimationDataWriter::WriteEvents(Montage, true, Dumper, Data);

	const IAnimationDataModel* Model = Montage.GetDataModel();
	FRocksAnimationDataWriter::WriteFloatCurves(Model != nullptr ? TConstArrayView<FFloatCurve>(Model->GetFloatCurves()) : TConstArrayView<FFloatCurve>(), Data);
	Data.EndObject();
	OutBody.Data = Data.FinishFragment();
	OutBody.References = Dumper.GetReferences();

	if (Zero.Replaced > 0)
	{
		OutBody.Diagnostics.Add({TEXT("SegmentPlayRateReplaced"), RocksExport::SeverityWarning,
			FString::Printf(TEXT("%d segments have a play rate of zero, which Unreal Engine plays at normal speed; the exported rate gives the same speed"), Zero.Replaced)});
	}

	if (Zero.Clips > 0)
	{
		OutBody.Diagnostics.Add({TEXT("SegmentClipRateZero"), RocksExport::SeverityWarning,
			FString::Printf(TEXT("%d segments use a clip whose RateScale is zero; Unreal Engine plays them at normal speed, but Rocks rejects a zero rate, so set the RateScale of the clip"), Zero.Clips)});
	}

	// Rocks의 구간 이벤트는 연결 슬롯이 하나다. UE 편집기에는 끝의 슬롯을 따로 고치는 화면이 없어 드물다.
	int32 ForeignEnds = 0;
	for (const FAnimNotifyEvent& Event : Montage.Notifies)
	{
		ForeignEnds += Event.NotifyStateClass != nullptr && Event.EndLink.GetSlotIndex() != Event.GetSlotIndex() ? 1 : 0;
	}

	if (ForeignEnds > 0)
	{
		OutBody.Diagnostics.Add({TEXT("EventEndLinkSlot"), RocksExport::SeverityWarning,
			FString::Printf(TEXT("%d events link their end to a different slot than their start; the exported events link both to the slot of the start"), ForeignEnds)});
	}

	if (Model != nullptr && Model->GetTransformCurves().Num() > 0)
	{
		OutBody.Diagnostics.Add({TEXT("MontageTransformCurves"), RocksExport::SeverityInfo,
			FString::Printf(TEXT("%d transform curves are not exported (montages do not play them)"), Model->GetTransformCurves().Num())});
	}
}
