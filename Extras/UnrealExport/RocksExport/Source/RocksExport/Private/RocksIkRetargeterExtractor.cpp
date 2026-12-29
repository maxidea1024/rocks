#include "RocksIkRetargeterExtractor.h"

#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetOverrides.h"
#include "Retargeter/IKRetargetProfile.h"
#include "Retargeter/RetargetOps/AlignPoleVectorOp.h"
#include "Retargeter/RetargetOps/FKChainsOp.h"
#include "Retargeter/RetargetOps/IKChainsOp.h"
#include "Retargeter/RetargetOps/PelvisMotionOp.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "Retargeter/RetargetOps/SpeedPlantingOp.h"
#include "Retargeter/RetargetOps/StrideWarpingOp.h"
#include "Rig/IKRigDefinition.h"
#include "RocksAssetBody.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "RocksReflectedMember.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"

namespace RocksIkRetargeterExtractorPrivate
{
	// data에 따로 쓰는 프로퍼티다.
	static const TCHAR* const SeparateProperties[] = {
		TEXT("RetargetOps"),
		TEXT("Profiles"),
		TEXT("CurrentProfile"),
		TEXT("OverrideSets"),
		TEXT("Variables"),
		TEXT("SourceRetargetPoses"),
		TEXT("TargetRetargetPoses"),
		// 옛 에셋의 pose다. 로드할 때 위의 둘로 옮겨진다.
		TEXT("RetargetPoses"),
		TEXT("CurrentRetargetPose"),
		TEXT("CurrentSourceRetargetPose"),
		TEXT("CurrentTargetRetargetPose"),
	};

	static void WriteName(const TCHAR* Key, FName Name, FRocksJsonWriter& Writer)
	{
		Writer.Key(Key);
		Writer.String(Name.ToString());
	}

	static void WriteFlag(const TCHAR* Key, bool bValue, FRocksJsonWriter& Writer)
	{
		Writer.Key(Key);
		Writer.Bool(bValue);
	}

	static void WritePoses(const TCHAR* Key, const TMap<FName, FIKRetargetPose>& Poses, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		Writer.Key(Key);
		Writer.BeginArray();
		for (const TPair<FName, FIKRetargetPose>& Pose : Poses)
		{
			Writer.BeginObject();
			WriteName(TEXT("name"), Pose.Key, Writer);
			const FVector Offset = Pose.Value.GetRootTranslationDelta();
			Writer.Key(TEXT("RootTranslationOffset"));
			Dumper.DumpStruct(TBaseStructure<FVector>::Get(), &Offset, Writer);

			// UE의 차례는 편집 이력에 달려 있다.
			TArray<TPair<FString, FQuat>> Bones;
			for (const TPair<FName, FQuat>& Bone : Pose.Value.GetAllDeltaRotations())
			{
				Bones.Emplace(Bone.Key.ToString(), Bone.Value);
			}

			Bones.Sort([](const TPair<FString, FQuat>& Left, const TPair<FString, FQuat>& Right) { return FRocksJsonWriter::CompareUtf8(Left.Key, Right.Key) < 0; });
			Writer.Key(TEXT("bones"));
			Writer.BeginArray();
			for (const TPair<FString, FQuat>& Bone : Bones)
			{
				Writer.BeginObject();
				Writer.Key(TEXT("name"));
				Writer.String(Bone.Key);
				Writer.Key(TEXT("rotation"));
				Dumper.DumpStruct(TBaseStructure<FQuat>::Get(), &Bone.Value, Writer);
				Writer.EndObject();
			}

			Writer.EndArray();
			Writer.EndObject();
		}

		Writer.EndArray();
	}

	// IK op이 푸는 rig에서 사슬마다의 목표가 가진 세기다.
	static void WriteGoals(const UIKRigDefinition* Rig, FRocksJsonWriter& Writer)
	{
		Writer.Key(TEXT("goals"));
		Writer.BeginArray();
		if (Rig != nullptr)
		{
			for (const FBoneChain& Chain : Rig->GetRetargetChains())
			{
				for (const UIKRigEffectorGoal* Goal : Rig->GetGoalArray())
				{
					if (Goal->GoalName == Chain.IKGoalName)
					{
						Writer.BeginObject();
						WriteName(TEXT("chain"), Chain.ChainName, Writer);
						Writer.Key(TEXT("PositionAlpha"));
						Writer.Double(Goal->PositionAlpha);
						Writer.Key(TEXT("RotationAlpha"));
						Writer.Double(Goal->RotationAlpha);
						Writer.EndObject();
					}
				}
			}
		}

		Writer.EndArray();
	}

	static void WriteOps(const TArray<FInstancedStruct>& Ops, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		Writer.Key(TEXT("ops"));
		Writer.BeginArray();
		for (const FInstancedStruct& Op : Ops)
		{
			// UE가 로드하면서 빈 op을 뺀다(UIKRetargeter::CleanOpStack).
			check(Op.IsValid());
			Writer.BeginObject();
			Writer.Key(TEXT("type"));
			Writer.String(Op.GetScriptStruct()->GetPathName());
			Writer.Key(TEXT("properties"));
			Dumper.DumpStruct(Op.GetScriptStruct(), Op.GetMemory(), Writer);
			if (const FIKRetargetRunIKRigOp* RunIk = Op.GetPtr<FIKRetargetRunIKRigOp>())
			{
				WriteGoals(RunIk->Settings.IKRigAsset, Writer);
			}

			Writer.EndObject();
		}

		Writer.EndArray();
	}

	// UE 5.6 전의 프로필은 설정을 op이 아니라 프로필의 칸에 가진다. UE는 프로필을 켤 때 그 값을 에셋의 설정을 담은 프로필에 합친다. 그
	// 값이 닿는 op의 설정을 먼저 담고 같은 함수로 합쳐, 읽는 쪽이 옛 칸을 알지 않게 한다.
	static TArray<FRetargetOpProfile> MergeDeprecatedSettings(const FRetargetProfile& Profile, const TArray<FInstancedStruct>& Ops)
	{
		TArray<const UScriptStruct*> Types;
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if (Profile.bApplyRootSettings)
		{
			Types.Add(FIKRetargetPelvisMotionOpSettings::StaticStruct());
		}

		if (Profile.bApplyChainSettings)
		{
			Types.Append({FIKRetargetFKChainsOpSettings::StaticStruct(), FIKRetargetIKChainsOpSettings::StaticStruct(), FIKRetargetSpeedPlantingOpSettings::StaticStruct(),
				FIKRetargetAlignPoleVectorOpSettings::StaticStruct()});
		}

		if (Profile.bApplyGlobalSettings)
		{
			Types.Add(FIKRetargetStrideWarpingOpSettings::StaticStruct());
		}

		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		if (Types.IsEmpty())
		{
			return Profile.RetargetOpProfiles;
		}

		FRetargetProfile Merged;
		for (const FInstancedStruct& Struct : Ops)
		{
			const FIKRetargetOpBase& Op = Struct.Get<FIKRetargetOpBase>();
			if (Types.Contains(Op.GetSettingsType()))
			{
				Merged.RetargetOpProfiles.Emplace(Op.GetName(), Op.GetSettingsType(), Op.GetSettingsConst());
			}
		}

		Merged.MergeWithOtherProfile(Profile);
		return Merged.RetargetOpProfiles;
	}

	static void WriteProfiles(const UIKRetargeter& Retargeter, const TMap<FName, FRetargetProfile>& Profiles, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		Writer.Key(TEXT("profiles"));
		Writer.BeginArray();
		for (const TPair<FName, FRetargetProfile>& Profile : Profiles)
		{
			Writer.BeginObject();
			WriteName(TEXT("name"), Profile.Key, Writer);
			WriteFlag(TEXT("bApplyTargetRetargetPose"), Profile.Value.bApplyTargetRetargetPose, Writer);
			WriteName(TEXT("TargetRetargetPoseName"), Profile.Value.TargetRetargetPoseName, Writer);
			WriteFlag(TEXT("bApplySourceRetargetPose"), Profile.Value.bApplySourceRetargetPose, Writer);
			WriteName(TEXT("SourceRetargetPoseName"), Profile.Value.SourceRetargetPoseName, Writer);
			WriteFlag(TEXT("bForceAllIKOff"), Profile.Value.bForceAllIKOff, Writer);
			Writer.Key(TEXT("ops"));
			Writer.BeginArray();
			for (const FRetargetOpProfile& Op : MergeDeprecatedSettings(Profile.Value, Retargeter.GetRetargetOps()))
			{
				// 설정을 고르지 않은 항목은 UE에서도 아무것도 바꾸지 않는다.
				const FInstancedStruct& Settings = Op.SettingsToApply;
				if (!Settings.IsValid())
				{
					continue;
				}

				Writer.BeginObject();
				WriteName(TEXT("op"), Op.OpToApplySettingsTo, Writer);
				Writer.Key(TEXT("type"));
				Writer.String(Settings.GetScriptStruct()->GetPathName());
				Writer.Key(TEXT("settings"));
				Dumper.DumpStruct(Settings.GetScriptStruct(), Settings.GetMemory(), Writer);
				Writer.EndObject();
			}

			Writer.EndArray();
			Writer.EndObject();
		}

		Writer.EndArray();
	}

	// 글자로 적힌 값을 그 칸의 타입으로 읽어 쓴다. 칸이 없거나 읽을 수 없으면 아무것도 쓰지 않는다. UE도 그런 바꿈을 쓰지 않는다.
	static void WriteOverrideValue(const FRetargetOpPropertyOverride& Override, const UScriptStruct* Settings, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		TArray<FRetargetOpPropertyOverride::FPropertySegment> Segments;
		if (Settings == nullptr || !FRetargetOpPropertyOverride::GetSegmentsFromProperyPath(Override.GetPropertyPath(), Settings, Segments))
		{
			return;
		}

		const FProperty* Property = FRetargetOpPropertyOverride::GetLeafProperty(Segments);
		if (Property == nullptr)
		{
			return;
		}

		void* Value = FMemory::Malloc(Property->GetSize(), Property->GetMinAlignment());
		Property->InitializeValue(Value);
		if (Property->ImportText_Direct(*Override.GetValueString(), Value, nullptr, PPF_None, nullptr) != nullptr)
		{
			Writer.Key(TEXT("value"));
			Dumper.DumpValue(Property, Value, Writer);
		}

		Property->DestroyValue(Value);
		FMemory::Free(Value);
	}

	static void WriteOverride(const FRetargetOpPropertyOverride& Override, const UScriptStruct* Settings, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		Writer.BeginObject();
		Writer.Key(TEXT("path"));
		Writer.BeginArray();
		for (const FPropertyPathParser::FPropertyPathStep& Step : FPropertyPathParser::ParsePath(Override.GetPropertyPath()))
		{
			Writer.BeginObject();
			Writer.Key(TEXT("name"));
			Writer.String(Step.PropertyName);
			if (Step.IsArray())
			{
				Writer.Key(TEXT("index"));
				Writer.Int(Step.ArrayIndex);
			}

			Writer.EndObject();
		}

		Writer.EndArray();
		WriteOverrideValue(Override, Settings, Dumper, Writer);
		WriteName(TEXT("curve"), Override.GetBoundCurveName(), Writer);
		WriteName(TEXT("variable"), Override.GetBoundVariableName(), Writer);
		Writer.EndObject();
	}

	static void WriteOverrideSets(const UIKRetargeter& Retargeter, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		Writer.Key(TEXT("overrideSets"));
		Writer.BeginArray();
		for (const TPair<FName, FRetargetOverrideSet>& Set : Retargeter.GetOverrideSets())
		{
			Writer.BeginObject();
			WriteName(TEXT("Name"), Set.Key, Writer);
			WriteName(TEXT("ParentName"), Set.Value.ParentName, Writer);
			WriteFlag(TEXT("bActiveByDefault"), Set.Value.bActiveByDefault, Writer);
			Writer.Key(TEXT("ops"));
			Writer.BeginArray();
			for (const FRetargetOpOverrides& Overrides : Set.Value.OpOverrides)
			{
				const FIKRetargetOpBase* Op = Retargeter.GetRetargetOpByName(Overrides.OpName);
				const UScriptStruct* Settings = Op != nullptr ? Op->GetSettingsType() : Overrides.ScriptStruct.Get();
				Writer.BeginObject();
				WriteName(TEXT("op"), Overrides.OpName, Writer);
				Writer.Key(TEXT("changes"));
				Writer.BeginArray();
				for (const FRetargetOpPropertyOverride& Override : Overrides.PropertyOverrides)
				{
					WriteOverride(Override, Settings, Dumper, Writer);
				}

				Writer.EndArray();
				Writer.EndObject();
			}

			Writer.EndArray();
			Writer.EndObject();
		}

		Writer.EndArray();
	}

	// 설정의 칸이 될 수 있는 수, bool, 구조만 값을 쓴다. 나머지는 이름과 종류만 쓴다(객체 변수의 참조가 의존에 섞이지 않게 한다).
	static bool HasPlainValue(const FPropertyBagPropertyDesc& Variable)
	{
		switch (Variable.ValueType)
		{
		case EPropertyBagPropertyType::Bool:
		case EPropertyBagPropertyType::Int32:
		case EPropertyBagPropertyType::Float:
		case EPropertyBagPropertyType::Double:
		case EPropertyBagPropertyType::Struct:
			return Variable.ContainerTypes.IsEmpty() && Variable.CachedProperty != nullptr;
		default:
			return false;
		}
	}

	static void WriteVariables(const FInstancedPropertyBag& Bag, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		Writer.Key(TEXT("variables"));
		Writer.BeginArray();
		if (const UPropertyBag* Struct = Bag.GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& Variable : Struct->GetPropertyDescs())
			{
				Writer.BeginObject();
				WriteName(TEXT("name"), Variable.Name, Writer);
				Writer.Key(TEXT("type"));
				Writer.String(Variable.ContainerTypes.IsEmpty() ? StaticEnum<EPropertyBagPropertyType>()->GetNameStringByValue(static_cast<int64>(Variable.ValueType)) : FString(TEXT("Container")));
				Writer.Key(TEXT("struct"));
				const bool bStruct = Variable.ValueType == EPropertyBagPropertyType::Struct && Variable.ValueTypeObject != nullptr;
				Writer.String(bStruct ? Variable.ValueTypeObject->GetPathName() : FString());
				if (HasPlainValue(Variable))
				{
					Writer.Key(TEXT("value"));
					Dumper.DumpValue(Variable.CachedProperty, Variable.CachedProperty->ContainerPtrToValuePtr<void>(Bag.GetValue().GetMemory()), Writer);
				}

				Writer.EndObject();
			}
		}

		Writer.EndArray();
	}
}

void FRocksIkRetargeterExtractor::Extract(UIKRetargeter& Retargeter, FRocksAssetBody& OutBody)
{
	using namespace RocksIkRetargeterExtractorPrivate;

	FRocksPropertyDumper Dumper(&Retargeter);
	for (const TCHAR* Name : SeparateProperties)
	{
		// 이름이 바뀌었으면 멈춘다(빼지 못한 값이 말없이 섞이지 않게 한다).
		const FProperty* Property = FindFProperty<FProperty>(UIKRetargeter::StaticClass(), Name);
		check(Property != nullptr);
		Dumper.ExcludeProperty(Property);
	}

	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	Dumper.DumpObject(&Retargeter, Settings);
	OutBody.Settings = Settings.FinishFragment();

	using FPoses = TMap<FName, FIKRetargetPose>;
	FRocksJsonWriter Data(FRocksJsonWriter::EStyle::Pretty, 1);
	Data.BeginObject();
	WritePoses(TEXT("sourcePoses"), RocksReflectedMember<FPoses>(Retargeter, TEXT("SourceRetargetPoses")), Dumper, Data);
	WritePoses(TEXT("targetPoses"), RocksReflectedMember<FPoses>(Retargeter, TEXT("TargetRetargetPoses")), Dumper, Data);
	WriteName(TEXT("sourcePose"), Retargeter.GetCurrentRetargetPoseName(ERetargetSourceOrTarget::Source), Data);
	WriteName(TEXT("targetPose"), Retargeter.GetCurrentRetargetPoseName(ERetargetSourceOrTarget::Target), Data);
	WriteOps(Retargeter.GetRetargetOps(), Dumper, Data);
	WriteProfiles(Retargeter, RocksReflectedMember<TMap<FName, FRetargetProfile>>(Retargeter, TEXT("Profiles")), Dumper, Data);
	WriteName(TEXT("currentProfile"), RocksReflectedMember<FName>(Retargeter, TEXT("CurrentProfile")), Data);
	WriteOverrideSets(Retargeter, Dumper, Data);
	WriteVariables(Retargeter.GetVariables().Bag, Dumper, Data);
	Data.EndObject();
	OutBody.Data = Data.FinishFragment();
	OutBody.References = Dumper.GetReferences();
}
