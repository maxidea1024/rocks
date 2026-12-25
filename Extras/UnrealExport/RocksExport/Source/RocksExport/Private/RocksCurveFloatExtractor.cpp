#include "RocksCurveFloatExtractor.h"

#include "Curves/CurveFloat.h"
#include "RocksAnimationDataWriter.h"
#include "RocksAssetBody.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"

void FRocksCurveFloatExtractor::Extract(UCurveFloat& Curve, FRocksAssetBody& OutBody)
{
	FRocksPropertyDumper Dumper(&Curve);
	Dumper.ExcludeProperty(FindFProperty<FProperty>(UCurveFloat::StaticClass(), GET_MEMBER_NAME_CHECKED(UCurveFloat, FloatCurve)));
	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	Dumper.DumpObject(&Curve, Settings);
	OutBody.Settings = Settings.FinishFragment();

	FRocksJsonWriter Data(FRocksJsonWriter::EStyle::Pretty, 1);
	Data.BeginObject();
	Data.Key(TEXT("curve"));
	FRocksAnimationDataWriter::WriteRichCurve(Curve.FloatCurve, Data);
	Data.EndObject();
	OutBody.Data = Data.FinishFragment();
	OutBody.References = Dumper.GetReferences();
}
