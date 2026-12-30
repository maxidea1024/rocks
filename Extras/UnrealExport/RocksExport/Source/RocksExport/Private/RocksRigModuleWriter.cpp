#include "RocksRigModuleWriter.h"

#include "ControlRig.h"
#include "ControlRigAssetReference.h"
#include "ControlRigEditorAsset.h"
#include "ControlRigOverride.h"
#include "ModularRigModel.h"
#include "RigVMCore/RigVMVariableDescription.h"
#include "RigVMEditorAsset.h"
#include "Rigs/RigHierarchy.h"
#include "RocksAssetBody.h"
#include "RocksControlRigExtractor.h"
#include "RocksExportCommon.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "RocksRigHierarchyWriter.h"
#include "RocksRigTypeTable.h"
#include "RocksRigValueWriter.h"
#include "UObject/StrongObjectPtr.h"

namespace RocksRigModuleWriterPrivate
{
	static const TCHAR* const NativePrefix = TEXT("/Script/");
	// 모듈의 이름과 그 안의 이름 사이다. 예: Arm/Root
	static const TCHAR* const ModuleSeparator = TEXT("/");

	// 덮어쓴 값이 있는 변수 하나다.
	struct FOverriddenVariable
	{
		const FRigVMGraphVariableDescription* Variable = nullptr;
		const FProperty* Property = nullptr;
		TArray<FString> Paths;
	};

	static TArray<FRigVMGraphVariableDescription> VariablesOf(const FControlRigAssetStrongReference& Rig)
	{
		const IRigVMEditorAssetInterface* Asset = Cast<IRigVMEditorAssetInterface>(Rig.GetEditorAsset());
		return Asset != nullptr ? Asset->GetAssetVariables() : TArray<FRigVMGraphVariableDescription>();
	}

	// 프로퍼티의 이름은 변수의 이름에서 쓸 수 없는 글자를 바꾼 것일 수 있다. 그래서 변수로 프로퍼티를 찾아 견준다.
	static const FRigVMGraphVariableDescription* FindVariable(const TArray<FRigVMGraphVariableDescription>& Variables, const FControlRigAssetStrongReference& Rig, const FName& PropertyName)
	{
		return Variables.FindByPredicate([&](const FRigVMGraphVariableDescription& Variable)
		{
			const FProperty* Property = Rig.FindVariablePropertyByName(Variable.Name);
			return Property != nullptr && Property->GetFName() == PropertyName;
		});
	}

	static bool IsPostConstruction(const FModularRigModel& Model, const FRigElementKey& Connector)
	{
		FString ModuleName;
		FString ConnectorName;
		if (!Connector.Name.ToString().Split(ModuleSeparator, &ModuleName, &ConnectorName, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
		{
			return false;
		}

		const FRigModuleReference* Module = Model.FindModule(*ModuleName);
		if (Module == nullptr)
		{
			return false;
		}

		const FControlRigAssetStrongReference Rig = Module->ControlRigAssetReference.LoadStrongReference(true);
		const URigHierarchy* Hierarchy = Rig.IsValid() ? Rig.GetDefaultHierarchy() : nullptr;
		const FRigConnectorElement* Element = Hierarchy != nullptr ? Hierarchy->Find<FRigConnectorElement>(FRigElementKey(*ConnectorName, ERigElementType::Connector)) : nullptr;
		return Element != nullptr && Element->IsPostConstructionConnector();
	}
}

FRocksRigModuleWriter::FRocksRigModuleWriter(const FModularRigModel& InModel, FRocksPropertyDumper& InDumper, FRocksRigTypeTable& InTypes, FRocksAssetBody& InBody)
	: Model(InModel)
	, Dumper(InDumper)
	, Types(InTypes)
	, Body(InBody)
{
}

void FRocksRigModuleWriter::WriteModules(FRocksJsonWriter& Writer)
{
	Writer.BeginArray();
	for (const FRigModuleReference& Module : Model.Modules)
	{
		WriteModule(Module, Writer);
	}

	Writer.EndArray();
}

void FRocksRigModuleWriter::WriteModule(const FRigModuleReference& Module, FRocksJsonWriter& Writer)
{
	using namespace RocksRigModuleWriterPrivate;

	const FString RigPath = FRocksControlRigExtractor::AssetPathOf(Module.ControlRigAssetReference.ToSoftObjectPath());
	FControlRigAssetStrongReference Rig;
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
			// UE에는 soft 경로지만 이것 없이는 조립 rig를 옮길 수 없다(28.2절).
			Body.References.Add({RigPath, true});
			Rig = Module.ControlRigAssetReference.LoadStrongReference(true);
		}
	}

	Writer.Key(TEXT("overrides"));
	WriteOverrides(Module, Rig, Writer);
	Writer.Key(TEXT("bindings"));
	WriteBindings(Module, Rig, Writer);
	Writer.EndObject();
}

void FRocksRigModuleWriter::WriteOverrides(const FRigModuleReference& Module, const FControlRigAssetStrongReference& Rig, FRocksJsonWriter& Writer)
{
	using namespace RocksRigModuleWriterPrivate;

	const TArray<FRigVMGraphVariableDescription> Variables = VariablesOf(Rig);
	const TStrongObjectPtr<UControlRig> Instance(!Module.ConfigOverrides.IsEmpty() && Rig.IsValid() ? Rig.CreateInstance(GetTransientPackage()) : nullptr);
	UStruct* Struct = Instance.IsValid() ? Instance->GetVariablesStruct() : nullptr;
	uint8* Memory = Instance.IsValid() ? Instance->GetVariablesMemory() : nullptr;

	// UE처럼 인스턴스의 기본값 위에 차례로 덮어쓴다.
	TArray<FOverriddenVariable> Overridden;
	for (const FControlRigOverrideValue& Override : Module.ConfigOverrides)
	{
		const FProperty* Root = Override.IsValid() ? Override.GetRootProperty() : nullptr;
		const FRigVMGraphVariableDescription* Variable = Root != nullptr ? FindVariable(Variables, Rig, Root->GetFName()) : nullptr;
		if (Variable == nullptr || Struct == nullptr || Memory == nullptr || !Override.CopyToSubject(Memory, Struct))
		{
			AddUnreadable(Module, FString::Printf(TEXT("the override %s"), *Override.GetPath()));
			continue;
		}

		FOverriddenVariable* Found = Overridden.FindByPredicate([&](const FOverriddenVariable& Item) { return Item.Variable == Variable; });
		if (Found == nullptr)
		{
			Found = &Overridden.AddDefaulted_GetRef();
			Found->Variable = Variable;
			// 배열 변수면 Root는 배열이 아니라 원소의 프로퍼티다. 이름이 같으므로 구조에서 변수의 것을 다시 찾는다.
			Found->Property = Struct->FindPropertyByName(Root->GetFName());
			check(Found->Property != nullptr);
		}

		Found->Paths.Add(Override.GetPath());
	}

	FRocksRigValueWriter Values(Dumper, Types);
	Writer.BeginArray();
	for (const FOverriddenVariable& Item : Overridden)
	{
		Writer.BeginObject();
		Writer.Key(TEXT("name"));
		Writer.String(Item.Variable->Name.ToString());
		Values.WriteVariableType(*Item.Variable, Writer);
		Writer.Key(TEXT("isPublic"));
		Writer.Bool(Item.Variable->bPublic);
		Writer.Key(TEXT("paths"));
		Writer.BeginArray();
		for (const FString& Path : Item.Paths)
		{
			Writer.String(Path);
		}

		Writer.EndArray();
		Writer.Key(TEXT("value"));
		Dumper.DumpValue(Item.Property, Item.Property->ContainerPtrToValuePtr<void>(Memory), Writer);
		Writer.EndObject();
	}

	Writer.EndArray();
}

void FRocksRigModuleWriter::WriteBindings(const FRigModuleReference& Module, const FControlRigAssetStrongReference& Rig, FRocksJsonWriter& Writer)
{
	using namespace RocksRigModuleWriterPrivate;

	const TArray<FRigVMGraphVariableDescription> Variables = VariablesOf(Rig);
	TArray<TPair<FString, FString>> Sorted;
	for (const TPair<FName, FString>& Binding : Module.Bindings)
	{
		Sorted.Emplace(Binding.Key.ToString(), Binding.Value);
	}

	Sorted.StableSort([](const TPair<FString, FString>& Left, const TPair<FString, FString>& Right) { return FRocksJsonWriter::CompareUtf8(Left.Key, Right.Key) < 0; });
	FRocksRigValueWriter Values(Dumper, Types);
	Writer.BeginArray();
	for (const TPair<FString, FString>& Binding : Sorted)
	{
		const FName Name(*Binding.Key);
		const FRigVMGraphVariableDescription* Variable = Variables.FindByPredicate([&](const FRigVMGraphVariableDescription& Item) { return Item.Name == Name; });
		if (Variable == nullptr)
		{
			AddUnreadable(Module, FString::Printf(TEXT("the binding of the variable %s"), *Binding.Key));
			continue;
		}

		Writer.BeginObject();
		Writer.Key(TEXT("variable"));
		Writer.String(Variable->Name.ToString());
		Values.WriteVariableType(*Variable, Writer);
		Writer.Key(TEXT("isPublic"));
		Writer.Bool(Variable->bPublic);
		Writer.Key(TEXT("source"));
		Writer.String(Binding.Value);
		Writer.EndObject();
	}

	Writer.EndArray();
}

void FRocksRigModuleWriter::WriteConnections(FRocksJsonWriter& Writer)
{
	using namespace RocksRigModuleWriterPrivate;

	Writer.BeginArray();
	for (const FModularRigSingleConnection& Connection : Model.Connections)
	{
		Writer.BeginObject();
		Writer.Key(TEXT("connector"));
		FRocksRigHierarchyWriter::WriteKey(Connection.Connector, Writer);
		Writer.Key(TEXT("isPostConstruction"));
		Writer.Bool(IsPostConstruction(Model, Connection.Connector));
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

void FRocksRigModuleWriter::AddUnreadable(const FRigModuleReference& Module, const FString& What)
{
	Body.Diagnostics.Add({TEXT("UnreadableRigValue"), RocksExport::SeverityWarning, FString::Printf(TEXT("%s of the module %s could not be read"), *What, *Module.Name.ToString())});
}
