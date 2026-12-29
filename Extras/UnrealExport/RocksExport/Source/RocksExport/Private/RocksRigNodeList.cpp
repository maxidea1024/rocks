#include "RocksRigNodeList.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "RigVMCore/RigVMDispatchFactory.h"
#include "RigVMCore/RigVMExecuteContext.h"
#include "RigVMCore/RigVMRegistry.h"
#include "RigVMCore/RigVMStruct.h"
#include "RigVMTypeUtils.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "RocksRigTypeTable.h"
#include "RocksRigValueWriter.h"
#include "UObject/StructOnScope.h"

namespace RocksRigNodeListPrivate
{
	static const TCHAR* const Plugins[] = {
		TEXT("RigVM"),
		TEXT("ControlRig"),
		TEXT("ControlRigSpline"),
		TEXT("FullBodyIK"),
	};

	// 이보다 많은 타입을 받는 인자는 목록을 적지 않고 "isWildcard"로 적는다(UE의 JSON 도구와 같은 기준).
	static constexpr int32 MaxListedTypes = 16;

	static bool IsUtf8Less(const FString& Left, const FString& Right)
	{
		return FRocksJsonWriter::CompareUtf8(Left, Right) < 0;
	}

	static bool CollectPackages(TSet<FString>& OutPackages, FString& OutError)
	{
		for (const TCHAR* Name : Plugins)
		{
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Name);
			if (!Plugin.IsValid() || !Plugin->IsEnabled())
			{
				OutError = FString::Printf(TEXT("the plugin %s must be enabled to list the rig nodes"), Name);
				return false;
			}

			for (const FModuleDescriptor& Module : Plugin->GetDescriptor().Modules)
			{
				OutPackages.Add(TEXT("/Script/") + Module.Name.ToString());
			}
		}

		return true;
	}

	static FString DirectionName(ERigVMPinDirection Direction)
	{
		return StaticEnum<ERigVMPinDirection>()->GetNameStringByValue(int64(Direction));
	}

	static void BeginPin(const FString& Name, ERigVMPinDirection Direction, FRocksJsonWriter& Writer)
	{
		Writer.BeginObject();
		Writer.Key(TEXT("name"));
		Writer.String(Name);
		Writer.Key(TEXT("direction"));
		Writer.String(DirectionName(Direction));
	}

	static void WriteFlag(const TCHAR* Key, bool bValue, FRocksJsonWriter& Writer)
	{
		if (bValue)
		{
			Writer.Key(Key);
			Writer.Bool(true);
		}
	}

	static void WriteUpgrade(const FRigVMStructUpgradeInfo& Upgrade, FRocksJsonWriter& Writer)
	{
		if (Upgrade.IsValid())
		{
			Writer.Key(TEXT("upgradesTo"));
			Writer.String(Upgrade.GetNewStruct()->GetPathName());
		}
	}

	static void WriteUnit(const UScriptStruct& Struct, FRocksPropertyDumper& Dumper, FRocksRigValueWriter& Values, FRocksJsonWriter& Writer)
	{
		const FStructOnScope Instance(&Struct);
		const FRigVMStruct* Node = reinterpret_cast<const FRigVMStruct*>(Instance.GetStructMemory());
		WriteFlag(TEXT("isDeprecated"), Struct.HasMetaDataHierarchical(FRigVMStruct::DeprecatedMetaName) != nullptr, Writer);
		WriteUpgrade(Node->GetUpgradeInfo(), Writer);
		Writer.Key(TEXT("pins"));
		Writer.BeginArray();
		for (TFieldIterator<FProperty> It(&Struct); It; ++It)
		{
			FProperty* Property = *It;
			const ERigVMPinDirection Direction = FRigVMStruct::GetPinDirectionFromProperty(Property);
			if (Direction == ERigVMPinDirection::Hidden || Direction == ERigVMPinDirection::Invalid)
			{
				continue;
			}

			const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
			const bool bExecute = StructProperty != nullptr && StructProperty->Struct->IsChildOf(FRigVMExecutePin::StaticStruct());
			BeginPin(Property->GetName(), Direction, Writer);
			Values.WriteType(RigVMTypeUtils::GetCPPTypeFromProperty(Property), RigVMTypeUtils::GetCPPTypeObjectFromProperty(Property), Writer);
			WriteFlag(TEXT("isExecute"), bExecute, Writer);
			WriteFlag(TEXT("isConstant"), Property->HasMetaData(FRigVMStruct::ConstantMetaName), Writer);
			if (!bExecute && Direction != ERigVMPinDirection::Output)
			{
				Writer.Key(TEXT("value"));
				Dumper.DumpValue(Property, Property->ContainerPtrToValuePtr<void>(Instance.GetStructMemory()), Writer);
			}

			Writer.EndObject();
		}

		Writer.EndArray();
	}

	// 레지스트리의 자물쇠를 쥔 채로는 인자의 타입만 모은다. 값과 이름을 구하는 함수는 자물쇠를 다시 잡는다.
	struct FArgument
	{
		FName Name;
		ERigVMPinDirection Direction = ERigVMPinDirection::Invalid;
		TArray<FRigVMTemplateArgumentType> Types;
		TRigVMTypeIndex SingleType = INDEX_NONE;
		bool bExecute = false;
	};

	static TArray<FArgument> CollectArguments(const FRigVMDispatchFactory& Factory)
	{
		TArray<FArgument> Arguments;
		FRigVMRegistryReadLock Registry;
		for (const FRigVMExecuteArgument& Execute : Factory.GetExecuteArguments_NoLock(FRigVMDispatchContext(), Registry))
		{
			FArgument& Argument = Arguments.AddDefaulted_GetRef();
			Argument.Name = Execute.Name;
			Argument.Direction = Execute.Direction;
			Argument.bExecute = true;
		}

		for (const FRigVMTemplateArgumentInfo& Info : Factory.GetArgumentInfos(Registry))
		{
			if (Info.Direction == ERigVMPinDirection::Hidden || Info.Direction == ERigVMPinDirection::Invalid)
			{
				continue;
			}

			const TArray<TRigVMTypeIndex> Types = Info.GetArgument_NoLock(Registry).GetSupportedTypeIndices_NoLock({}, Registry);
			FArgument& Argument = Arguments.AddDefaulted_GetRef();
			Argument.Name = Info.Name;
			Argument.Direction = Info.Direction;
			Argument.SingleType = Types.Num() == 1 ? Types[0] : TRigVMTypeIndex(INDEX_NONE);
			if (Types.Num() <= MaxListedTypes)
			{
				for (const TRigVMTypeIndex Type : Types)
				{
					Argument.Types.Add(Registry->GetType_NoLock(Type));
				}
			}
		}

		return Arguments;
	}

	static void WriteDispatch(const FRigVMDispatchFactory& Factory, FRocksRigValueWriter& Values, FRocksJsonWriter& Writer)
	{
		WriteFlag(TEXT("isDeprecated"), Factory.GetScriptStruct()->HasMetaDataHierarchical(FRigVMStruct::DeprecatedMetaName) != nullptr, Writer);
		Writer.Key(TEXT("pins"));
		Writer.BeginArray();
		for (const FArgument& Argument : CollectArguments(Factory))
		{
			BeginPin(Argument.Name.ToString(), Argument.Direction, Writer);
			if (Argument.bExecute)
			{
				WriteFlag(TEXT("isExecute"), true, Writer);
			}
			else if (Argument.Types.Num() == 1)
			{
				const FRigVMTemplateArgumentType& Type = Argument.Types[0];
				const FString CppType = Type.CPPType.ToString();
				Values.WriteType(CppType, Type.CPPTypeObject, Writer);
				const bool bTakesValue = Argument.Direction != ERigVMPinDirection::Output && !Type.IsWildCard();
				const bool bUnreadable = bTakesValue && !Values.WriteText(CppType, Type.CPPTypeObject, Factory.GetArgumentDefaultValue(Argument.Name, Argument.SingleType), Writer);
				WriteFlag(TEXT("isUnreadable"), bUnreadable, Writer);
			}
			else if (Argument.Types.IsEmpty())
			{
				WriteFlag(TEXT("isWildcard"), true, Writer);
			}
			else
			{
				TArray<FString> Names;
				for (const FRigVMTemplateArgumentType& Type : Argument.Types)
				{
					Names.Add(Type.CPPType.ToString());
				}

				Names.StableSort(IsUtf8Less);
				Writer.Key(TEXT("types"));
				Writer.BeginArray();
				for (const FString& Name : Names)
				{
					Writer.String(Name);
				}

				Writer.EndArray();
			}

			Writer.EndObject();
		}

		Writer.EndArray();
	}
}

bool FRocksRigNodeList::Build(TArray<uint8>& OutBytes, FString& OutError)
{
	using namespace RocksRigNodeListPrivate;

	TSet<FString> Packages;
	if (!CollectPackages(Packages, OutError))
	{
		return false;
	}

	FRigVMRegistry& Registry = FRigVMRegistry::Get();
	Registry.RefreshEngineTypesIfRequired();

	// 구조의 경로 → factory다. 노드(Unit)는 nullptr다. 한 구조에 함수가 여럿일 수 있어 겹친 것은 하나로 본다.
	TMap<FString, const FRigVMDispatchFactory*> Nodes;
	TMap<FString, const UScriptStruct*> Structs;
	for (const FRigVMFunction& Function : Registry.GetFunctions())
	{
		if (Function.Factory == nullptr && Function.Struct != nullptr && Packages.Contains(Function.Struct->GetPackage()->GetName()))
		{
			const FString Path = Function.Struct->GetPathName();
			Nodes.Add(Path, nullptr);
			Structs.Add(Path, Function.Struct);
		}
	}

	for (const FRigVMDispatchFactory* Factory : Registry.GetFactories())
	{
		const UScriptStruct* Struct = Factory->GetScriptStruct();
		if (Packages.Contains(Struct->GetPackage()->GetName()))
		{
			Nodes.Add(Struct->GetPathName(), Factory);
			Structs.Add(Struct->GetPathName(), Struct);
		}
	}

	Nodes.KeySort(IsUtf8Less);
	FRocksPropertyDumper Dumper(nullptr);
	FRocksRigTypeTable Types;
	FRocksRigValueWriter Values(Dumper, Types);
	FRocksJsonWriter Writer;
	Writer.BeginObject();
	Writer.Key(TEXT("engineVersion"));
	Writer.String(FEngineVersion::Current().ToString(EVersionComponent::Patch));
	Writer.Key(TEXT("nodes"));
	Writer.BeginArray();
	for (const TPair<FString, const FRigVMDispatchFactory*>& Node : Nodes)
	{
		const UScriptStruct& Struct = *Structs.FindChecked(Node.Key);
		Writer.BeginObject();
		Writer.Key(TEXT("type"));
		Writer.String(Node.Key);
		Writer.Key(TEXT("kind"));
		Writer.String(Node.Value != nullptr ? TEXT("Dispatch") : TEXT("Unit"));
		Writer.Key(TEXT("title"));
		// 표시 문자열은 편집기의 언어마다 다르므로 원문을 쓴다.
		Writer.String(Struct.HasMetaData(TEXT("DisplayName")) ? Struct.GetMetaData(TEXT("DisplayName")) : Struct.GetName());
		if (Node.Value != nullptr)
		{
			WriteDispatch(*Node.Value, Values, Writer);
		}
		else
		{
			WriteUnit(Struct, Dumper, Values, Writer);
		}

		Writer.EndObject();
	}

	Writer.EndArray();
	Writer.Key(TEXT("types"));
	Types.Write(Writer);
	Writer.EndObject();
	OutBytes = Writer.Finish();
	return true;
}

bool FRocksRigNodeList::Save(const FString& FilePath, FString& OutError)
{
	TArray<uint8> Bytes;
	if (!Build(Bytes, OutError))
	{
		return false;
	}

	if (!FFileHelper::SaveArrayToFile(Bytes, *FilePath))
	{
		OutError = FString::Printf(TEXT("the rig node list could not be written to %s"), *FilePath);
		return false;
	}

	return true;
}
