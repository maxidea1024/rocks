#include "RocksRigValueWriter.h"

#include "RigVMCore/RigVMMemoryStorageStruct.h"
#include "RigVMCore/RigVMVariableDescription.h"
#include "RigVMModel/RigVMPin.h"
#include "RigVMTypeUtils.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "RocksRigTypeTable.h"
#include "UObject/Class.h"

namespace RocksRigValueWriterPrivate
{
	static const TCHAR* const ValueKey = TEXT("value");
	static const TCHAR* const PropertyName = TEXT("Value");

	static UObject* TypeObjectOf(const FRigVMGraphVariableDescription& Variable)
	{
		UObject* TypeObject = Variable.CPPTypeObject;
		return TypeObject == nullptr && !Variable.CPPTypeObjectPath.IsNone() ? FSoftObjectPath(Variable.CPPTypeObjectPath.ToString()).TryLoad() : TypeObject;
	}

	// 타입 객체 없이 담을 수 있는 타입이다.
	static bool IsPlainType(const FString& CppType)
	{
		static const TCHAR* const PlainTypes[] = {
			TEXT("bool"),
			TEXT("uint8"),
			TEXT("int"),
			TEXT("int32"),
			TEXT("uint32"),
			TEXT("int64"),
			TEXT("uint64"),
			TEXT("float"),
			TEXT("double"),
			TEXT("FName"),
			TEXT("FString"),
			TEXT("FText"),
		};
		for (const TCHAR* Plain : PlainTypes)
		{
			if (CppType.Equals(Plain, ESearchCase::CaseSensitive))
			{
				return true;
			}
		}

		return false;
	}

	// UE의 저장소는 모르는 타입에서 ensure를 내고, 구조의 이름이 글자와 다르면 멈춘다(FRigVMPropertyDescription). 이름이 바뀐 구조를
	// 쓰는 지역 변수는 옛 이름이 남아 있다. 그래서 담을 수 있는지 먼저 보고 구조의 이름은 지금의 것으로 바꾼다.
	static bool FindStoredType(const FString& CppType, const UObject* TypeObject, FString& OutType)
	{
		if (RigVMTypeUtils::IsArrayType(CppType))
		{
			FString Element;
			if (!FindStoredType(RigVMTypeUtils::BaseTypeFromArrayType(CppType), TypeObject, Element))
			{
				return false;
			}

			OutType = RigVMTypeUtils::ArrayTypeFromBaseType(Element);
			return true;
		}

		if (CppType.StartsWith(TEXT("TMap<")) || CppType.StartsWith(TEXT("TSet<")) || (TypeObject == nullptr && !IsPlainType(CppType)))
		{
			return false;
		}

		const UScriptStruct* Struct = Cast<UScriptStruct>(TypeObject);
		OutType = Struct != nullptr ? RigVMTypeUtils::GetUniqueStructTypeName(Struct) : CppType;
		return true;
	}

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

FRocksRigValueWriter::FRocksRigValueWriter(FRocksPropertyDumper& InDumper, FRocksRigTypeTable& InTypes)
	: Dumper(InDumper)
	, Types(InTypes)
{
}

void FRocksRigValueWriter::WriteType(const FString& CppType, const UObject* TypeObject, FRocksJsonWriter& Writer)
{
	Types.Add(TypeObject);
	WriteTypeKeys(CppType, TypeObject, Writer);
}

void FRocksRigValueWriter::WriteTypeKeys(const FString& CppType, const UObject* TypeObject, FRocksJsonWriter& Writer)
{
	const bool bArray = RigVMTypeUtils::IsArrayType(CppType);
	Writer.Key(TEXT("type"));
	Writer.String(bArray ? RigVMTypeUtils::BaseTypeFromArrayType(CppType) : CppType);
	Writer.Key(TEXT("typeObject"));
	Writer.String(TypeObject != nullptr ? TypeObject->GetPathName() : FString());
	Writer.Key(TEXT("isArray"));
	Writer.Bool(bArray);
}

void FRocksRigValueWriter::WriteVariableType(const FRigVMGraphVariableDescription& Variable, FRocksJsonWriter& Writer)
{
	WriteType(Variable.CPPType, RocksRigValueWriterPrivate::TypeObjectOf(Variable), Writer);
}

bool FRocksRigValueWriter::WriteVariable(const FRigVMGraphVariableDescription& Variable, FRocksJsonWriter& Writer)
{
	using namespace RocksRigValueWriterPrivate;

	Writer.BeginObject();
	Writer.Key(TEXT("name"));
	Writer.String(Variable.Name.ToString());
	WriteVariableType(Variable, Writer);
	Writer.Key(TEXT("isPublic"));
	Writer.Bool(Variable.bPublic);

	// 표시 문자열은 언어마다 다르므로 원문을 쓴다.
	const FString* Tooltip = FTextInspector::GetSourceString(Variable.Tooltip);
	Writer.Key(TEXT("tooltip"));
	Writer.String(Tooltip != nullptr ? *Tooltip : FString());
	const bool bWritten = WriteText(Variable.CPPType, TypeObjectOf(Variable), Variable.DefaultValue, Writer);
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

	FString StoredType;
	if (!FindStoredType(CppType, TypeObject, StoredType))
	{
		return false;
	}

	const FRigVMPropertyDescription Description(PropertyName, StoredType, TypeObject, FString());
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
