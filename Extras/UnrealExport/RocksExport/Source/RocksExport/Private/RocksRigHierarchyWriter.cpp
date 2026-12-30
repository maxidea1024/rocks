#include "RocksRigHierarchyWriter.h"

#include "EulerTransform.h"
#include "Rigs/RigConnectionRules.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyElements.h"
#include "Rigs/RigHierarchyMetadata.h"
#include "RocksExportClosure.h"
#include "RocksExportCommon.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "UObject/StructOnScope.h"

namespace RocksRigHierarchyWriterPrivate
{
	static const TCHAR* const MetadataValue = TEXT("Value");

	// 이름이 바뀌었으면 멈춘다(빼지 못한 값이 말없이 섞이지 않게 한다).
	static void Exclude(const UStruct* Struct, const TCHAR* Name, FRocksPropertyDumper& Dumper)
	{
		const FProperty* Property = FindFProperty<FProperty>(Struct, Name);
		check(Property != nullptr);
		Dumper.ExcludeProperty(Property);
	}

	template <typename EnumType>
	static void WriteEnum(const TCHAR* Key, EnumType Value, FRocksJsonWriter& Writer)
	{
		Writer.Key(Key);
		Writer.String(StaticEnum<EnumType>()->GetNameStringByValue(int64(Value)));
	}

	template <typename StructType>
	static void WriteStruct(const StructType& Value, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		Dumper.DumpStruct(TBaseStructure<StructType>::Get(), &Value, Writer);
	}

	static void WriteTransform(const TCHAR* Key, const FTransform& Value, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		Writer.Key(Key);
		WriteStruct(Value, Dumper, Writer);
	}

	// UE는 컨트롤의 값을 실수의 묶음으로 담는다. 컨트롤의 종류가 뜻하는 타입으로 바꿔 쓴다.
	static void WriteControlValue(const TCHAR* Key, const FRigControlValue& Value, ERigControlType Type, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		Writer.Key(Key);
		switch (Type)
		{
			case ERigControlType::Bool:
				Writer.Bool(Value.Get<bool>());
				break;
			case ERigControlType::Float:
			case ERigControlType::ScaleFloat:
				Writer.Float(Value.Get<float>());
				break;
			case ERigControlType::Integer:
				Writer.Int(Value.Get<int32>());
				break;
			case ERigControlType::Vector2D:
			{
				const FVector3f Axes = Value.Get<FVector3f>();
				WriteStruct(FVector2D(Axes.X, Axes.Y), Dumper, Writer);
				break;
			}
			case ERigControlType::Position:
			case ERigControlType::Scale:
				WriteStruct(FVector(Value.Get<FVector3f>()), Dumper, Writer);
				break;
			case ERigControlType::Rotator:
				WriteStruct(FRotator::MakeFromEuler(FVector(Value.Get<FVector3f>())), Dumper, Writer);
				break;
			case ERigControlType::Transform:
				WriteStruct(Value.Get<FRigControlValue::FTransform_Float>().ToTransform(), Dumper, Writer);
				break;
			case ERigControlType::TransformNoScale:
				WriteStruct(FTransform(Value.Get<FRigControlValue::FTransformNoScale_Float>().ToTransform()), Dumper, Writer);
				break;
			case ERigControlType::EulerTransform:
			{
				const FEulerTransform Transform = Value.Get<FRigControlValue::FEulerTransform_Float>().ToTransform();
				Dumper.DumpStruct(FEulerTransform::StaticStruct(), &Transform, Writer);
				break;
			}
			default:
				Writer.Null();
				break;
		}
	}

	// 규칙은 구조의 경로와 글로 담겨 있다. 구조로 펼쳐 쓴다. 묶는 규칙(And·Or)의 안쪽도 같은 꼴이라 따라 내려간다. 구조를 찾지 못하면
	// (그 플러그인이 없으면) 경로만 쓰고 알린다.
	static void WriteRule(const FRigConnectionRuleStash& Stash, const FString& Connector, FRocksPropertyDumper& Dumper, TArray<FRocksExportDiagnostic>& Diagnostics, FRocksJsonWriter& Writer)
	{
		Writer.BeginObject();
		Writer.Key(TEXT("type"));
		TSharedPtr<FStructOnScope> Storage;
		// Get은 구조를 찾지 못하면 멈춘다.
		const FRigConnectionRule* Rule = Stash.IsValid() && Stash.GetScriptStruct() != nullptr ? Stash.Get(Storage) : nullptr;
		if (Rule == nullptr)
		{
			Diagnostics.Add({TEXT("UnreadableRigValue"), RocksExport::SeverityWarning, FString::Printf(TEXT("the rule %s of the connector %s could not be read"), *Stash.ScriptStructPath, *Connector)});
			Writer.String(Stash.ScriptStructPath);
			Writer.EndObject();
			return;
		}

		const UScriptStruct* Struct = Rule->GetScriptStruct();
		Writer.String(Struct->GetPathName());
		const TArray<FRigConnectionRuleStash>* Children = nullptr;
		if (Struct == FRigAndConnectionRule::StaticStruct())
		{
			Children = &static_cast<const FRigAndConnectionRule*>(Rule)->ChildRules;
		}
		else if (Struct == FRigOrConnectionRule::StaticStruct())
		{
			Children = &static_cast<const FRigOrConnectionRule*>(Rule)->ChildRules;
		}

		if (Children != nullptr)
		{
			Writer.Key(TEXT("children"));
			Writer.BeginArray();
			for (const FRigConnectionRuleStash& Child : *Children)
			{
				WriteRule(Child, Connector, Dumper, Diagnostics, Writer);
			}

			Writer.EndArray();
		}
		else
		{
			Writer.Key(TEXT("properties"));
			Dumper.DumpStruct(Struct, Rule, Writer);
		}

		Writer.EndObject();
	}
}

FRocksRigHierarchyWriter::FRocksRigHierarchyWriter(FRocksPropertyDumper& InDumper, TArray<FRocksExportDiagnostic>& InDiagnostics)
	: Dumper(InDumper)
	, Diagnostics(InDiagnostics)
{
	using namespace RocksRigHierarchyWriterPrivate;

	// 종류에 맞는 타입으로 따로 쓴다(WriteControlValue).
	Exclude(FRigControlSettings::StaticStruct(), TEXT("MinimumValue"), Dumper);
	Exclude(FRigControlSettings::StaticStruct(), TEXT("MaximumValue"), Dumper);

	// 펼쳐 쓴다(WriteRule).
	Exclude(FRigConnectorSettings::StaticStruct(), TEXT("Rules"), Dumper);
}

void FRocksRigHierarchyWriter::WriteKey(const FRigElementKey& Key, FRocksJsonWriter& Writer)
{
	using namespace RocksRigHierarchyWriterPrivate;

	Writer.BeginObject();
	WriteEnum(TEXT("type"), Key.Type, Writer);
	Writer.Key(TEXT("name"));
	Writer.String(Key.Name.ToString());
	Writer.EndObject();
}

void FRocksRigHierarchyWriter::Write(URigHierarchy& Hierarchy, FRocksJsonWriter& Writer)
{
	Writer.BeginArray();
	for (int32 Index = 0; Index < Hierarchy.Num(); ++Index)
	{
		const FRigBaseElement& Element = *Hierarchy.Get(Index);
		const FRigControlElement* Control = Cast<FRigControlElement>(&Element);
		if (Control == nullptr || !Control->Settings.bIsTransientControl)
		{
			WriteElement(Hierarchy, Element, Writer);
		}
	}

	Writer.EndArray();
}

void FRocksRigHierarchyWriter::WriteElement(URigHierarchy& Hierarchy, const FRigBaseElement& Element, FRocksJsonWriter& Writer)
{
	using namespace RocksRigHierarchyWriterPrivate;

	const FRigElementKey& Key = Element.GetKey();
	Writer.BeginObject();
	WriteEnum(TEXT("type"), Key.Type, Writer);
	Writer.Key(TEXT("name"));
	Writer.String(Key.Name.ToString());
	WriteParents(Hierarchy, Element, Writer);
	if (const FRigBoneElement* Bone = Cast<FRigBoneElement>(&Element))
	{
		Writer.Key(TEXT("imported"));
		Writer.Bool(Bone->BoneType == ERigBoneType::Imported);
	}

	if (FRigControlElement* Control = Hierarchy.Find<FRigControlElement>(Key))
	{
		WriteControl(Hierarchy, *Control, Writer);
	}
	else if (FRigCurveElement* Curve = Hierarchy.Find<FRigCurveElement>(Key))
	{
		Writer.Key(TEXT("value"));
		Writer.Float(Hierarchy.GetCurveValue(Curve));
	}
	else if (const FRigConnectorElement* Connector = Cast<FRigConnectorElement>(&Element))
	{
		Writer.Key(TEXT("settings"));
		Dumper.DumpStruct(FRigConnectorSettings::StaticStruct(), &Connector->Settings, Writer);
		Writer.Key(TEXT("rules"));
		Writer.BeginArray();
		for (const FRigConnectionRuleStash& Rule : Connector->Settings.Rules)
		{
			WriteRule(Rule, Key.Name.ToString(), Dumper, Diagnostics, Writer);
		}

		Writer.EndArray();
	}
	else
	{
		WriteTransform(TEXT("local"), Hierarchy.GetInitialLocalTransform(Key), Dumper, Writer);
	}

	WriteMetadata(Hierarchy, Element, Writer);
	Writer.EndObject();

	if (const int32 Components = Hierarchy.GetComponentKeys(Key).Num(); Components > 0)
	{
		Diagnostics.Add({TEXT("RigComponentSkipped"), RocksExport::SeverityInfo, FString::Printf(TEXT("%s holds %d rig components, which are not exported"), *Key.ToString(), Components)});
	}
}

void FRocksRigHierarchyWriter::WriteParents(const URigHierarchy& Hierarchy, const FRigBaseElement& Element, FRocksJsonWriter& Writer)
{
	Writer.Key(TEXT("parents"));
	Writer.BeginArray();
	const FRigBaseElementParentArray Parents = Hierarchy.GetParents(&Element);
	const TArray<FRigElementWeight> Weights = Hierarchy.GetParentWeightArray(&Element, true);
	for (int32 Index = 0; Index < Parents.Num(); ++Index)
	{
		const FRigElementKey& Key = Parents[Index]->GetKey();
		const FRigElementWeight Weight = Weights.IsValidIndex(Index) ? Weights[Index] : FRigElementWeight(1.0f);
		Writer.BeginObject();
		RocksRigHierarchyWriterPrivate::WriteEnum(TEXT("type"), Key.Type, Writer);
		Writer.Key(TEXT("name"));
		Writer.String(Key.Name.ToString());
		Writer.Key(TEXT("weight"));
		Dumper.DumpStruct(FRigElementWeight::StaticStruct(), &Weight, Writer);
		Writer.EndObject();
	}

	Writer.EndArray();
}

void FRocksRigHierarchyWriter::WriteControl(URigHierarchy& Hierarchy, FRigControlElement& Control, FRocksJsonWriter& Writer)
{
	using namespace RocksRigHierarchyWriterPrivate;

	const FRigControlSettings& Settings = Control.Settings;
	WriteTransform(TEXT("offset"), Hierarchy.GetControlOffsetTransform(&Control, ERigTransformType::InitialLocal), Dumper, Writer);
	WriteTransform(TEXT("shape"), Hierarchy.GetControlShapeTransform(&Control, ERigTransformType::InitialLocal), Dumper, Writer);
	// 값의 각도는 UE가 따로 들고 있어 자세와 다를 수 있다. 자세는 이 변환이다.
	WriteTransform(TEXT("transform"), Hierarchy.GetInitialLocalTransform(Control.GetKey()), Dumper, Writer);
	WriteControlValue(TEXT("value"), Hierarchy.GetControlValue(&Control, ERigControlValueType::Initial), Settings.ControlType, Dumper, Writer);
	WriteControlValue(TEXT("minimum"), Settings.MinimumValue, Settings.ControlType, Dumper, Writer);
	WriteControlValue(TEXT("maximum"), Settings.MaximumValue, Settings.ControlType, Dumper, Writer);
	Writer.Key(TEXT("settings"));
	Dumper.DumpStruct(FRigControlSettings::StaticStruct(), &Settings, Writer);
}

void FRocksRigHierarchyWriter::WriteMetadata(const URigHierarchy& Hierarchy, const FRigBaseElement& Element, FRocksJsonWriter& Writer)
{
	using namespace RocksRigHierarchyWriterPrivate;

	TArray<FName> Names = Hierarchy.GetMetadataNames(Element.GetKey());
	Names.Sort([](const FName& Left, const FName& Right) { return FRocksJsonWriter::CompareUtf8(Left.ToString(), Right.ToString()) < 0; });
	Writer.Key(TEXT("metadata"));
	Writer.BeginArray();
	for (const FName Name : Names)
	{
		const FRigBaseMetadata* Metadata = Hierarchy.FindMetadataForElement(&Element, Name, ERigMetadataType::Invalid);
		if (Metadata == nullptr || !Metadata->IsValid())
		{
			continue;
		}

		const FProperty* Value = FindFProperty<FProperty>(Metadata->GetMetadataStruct(), MetadataValue);
		check(Value != nullptr);
		Writer.BeginObject();
		Writer.Key(TEXT("name"));
		Writer.String(Name.ToString());
		WriteEnum(TEXT("type"), Metadata->GetType(), Writer);
		Writer.Key(TEXT("value"));
		Dumper.DumpValue(Value, Metadata->GetValueData(), Writer);
		Writer.EndObject();
	}

	Writer.EndArray();
}
