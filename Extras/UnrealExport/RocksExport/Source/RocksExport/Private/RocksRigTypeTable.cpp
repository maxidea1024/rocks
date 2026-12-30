#include "RocksRigTypeTable.h"

#include "RigVMCore/RigVMExecuteContext.h"
#include "RigVMCore/RigVMUnknownType.h"
#include "RigVMTypeUtils.h"
#include "RocksJsonWriter.h"
#include "RocksRigValueWriter.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

namespace RocksRigTypeTablePrivate
{
	// 덤프에 나오지 않는 칸이다(FRocksPropertyDumper::ShouldSkip).
	static bool IsSkipped(const FProperty& Property)
	{
		return Property.HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated);
	}

	static void WriteStruct(const UScriptStruct& Struct, FRocksJsonWriter& Writer)
	{
		Writer.Key(TEXT("fields"));
		Writer.BeginArray();
		for (TFieldIterator<FProperty> It(&Struct); It; ++It)
		{
			if (IsSkipped(**It))
			{
				continue;
			}

			Writer.BeginObject();
			Writer.Key(TEXT("name"));
			Writer.String(It->GetName());
			FRocksRigValueWriter::WriteTypeKeys(RigVMTypeUtils::GetCPPTypeFromProperty(*It), RigVMTypeUtils::GetCPPTypeObjectFromProperty(*It), Writer);
			Writer.EndObject();
		}

		Writer.EndArray();
	}

	static void WriteEnum(const UEnum& Enum, FRocksJsonWriter& Writer)
	{
		Writer.Key(TEXT("values"));
		Writer.BeginArray();
		for (int32 Index = 0; Index < Enum.NumEnums(); ++Index)
		{
			Writer.BeginObject();
			Writer.Key(TEXT("name"));
			Writer.String(Enum.GetNameStringByIndex(Index));
			Writer.Key(TEXT("value"));
			Writer.Int(Enum.GetValueByIndex(Index));
			Writer.EndObject();
		}

		Writer.EndArray();
	}
}

void FRocksRigTypeTable::Add(const UObject* TypeObject)
{
	using namespace RocksRigTypeTablePrivate;

	const UScriptStruct* Struct = Cast<UScriptStruct>(TypeObject);
	const bool bListed = Struct != nullptr ? !Struct->IsChildOf(FRigVMExecutePin::StaticStruct()) && Struct != FRigVMUnknownType::StaticStruct() : Cast<UEnum>(TypeObject) != nullptr;
	if (!bListed)
	{
		return;
	}

	const FString Path = TypeObject->GetPathName();
	if (Types.Contains(Path))
	{
		return;
	}

	Types.Add(Path, TypeObject);
	if (Struct != nullptr)
	{
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			if (!IsSkipped(**It))
			{
				Add(RigVMTypeUtils::GetCPPTypeObjectFromProperty(*It));
			}
		}
	}
}

void FRocksRigTypeTable::Write(FRocksJsonWriter& Writer) const
{
	using namespace RocksRigTypeTablePrivate;

	TArray<FString> Paths;
	Types.GetKeys(Paths);
	Paths.StableSort([](const FString& Left, const FString& Right) { return FRocksJsonWriter::CompareUtf8(Left, Right) < 0; });
	Writer.BeginArray();
	for (const FString& Path : Paths)
	{
		const UObject* Type = Types.FindChecked(Path);
		Writer.BeginObject();
		Writer.Key(TEXT("path"));
		Writer.String(Path);
		Writer.Key(TEXT("kind"));
		if (const UScriptStruct* Struct = Cast<UScriptStruct>(Type))
		{
			Writer.String(TEXT("Struct"));
			WriteStruct(*Struct, Writer);
		}
		else
		{
			Writer.String(TEXT("Enum"));
			WriteEnum(*CastChecked<UEnum>(Type), Writer);
		}

		Writer.EndObject();
	}

	Writer.EndArray();
}
