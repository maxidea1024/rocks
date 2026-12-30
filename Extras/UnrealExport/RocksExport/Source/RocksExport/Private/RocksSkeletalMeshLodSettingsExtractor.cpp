#include "RocksSkeletalMeshLodSettingsExtractor.h"

#include "Engine/SkeletalMeshLODSettings.h"
#include "RocksAssetBody.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"

void FRocksSkeletalMeshLodSettingsExtractor::Extract(USkeletalMeshLODSettings& LodSettings, FRocksAssetBody& OutBody)
{
	FRocksPropertyDumper Dumper(&LodSettings);
	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	Dumper.DumpObject(&LodSettings, Settings);
	OutBody.Settings = Settings.FinishFragment();
	OutBody.References = Dumper.GetReferences();
}
