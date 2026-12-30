#include "RocksControlRigExtractor.h"

#include "ControlRigEditorAsset.h"
#include "ControlRigRuntimeAsset.h"
#include "Misc/PackageName.h"
#include "RigVMCore/RigVMVariableDescription.h"
#include "RigVMEditorAsset.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigModuleDefines.h"
#include "RocksAssetBody.h"
#include "RocksExportCommon.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "RocksRigGraphWriter.h"
#include "RocksRigHierarchyWriter.h"
#include "RocksRigModuleWriter.h"
#include "RocksRigTypeTable.h"
#include "RocksRigValueWriter.h"

namespace RocksControlRigExtractorPrivate
{
	static const TCHAR* const GeneratedClassSuffix = TEXT("_C");

	// settings에 쓰는 프로퍼티다. 두 에셋 클래스에 같은 이름으로 있다.
	static const TCHAR* const SettingNames[] = {
		TEXT("PreviewSkeletalMesh"),
		TEXT("SourceHierarchyImport"),
		TEXT("SourceCurveImport"),
		TEXT("ShapeLibraries"),
		TEXT("RigModuleSettings"),
	};

	// 편집할 내용을 가진 객체다. 옛 에셋은 자신이고 새 에셋은 편집기 전용 하위 객체다.
	static UObject* EditorObjectOf(UObject& Asset)
	{
		UControlRigRuntimeAsset* Runtime = Cast<UControlRigRuntimeAsset>(&Asset);
		return Runtime != nullptr ? Runtime->GetEditorAsset() : &Asset;
	}

	static void WriteSettings(const UObject& Asset, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		Writer.BeginObject();
		for (const TCHAR* Name : SettingNames)
		{
			// 이름이 바뀌었으면 멈춘다(값이 말없이 빠지지 않게 한다).
			const FProperty* Property = FindFProperty<FProperty>(Asset.GetClass(), Name);
			check(Property != nullptr);
			Writer.Key(Name);
			Dumper.DumpValue(Property, Property->ContainerPtrToValuePtr<void>(&Asset), Writer);
		}

		Writer.EndObject();
	}

	static void WriteVariables(const IRigVMEditorAssetInterface& Rig, FRocksPropertyDumper& Dumper, FRocksRigTypeTable& Types, FRocksAssetBody& Body, FRocksJsonWriter& Writer)
	{
		FRocksRigValueWriter Values(Dumper, Types);
		Writer.BeginArray();
		for (const FRigVMGraphVariableDescription& Variable : Rig.GetAssetVariables())
		{
			if (!Values.WriteVariable(Variable, Writer))
			{
				Body.Diagnostics.Add({TEXT("UnreadableRigValue"), RocksExport::SeverityWarning, FString::Printf(TEXT("the value of the variable %s could not be read"), *Variable.Name.ToString())});
			}
		}

		Writer.EndArray();
	}
}

const TCHAR* const FRocksControlRigExtractor::ClassName = TEXT("ControlRig");

FString FRocksControlRigExtractor::AssetPathOf(const FSoftObjectPath& Path)
{
	using namespace RocksControlRigExtractorPrivate;

	if (Path.IsNull())
	{
		return FString();
	}

	const FString Package = Path.GetLongPackageName();
	const FString Name = Path.GetAssetName();
	const FString ShortName = FPackageName::GetShortName(Package);
	return Name == ShortName + GeneratedClassSuffix ? Package + TEXT(".") + ShortName : Path.GetWithoutSubPath().ToString();
}

bool FRocksControlRigExtractor::Extract(UObject& Asset, FRocksAssetBody& OutBody)
{
	using namespace RocksControlRigExtractorPrivate;

	UObject* EditorObject = EditorObjectOf(Asset);
	IControlRigEditorAssetInterface* Rig = Cast<IControlRigEditorAssetInterface>(EditorObject);
	IRigVMEditorAssetInterface* Graphs = Cast<IRigVMEditorAssetInterface>(EditorObject);
	URigHierarchy* Hierarchy = Rig != nullptr ? Rig->GetHierarchy() : nullptr;
	if (Graphs == nullptr || Hierarchy == nullptr)
	{
		return false;
	}

	FRocksPropertyDumper Dumper(&Asset);
	FRocksRigTypeTable Types;
	FRocksRigHierarchyWriter Elements(Dumper, OutBody.Diagnostics);
	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	WriteSettings(Asset, Dumper, Settings);
	OutBody.Settings = Settings.FinishFragment();

	FRocksJsonWriter Data(FRocksJsonWriter::EStyle::Pretty, 1);
	Data.BeginObject();
	Data.Key(TEXT("rigType"));
	// UE는 GetControlRigType의 값을 저장할 때에야 고친다. 저장하기 전의 rig도 맞도록 같은 규칙으로 정한다.
	const EControlRigType Type = Rig->IsControlRigModule() ? EControlRigType::RigModule : Rig->IsModularRig() ? EControlRigType::ModularRig : EControlRigType::IndependentRig;
	Data.String(StaticEnum<EControlRigType>()->GetNameStringByValue(int64(Type)));
	Data.Key(TEXT("elements"));
	Elements.Write(*Hierarchy, Data);
	Data.Key(TEXT("variables"));
	WriteVariables(*Graphs, Dumper, Types, OutBody, Data);
	Data.Key(TEXT("graphs"));
	FRocksRigGraphWriter(*Graphs, Asset.GetPathName(), Dumper, Types, OutBody).Write(Data);

	FRocksRigModuleWriter Modules(Rig->GetModularRigModel(), Dumper, Types, OutBody);
	Data.Key(TEXT("modules"));
	Modules.WriteModules(Data);
	Data.Key(TEXT("connections"));
	Modules.WriteConnections(Data);

	// 변수와 그래프와 모듈을 쓴 뒤라야 쓴 타입을 모두 안다.
	Data.Key(TEXT("types"));
	Types.Write(Data);
	Data.EndObject();
	OutBody.Data = Data.FinishFragment();
	OutBody.References.Append(Dumper.GetReferences());
	return true;
}
