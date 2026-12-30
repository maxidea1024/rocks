#include "RocksExporter.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "Curves/CurveFloat.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshLODSettings.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "LandscapeGrassType.h"
#include "Misc/EngineVersion.h"
#include "RocksAssetBody.h"
#include "RocksBundleWriter.h"
#include "RocksExportClosure.h"
#include "RocksExportCommon.h"
#include "RocksJsonWriter.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicalMaterials/PhysicalMaterialMask.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Retargeter/IKRetargeter.h"
#include "Rig/IKRigDefinition.h"
#include "RocksAnimMontageExtractor.h"
#include "RocksAnimSequenceExtractor.h"
#include "RocksBlendSpaceExtractor.h"
#include "RocksControlRigExtractor.h"
#include "RocksCurveFloatExtractor.h"
#include "RocksGrassTypeExtractor.h"
#include "RocksIkRetargeterExtractor.h"
#include "RocksIkRigExtractor.h"
#include "RocksMaterialBaker.h"
#include "RocksMaterialExtractor.h"
#include "RocksPhysicalMaterialExtractor.h"
#include "RocksPhysicalMaterialMaskExtractor.h"
#include "RocksPhysicsAssetExtractor.h"
#include "RocksSkeletalMeshExtractor.h"
#include "RocksSkeletalMeshLodSettingsExtractor.h"
#include "RocksSkeletonExtractor.h"
#include "RocksStaticMeshExtractor.h"
#include "RocksTextureExtractor.h"
#include "UObject/StrongObjectPtr.h"

namespace RocksExporterPrivate
{
	// 플러그인 서술자를 찾지 못했을 때의 버전 문자열이다(정상 설치에서는 쓰이지 않는다).
	static const TCHAR* const UnknownValue = TEXT("unknown");

	static const TCHAR* const MontageClass = TEXT("AnimMontage");
	static const TCHAR* const IkRigClass = TEXT("IKRigDefinition");
	static const TCHAR* const RetargeterClass = TEXT("IKRetargeter");
	static const TCHAR* const LodSettingsClass = TEXT("SkeletalMeshLODSettings");
	static const TCHAR* const MaskClass = TEXT("PhysicalMaterialMask");

	static FString PluginVersion()
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(RocksExport::PluginName);
		return Plugin.IsValid() ? Plugin->GetDescriptor().VersionName : FString(UnknownValue);
	}

	// 설치판(Launcher) 엔진에는 git commit이 없어 Perforce changelist 번호를 쓴다(11.7절). 소스 빌드처럼
	// changelist가 0이면 unknown이다.
	static FString EngineCommit()
	{
		const uint32 Changelist = FEngineVersion::Current().GetChangelist();
		return Changelist != 0 ? FString::Printf(TEXT("%u"), Changelist) : FString(UnknownValue);
	}

	static bool SubstrateEnabled()
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Substrate"));
		return Variable != nullptr && Variable->GetInt() != 0;
	}

	// [TextureImporter] RetainJpegFormat이다(4.3절, UE 기본 True — BaseEditor.ini).
	static bool RetainJpegFormat()
	{
		bool bRetain = true;
		GConfig->GetBool(TEXT("TextureImporter"), TEXT("RetainJpegFormat"), bRetain, GEditorIni);
		return bRetain;
	}

	// 덤프가 모은 참조를 의존 목록에 합친다(11.7절 4번 — 합집합, 둘 다면 Hard). 옛 경로(UE redirector)는 닫힘이 푼
	// redirect 표로 대상 경로·클래스를 정해 합친다(본문에는 저장된 옛 경로가 그대로 남고 bundle.json redirects가 잇는다
	// — 11.7절 21번). 표에 없는 redirector는 warning `UnresolvedRedirector`로 알리고 넣지 않는다. AssetRegistry가 모르는
	// 객체(에셋이 아닌 것)와 objectPath 문법을 어기는 경로는 넣지 않는다.
	static void MergeReferences(FRocksExportAsset& Asset, const TArray<FRocksPropertyDumper::FReference>& References, const TArray<FRocksExportRedirect>& Redirects)
	{
		IAssetRegistry& Registry = IAssetRegistry::GetChecked();
		bool bAdded = false;
		for (const FRocksPropertyDumper::FReference& Reference : References)
		{
			const FRocksExportRedirect* Redirect = Redirects.FindByPredicate([&Reference](const FRocksExportRedirect& Item) { return Item.From == Reference.Path; });
			const FString Path = Redirect != nullptr ? Redirect->To : Reference.Path;
			if (Path == Asset.ObjectPath)
			{
				continue;
			}

			FRocksExportDependency* Existing = Asset.Dependencies.FindByPredicate([&Path](const FRocksExportDependency& Dependency)
				{
					return Dependency.ObjectPath == Path;
				});
			if (Existing != nullptr)
			{
				Existing->bHard = Existing->bHard || Reference.bHard;
				continue;
			}

			const FAssetData Target = Registry.GetAssetByObjectPath(FSoftObjectPath(Path));
			if (!Target.IsValid() || !RocksIsValidExchangeObjectPath(Path))
			{
				continue;
			}

			if (Target.IsRedirector())
			{
				Asset.Diagnostics.Add({TEXT("UnresolvedRedirector"), RocksExport::SeverityWarning,
					FString::Printf(TEXT("reference %s is a redirector the dependency closure did not resolve and is not recorded"), *Path)});
				continue;
			}

			bool bInScope = false;
			Asset.Dependencies.Add({Path, RocksExchangeClassNameOfAsset(Target, bInScope), Reference.bHard});
			bAdded = true;
		}

		if (bAdded)
		{
			Asset.Dependencies.Sort([](const FRocksExportDependency& Left, const FRocksExportDependency& Right)
				{
					return FRocksJsonWriter::CompareUtf8(Left.ObjectPath, Right.ObjectPath) < 0;
				});
		}
	}

	// 범위 안 종류의 본문을 만든다(UX2a 텍스처, UX3a 정적 메시, UX7a 스켈레톤·스킨 메시, UX8a 애니메이션, UX4a 머티리얼 계열, UX9a 물리 재질, UX12a 물리 에셋, ACM9b 커브, ACM9c montage, AB7a Blend Space, UX13a 지형 grass 종류, IK7a IK rig, RTG9b 리타기터, UX14a LOD 설정, UX15a 물리 재질 마스크, CTR13a Control Rig). 로드 실패는 에셋 수준
	// error 진단이다. blob 쓰기 실패만 false다.
	static bool ExtractBody(FRocksExportAsset& Asset, const TArray<FRocksExportRedirect>& Redirects, int32 BakeSize, FRocksBundleWriter& Bundle,
		FRocksAssetBody& OutBody, FString& OutError)
	{
		const bool bTexture = FRocksTextureExtractor::IsTextureClass(Asset.ClassName);
		const bool bKnown = bTexture || Asset.ClassName == TEXT("StaticMesh") || Asset.ClassName == TEXT("Skeleton") || Asset.ClassName == TEXT("SkeletalMesh")
			|| Asset.ClassName == TEXT("AnimSequence") || FRocksMaterialExtractor::IsMaterialClass(Asset.ClassName) || Asset.ClassName == TEXT("PhysicalMaterial")
			|| Asset.ClassName == TEXT("PhysicsAsset") || Asset.ClassName == TEXT("CurveFloat") || Asset.ClassName == MontageClass || Asset.ClassName == TEXT("LandscapeGrassType")
			|| FRocksBlendSpaceExtractor::IsBlendSpaceClass(Asset.ClassName) || Asset.ClassName == IkRigClass
			|| Asset.ClassName == RetargeterClass || Asset.ClassName == LodSettingsClass || Asset.ClassName == MaskClass || Asset.ClassName == FRocksControlRigExtractor::ClassName;
		if (!Asset.bInScope || !bKnown)
		{
			return true;
		}

		UObject* Object = FSoftObjectPath(Asset.ObjectPath).TryLoad();
		bool bExtracted = true;
		if (UTexture* Texture = bTexture ? Cast<UTexture>(Object) : nullptr)
		{
			bExtracted = FRocksTextureExtractor::Extract(*Texture, Bundle, OutBody, OutError);
		}
		else if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Object))
		{
			bExtracted = FRocksStaticMeshExtractor::Extract(*StaticMesh, Bundle, OutBody, OutError);
		}
		else if (USkeleton* Skeleton = Cast<USkeleton>(Object))
		{
			FRocksSkeletonExtractor::Extract(*Skeleton, OutBody);
		}
		else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Object))
		{
			bExtracted = FRocksSkeletalMeshExtractor::Extract(*SkeletalMesh, Bundle, OutBody, OutError);
		}
		else if (UAnimSequence* Sequence = Cast<UAnimSequence>(Object))
		{
			bExtracted = FRocksAnimSequenceExtractor::Extract(*Sequence, Bundle, OutBody, OutError);
		}
		else if (Object != nullptr && FRocksMaterialExtractor::IsMaterialClass(Asset.ClassName))
		{
			bExtracted = FRocksMaterialExtractor::Extract(*Object, BakeSize, Bundle, OutBody, OutError);
		}
		else if (UPhysicalMaterial* PhysicalMaterial = Cast<UPhysicalMaterial>(Object))
		{
			FRocksPhysicalMaterialExtractor::Extract(*PhysicalMaterial, OutBody);
		}
		else if (UPhysicalMaterialMask* Mask = Cast<UPhysicalMaterialMask>(Object))
		{
			bExtracted = FRocksPhysicalMaterialMaskExtractor::Extract(*Mask, Bundle, OutBody, OutError);
		}
		else if (UPhysicsAsset* PhysicsAsset = Cast<UPhysicsAsset>(Object))
		{
			FRocksPhysicsAssetExtractor::Extract(*PhysicsAsset, OutBody);
		}
		else if (ULandscapeGrassType* GrassType = Cast<ULandscapeGrassType>(Object))
		{
			FRocksGrassTypeExtractor::Extract(*GrassType, OutBody);
		}
		else if (UCurveFloat* Curve = Cast<UCurveFloat>(Object))
		{
			FRocksCurveFloatExtractor::Extract(*Curve, OutBody);
		}
		else if (UAnimMontage* Montage = Cast<UAnimMontage>(Object))
		{
			FRocksAnimMontageExtractor::Extract(*Montage, OutBody);
		}
		else if (UBlendSpace* BlendSpace = Cast<UBlendSpace>(Object))
		{
			FRocksBlendSpaceExtractor::Extract(*BlendSpace, OutBody);
		}
		else if (UIKRigDefinition* Rig = Cast<UIKRigDefinition>(Object))
		{
			FRocksIkRigExtractor::Extract(*Rig, OutBody);
		}
		else if (UIKRetargeter* Retargeter = Cast<UIKRetargeter>(Object))
		{
			FRocksIkRetargeterExtractor::Extract(*Retargeter, OutBody);
		}
		else if (USkeletalMeshLODSettings* LodSettings = Cast<USkeletalMeshLODSettings>(Object))
		{
			FRocksSkeletalMeshLodSettingsExtractor::Extract(*LodSettings, OutBody);
		}
		else if (Object != nullptr && Asset.ClassName == FRocksControlRigExtractor::ClassName && FRocksControlRigExtractor::Extract(*Object, OutBody))
		{
			// 추출이 끝났다. 편집할 내용이 없는 에셋(쿠킹된 것)이면 아래의 LoadFailed다.
		}
		else
		{
			Asset.Diagnostics.Add({TEXT("LoadFailed"), RocksExport::SeverityError, FString::Printf(TEXT("the asset could not be loaded as %s"), *Asset.ClassName)});
			return true;
		}

		if (!bExtracted)
		{
			return false;
		}

		MergeReferences(Asset, OutBody.References, Redirects);
		Asset.Diagnostics.Append(OutBody.Diagnostics);
		return true;
	}

	// ISO 8601 UTC 초 단위 표기(예: 2026-11-22T09:30:00Z)다.
	static FString UtcNow()
	{
		const FDateTime Now = FDateTime::UtcNow();
		return FString::Printf(TEXT("%04d-%02d-%02dT%02d:%02d:%02dZ"), Now.GetYear(), Now.GetMonth(), Now.GetDay(), Now.GetHour(), Now.GetMinute(), Now.GetSecond());
	}
}

TArray<uint8> FRocksExporter::MakeBundleJson(const TArray<FRocksExportAsset>& Assets, const TArray<FRocksExportRedirect>& Redirects, const FString& CreatedUtc,
	bool bBaked)
{
	using namespace RocksExporterPrivate;

	const FEngineVersion& Engine = FEngineVersion::Current();
	FRocksJsonWriter Writer;
	Writer.BeginObject();
	Writer.Key(TEXT("formatVersion"));
	Writer.Int(RocksExport::BundleFormatVersion);

	Writer.Key(TEXT("exporter"));
	Writer.BeginObject();
	Writer.Key(TEXT("plugin"));
	Writer.String(RocksExport::PluginName);
	Writer.Key(TEXT("pluginVersion"));
	Writer.String(PluginVersion());
	Writer.Key(TEXT("engineVersion"));
	Writer.String(FString::Printf(TEXT("%u.%u.%u"), Engine.GetMajor(), Engine.GetMinor(), Engine.GetPatch()));
	Writer.Key(TEXT("engineCommit"));
	Writer.String(EngineCommit());
	Writer.EndObject();

	Writer.Key(TEXT("projectSettings"));
	Writer.BeginObject();
	Writer.Key(TEXT("substrate"));
	Writer.Bool(SubstrateEnabled());
	Writer.Key(TEXT("retainJpegFormat"));
	Writer.Bool(RetainJpegFormat());
	Writer.EndObject();

	// environment는 굽기(UX6)를 했을 때만 쓴다(3.4절).
	if (bBaked)
	{
		Writer.Key(TEXT("environment"));
		FRocksMaterialBaker::WriteEnvironment(Writer);
	}

	if (!CreatedUtc.IsEmpty())
	{
		Writer.Key(TEXT("createdUtc"));
		Writer.String(CreatedUtc);
	}

	Writer.Key(TEXT("assets"));
	Writer.BeginArray();
	for (const FRocksExportAsset& Asset : Assets)
	{
		Writer.BeginObject();
		Writer.Key(TEXT("objectPath"));
		Writer.String(Asset.ObjectPath);
		Writer.Key(TEXT("class"));
		Writer.String(Asset.ClassName);
		Writer.Key(TEXT("file"));
		Writer.String(FRocksBundleWriter::AssetFileForPackage(Asset.PackageName.ToString()));
		Writer.EndObject();
	}

	Writer.EndArray();

	Writer.Key(TEXT("redirects"));
	Writer.BeginArray();
	for (const FRocksExportRedirect& Redirect : Redirects)
	{
		Writer.BeginObject();
		Writer.Key(TEXT("from"));
		Writer.String(Redirect.From);
		Writer.Key(TEXT("to"));
		Writer.String(Redirect.To);
		Writer.EndObject();
	}

	Writer.EndArray();
	Writer.EndObject();
	return Writer.Finish();
}

TArray<uint8> FRocksExporter::MakeAssetJson(const FRocksExportAsset& Asset, const FRocksAssetBody& Body)
{
	FRocksJsonWriter Writer;
	Writer.BeginObject();
	Writer.Key(TEXT("objectPath"));
	Writer.String(Asset.ObjectPath);
	Writer.Key(TEXT("class"));
	Writer.String(Asset.ClassName);
	Writer.Key(TEXT("ueClass"));
	Writer.String(Asset.UeClass);

	Writer.Key(TEXT("dependencies"));
	Writer.BeginArray();
	for (const FRocksExportDependency& Dependency : Asset.Dependencies)
	{
		Writer.BeginObject();
		Writer.Key(TEXT("objectPath"));
		Writer.String(Dependency.ObjectPath);
		Writer.Key(TEXT("class"));
		Writer.String(Dependency.ClassName);
		Writer.Key(TEXT("kind"));
		Writer.String(Dependency.bHard ? TEXT("hard") : TEXT("soft"));
		Writer.EndObject();
	}

	Writer.EndArray();

	Writer.Key(TEXT("diagnostics"));
	Writer.BeginArray();
	for (const FRocksExportDiagnostic& Diagnostic : Asset.Diagnostics)
	{
		Writer.BeginObject();
		Writer.Key(TEXT("code"));
		Writer.String(Diagnostic.Code);
		Writer.Key(TEXT("severity"));
		Writer.String(Diagnostic.Severity);
		Writer.Key(TEXT("message"));
		Writer.String(Diagnostic.Message);
		Writer.EndObject();
	}

	Writer.EndArray();

	// 종류별 본문(4–8절)이다. 추출기가 없는 종류는 빈 객체다.
	const auto WritePart = [&Writer](const TCHAR* Key, const TArray<uint8>& Fragment)
	{
		Writer.Key(Key);
		if (Fragment.IsEmpty())
		{
			Writer.BeginObject();
			Writer.EndObject();
		}
		else
		{
			Writer.RawValue(Fragment);
		}
	};

	WritePart(TEXT("settings"), Body.Settings);
	WritePart(TEXT("data"), Body.Data);
	Writer.EndObject();
	return Writer.Finish();
}

bool FRocksExporter::Export(const FRocksExportOptions& Options, FRocksExportResult& OutResult)
{
	OutResult = FRocksExportResult();
	if (Options.OutputDirectory.IsEmpty())
	{
		OutResult.Error = TEXT("no output directory");
		return false;
	}

	// 굽기 인자는 공개 API에서도 본다(8.9절 1번 — 에디터 메뉴·다른 호출자가 nullrhi에서 굽기를 부르지 않게).
	if (Options.BakeSize != 0 && (Options.BakeSize < RocksExport::MinBakeSize || Options.BakeSize > RocksExport::MaxBakeSize))
	{
		OutResult.Error = FString::Printf(TEXT("bake size %d is outside %d-%d"), Options.BakeSize, RocksExport::MinBakeSize, RocksExport::MaxBakeSize);
		return false;
	}

	if (Options.BakeSize != 0 && !FRocksMaterialBaker::CanBake())
	{
		OutResult.Error = TEXT("material baking needs rendering (-AllowCommandletRendering, no -nullrhi)");
		return false;
	}

	if (Options.Selections.IsEmpty() && Options.SelectedAssets.IsEmpty())
	{
		OutResult.Error = TEXT("no assets selected");
		return false;
	}

	FRocksExportClosure Closure(IAssetRegistry::GetChecked(), Options.bClosure);
	for (const FString& Selection : Options.Selections)
	{
		if (!Closure.AddRoot(Selection, OutResult.Error))
		{
			return false;
		}
	}

	for (const FAssetData& Asset : Options.SelectedAssets)
	{
		if (!Closure.AddRootAsset(Asset, OutResult.Error))
		{
			return false;
		}
	}

	if (!Closure.Collect(OutResult.Error))
	{
		return false;
	}

	for (const FString& Skipped : Closure.GetSkipped())
	{
		UE_LOG(LogRocksExport, Warning, TEXT("%s: MultiAssetPackage its package holds several assets; exchange format v1 stores one asset per package, so it is not exported"), *Skipped);
	}

	FRocksBundleWriter Bundle;
	if (!Bundle.Begin(Options.OutputDirectory, OutResult.Error))
	{
		return false;
	}

	TArray<FRocksExportAsset> Assets = Closure.GetAssets();

	// montage는 로드될 때 스켈레톤에 없는 슬롯을 등록한다(UAnimMontage::PostLoad). 스켈레톤을 언제 추출하든 같은 슬롯
	// 그룹이 나오게, 묶음의 montage를 먼저 모두 로드해 내보내기가 끝날 때까지 잡아 둔다(21.2절).
	TArray<TStrongObjectPtr<UObject>> Montages;
	for (const FRocksExportAsset& Asset : Assets)
	{
		if (Asset.ClassName == RocksExporterPrivate::MontageClass)
		{
			Montages.Emplace(FSoftObjectPath(Asset.ObjectPath).TryLoad());
		}
	}

	bool bBaked = false;
	for (FRocksExportAsset& Asset : Assets)
	{
		FRocksAssetBody Body;
		if (!RocksExporterPrivate::ExtractBody(Asset, Closure.GetRedirects(), Options.BakeSize, Bundle, Body, OutResult.Error))
		{
			return false;
		}

		bBaked = bBaked || Body.bBaked;

		if (!Bundle.WriteAssetFile(Asset.PackageName.ToString(), MakeAssetJson(Asset, Body), OutResult.Error))
		{
			return false;
		}

		OutResult.UnsupportedCount += Asset.bInScope ? 0 : 1;
		OutResult.DiagnosticCount += Asset.Diagnostics.Num();
		for (const FRocksExportDiagnostic& Diagnostic : Asset.Diagnostics)
		{
			if (Diagnostic.Severity == RocksExport::SeverityInfo)
			{
				UE_LOG(LogRocksExport, Display, TEXT("%s: %s %s"), *Asset.ObjectPath, *Diagnostic.Code, *Diagnostic.Message);
			}
			else
			{
				UE_LOG(LogRocksExport, Warning, TEXT("%s: %s %s"), *Asset.ObjectPath, *Diagnostic.Code, *Diagnostic.Message);
			}
		}
	}

	const TArray<uint8> BundleJson = MakeBundleJson(Assets, Closure.GetRedirects(), RocksExporterPrivate::UtcNow(), bBaked);
	if (!Bundle.Commit(BundleJson, OutResult.Error))
	{
		return false;
	}

	OutResult.AssetCount = Closure.GetAssets().Num();
	OutResult.RedirectCount = Closure.GetRedirects().Num();
	OutResult.SkippedCount = Closure.GetSkipped().Num();
	OutResult.OutputDirectory = FPaths::ConvertRelativePathToFull(Options.OutputDirectory);
	return true;
}
