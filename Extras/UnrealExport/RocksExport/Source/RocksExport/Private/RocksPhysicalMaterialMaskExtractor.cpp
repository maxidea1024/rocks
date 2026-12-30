#include "RocksPhysicalMaterialMaskExtractor.h"

#include "Engine/Texture.h"
#include "PhysicalMaterials/PhysicalMaterialMask.h"
#include "RocksAssetBody.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "RocksTextureExtractor.h"

bool FRocksPhysicalMaterialMaskExtractor::Extract(UPhysicalMaterialMask& Mask, FRocksBundleWriter& Bundle, FRocksAssetBody& OutBody, FString& OutError)
{
	FRocksPropertyDumper Dumper(&Mask);
	Dumper.ExcludeProperty(FindFProperty<FProperty>(UPhysicalMaterialMask::StaticClass(), GET_MEMBER_NAME_CHECKED(UPhysicalMaterialMask, MaskTexture)));
	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	Dumper.DumpObject(&Mask, Settings);
	OutBody.Settings = Settings.FinishFragment();
	OutBody.References = Dumper.GetReferences();

	FRocksJsonWriter Data(FRocksJsonWriter::EStyle::Pretty, 1);
	Data.BeginObject();
	Data.Key(TEXT("mask"));
	if (UTexture* Texture = Mask.MaskTexture)
	{
		if (!FRocksTextureExtractor::WriteSourceValue(*Texture, Bundle, Data, OutBody, OutError))
		{
			return false;
		}
	}
	else
	{
		Data.Null();
	}

	Data.EndObject();
	OutBody.Data = Data.FinishFragment();
	return true;
}
