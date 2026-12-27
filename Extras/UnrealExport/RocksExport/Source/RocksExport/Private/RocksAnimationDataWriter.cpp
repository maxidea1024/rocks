#include "RocksAnimationDataWriter.h"

#include "Animation/AnimLinkableElement.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Animation/AnimSequenceBase.h"
#include "Curves/RichCurve.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"

void FRocksAnimationDataWriter::WriteRichCurve(const FRichCurve& Curve, FRocksJsonWriter& Writer)
{
	const UEnum* InterpModes = StaticEnum<ERichCurveInterpMode>();
	const UEnum* TangentModes = StaticEnum<ERichCurveTangentMode>();
	const UEnum* WeightModes = StaticEnum<ERichCurveTangentWeightMode>();
	const UEnum* Extrapolations = StaticEnum<ERichCurveExtrapolation>();
	Writer.BeginObject();
	Writer.Key(TEXT("keys"));
	Writer.BeginArray();
	for (const FRichCurveKey& Key : Curve.GetConstRefOfKeys())
	{
		Writer.BeginObject();
		Writer.Key(TEXT("interpMode"));
		Writer.String(InterpModes->GetNameStringByValue(Key.InterpMode));
		Writer.Key(TEXT("tangentMode"));
		Writer.String(TangentModes->GetNameStringByValue(Key.TangentMode));
		Writer.Key(TEXT("tangentWeightMode"));
		Writer.String(WeightModes->GetNameStringByValue(Key.TangentWeightMode));
		Writer.Key(TEXT("time"));
		Writer.Float(Key.Time);
		Writer.Key(TEXT("value"));
		Writer.Float(Key.Value);
		Writer.Key(TEXT("arriveTangent"));
		Writer.Float(Key.ArriveTangent);
		Writer.Key(TEXT("arriveTangentWeight"));
		Writer.Float(Key.ArriveTangentWeight);
		Writer.Key(TEXT("leaveTangent"));
		Writer.Float(Key.LeaveTangent);
		Writer.Key(TEXT("leaveTangentWeight"));
		Writer.Float(Key.LeaveTangentWeight);
		Writer.EndObject();
	}

	Writer.EndArray();
	Writer.Key(TEXT("preInfinityExtrap"));
	Writer.String(Extrapolations->GetNameStringByValue(Curve.PreInfinityExtrap));
	Writer.Key(TEXT("postInfinityExtrap"));
	Writer.String(Extrapolations->GetNameStringByValue(Curve.PostInfinityExtrap));
	Writer.Key(TEXT("defaultValue"));
	Writer.Float(Curve.GetDefaultValue());
	Writer.EndObject();
}

void FRocksAnimationDataWriter::WriteCurveFlags(const FAnimCurveBase& Curve, FRocksJsonWriter& Writer)
{
	Writer.Key(TEXT("name"));
	Writer.String(Curve.GetName().ToString());
	Writer.Key(TEXT("flags"));
	Writer.Int(Curve.GetCurveTypeFlags());
}

void FRocksAnimationDataWriter::WriteFloatCurves(TConstArrayView<FFloatCurve> Curves, FRocksJsonWriter& Writer)
{
	Writer.Key(TEXT("curves"));
	Writer.BeginArray();
	for (const FFloatCurve& Curve : Curves)
	{
		Writer.BeginObject();
		WriteCurveFlags(Curve, Writer);
		Writer.Key(TEXT("curve"));
		WriteRichCurve(Curve.FloatCurve, Writer);
		Writer.EndObject();
	}

	Writer.EndArray();
}

void FRocksAnimationDataWriter::WriteLink(const UAnimMontage& Montage, const FAnimLinkableElement& Element, FRocksJsonWriter& Writer)
{
	Writer.Key(TEXT("linkMethod"));
	switch (Element.GetLinkMethod())
	{
	case EAnimLinkMethod::Relative:
		Writer.String(TEXT("Relative"));
		break;
	case EAnimLinkMethod::Proportional:
		Writer.String(TEXT("Proportional"));
		break;
	default:
		Writer.String(TEXT("Absolute"));
		break;
	}

	Writer.Key(TEXT("linkSlot"));
	if (Montage.SlotAnimTracks.IsValidIndex(Element.GetSlotIndex()))
	{
		Writer.String(Montage.SlotAnimTracks[Element.GetSlotIndex()].SlotName.ToString());
	}
	else
	{
		Writer.Null();
	}
}

void FRocksAnimationDataWriter::WriteEvents(const UAnimSequenceBase& Asset, bool bMontage, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
{
	// 계산한 절대 시간·길이(7.3절)와 종류 클래스, notify 객체 덤프.
	Writer.Key(TEXT("events"));
	Writer.BeginArray();
	for (const FAnimNotifyEvent& Event : Asset.Notifies)
	{
		const UObject* Notify = Event.Notify != nullptr ? static_cast<const UObject*>(Event.Notify.Get()) : static_cast<const UObject*>(Event.NotifyStateClass.Get());
		Writer.BeginObject();
		Writer.Key(TEXT("time"));
		Writer.Float(Event.GetTriggerTime());
		Writer.Key(TEXT("duration"));
		Writer.Float(Event.GetDuration());
		Writer.Key(TEXT("track"));
		Writer.Int(Event.TrackIndex);
		Writer.Key(TEXT("name"));
		Writer.String(Event.NotifyName.IsNone() ? FString() : Event.NotifyName.ToString());
		Writer.Key(TEXT("type"));
		if (Notify != nullptr)
		{
			Writer.String(Notify->GetClass()->GetPathName());
		}
		else
		{
			Writer.Null();
		}

		Writer.Key(TEXT("triggerChance"));
		Writer.Float(Event.NotifyTriggerChance);
		Writer.Key(TEXT("triggerOnDedicatedServer"));
		Writer.Bool(Event.bTriggerOnDedicatedServer);
		Writer.Key(TEXT("triggerOnFollower"));
		Writer.Bool(Event.bTriggerOnFollower);
		Writer.Key(TEXT("triggerWeightThreshold"));
		Writer.Float(Event.TriggerWeightThreshold);
		Writer.Key(TEXT("filterType"));
		Writer.String(Event.NotifyFilterType == ENotifyFilterType::LOD ? TEXT("LOD") : TEXT("NoFiltering"));
		Writer.Key(TEXT("filterLod"));
		Writer.Int(Event.NotifyFilterLOD);
		if (bMontage)
		{
			// MontageTickType뿐 아니라 늘 branching point인 notify 클래스도 본다.
			Writer.Key(TEXT("immediate"));
			Writer.Bool(Event.IsBranchingPoint());
			WriteLink(*CastChecked<UAnimMontage>(&Asset), Event, Writer);
		}

		Writer.Key(TEXT("properties"));
		if (Notify != nullptr)
		{
			Dumper.DumpObject(Notify, Writer);
		}
		else
		{
			Writer.Null();
		}

		Writer.EndObject();
	}

	Writer.EndArray();

	Writer.Key(TEXT("eventTracks"));
	Writer.BeginArray();
	for (const FAnimNotifyTrack& Track : Asset.AnimNotifyTracks)
	{
		Writer.String(Track.TrackName.ToString());
	}

	Writer.EndArray();
}
