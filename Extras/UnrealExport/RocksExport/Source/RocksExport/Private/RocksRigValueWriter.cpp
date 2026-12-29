#include "RocksRigValueWriter.h"

#include "RigVMCore/RigVMMemoryStorageStruct.h"
#include "RigVMCore/RigVMVariableDescription.h"
#include "RigVMModel/RigVMPin.h"
#include "RigVMTypeUtils.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"

namespace RocksRigValueWriterPrivate
{
	static const TCHAR* const ValueKey = TEXT("value");
	static const TCHAR* const PropertyName = TEXT("Value");

	// UE가 하위 핀의 글자열을 따옴표로만 감싸므로 이 글자가 들어 있으면 모은 글을 믿을 수 없다.
	static bool HasUnescapedText(const URigVMPin& Pin)
	{
		if (Pin.GetSubPins().IsEmpty())
		{
			const FString Text = Pin.IsStringType() ? Pin.GetDefaultValue() : FString();
			return Text.Contains(TEXT("\"")) || Text.Contains(TEXT("\\"));
		}

		for (const URigVMPin* SubPin : Pin.GetSubPins())
		{
			if (HasUnescapedText(*SubPin))
			{
				return true;
			}
		}

		return false;
	}
}

FRocksRigValueWriter::FRocksRigValueWriter(FRocksPropertyDumper& InDumper)
	: Dumper(InDumper)
{
}

void FRocksRigValueWriter::WriteType(const FString& CppType, const UObject* TypeObject, FRocksJsonWriter& Writer)
{
	const bool bArray = RigVMTypeUtils::IsArrayType(CppType);
	Writer.Key(TEXT("type"));
	Writer.String(bArray ? RigVMTypeUtils::BaseTypeFromArrayType(CppType) : CppType);
	Writer.Key(TEXT("typeObject"));
	Writer.String(TypeObject != nullptr ? TypeObject->GetPathName() : FString());
	Writer.Key(TEXT("isArray"));
	Writer.Bool(bArray);
}

bool FRocksRigValueWriter::WriteVariable(const FRigVMGraphVariableDescription& Variable, FRocksJsonWriter& Writer)
{
	UObject* TypeObject = Variable.CPPTypeObject;
	if (TypeObject == nullptr && !Variable.CPPTypeObjectPath.IsNone())
	{
		TypeObject = FSoftObjectPath(Variable.CPPTypeObjectPath.ToString()).TryLoad();
	}

	Writer.BeginObject();
	Writer.Key(TEXT("name"));
	Writer.String(Variable.Name.ToString());
	WriteType(Variable.CPPType, TypeObject, Writer);
	Writer.Key(TEXT("isPublic"));
	Writer.Bool(Variable.bPublic);
	const bool bWritten = WriteText(Variable.CPPType, TypeObject, Variable.DefaultValue, Writer);
	Writer.EndObject();
	return bWritten;
}

bool FRocksRigValueWriter::WriteText(const FString& CppType, UObject* TypeObject, const FString& Text, FRocksJsonWriter& Writer)
{
	return WriteValue(CppType, TypeObject, Text, Writer, true);
}

bool FRocksRigValueWriter::WriteValue(const FString& CppType, UObject* TypeObject, const FString& Text, FRocksJsonWriter& Writer, bool bWriteKey)
{
	using namespace RocksRigValueWriterPrivate;

	const FRigVMPropertyDescription Description(PropertyName, CppType, TypeObject, FString());
	FRigVMMemoryStorageStruct Storage(ERigVMMemoryType::Literal, {Description});
	if (Storage.Num() != 1 || (!Text.IsEmpty() && !Storage.SetDataFromString(0, Text)))
	{
		return false;
	}

	if (bWriteKey)
	{
		Writer.Key(ValueKey);
	}

	Dumper.DumpValue(Storage.GetProperty(0), Storage.GetData<uint8>(0), Writer);
	return true;
}

bool FRocksRigValueWriter::WritePin(const URigVMPin& Pin, FRocksJsonWriter& Writer)
{
	using namespace RocksRigValueWriterPrivate;

	const bool bHasParts = !Pin.GetSubPins().IsEmpty();
	if ((!bHasParts || !HasUnescapedText(Pin)) && WriteText(Pin.GetCPPType(), Pin.GetCPPTypeObject(), Pin.GetDefaultValue(), Writer))
	{
		return true;
	}

	if (!bHasParts)
	{
		return false;
	}

	// 조각을 따로 써 본 뒤에 붙인다. 가운데서 실패해도 이미 쓴 것이 남지 않는다.
	FRocksJsonWriter Trial(FRocksJsonWriter::EStyle::Compact);
	if (!WritePinParts(Pin, Trial))
	{
		return false;
	}

	Writer.Key(ValueKey);
	return WritePinParts(Pin, Writer);
}

bool FRocksRigValueWriter::WritePinParts(const URigVMPin& Pin, FRocksJsonWriter& Writer)
{
	const TArray<URigVMPin*>& SubPins = Pin.GetSubPins();
	if (SubPins.IsEmpty())
	{
		return WriteValue(Pin.GetCPPType(), Pin.GetCPPTypeObject(), Pin.GetDefaultValue(), Writer, false);
	}

	const bool bArray = Pin.IsArray();
	if (bArray)
	{
		Writer.BeginArray();
	}
	else
	{
		Writer.BeginObject();
	}

	for (const URigVMPin* SubPin : SubPins)
	{
		if (!bArray)
		{
			Writer.Key(SubPin->GetName());
		}

		if (!WritePinParts(*SubPin, Writer))
		{
			return false;
		}
	}

	if (bArray)
	{
		Writer.EndArray();
	}
	else
	{
		Writer.EndObject();
	}

	return true;
}
