#include "ControlRig.h"
#include "ControlRigAssetFactory.h"
#include "ControlRigAssetReference.h"
#include "ControlRigBlueprintLegacy.h"
#include "ControlRigEditorAsset.h"
#include "ControlRigOverride.h"
#include "ControlRigRuntimeAsset.h"
#include "ModularRig.h"
#include "ModularRigController.h"
#include "RigVMEditorAsset.h"
#include "RigVMModel/Nodes/RigVMCollapseNode.h"
#include "RigVMModel/Nodes/RigVMFunctionReferenceNode.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "RigVMModel/Nodes/RigVMVariableNode.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMFunctionLibrary.h"
#include "RigVMModel/RigVMGraph.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "RocksAssetBody.h"
#include "RocksControlRigExtractor.h"
#include "RocksExportClosure.h"
#include "RocksExportCommon.h"
#include "RocksExportSelfTest.h"
#include "RocksExportSelfTestJson.h"
#include "RocksRigNodeList.h"
#include "UObject/Package.h"
#include "Units/Execution/RigUnit_BeginExecution.h"
#include "Units/Hierarchy/RigUnit_SetBoneTransform.h"

namespace RocksExportControlRigTestPrivate
{
	using namespace RocksExportSelfTestJson;

	static const TCHAR* const PackageRoot = TEXT("/Temp/RocksExportSelfTest/");
	static const TCHAR* const LibraryName = TEXT("CR_Library");
	static const TCHAR* const CallerName = TEXT("CR_Caller");
	static const TCHAR* const ModularName = TEXT("CR_Modular");
	static const TCHAR* const LimbName = TEXT("CR_Limb");
	static const TCHAR* const FunctionName = TEXT("Shift");
	static const FRotator TurnedPose(10.0, 20.0, 30.0);
	static const TCHAR* const SetTransformType = TEXT("/Script/ControlRig.RigUnit_SetTransform");
	static const TCHAR* const SetBoneTransformType = TEXT("/Script/ControlRig.RigUnit_SetBoneTransform");

	static const TCHAR* const ArmRig = TEXT("/ControlRigModules/Modules/Arm.Arm");

	// UE가 내놓는 모듈이다. 플러그인이 없는 프로젝트에서는 건너뛴다.
	static const TCHAR* const StockRigs[] = {
		TEXT("/ControlRig/Modules/Modules56/Root.Root"),
		ArmRig,
		TEXT("/ControlRigModules/Modules/Leg.Leg"),
	};

	static UControlRigRuntimeAsset* CreateRig(const TCHAR* Name, UClass* ParentClass)
	{
		UControlRigAssetFactory* Factory = NewObject<UControlRigAssetFactory>();
		Factory->ParentClass = ParentClass;
		const FString Path = FString(PackageRoot) + Name;

		// 앞에 돌린 시험의 rig가 남아 있으면 이름을 비운다. 살아 있는 에셋 위에 다시 만들지 않는다.
		if (UPackage* Old = FindPackage(nullptr, *Path))
		{
			const FName Unused = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), Old->GetFName());
			Old->Rename(*Unused.ToString(), nullptr, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		}

		UPackage* Package = CreatePackage(*Path);
		return Cast<UControlRigRuntimeAsset>(Factory->FactoryCreateNew(UControlRigRuntimeAsset::StaticClass(), Package, FName(Name), RF_Public, nullptr, GWarn));
	}

	static TSharedPtr<FJsonObject> FindNamed(const TArray<TSharedPtr<FJsonObject>>& Items, const TCHAR* Key, const FString& Value)
	{
		for (const TSharedPtr<FJsonObject>& Item : Items)
		{
			if (Item.IsValid() && IsText(Item, Key, *Value))
			{
				return Item;
			}
		}

		return nullptr;
	}

	static bool HasLink(const TSharedPtr<FJsonObject>& Graph, const FString& Source, const FString& Target)
	{
		const TArray<TSharedPtr<FJsonValue>>* Links = nullptr;
		if (!Graph->TryGetArrayField(TEXT("links"), Links))
		{
			return false;
		}

		for (const TSharedPtr<FJsonValue>& Link : *Links)
		{
			const TArray<TSharedPtr<FJsonValue>>& Ends = Link->AsArray();
			if (Ends.Num() == 2 && Ends[0]->AsString() == Source && Ends[1]->AsString() == Target)
			{
				return true;
			}
		}

		return false;
	}

	static bool HasHardReference(const FRocksAssetBody& Body, const FString& Path)
	{
		return Body.References.ContainsByPredicate([&Path](const auto& Reference) { return Reference.Path == Path && Reference.bHard; });
	}

	// 두 번 추출해 bytes가 같은지, 패키지가 바뀐 것으로 표시되지 않는지 보고 본문을 돌려준다.
	static bool ExtractTwice(UObject& Asset, FRocksAssetBody& OutBody, TArray<FString>& Errors)
	{
		const FString Name = Asset.GetPathName();
		UPackage* Package = Asset.GetPackage();
		const bool bWasDirty = Package->IsDirty();
		Package->SetDirtyFlag(false);
		FRocksAssetBody Again;
		const bool bExtracted = FRocksControlRigExtractor::Extract(Asset, OutBody) && FRocksControlRigExtractor::Extract(Asset, Again);
		const bool bDirtied = Package->IsDirty();
		Package->SetDirtyFlag(bWasDirty);
		Expect(Errors, bExtracted, FString::Printf(TEXT("%s has no content to extract"), *Name));
		Expect(Errors, !bDirtied, FString::Printf(TEXT("%s was marked dirty by the extraction"), *Name));
		Expect(Errors, OutBody.Data == Again.Data && OutBody.Settings == Again.Settings, FString::Printf(TEXT("%s extraction is not deterministic"), *Name));
		return bExtracted;
	}

	// 다른 rig가 부를 함수 하나를 가진 rig다.
	static URigVMLibraryNode* FillLibrary(UControlRigRuntimeAsset& Asset)
	{
		IRigVMEditorAssetInterface* Rig = Cast<IRigVMEditorAssetInterface>(Asset.GetEditorAsset());
		URigVMController* Controller = Rig->GetOrCreateController(Rig->GetLocalFunctionLibrary());
		URigVMLibraryNode* Function = Controller->AddFunctionToLibrary(FunctionName, true, FVector2D::ZeroVector, false);
		if (Function != nullptr)
		{
			Controller->MarkFunctionAsPublic(FunctionName, true, false);
		}

		return Function;
	}

	// 본 둘, 컨트롤 둘, 변수 하나와, 낡은 노드 둘(하나는 접은 그래프 안)과 다른 rig의 함수를 부르는 그래프다.
	static bool FillCaller(UControlRigRuntimeAsset& Asset, const URigVMLibraryNode& Function)
	{
		UObject* EditorAsset = Asset.GetEditorAsset();
		IRigVMEditorAssetInterface* Rig = Cast<IRigVMEditorAssetInterface>(EditorAsset);
		URigHierarchyController* Hierarchy = Cast<IControlRigEditorAssetInterface>(EditorAsset)->GetHierarchyController();
		const FRigElementKey Root = Hierarchy->AddBone(TEXT("root"), FRigElementKey(), FTransform::Identity, false, ERigBoneType::Imported);
		const FRigElementKey Child = Hierarchy->AddBone(TEXT("child"), Root, FTransform(FVector(0.0, 0.0, 96.0)), false, ERigBoneType::User);
		FRigControlSettings Settings;
		Settings.ControlType = ERigControlType::Float;
		Settings.MinimumValue = FRigControlValue::Make<float>(-2.0f);
		Settings.MaximumValue = FRigControlValue::Make<float>(3.0f);
		Hierarchy->AddControl(TEXT("slider"), Root, Settings, FRigControlValue::Make<float>(0.25f), FTransform(FVector(5.0, 0.0, 0.0)), FTransform::Identity, false);

		FRigControlSettings TurnSettings;
		TurnSettings.ControlType = ERigControlType::Rotator;
		TurnSettings.bUsePreferredRotationOrder = true;
		TurnSettings.PreferredRotationOrder = EEulerRotationOrder::ZYX;
		TurnSettings.LimitEnabled = {FRigControlLimitEnabled(true, false), FRigControlLimitEnabled(false, true), FRigControlLimitEnabled(false, false)};
		TurnSettings.MinimumValue = URigHierarchy::MakeControlValueFromRotator(FRotator(-10.0, -20.0, -30.0));
		TurnSettings.MaximumValue = URigHierarchy::MakeControlValueFromRotator(FRotator(40.0, 50.0, 60.0));
		Hierarchy->AddControl(TEXT("turn"), Root, TurnSettings, URigHierarchy::MakeControlValueFromRotator(TurnedPose), FTransform::Identity, FTransform::Identity, false);
		Rig->AddMemberVariable(TEXT("Blend"), TEXT("double"), true, false, TEXT("0.500000"));

		URigVMController* Controller = Rig->GetOrCreateController();
		FString Begin;
		for (const URigVMNode* Node : Controller->GetGraph()->GetNodes())
		{
			const URigVMUnitNode* Unit = Cast<URigVMUnitNode>(Node);
			if (Unit != nullptr && Unit->GetScriptStruct() == FRigUnit_BeginExecution::StaticStruct())
			{
				Begin = Unit->GetName();
			}
		}

		if (Begin.IsEmpty())
		{
			Begin = TEXT("Begin");
			Controller->AddUnitNode(FRigUnit_BeginExecution::StaticStruct(), TEXT("Execute"), FVector2D::ZeroVector, Begin, false);
		}

		UScriptStruct* Deprecated = FRigUnit_SetBoneTransform::StaticStruct();
		const bool bAdded = Controller->AddUnitNode(Deprecated, TEXT("Execute"), FVector2D(200.0, 0.0), TEXT("Old"), false) != nullptr
			&& Controller->AddUnitNode(Deprecated, TEXT("Execute"), FVector2D(400.0, 0.0), TEXT("OldInner"), false) != nullptr
			&& Controller->AddVariableNode(TEXT("Blend"), TEXT("double"), nullptr, true, FString(), FVector2D(0.0, 200.0), TEXT("GetBlend"), false) != nullptr
			&& Controller->AddFunctionReferenceNodeFromDescription(Function.GetFunctionHeader(), FVector2D(600.0, 0.0), TEXT("Call"), false) != nullptr;
		return bAdded && Controller->SetPinDefaultValue(TEXT("Old.Bone"), Child.Name.ToString(), true, false) && Controller->SetPinDefaultValue(TEXT("OldInner.Bone"), Root.Name.ToString(), true, false)
			&& Controller->AddLink(TEXT("GetBlend.Value"), TEXT("Old.Weight"), false) && Controller->AddLink(Begin + TEXT(".ExecutePin"), TEXT("Old.ExecutePin"), false)
			&& Controller->AddLink(TEXT("Old.ExecutePin"), TEXT("OldInner.ExecutePin"), false) && Controller->AddLink(TEXT("OldInner.ExecutePin"), TEXT("Call.ExecuteContext"), false)
			&& Controller->CollapseNodes({FName(TEXT("OldInner"))}, TEXT("Inner"), false) != nullptr;
	}

	static void CheckHierarchy(const TSharedPtr<FJsonObject>& Data, TArray<FString>& Errors)
	{
		const TArray<TSharedPtr<FJsonObject>> Elements = Objects(Data, TEXT("elements"));
		const TSharedPtr<FJsonObject> Child = FindNamed(Elements, TEXT("name"), TEXT("child"));
		const TSharedPtr<FJsonObject> Root = FindNamed(Elements, TEXT("name"), TEXT("root"));
		const TSharedPtr<FJsonObject> Slider = FindNamed(Elements, TEXT("name"), TEXT("slider"));
		const TSharedPtr<FJsonObject> Turn = FindNamed(Elements, TEXT("name"), TEXT("turn"));
		const bool bFound = Elements.Num() == 4 && Child.IsValid() && Root.IsValid() && Slider.IsValid() && Turn.IsValid();
		Expect(Errors, bFound, TEXT("Control Rig elements"));
		if (!bFound)
		{
			return;
		}

		const TArray<TSharedPtr<FJsonObject>> Parents = Objects(Child, TEXT("parents"));
		Expect(Errors, IsFlag(Root, TEXT("imported"), true) && IsFlag(Child, TEXT("imported"), false) && Parents.Num() == 1 && IsText(Parents[0], TEXT("name"), TEXT("root"))
			&& IsNumber(Child->GetObjectField(TEXT("local"))->GetObjectField(TEXT("Translation")), TEXT("Z"), 96.0), TEXT("Control Rig bones"));
		Expect(Errors, IsText(Slider, TEXT("type"), TEXT("Control")) && IsNumber(Slider, TEXT("value"), 0.25) && IsNumber(Slider, TEXT("minimum"), -2.0) && IsNumber(Slider, TEXT("maximum"), 3.0)
			&& IsNumber(Slider->GetObjectField(TEXT("offset"))->GetObjectField(TEXT("Translation")), TEXT("X"), 5.0) && IsText(Slider->GetObjectField(TEXT("settings")), TEXT("ControlType"), TEXT("Float")), TEXT("Control Rig control"));

		// 회전의 자세는 변환으로 온다. 제한은 X, Y, Z(Roll, Pitch, Yaw)의 차례다.
		const TSharedPtr<FJsonObject> Rotation = Turn->GetObjectField(TEXT("transform"))->GetObjectField(TEXT("Rotation"));
		const FQuat Pose(Rotation->GetNumberField(TEXT("X")), Rotation->GetNumberField(TEXT("Y")), Rotation->GetNumberField(TEXT("Z")), Rotation->GetNumberField(TEXT("W")));
		const TArray<TSharedPtr<FJsonObject>> Limits = Objects(Turn->GetObjectField(TEXT("settings")), TEXT("LimitEnabled"));
		Expect(Errors, Pose.AngularDistance(TurnedPose.Quaternion()) < 1.0e-4 && IsNumber(Turn->GetObjectField(TEXT("minimum")), TEXT("Roll"), -30.0) && IsNumber(Turn->GetObjectField(TEXT("maximum")), TEXT("Pitch"), 40.0)
			&& IsText(Turn->GetObjectField(TEXT("settings")), TEXT("PreferredRotationOrder"), TEXT("ZYX")) && Limits.Num() == 3 && IsFlag(Limits[0], TEXT("bMinimum"), true) && IsFlag(Limits[1], TEXT("bMaximum"), true), TEXT("Control Rig rotation control"));
	}

	// 낡은 노드가 새 노드가 되고, 값과 연결이 새 핀으로 옮겨 갔는지 본다.
	static void CheckGraphs(const TSharedPtr<FJsonObject>& Data, const FString& RootPath, const FString& LibraryPath, TArray<FString>& Errors)
	{
		const TArray<TSharedPtr<FJsonObject>> Graphs = Objects(Data, TEXT("graphs"));
		const TSharedPtr<FJsonObject> Event = FindNamed(Graphs, TEXT("path"), RootPath);
		const TSharedPtr<FJsonObject> Inner = FindNamed(Graphs, TEXT("path"), RootPath + TEXT("|Inner"));
		const bool bGraphs = Graphs.Num() == 2 && Event.IsValid() && Inner.IsValid() && IsText(Event, TEXT("role"), TEXT("Event")) && IsText(Inner, TEXT("role"), TEXT("Collapse"));
		Expect(Errors, bGraphs, TEXT("Control Rig graphs"));
		if (!bGraphs)
		{
			return;
		}

		const TArray<TSharedPtr<FJsonObject>> Nodes = Objects(Event, TEXT("nodes"));
		const TSharedPtr<FJsonObject> Upgraded = FindNamed(Nodes, TEXT("name"), TEXT("Old"));
		const TSharedPtr<FJsonObject> InnerUpgraded = FindNamed(Objects(Inner, TEXT("nodes")), TEXT("name"), TEXT("OldInner"));
		const bool bUpgraded = Upgraded.IsValid() && InnerUpgraded.IsValid() && IsText(Upgraded, TEXT("type"), SetTransformType) && IsText(InnerUpgraded, TEXT("type"), SetTransformType)
			&& IsText(Upgraded, TEXT("kind"), TEXT("Unit")) && !Upgraded->HasField(TEXT("isDeprecated"));
		Expect(Errors, bUpgraded, TEXT("deprecated Control Rig nodes were not upgraded"));
		if (bUpgraded)
		{
			const TSharedPtr<FJsonObject> Item = FindNamed(Objects(Upgraded, TEXT("pins")), TEXT("name"), TEXT("Item"));
			const TSharedPtr<FJsonObject>* Value = nullptr;
			Expect(Errors, Item.IsValid() && IsText(Item, TEXT("typeObject"), TEXT("/Script/ControlRig.RigElementKey")) && Item->TryGetObjectField(TEXT("value"), Value)
				&& IsText(*Value, TEXT("Type"), TEXT("Bone")) && IsText(*Value, TEXT("Name"), TEXT("child")), TEXT("upgraded pin value"));
			const TSharedPtr<FJsonObject> Weight = FindNamed(Objects(Upgraded, TEXT("pins")), TEXT("name"), TEXT("Weight"));
			Expect(Errors, Weight.IsValid() && !Weight->HasField(TEXT("value")), TEXT("a linked pin must not hold a value"));
		}

		Expect(Errors, HasLink(Event, TEXT("GetBlend.Value"), TEXT("Old.Weight")), TEXT("link to the upgraded node"));
		const TSharedPtr<FJsonObject> Variable = FindNamed(Nodes, TEXT("name"), TEXT("GetBlend"));
		Expect(Errors, Variable.IsValid() && IsText(Variable, TEXT("kind"), TEXT("Variable")) && IsText(Variable, TEXT("variable"), TEXT("Blend")) && IsFlag(Variable, TEXT("isGetter"), true)
			&& IsText(Variable, TEXT("scope"), TEXT("Rig")), TEXT("Control Rig variable node"));
		const TSharedPtr<FJsonObject> Collapse = FindNamed(Nodes, TEXT("name"), TEXT("Inner"));
		Expect(Errors, Collapse.IsValid() && IsText(Collapse, TEXT("kind"), TEXT("Collapse")) && IsText(Collapse, TEXT("graph"), *(RootPath + TEXT("|Inner"))), TEXT("collapsed node"));
		const TSharedPtr<FJsonObject> Call = FindNamed(Nodes, TEXT("name"), TEXT("Call"));
		const TSharedPtr<FJsonObject>* Function = nullptr;
		Expect(Errors, Call.IsValid() && IsText(Call, TEXT("kind"), TEXT("FunctionReference")) && Call->TryGetObjectField(TEXT("function"), Function) && IsText(*Function, TEXT("name"), FunctionName)
			&& IsText((*Function)->GetObjectField(TEXT("owner")), TEXT("objectPath"), *LibraryPath), TEXT("function call"));
	}

	// 핀에 나온 구조의 칸과, 그 칸의 열거자의 수가 표에 있는지 본다.
	static void CheckTypes(const TSharedPtr<FJsonObject>& Data, TArray<FString>& Errors)
	{
		const TArray<TSharedPtr<FJsonObject>> Types = Objects(Data, TEXT("types"));
		const TSharedPtr<FJsonObject> Key = FindNamed(Types, TEXT("path"), TEXT("/Script/ControlRig.RigElementKey"));
		const TSharedPtr<FJsonObject> ElementType = FindNamed(Types, TEXT("path"), TEXT("/Script/ControlRig.ERigElementType"));
		const bool bFound = Key.IsValid() && ElementType.IsValid() && IsText(Key, TEXT("kind"), TEXT("Struct")) && IsText(ElementType, TEXT("kind"), TEXT("Enum"));
		Expect(Errors, bFound, TEXT("Control Rig type table"));
		if (!bFound)
		{
			return;
		}

		const TSharedPtr<FJsonObject> Field = FindNamed(Objects(Key, TEXT("fields")), TEXT("name"), TEXT("Type"));
		const TSharedPtr<FJsonObject> Socket = FindNamed(Objects(ElementType, TEXT("values")), TEXT("name"), TEXT("Socket"));
		Expect(Errors, Field.IsValid() && IsText(Field, TEXT("typeObject"), TEXT("/Script/ControlRig.ERigElementType")) && IsFlag(Field, TEXT("isArray"), false), TEXT("the field of a listed struct"));
		Expect(Errors, Socket.IsValid() && IsNumber(Socket, TEXT("value"), 128.0), TEXT("the number of a listed enumerator"));
	}

	static void CheckMadeRigs(TArray<FString>& Errors)
	{
		UControlRigRuntimeAsset* Library = CreateRig(LibraryName, UControlRig::StaticClass());
		UControlRigRuntimeAsset* Caller = CreateRig(CallerName, UControlRig::StaticClass());
		URigVMLibraryNode* Function = Library != nullptr ? FillLibrary(*Library) : nullptr;
		const bool bFilled = Function != nullptr && Caller != nullptr && FillCaller(*Caller, *Function);
		Expect(Errors, bFilled, TEXT("cannot make the test Control Rigs"));
		if (!bFilled)
		{
			return;
		}

		FRocksAssetBody LibraryBody;
		FRocksAssetBody Body;
		if (!ExtractTwice(*Library, LibraryBody, Errors) || !ExtractTwice(*Caller, Body, Errors))
		{
			return;
		}

		const TSharedPtr<FJsonObject> LibraryData = Parse(LibraryBody.Data);
		const TSharedPtr<FJsonObject> Data = Parse(Body.Data);
		const TSharedPtr<FJsonObject> Settings = Parse(Body.Settings);
		const bool bParsed = LibraryData.IsValid() && Data.IsValid() && Settings.IsValid();
		Expect(Errors, bParsed, TEXT("Control Rig JSON"));
		if (!bParsed)
		{
			return;
		}

		for (const FRocksExportDiagnostic& Diagnostic : Body.Diagnostics)
		{
			Errors.Add(FString::Printf(TEXT("unexpected Control Rig diagnostic %s: %s"), *Diagnostic.Code, *Diagnostic.Message));
		}

		Expect(Errors, IsText(Data, TEXT("rigType"), TEXT("IndependentRig")) && Settings->HasField(TEXT("PreviewSkeletalMesh")) && Settings->HasField(TEXT("ShapeLibraries")), TEXT("Control Rig type and settings"));
		CheckHierarchy(Data, Errors);

		const TSharedPtr<FJsonObject> Variable = FindNamed(Objects(Data, TEXT("variables")), TEXT("name"), TEXT("Blend"));
		Expect(Errors, Variable.IsValid() && IsText(Variable, TEXT("type"), TEXT("double")) && IsFlag(Variable, TEXT("isPublic"), true) && IsNumber(Variable, TEXT("value"), 0.5), TEXT("Control Rig variable"));

		// 원본의 그래프는 낡은 노드를 그대로 갖고 있어야 한다.
		IRigVMEditorAssetInterface* Rig = Cast<IRigVMEditorAssetInterface>(Caller->GetEditorAsset());
		const URigVMGraph* Root = Rig->GetOrCreateController()->GetGraph();
		const URigVMUnitNode* Old = Cast<URigVMUnitNode>(Root->FindNodeByName(TEXT("Old")));
		Expect(Errors, Old != nullptr && Old->GetScriptStruct() == FRigUnit_SetBoneTransform::StaticStruct(), TEXT("the extraction changed the original graph"));
		CheckGraphs(Data, Root->GetName(), Library->GetPathName(), Errors);
		CheckTypes(Data, Errors);
		Expect(Errors, HasHardReference(Body, Library->GetPathName()), TEXT("the function owner is not a hard dependency"));

		const TArray<TSharedPtr<FJsonObject>> LibraryGraphs = Objects(LibraryData, TEXT("graphs"));
		const TSharedPtr<FJsonObject> FunctionGraph = FindNamed(LibraryGraphs, TEXT("role"), TEXT("Function"));
		const TSharedPtr<FJsonObject>* FunctionInfo = nullptr;
		Expect(Errors, FunctionGraph.IsValid() && FunctionGraph->TryGetObjectField(TEXT("function"), FunctionInfo) && IsText(*FunctionInfo, TEXT("name"), FunctionName)
			&& IsFlag(*FunctionInfo, TEXT("isPublic"), true) && IsFlag(*FunctionInfo, TEXT("isPure"), false), TEXT("Control Rig function graph"));
	}

	// UE가 내놓는 모듈은 실제 그래프가 크다. 값을 읽지 못한 핀과 잃은 연결이 없는지, 함수의 주인이 hard 의존인지 본다.
	static void CheckStockRigs(TArray<FString>& Errors)
	{
		for (const TCHAR* Path : StockRigs)
		{
			UObject* Asset = LoadObject<UObject>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (Asset == nullptr)
			{
				RocksExportSelfTest::MarkNotRun(FString::Printf(TEXT("ControlRigExtraction: not run: %s is missing"), Path));
				continue;
			}

			FRocksAssetBody Body;
			const TSharedPtr<FJsonObject> Data = ExtractTwice(*Asset, Body, Errors) ? Parse(Body.Data) : nullptr;
			Expect(Errors, Data.IsValid(), FString::Printf(TEXT("%s JSON"), Path));
			if (!Data.IsValid())
			{
				continue;
			}

			for (const FRocksExportDiagnostic& Diagnostic : Body.Diagnostics)
			{
				if (Diagnostic.Severity != RocksExport::SeverityInfo)
				{
					Errors.Add(FString::Printf(TEXT("%s: %s: %s"), Path, *Diagnostic.Code, *Diagnostic.Message));
				}
			}

			const TArray<TSharedPtr<FJsonObject>> Graphs = Objects(Data, TEXT("graphs"));
			Expect(Errors, IsText(Data, TEXT("rigType"), TEXT("RigModule")) && !Graphs.IsEmpty() && FindNamed(Objects(Data, TEXT("elements")), TEXT("type"), TEXT("Connector")).IsValid(),
				FString::Printf(TEXT("%s content"), Path));
			for (const TSharedPtr<FJsonObject>& Graph : Graphs)
			{
				for (const TSharedPtr<FJsonObject>& Node : Objects(Graph, TEXT("nodes")))
				{
					const TSharedPtr<FJsonObject>* Function = nullptr;
					if (Node->TryGetObjectField(TEXT("function"), Function))
					{
						const FString Owner = (*Function)->GetObjectField(TEXT("owner"))->GetStringField(TEXT("objectPath"));
						Expect(Errors, Owner == Asset->GetPathName() || HasHardReference(Body, Owner), FString::Printf(TEXT("%s calls a function of %s, which is not a hard dependency"), Path, *Owner));
					}
				}
			}
		}
	}

	static void CheckModularRig(TArray<FString>& Errors)
	{
		UControlRigRuntimeAsset* Modular = CreateRig(ModularName, UModularRig::StaticClass());
		FRocksAssetBody Body;
		const TSharedPtr<FJsonObject> Data = Modular != nullptr && ExtractTwice(*Modular, Body, Errors) ? Parse(Body.Data) : nullptr;
		Expect(Errors, Data.IsValid(), TEXT("modular rig"));
		if (!Data.IsValid())
		{
			return;
		}

		const TArray<TSharedPtr<FJsonObject>> Modules = Objects(Data, TEXT("modules"));
		const TSharedPtr<FJsonObject>* Rig = nullptr;
		FString RigPath;
		Expect(Errors, IsText(Data, TEXT("rigType"), TEXT("ModularRig")) && Modules.Num() == 1 && IsText(Modules[0], TEXT("name"), TEXT("Root")) && IsText(Modules[0], TEXT("parent"), TEXT(""))
			&& Modules[0]->TryGetObjectField(TEXT("rig"), Rig) && (*Rig)->TryGetStringField(TEXT("objectPath"), RigPath) && HasHardReference(Body, RigPath), TEXT("modular rig modules"));
	}

	// 모듈 하나를 더해 값을 덮어쓰고 변수를 잇는다. 추출은 덮어쓴 뒤의 값 전체와 타입을 적는다.
	static void CheckModuleValues(TArray<FString>& Errors)
	{
		UObject* Arm = LoadObject<UObject>(nullptr, ArmRig, nullptr, LOAD_NoWarn | LOAD_Quiet);
		UControlRigRuntimeAsset* Modular = Arm != nullptr ? CreateRig(ModularName, UModularRig::StaticClass()) : nullptr;
		if (Modular == nullptr)
		{
			return;
		}

		UObject* EditorAsset = Modular->GetEditorAsset();
		IRigVMEditorAssetInterface* Rig = Cast<IRigVMEditorAssetInterface>(EditorAsset);
		UModularRigController* Controller = Cast<IControlRigEditorAssetInterface>(EditorAsset)->GetModularRigController();
		const FControlRigAssetStrongReference ArmReference(Arm);
		const FName Name = Controller->AddModuleFromAssetReference(TEXT("Arm"), ArmReference, NAME_None, false);
		const IRigVMEditorAssetInterface* ArmEditor = Cast<IRigVMEditorAssetInterface>(ArmReference.GetEditorAsset());
		TArray<FRigVMGraphVariableDescription> Variables;
		if (ArmEditor != nullptr)
		{
			Variables = ArmEditor->GetAssetVariables().FilterByPredicate([](const FRigVMGraphVariableDescription& Variable) { return Variable.bPublic && Variable.CPPType == TEXT("bool"); });
		}

		Expect(Errors, !Name.IsNone() && Variables.Num() >= 2, TEXT("the arm module has no two public flags to test with"));
		if (Name.IsNone() || Variables.Num() < 2)
		{
			return;
		}

		const FString Value = Variables[0].DefaultValue.ToBool() ? TEXT("False") : TEXT("True");
		Rig->AddMemberVariable(TEXT("Flag"), TEXT("bool"), true, false, TEXT("True"));
		Expect(Errors, Controller->SetConfigValueInModule(Name, FControlRigOverrideValue(Variables[0].Name.ToString(), ArmReference.GetVariablesStruct(), Value, Name), false) && Controller->BindModuleVariable(Name, Variables[1].Name, TEXT("Flag"), false), TEXT("the arm module could not be set up"));

		FRocksAssetBody Body;
		const TSharedPtr<FJsonObject> Data = ExtractTwice(*Modular, Body, Errors) ? Parse(Body.Data) : nullptr;
		const TSharedPtr<FJsonObject> Module = Data.IsValid() ? FindNamed(Objects(Data, TEXT("modules")), TEXT("name"), Name.ToString()) : nullptr;
		Expect(Errors, Module.IsValid(), TEXT("the arm module"));
		if (!Module.IsValid())
		{
			return;
		}

		const TArray<TSharedPtr<FJsonObject>> Overrides = Objects(Module, TEXT("overrides"));
		const TArray<TSharedPtr<FJsonObject>> Bindings = Objects(Module, TEXT("bindings"));
		bool bValue = false;
		Expect(Errors, Overrides.Num() == 1 && IsText(Overrides[0], TEXT("name"), *Variables[0].Name.ToString()) && IsText(Overrides[0], TEXT("type"), TEXT("bool"))
			&& Overrides[0]->TryGetBoolField(TEXT("value"), bValue) && bValue == Value.ToBool(), TEXT("the value of the arm module"));
		Expect(Errors, Bindings.Num() == 1 && IsText(Bindings[0], TEXT("variable"), *Variables[1].Name.ToString()) && IsText(Bindings[0], TEXT("type"), TEXT("bool")) && IsText(Bindings[0], TEXT("source"), TEXT("Flag")),
			TEXT("the binding of the arm module"));
	}

	// 배열 변수의 원소 하나를 덮어쓴다. UE는 배열이 아니라 원소의 프로퍼티로 덮어쓴 자리를 기억하므로 값 전체를 읽는지 본다.
	static void CheckArrayOverride(TArray<FString>& Errors)
	{
		UControlRigRuntimeAsset* Limb = CreateRig(LimbName, UControlRig::StaticClass());
		UControlRigRuntimeAsset* Modular = CreateRig(ModularName, UModularRig::StaticClass());
		IControlRigEditorAssetInterface* LimbRig = Limb != nullptr ? Cast<IControlRigEditorAssetInterface>(Limb->GetEditorAsset()) : nullptr;
		if (LimbRig == nullptr || Modular == nullptr)
		{
			Errors.Add(TEXT("the rigs of the array override could not be made"));
			return;
		}

		// 앞의 변수가 있어야 배열이 구조의 맨 앞에 있지 않다.
		IRigVMEditorAssetInterface* LimbVariables = Cast<IRigVMEditorAssetInterface>(Limb->GetEditorAsset());
		LimbVariables->AddMemberVariable(TEXT("Before"), TEXT("double"), true, false, TEXT("5.000000"));
		LimbVariables->AddMemberVariable(TEXT("Lengths"), TEXT("TArray<double>"), true, false, TEXT("(1.000000,2.000000,3.000000)"));
		FString Reason;
		Expect(Errors, LimbRig->TurnIntoControlRigModule(false, &Reason), TEXT("the limb could not be turned into a rig module"));
		// UE는 저장할 때 종류를 적는다. 저장하지 않은 모듈도 종류가 맞게 나온다.
		FRocksAssetBody LimbBody;
		const TSharedPtr<FJsonObject> LimbData = ExtractTwice(*Limb, LimbBody, Errors) ? Parse(LimbBody.Data) : nullptr;
		Expect(Errors, LimbData.IsValid() && IsText(LimbData, TEXT("rigType"), TEXT("RigModule")), TEXT("the type of a rig module that was not saved"));
		LimbRig->SetControlRigType(EControlRigType::RigModule);

		UModularRigController* Controller = Cast<IControlRigEditorAssetInterface>(Modular->GetEditorAsset())->GetModularRigController();
		const FControlRigAssetStrongReference LimbReference(static_cast<UObject*>(Limb));
		const FName Name = Controller->AddModuleFromAssetReference(TEXT("Limb"), LimbReference, NAME_None, false);
		Expect(Errors, !Name.IsNone() && Controller->SetConfigValueInModule(Name, FControlRigOverrideValue(TEXT("Lengths[1]"), LimbReference.GetVariablesStruct(), FString(TEXT("9.000000")), Name), false), TEXT("the array of the limb module could not be overridden"));

		FRocksAssetBody Body;
		const TSharedPtr<FJsonObject> Data = ExtractTwice(*Modular, Body, Errors) ? Parse(Body.Data) : nullptr;
		const TSharedPtr<FJsonObject> Module = Data.IsValid() ? FindNamed(Objects(Data, TEXT("modules")), TEXT("name"), Name.ToString()) : nullptr;
		const TArray<TSharedPtr<FJsonObject>> Overrides = Module.IsValid() ? Objects(Module, TEXT("overrides")) : TArray<TSharedPtr<FJsonObject>>();
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		Expect(Errors, Overrides.Num() == 1 && IsText(Overrides[0], TEXT("name"), TEXT("Lengths")) && IsFlag(Overrides[0], TEXT("isArray"), true) && Overrides[0]->TryGetArrayField(TEXT("value"), Values)
			&& Values->Num() == 3 && (*Values)[0]->AsNumber() == 1.0 && (*Values)[1]->AsNumber() == 9.0 && (*Values)[2]->AsNumber() == 3.0, TEXT("the array of the limb module"));
	}

	static void CheckPaths(TArray<FString>& Errors)
	{
		bool bOldInScope = false;
		bool bNewInScope = false;
		Expect(Errors, RocksExchangeClassName(UControlRigBlueprint::StaticClass(), bOldInScope) == FRocksControlRigExtractor::ClassName && bOldInScope
			&& RocksExchangeClassName(UControlRigRuntimeAsset::StaticClass(), bNewInScope) == FRocksControlRigExtractor::ClassName && bNewInScope, TEXT("Control Rig classes are not in scope"));

		const FString Expected = TEXT("/Game/Rigs/CR_A.CR_A");
		for (const TCHAR* Path : {TEXT("/Game/Rigs/CR_A.CR_A"), TEXT("/Game/Rigs/CR_A.CR_A_C"), TEXT("/Game/Rigs/CR_A.CR_A:EditorAsset")})
		{
			Expect(Errors, FRocksControlRigExtractor::AssetPathOf(FSoftObjectPath(Path)) == Expected, FString::Printf(TEXT("owner of %s"), Path));
		}

		Expect(Errors, FRocksControlRigExtractor::AssetPathOf(FSoftObjectPath()).IsEmpty(), TEXT("owner of an empty path"));
	}
}

void RocksExportSelfTest::RunControlRigExtraction(TArray<FString>& Errors)
{
	using namespace RocksExportControlRigTestPrivate;

	CheckPaths(Errors);
	CheckMadeRigs(Errors);
	CheckModularRig(Errors);
	CheckModuleValues(Errors);
	CheckArrayOverride(Errors);
	CheckStockRigs(Errors);
}

void RocksExportSelfTest::RunRigNodeList(TArray<FString>& Errors)
{
	using namespace RocksExportControlRigTestPrivate;

	TArray<uint8> Bytes;
	TArray<uint8> Again;
	FString Error;
	if (!FRocksRigNodeList::Build(Bytes, Error))
	{
		MarkNotRun(FString::Printf(TEXT("RigNodeList: not run: %s"), *Error));
		return;
	}

	Expect(Errors, FRocksRigNodeList::Build(Again, Error) && Bytes == Again, TEXT("rig node list is not deterministic"));
	const TSharedPtr<FJsonObject> List = Parse(Bytes);
	Expect(Errors, List.IsValid(), TEXT("rig node list JSON"));
	if (!List.IsValid())
	{
		return;
	}

	const TArray<TSharedPtr<FJsonObject>> Nodes = Objects(List, TEXT("nodes"));
	const TSharedPtr<FJsonObject> Old = FindNamed(Nodes, TEXT("type"), SetBoneTransformType);
	const TSharedPtr<FJsonObject> New = FindNamed(Nodes, TEXT("type"), SetTransformType);
	const TSharedPtr<FJsonObject> If = FindNamed(Nodes, TEXT("type"), TEXT("/Script/RigVM.RigVMDispatch_If"));
	Expect(Errors, Old.IsValid() && IsFlag(Old, TEXT("isDeprecated"), true) && IsText(Old, TEXT("upgradesTo"), SetTransformType), TEXT("deprecated node in the rig node list"));
	const TSharedPtr<FJsonObject> Item = New.IsValid() ? FindNamed(Objects(New, TEXT("pins")), TEXT("name"), TEXT("Item")) : nullptr;
	Expect(Errors, Item.IsValid() && !New->HasField(TEXT("isDeprecated")) && IsText(New, TEXT("kind"), TEXT("Unit")) && IsText(Item, TEXT("direction"), TEXT("Input")) && Item->HasField(TEXT("value")), TEXT("unit in the rig node list"));
	const TSharedPtr<FJsonObject> Condition = If.IsValid() ? FindNamed(Objects(If, TEXT("pins")), TEXT("name"), TEXT("Condition")) : nullptr;
	const TSharedPtr<FJsonObject> True = If.IsValid() ? FindNamed(Objects(If, TEXT("pins")), TEXT("name"), TEXT("True")) : nullptr;
	Expect(Errors, Condition.IsValid() && True.IsValid() && IsText(If, TEXT("kind"), TEXT("Dispatch")) && IsText(Condition, TEXT("type"), TEXT("bool")) && IsFlag(Condition, TEXT("value"), false)
		&& IsFlag(True, TEXT("isWildcard"), true), TEXT("dispatch in the rig node list"));
}
