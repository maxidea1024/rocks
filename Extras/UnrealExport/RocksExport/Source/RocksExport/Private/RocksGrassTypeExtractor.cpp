#include "RocksGrassTypeExtractor.h"

#include "Engine/Engine.h"
#include "LandscapeGrassType.h"
#include "RocksAssetBody.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"

void FRocksGrassTypeExtractor::Extract(ULandscapeGrassType& GrassType, FRocksAssetBody& OutBody)
{
	FRocksPropertyDumper Dumper(&GrassType);
	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	Dumper.DumpObject(&GrassType, Settings);
	OutBody.Settings = Settings.FinishFragment();

	FRocksJsonWriter Data(FRocksJsonWriter::EStyle::Pretty, 1);
	Data.BeginObject();
	Data.Key(TEXT("usesQualityLevels"));
	Data.Bool(GEngine != nullptr && GEngine->UseGrassVarityPerQualityLevels);
	Data.EndObject();
	OutBody.Data = Data.FinishFragment();
	OutBody.References = Dumper.GetReferences();
}
