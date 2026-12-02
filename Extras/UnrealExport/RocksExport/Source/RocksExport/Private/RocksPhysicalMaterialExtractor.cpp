#include "RocksPhysicalMaterialExtractor.h"

#include "PhysicalMaterials/PhysicalMaterial.h"
#include "RocksAssetBody.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"

void FRocksPhysicalMaterialExtractor::Extract(UPhysicalMaterial& Material, FRocksAssetBody& OutBody)
{
	FRocksPropertyDumper Dumper(&Material);
	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	Dumper.DumpObject(&Material, Settings);
	OutBody.Settings = Settings.FinishFragment();
	OutBody.References = Dumper.GetReferences();
}
