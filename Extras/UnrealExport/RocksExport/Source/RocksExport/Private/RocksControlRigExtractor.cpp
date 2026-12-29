#include "RocksControlRigExtractor.h"

#include "ControlRigEditorAsset.h"
#include "ControlRigOverride.h"
#include "ControlRigRuntimeAsset.h"
#include "Misc/PackageName.h"
#include "ModularRigModel.h"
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
#include "RocksRigTypeTable.h"
#include "RocksRigValueWriter.h"

namespace RocksControlRigExtractorPrivate
{
	static const TCHAR* const GeneratedClassSuffix = TEXT("_C");
	static const TCHAR* const NativePrefix = TEXT("/Script/");

	// settings에 쓰는 프로퍼티다. 두 에셋 클래스에 같은 이름으로 있다.
	static const TCHAR* const SettingNames[] = {
		TEXT("PreviewSkeletalMesh"),
		TEXT("SourceHierarchyImport"),
		TEXT("SourceCurveImport"),
		TEXT("ShapeLibraries"),
		TEXT("RigModuleSettings"),
	};

	static bool IsUtf8Less(const FString& Left, const FString& Right)
	{
		return FRocksJsonWriter::CompareUtf8(Left, Right) < 0;
	}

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

	static void WriteOverrides(const FString& ModuleName, const FControlRigOverrideContainer& Overrides, FRocksPropertyDumper& Dumper, FRocksAssetBody& Body, FRocksJsonWriter& Writer)
	{
		Writer.BeginArray();
		for (const FControlRigOverrideValue& Override : Overrides)
		{
			const FProperty* Property = Override.GetLeafProperty();
			if (!Override.IsValid() || Property == nullptr || Override.GetData() == nullptr)
			{
				Body.Diagnostics.Add({TEXT("UnreadableRigValue"), RocksExport::SeverityWarning, FString::Printf(TEXT("the override %s of the module %s could not be read"), *Override.GetPath(), *ModuleName)});
				continue;
			}

			Writer.BeginObject();
			Writer.Key(TEXT("path"));
			Writer.String(Override.GetPath());
			Writer.Key(TEXT("value"));
			Dumper.DumpValue(Property, Override.GetData(), Writer);
			Writer.EndObject();
		}

		Writer.EndArray();
	}

	static void WriteBindings(const TMap<FName, FString>& Bindings, FRocksJsonWriter& Writer)
	{
		TArray<TPair<FString, FString>> Sorted;
		for (const TPair<FName, FString>& Binding : Bindings)
		{
			Sorted.Emplace(Binding.Key.ToString(), Binding.Value);
		}

		Sorted.StableSort([](const TPair<FString, FString>& Left, const TPair<FString, FString>& Right) { return IsUtf8Less(Left.Key, Right.Key); });
		Writer.BeginArray();
		for (const TPair<FString, FString>& Binding : Sorted)
		{
			Writer.BeginObject();
			Writer.Key(TEXT("variable"));
			Writer.String(Binding.Key);
			Writer.Key(TEXT("source"));
			Writer.String(Binding.Value);
			Writer.EndObject();
		}

		Writer.EndArray();
	}

	static void WriteModule(const FRigModuleReference& Module, FRocksPropertyDumper& Dumper, FRocksAssetBody& Body, FRocksJsonWriter& Writer)
	{
		const FString RigPath = FRocksControlRigExtractor::AssetPathOf(Module.ControlRigAssetReference.ToSoftObjectPath());
		Writer.BeginObject();
		Writer.Key(TEXT("name"));
		Writer.String(Module.Name.ToString());
		Writer.Key(TEXT("parent"));
		Writer.String(Module.ParentModuleName.IsNone() ? FString() : Module.ParentModuleName.ToString());
		Writer.Key(TEXT("rig"));
		if (RigPath.IsEmpty())
		{
			Writer.Null();
		}
		else
		{
			Writer.BeginObject();
			Writer.Key(TEXT("objectPath"));
			Writer.String(RigPath);
			Writer.EndObject();

			if (RigPath.StartsWith(NativePrefix))
			{
				// C++로 짠 rig는 에셋이 아니라 내보낼 것이 없다.
				Body.Diagnostics.Add({TEXT("NativeRigModule"), RocksExport::SeverityWarning, FString::Printf(TEXT("the module %s uses the native rig %s, which cannot be exported"), *Module.Name.ToString(), *RigPath)});
			}
			else
			{
				// UE에는 soft 경로지만 이것 없이는 조립 rig를 옮길 수 없다(27.2절).
				Body.References.Add({RigPath, true});
			}
		}

		Writer.Key(TEXT("overrides"));
		WriteOverrides(Module.Name.ToString(), Module.ConfigOverrides, Dumper, Body, Writer);
		Writer.Key(TEXT("bindings"));
		WriteBindings(Module.Bindings, Writer);
		Writer.EndObject();
	}

	static void WriteConnections(const FModularRigConnections& Connections, FRocksJsonWriter& Writer)
	{
		Writer.BeginArray();
		for (const FModularRigSingleConnection& Connection : Connections)
		{
			Writer.BeginObject();
			Writer.Key(TEXT("connector"));
			FRocksRigHierarchyWriter::WriteKey(Connection.Connector, Writer);
			Writer.Key(TEXT("targets"));
			Writer.BeginArray();
			for (const FRigElementKey& Target : Connection.Targets)
			{
				FRocksRigHierarchyWriter::WriteKey(Target, Writer);
			}

			Writer.EndArray();
			Writer.EndObject();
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
	Data.String(StaticEnum<EControlRigType>()->GetNameStringByValue(int64(Rig->GetControlRigType())));
	Data.Key(TEXT("elements"));
	Elements.Write(*Hierarchy, Data);
	Data.Key(TEXT("variables"));
	WriteVariables(*Graphs, Dumper, Types, OutBody, Data);
	Data.Key(TEXT("graphs"));
	FRocksRigGraphWriter(*Graphs, Asset.GetPathName(), Dumper, Types, OutBody).Write(Data);

	const FModularRigModel& Model = Rig->GetModularRigModel();
	Data.Key(TEXT("modules"));
	Data.BeginArray();
	for (const FRigModuleReference& Module : Model.Modules)
	{
		WriteModule(Module, Dumper, OutBody, Data);
	}

	Data.EndArray();
	Data.Key(TEXT("connections"));
	WriteConnections(Model.Connections, Data);

	// 변수와 그래프를 쓴 뒤라야 쓴 타입을 모두 안다.
	Data.Key(TEXT("types"));
	Types.Write(Data);
	Data.EndObject();
	OutBody.Data = Data.FinishFragment();
	OutBody.References.Append(Dumper.GetReferences());
	return true;
}
