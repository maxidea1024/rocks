#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PhysicalMaterials/PhysicalMaterialMask.h"
#include "RocksAssetBody.h"
#include "RocksBundleWriter.h"
#include "RocksExportClosure.h"
#include "RocksExportGoldenLibrary.h"
#include "RocksExportSelfTest.h"
#include "RocksJsonWriter.h"
#include "RocksPhysicalMaterialMaskExtractor.h"
#include "RocksPropertyDumper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

namespace RocksExportMaskTestPrivate
{
	// 저장하지 않는 임시 에셋이다.
	static const TCHAR* const MaskPackage = TEXT("/Temp/RocksExportSelfTest/PMM_Test");
	static const TCHAR* const EmptyPackage = TEXT("/Temp/RocksExportSelfTest/PMM_Empty");
	static constexpr int32 MaskWidth = 8;
	static constexpr int32 MaskHeight = 2;
	static constexpr int32 PixelBytes = 4;

	static void Expect(TArray<FString>& Errors, bool bCondition, const FString& What)
	{
		if (!bCondition)
		{
			Errors.Add(What);
		}
	}

	static FString ToText(const TArray<uint8>& Bytes)
	{
		const FUTF8ToTCHAR Converted(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num());
		return FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	}

	static TSharedPtr<FJsonObject> Parse(const TArray<uint8>& Bytes)
	{
		TSharedPtr<FJsonObject> Object;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ToText(Bytes)), Object) ? Object : nullptr;
	}

	static FString Dump(UObject& Object)
	{
		FRocksPropertyDumper Dumper(&Object);
		FRocksJsonWriter Writer(FRocksJsonWriter::EStyle::Compact);
		Dumper.DumpObject(&Object, Writer);
		return ToText(Writer.Finish());
	}

	static bool HasMask(const FRocksAssetBody& Body, EJson Type)
	{
		const TSharedPtr<FJsonObject> Data = Parse(Body.Data);
		const TSharedPtr<FJsonValue> Value = Data.IsValid() ? Data->TryGetField(TEXT("mask")) : nullptr;
		return Value.IsValid() && Value->Type == Type;
	}

	// data.mask의 값과 픽셀 blob이 텍스처의 원본과 같은지 본다.
	static void CheckPicture(TArray<FString>& Errors, const FJsonObject& Picture, const FString& Output)
	{
		Expect(Errors, Picture.GetStringField(TEXT("format")) == TEXT("BGRA8") && Picture.GetIntegerField(TEXT("numLayers")) == 1, TEXT("mask picture format"));
		const TArray<TSharedPtr<FJsonValue>>& Blocks = Picture.GetArrayField(TEXT("blocks"));
		Expect(Errors, Blocks.Num() == 1, TEXT("mask picture blocks"));
		if (Blocks.Num() != 1)
		{
			return;
		}

		const TSharedPtr<FJsonObject> Block = Blocks[0]->AsObject();
		const TArray<TSharedPtr<FJsonValue>>& Mips = Block->GetArrayField(TEXT("mips"));
		Expect(Errors, Block->GetIntegerField(TEXT("sizeX")) == MaskWidth && Block->GetIntegerField(TEXT("sizeY")) == MaskHeight && Mips.Num() == 1, TEXT("mask picture size"));
		if (Mips.Num() != 1)
		{
			return;
		}

		const TArray<TSharedPtr<FJsonValue>>& Layers = Mips[0]->AsObject()->GetArrayField(TEXT("pixels"));
		Expect(Errors, Layers.Num() == 1, TEXT("mask picture layers"));
		FString Hex;
		if (Layers.Num() != 1 || !Layers[0]->AsObject()->TryGetStringField(TEXT("blob"), Hex))
		{
			Errors.Add(TEXT("mask picture blob"));
			return;
		}

		TArray<uint8> Pixels;
		const bool bLoaded = FFileHelper::LoadFileToArray(Pixels, *(Output / FRocksBundleWriter::BlobFileForHex(Hex)));
		Expect(Errors, bLoaded && Pixels.Num() == MaskWidth * MaskHeight * PixelBytes, TEXT("mask picture bytes"));
		if (bLoaded && Pixels.Num() == MaskWidth * MaskHeight * PixelBytes)
		{
			// BGRA 순서다. 윗줄 첫 칸은 빨강이고 아랫줄 첫 칸은 검정, 그다음은 흰색이다.
			const uint8 Red[] = {0, 0, 255, 255};
			const uint8 Black[] = {0, 0, 0, 255};
			const uint8 White[] = {255, 255, 255, 255};
			const uint8* const Second = Pixels.GetData() + MaskWidth * PixelBytes;
			Expect(Errors, FMemory::Memcmp(Pixels.GetData(), Red, PixelBytes) == 0 && FMemory::Memcmp(Second, Black, PixelBytes) == 0
				&& FMemory::Memcmp(Second + PixelBytes, White, PixelBytes) == 0, TEXT("mask picture colors"));
		}
	}
}

void RocksExportSelfTest::RunPhysicalMaterialMaskExtraction(TArray<FString>& Errors)
{
	using namespace RocksExportMaskTestPrivate;

	bool bInScope = false;
	Expect(Errors, RocksExchangeClassName(UPhysicalMaterialMask::StaticClass(), bInScope) == TEXT("PhysicalMaterialMask") && bInScope, TEXT("UPhysicalMaterialMask is not in scope"));

	const FString Output = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("RocksExportSelfTest/Mask/Mask.rxbundle"));
	IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Output), false, true);
	FRocksBundleWriter Bundle;
	FString Error;
	Expect(Errors, Bundle.Begin(Output, Error), FString::Printf(TEXT("mask bundle: %s"), *Error));

	UPhysicalMaterialMask* Mask = NewObject<UPhysicalMaterialMask>(CreatePackage(MaskPackage), TEXT("PMM_Test"), RF_Public | RF_Standalone);
	URocksExportGoldenLibrary::FillMaterialMask(*Mask);
	const FString Before = Dump(*Mask);
	FRocksAssetBody Body;
	FRocksAssetBody Again;
	Expect(Errors, FRocksPhysicalMaterialMaskExtractor::Extract(*Mask, Bundle, Body, Error)
		&& FRocksPhysicalMaterialMaskExtractor::Extract(*Mask, Bundle, Again, Error), FString::Printf(TEXT("mask extraction: %s"), *Error));
	Expect(Errors, Dump(*Mask) == Before, TEXT("mask extraction changed the asset"));
	Expect(Errors, Body.Settings == Again.Settings && Body.Data == Again.Data, TEXT("mask extraction is not deterministic"));
	Expect(Errors, Body.Diagnostics.IsEmpty(), TEXT("mask extraction reported a problem"));
	const FString TexturePath = Mask->MaskTexture->GetPathName();
	Expect(Errors, !Body.References.ContainsByPredicate([&TexturePath](const FRocksPropertyDumper::FReference& Item) { return Item.Path == TexturePath; }),
		TEXT("the mask texture is a reference"));

	const TSharedPtr<FJsonObject> Settings = Parse(Body.Settings);
	Expect(Errors, Settings.IsValid() && !Settings->HasField(TEXT("MaskTexture")) && Settings->GetIntegerField(TEXT("UVChannelIndex")) == 1
		&& Settings->GetStringField(TEXT("AddressX")) == TEXT("TA_Clamp") && Settings->GetStringField(TEXT("AddressY")) == TEXT("TA_Mirror"), TEXT("mask settings"));

	// 그림이 없는 마스크는 null이고 문제가 아니다. 원본이 없는 그림은 null과 진단이다.
	UPhysicalMaterialMask* Empty = NewObject<UPhysicalMaterialMask>(CreatePackage(EmptyPackage), TEXT("PMM_Empty"), RF_Public | RF_Standalone);
	FRocksAssetBody EmptyBody;
	Expect(Errors, FRocksPhysicalMaterialMaskExtractor::Extract(*Empty, Bundle, EmptyBody, Error) && EmptyBody.Diagnostics.IsEmpty() && HasMask(EmptyBody, EJson::Null),
		TEXT("mask without a picture"));
	Empty->MaskTexture = NewObject<UTexture2D>(Empty->GetOutermost(), TEXT("PMM_Empty_Mask"), RF_NoFlags);
	FRocksAssetBody BrokenBody;
	Expect(Errors, FRocksPhysicalMaterialMaskExtractor::Extract(*Empty, Bundle, BrokenBody, Error) && HasMask(BrokenBody, EJson::Null)
		&& BrokenBody.Diagnostics.Num() == 1 && BrokenBody.Diagnostics[0].Code == TEXT("NoSourceData"), TEXT("mask whose picture has no source"));

	// blob 파일은 묶음을 완성한 뒤 출력 자리에 있다.
	const FTCHARToUTF8 Manifest(TEXT("{}"));
	Expect(Errors, Bundle.Commit(TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Manifest.Get()), Manifest.Length()), Error), FString::Printf(TEXT("mask bundle commit: %s"), *Error));
	const TSharedPtr<FJsonObject> Data = Parse(Body.Data);
	const TSharedPtr<FJsonObject>* Picture = nullptr;
	const bool bPicture = Data.IsValid() && Data->TryGetObjectField(TEXT("mask"), Picture);
	Expect(Errors, bPicture, TEXT("mask picture missing"));
	if (bPicture)
	{
		CheckPicture(Errors, **Picture, Output);
	}

	for (UPhysicalMaterialMask* Item : {Mask, Empty})
	{
		Item->ClearFlags(RF_Public | RF_Standalone);
		Item->MarkAsGarbage();
	}
}
