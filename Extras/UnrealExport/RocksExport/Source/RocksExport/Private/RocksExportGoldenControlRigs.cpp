#include "AssetRegistry/AssetRegistryModule.h"
#include "ControlRig.h"
#include "ControlRigAssetFactory.h"
#include "ControlRigAssetReference.h"
#include "ControlRigEditorAsset.h"
#include "ControlRigOverride.h"
#include "ControlRigRuntimeAsset.h"
#include "Misc/FileHelper.h"
#include "ModularRig.h"
#include "ModularRigController.h"
#include "RigVMCore/RigVMByteCode.h"
#include "RigVMEditorAsset.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMFunctionLibrary.h"
#include "RigVMModel/RigVMGraph.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "RocksExportCommon.h"
#include "RocksExportGoldenLibrary.h"
#include "UObject/Package.h"
#include "Units/Execution/RigUnit_BeginExecution.h"

namespace RocksExportGoldenControlRigsPrivate
{
	static constexpr int32 FrameCount = 12;
	static constexpr float FrameSeconds = 1.0f / 30.0f;

	static const TCHAR* const ArmName = TEXT("CR_GoldenArm");
	static const TCHAR* const SpineName = TEXT("CR_GoldenSpine");
	static const TCHAR* const AimName = TEXT("CR_GoldenAim");
	static const TCHAR* const LibraryName = TEXT("CR_GoldenLibrary");
	static const TCHAR* const LoopName = TEXT("CR_GoldenLoop");
	static const TCHAR* const LimbName = TEXT("CR_GoldenLimb");
	static const TCHAR* const BodyName = TEXT("CR_GoldenBody");
	// 자세를 쓰는 rig다. 라이브러리와 모듈은 혼자 돌지 않는다.
	static const TCHAR* const PosedRigs[] = {ArmName, SpineName, AimName, LoopName, BodyName};

	static const TCHAR* const CurlName = TEXT("Curl");
	static const TCHAR* const KeyPath = TEXT("/Script/ControlRig.RigElementKey");

	struct FPin
	{
		const TCHAR* Name;
		FString Value;
	};

	static FString Key(const TCHAR* Type, const FString& Name)
	{
		return FString::Printf(TEXT("(Type=%s,Name=\"%s\")"), Type, *Name);
	}

	static FString Bone(const FString& Name)
	{
		return Key(TEXT("Bone"), Name);
	}

	static FString Control(const FString& Name)
	{
		return Key(TEXT("Control"), Name);
	}

	// 이름이 Prefix1부터 PrefixCount까지인 본의 목록이다.
	static FString BoneList(const TCHAR* Prefix, int32 Count)
	{
		TArray<FString> Items;
		for (int32 Index = 1; Index <= Count; ++Index)
		{
			Items.Add(Bone(FString::Printf(TEXT("%s%d"), Prefix, Index)));
		}

		return TEXT("(") + FString::Join(Items, TEXT(",")) + TEXT(")");
	}

	static FString Rotation(const FVector& Axis, double Degrees)
	{
		const FQuat Value(Axis.GetSafeNormal(), FMath::DegreesToRadians(Degrees));
		return FString::Printf(TEXT("(X=%.9f,Y=%.9f,Z=%.9f,W=%.9f)"), Value.X, Value.Y, Value.Z, Value.W);
	}

	// 그래프 하나를 왼쪽에서 오른쪽으로 채운다. 하나라도 거부되면 로그를 남기고 IsWhole이 거짓이 된다.
	class FGraph
	{
	public:
		explicit FGraph(URigVMController& InController, const TCHAR* InExecute)
			: Controller(InController)
			, Last(InExecute)
		{
		}

		// 구조가 Struct인 노드를 더하고 핀의 값을 적는다. Struct에는 모듈이 앞에 붙는다. 예: "ControlRig.RigUnit_AimItem"
		void Add(const TCHAR* Name, const TCHAR* Struct, const TArray<FPin>& Pins = {})
		{
			Check(Controller.AddUnitNodeFromStructPath(FString(TEXT("/Script/")) + Struct, TEXT("Execute"), Next(), Name, false) != nullptr, Name);
			Set(Name, Pins);
		}

		void Set(const TCHAR* Name, const TArray<FPin>& Pins)
		{
			for (const FPin& Pin : Pins)
			{
				const FString Path = FString(Name) + TEXT(".") + Pin.Name;
				Check(Controller.SetPinDefaultValue(Path, Pin.Value, true, false), Path);
			}
		}

		// 실행 노드를 더해 실행 줄의 끝에 잇는다.
		void Run(const TCHAR* Name, const TCHAR* Struct, const TArray<FPin>& Pins = {})
		{
			Add(Name, Struct, Pins);
			Join(Name, TEXT("ExecutePin"));
		}

		void Join(const TCHAR* Name, const TCHAR* Execute)
		{
			const FString Path = FString(Name) + TEXT(".") + Execute;
			Link(Last, Path);
			Last = Path;
		}

		// 실행 줄을 그 핀에서 다시 잇는다.
		void From(const TCHAR* Path)
		{
			Last = Path;
		}

		void Link(const FString& Source, const FString& Target)
		{
			Check(Controller.AddLink(Source, Target, false), Source + TEXT(" -> ") + Target);
		}

		void Get(const TCHAR* Name, const TCHAR* Variable)
		{
			Check(Controller.AddVariableNode(Variable, TEXT("double"), nullptr, true, FString(), Next(), Name, false) != nullptr, Name);
		}

		// 요소의 전역 변환을 읽는 노드다.
		void Read(const TCHAR* Name, const FString& Item)
		{
			Add(Name, TEXT("ControlRig.RigUnit_GetTransform"), {{TEXT("Item"), Item}});
		}

		void Check(bool bIsDone, const FString& What)
		{
			if (!bIsDone)
			{
				UE_LOG(LogRocksExport, Error, TEXT("golden Control Rig %s: %s was refused"), *Controller.GetGraph()->GetPathName(), *What);
				bIsWhole = false;
			}
		}

		FVector2D Next()
		{
			Position.X += 260.0;
			return Position;
		}

		URigVMController& Controller;
		FString Last;
		FVector2D Position = FVector2D::ZeroVector;
		bool bIsWhole = true;
	};

	// 만드는 rig 하나다.
	struct FRig
	{
		UControlRigRuntimeAsset* Asset = nullptr;
		IRigVMEditorAssetInterface* Editor = nullptr;
		IControlRigEditorAssetInterface* Control = nullptr;
		URigHierarchyController* Hierarchy = nullptr;

		FRigElementKey AddBone(const TCHAR* Name, const TCHAR* Parent, const FVector& Translation, const FRotator& Turn = FRotator::ZeroRotator) const
		{
			const FRigElementKey ParentKey = Parent != nullptr ? FRigElementKey(Parent, ERigElementType::Bone) : FRigElementKey();
			return Hierarchy->AddBone(Name, ParentKey, FTransform(Turn, Translation), false, ERigBoneType::Imported);
		}

		// 부모 아래 Prefix1부터 이어지는 본 사슬이다. 첫 본은 First에, 나머지는 Step씩 떨어져 Turn만큼 돌아 있다.
		void AddChain(const TCHAR* Prefix, int32 Count, const TCHAR* Parent, const FVector& First, const FVector& Step, const FRotator& Turn = FRotator::ZeroRotator) const
		{
			FString Above = Parent;
			for (int32 Index = 1; Index <= Count; ++Index)
			{
				const FString Name = FString::Printf(TEXT("%s%d"), Prefix, Index);
				AddBone(*Name, *Above, Index == 1 ? First : Step, Turn);
				Above = Name;
			}
		}

		void AddControl(const TCHAR* Name, ERigControlType Type, const FVector& Offset) const
		{
			FRigControlSettings Settings;
			Settings.ControlType = Type;
			FRigControlValue Value = FRigControlValue::Make<float>(0.0f);
			if (Type == ERigControlType::Position)
			{
				Value = FRigControlValue::Make<FVector3f>(FVector3f::ZeroVector);
			}
			else if (Type == ERigControlType::EulerTransform)
			{
				Value = FRigControlValue::Make<FRigControlValue::FEulerTransform_Float>(FRigControlValue::FEulerTransform_Float(FEulerTransform::Identity));
			}

			Hierarchy->AddControl(Name, FRigElementKey(), Settings, Value, FTransform(Offset), FTransform::Identity, false);
		}

		// Forwards Solve 이벤트에서 시작하는 주 그래프다.
		FGraph Forward() const
		{
			URigVMController* Controller = Editor->GetOrCreateController();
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

			return FGraph(*Controller, *(Begin + TEXT(".ExecutePin")));
		}
	};

	static bool MakeRig(const FString& Folder, const TCHAR* Name, UClass* ParentClass, FRig& Out)
	{
		UControlRigAssetFactory* Factory = NewObject<UControlRigAssetFactory>();
		Factory->ParentClass = ParentClass;
		UPackage* Package = CreatePackage(*(Folder / Name));
		Out.Asset = Cast<UControlRigRuntimeAsset>(Factory->FactoryCreateNew(UControlRigRuntimeAsset::StaticClass(), Package, FName(Name), RF_Public | RF_Standalone, nullptr, GWarn));
		if (Out.Asset == nullptr)
		{
			UE_LOG(LogRocksExport, Error, TEXT("cannot create the golden Control Rig %s"), Name);
			return false;
		}

		FAssetRegistryModule::AssetCreated(Out.Asset);
		Package->MarkPackageDirty();
		UObject* EditorAsset = Out.Asset->GetEditorAsset();
		Out.Editor = Cast<IRigVMEditorAssetInterface>(EditorAsset);
		Out.Control = Cast<IControlRigEditorAssetInterface>(EditorAsset);
		Out.Hierarchy = Out.Control->GetHierarchyController();
		return true;
	}

	// 팔 하나를 컨트롤로 끌고 팔꿈치는 폴이 정한다. 손은 컨트롤의 회전을 따른다.
	static bool FillArm(const FRig& Rig)
	{
		Rig.AddBone(TEXT("root"), nullptr, FVector::ZeroVector);
		Rig.AddBone(TEXT("shoulder"), TEXT("root"), FVector(0.0, 10.0, 100.0), FRotator(0.0, 20.0, 0.0));
		Rig.AddBone(TEXT("upper"), TEXT("shoulder"), FVector(12.0, 0.0, 0.0), FRotator(0.0, 15.0, 0.0));
		Rig.AddBone(TEXT("lower"), TEXT("upper"), FVector(30.0, 0.0, 0.0), FRotator(0.0, -30.0, 0.0));
		Rig.AddBone(TEXT("hand"), TEXT("lower"), FVector(26.0, 0.0, 0.0));
		Rig.AddBone(TEXT("finger"), TEXT("hand"), FVector(9.0, 1.0, 0.0), FRotator(10.0, 0.0, 5.0));
		Rig.AddControl(TEXT("hand_ctrl"), ERigControlType::EulerTransform, FVector(50.0, 30.0, 95.0));
		Rig.AddControl(TEXT("pole_ctrl"), ERigControlType::Position, FVector(30.0, 80.0, 100.0));
		Rig.AddControl(TEXT("reach"), ERigControlType::Float, FVector::ZeroVector);

		FGraph Graph = Rig.Forward();
		Graph.Read(TEXT("Hand"), Control(TEXT("hand_ctrl")));
		Graph.Read(TEXT("Pole"), Control(TEXT("pole_ctrl")));
		Graph.Add(TEXT("Reach"), TEXT("ControlRig.RigUnit_GetControlFloat"), {{TEXT("Control"), TEXT("reach")}});
		Graph.Run(TEXT("Arm"), TEXT("ControlRig.RigUnit_TwoBoneIKSimplePerItem"),
			{{TEXT("ItemA"), Bone(TEXT("upper"))}, {TEXT("ItemB"), Bone(TEXT("lower"))}, {TEXT("EffectorItem"), Bone(TEXT("hand"))}, {TEXT("PoleVectorKind"), TEXT("Location")},
				{TEXT("bEnableStretch"), TEXT("True")}, {TEXT("StretchStartRatio"), TEXT("0.900000")}, {TEXT("StretchMaximumRatio"), TEXT("1.200000")}});
		Graph.Link(TEXT("Hand.Transform"), TEXT("Arm.Effector"));
		Graph.Link(TEXT("Pole.Transform.Translation"), TEXT("Arm.PoleVector"));
		Graph.Link(TEXT("Reach.FloatValue"), TEXT("Arm.Weight"));
		Graph.Run(TEXT("Point"), TEXT("ControlRig.RigUnit_OffsetTransformForItem"),
			{{TEXT("Item"), Bone(TEXT("finger"))}, {TEXT("OffsetTransform.Rotation"), Rotation(FVector(0.0, 1.0, 0.3), 25.0)}, {TEXT("OffsetTransform.Translation"), TEXT("(X=1.000000,Y=0.000000,Z=-2.000000)")},
				{TEXT("Weight"), TEXT("0.750000")}});
		return Graph.bIsWhole;
	}

	// 척추를 컨트롤 넷의 스플라인에 맞춰 놓고 회전을 나눠 준다. 꼬리는 CCDIK, 촉수는 FABRIK로 컨트롤을 따른다.
	static bool FillSpine(const FRig& Rig)
	{
		Rig.AddBone(TEXT("root"), nullptr, FVector::ZeroVector);
		Rig.AddChain(TEXT("spine"), 6, TEXT("root"), FVector(0.0, 0.0, 40.0), FVector(10.0, 0.0, 0.0));
		// 곧은 사슬은 Rocks가 조금 굽히고 풀어 결과가 다르다. 흔들려도 곧아지지 않을 만큼 굽혀 둔다.
		Rig.AddChain(TEXT("tail"), 5, TEXT("root"), FVector(0.0, -20.0, 40.0), FVector(8.0, 0.5, 0.0), FRotator(0.0, 12.0, 0.0));
		Rig.AddChain(TEXT("whip"), 5, TEXT("root"), FVector(0.0, 20.0, 40.0), FVector(8.0, 0.0, 0.5), FRotator(-12.0, 0.0, 0.0));
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Rig.AddControl(*FString::Printf(TEXT("spline%d"), Index + 1), ERigControlType::Position, FVector(17.0 * Index, 0.0, 40.0 + 4.0 * (Index % 2)));
		}

		Rig.AddControl(TEXT("tail_ctrl"), ERigControlType::EulerTransform, FVector(28.0, -25.0, 45.0));
		Rig.AddControl(TEXT("whip_ctrl"), ERigControlType::EulerTransform, FVector(26.0, 28.0, 36.0));

		FGraph Graph = Rig.Forward();
		Graph.Add(TEXT("Spline"), TEXT("ControlRigSpline.RigUnit_ControlRigSplineFromPoints"), {{TEXT("Points"), TEXT("((X=0,Y=0,Z=0),(X=0,Y=0,Z=0),(X=0,Y=0,Z=0),(X=0,Y=0,Z=0))")}});
		for (int32 Index = 0; Index < 4; ++Index)
		{
			const FString Name = FString::Printf(TEXT("Point%d"), Index + 1);
			Graph.Read(*Name, Control(FString::Printf(TEXT("spline%d"), Index + 1)));
			Graph.Link(Name + TEXT(".Transform.Translation"), FString::Printf(TEXT("Spline.Points.%d"), Index));
		}

		Graph.Run(TEXT("Fit"), TEXT("ControlRigSpline.RigUnit_FitChainToSplineCurveItemArray"),
			{{TEXT("Items"), BoneList(TEXT("spine"), 6)}, {TEXT("SecondaryAxis"), TEXT("(X=0.000000,Y=0.000000,Z=1.000000)")}, {TEXT("PoleVectorPosition"), TEXT("(X=20.000000,Y=0.000000,Z=300.000000)")},
				// Stretched는 UE가 늘린 마디를 직선 거리로 놓아 Rocks와 식이 다르다. 곡선도 이 수의 점으로만 재므로 가장 촘촘히 잰다.
				{TEXT("Alignment"), TEXT("Front")}, {TEXT("SamplingPrecision"), TEXT("64")}});
		Graph.Link(TEXT("Spline.Spline"), TEXT("Fit.Spline"));
		Graph.Run(TEXT("Share"), TEXT("ControlRig.RigUnit_DistributeRotationForItemArray"),
			{{TEXT("Items"), BoneList(TEXT("spine"), 6)},
				{TEXT("Rotations"), FString::Printf(TEXT("((Rotation=%s,Ratio=0.000000),(Rotation=%s,Ratio=1.000000))"), *Rotation(FVector::XAxisVector, 0.0), *Rotation(FVector::XAxisVector, 40.0))},
				{TEXT("RotationEaseType"), TEXT("QuadraticEaseInOut")}, {TEXT("Weight"), TEXT("0.500000")}});
		Graph.Read(TEXT("Tail"), Control(TEXT("tail_ctrl")));
		Graph.Run(TEXT("Cyclic"), TEXT("ControlRig.RigUnit_CCDIKItemArray"), {{TEXT("Items"), BoneList(TEXT("tail"), 5)}, {TEXT("Precision"), TEXT("0.010000")}, {TEXT("MaxIterations"), TEXT("16")}});
		Graph.Link(TEXT("Tail.Transform"), TEXT("Cyclic.EffectorTransform"));
		Graph.Read(TEXT("Whip"), Control(TEXT("whip_ctrl")));
		Graph.Run(TEXT("Reaching"), TEXT("ControlRig.RigUnit_FABRIKItemArray"), {{TEXT("Items"), BoneList(TEXT("whip"), 5)}, {TEXT("Precision"), TEXT("0.010000")}, {TEXT("MaxIterations"), TEXT("16")}});
		Graph.Link(TEXT("Whip.Transform"), TEXT("Reaching.EffectorTransform"));
		return Graph.bIsWhole;
	}

	// 눈 둘이 컨트롤을 보고, 상자와 받침이 부모 둘을 따르고, 추가 스프링으로 늦게 따라온다.
	static bool FillAim(const FRig& Rig)
	{
		Rig.AddBone(TEXT("root"), nullptr, FVector::ZeroVector);
		Rig.AddBone(TEXT("head"), TEXT("root"), FVector(0.0, 0.0, 60.0), FRotator(5.0, 10.0, 0.0));
		Rig.AddBone(TEXT("eye_l"), TEXT("head"), FVector(8.0, -4.0, 4.0));
		Rig.AddBone(TEXT("eye_r"), TEXT("head"), FVector(8.0, 4.0, 4.0));
		Rig.AddBone(TEXT("box"), TEXT("root"), FVector(30.0, 30.0, 20.0), FRotator(0.0, 45.0, 0.0));
		Rig.AddBone(TEXT("stand"), TEXT("root"), FVector(30.0, -30.0, 0.0));
		Rig.AddBone(TEXT("weight"), TEXT("root"), FVector(60.0, 0.0, 60.0));
		Rig.AddControl(TEXT("target"), ERigControlType::Position, FVector(70.0, 0.0, 65.0));
		Rig.AddControl(TEXT("carrier"), ERigControlType::EulerTransform, FVector(25.0, 25.0, 30.0));

		FGraph Graph = Rig.Forward();
		Graph.Read(TEXT("Target"), Control(TEXT("target")));
		for (const TCHAR* Side : {TEXT("l"), TEXT("r")})
		{
			const FString Name = FString(TEXT("Eye")) + Side;
			Graph.Run(*Name, TEXT("ControlRig.RigUnit_AimItem"),
				{{TEXT("Item"), Bone(FString(TEXT("eye_")) + Side)}, {TEXT("Primary.Kind"), TEXT("Location")}, {TEXT("Secondary.Kind"), TEXT("Direction")}, {TEXT("Secondary.Target"), TEXT("(X=0.000000,Y=0.000000,Z=1.000000)")},
					{TEXT("Secondary.Weight"), Side[0] == TEXT('l') ? TEXT("1.000000") : TEXT("0.500000")}});
			Graph.Link(TEXT("Target.Transform.Translation"), Name + TEXT(".Primary.Target"));
		}

		const FString Parents = FString::Printf(TEXT("((Item=%s,Weight=1.000000),(Item=%s,Weight=0.500000))"), *Control(TEXT("carrier")), *Bone(TEXT("head")));
		Graph.Run(TEXT("Carry"), TEXT("ControlRig.RigUnit_ParentConstraint"), {{TEXT("Child"), Bone(TEXT("box"))}, {TEXT("Parents"), Parents}});
		Graph.Run(TEXT("Follow"), TEXT("ControlRig.RigUnit_PositionConstraintLocalSpaceOffset"),
			{{TEXT("Child"), Bone(TEXT("stand"))}, {TEXT("Parents"), Parents}, {TEXT("Filter"), TEXT("(bX=True,bY=True,bZ=False)")}, {TEXT("Weight"), TEXT("0.800000")}});
		Graph.Add(TEXT("Spring"), TEXT("ControlRig.RigUnit_SpringInterpVectorV2"), {{TEXT("Strength"), TEXT("3.000000")}, {TEXT("CriticalDamping"), TEXT("0.500000")}, {TEXT("bInitializeFromTarget"), TEXT("True")}});
		Graph.Link(TEXT("Target.Transform.Translation"), TEXT("Spring.Target"));
		Graph.Run(TEXT("Place"), TEXT("ControlRig.RigUnit_SetTranslation"), {{TEXT("Item"), Bone(TEXT("weight"))}});
		Graph.Link(TEXT("Spring.Result"), TEXT("Place.Value"));
		return Graph.bIsWhole;
	}

	// 요소 Item을 Y축 둘레로 Angle(라디안)만큼 돌리는 공개 함수 Curl이다.
	static URigVMLibraryNode* FillLibrary(const FRig& Rig)
	{
		URigVMController* Library = Rig.Editor->GetOrCreateController(Rig.Editor->GetLocalFunctionLibrary());
		URigVMLibraryNode* Function = Library->AddFunctionToLibrary(CurlName, true, FVector2D::ZeroVector, false);
		if (Function == nullptr)
		{
			return nullptr;
		}

		URigVMController* Controller = Rig.Editor->GetOrCreateController(Function->GetContainedGraph());
		Controller->AddExposedPin(TEXT("Item"), ERigVMPinDirection::Input, TEXT("FRigElementKey"), KeyPath, FString(), false);
		Controller->AddExposedPin(TEXT("Angle"), ERigVMPinDirection::Input, TEXT("double"), NAME_None, TEXT("0.000000"), false);
		FGraph Graph(*Controller, TEXT("Entry.ExecuteContext"));
		Graph.Add(TEXT("Turn"), TEXT("RigVM.RigVMFunction_MathQuaternionFromAxisAndAngle"), {{TEXT("Axis"), TEXT("(X=0.000000,Y=1.000000,Z=0.000000)")}});
		Graph.Link(TEXT("Entry.Angle"), TEXT("Turn.Angle"));
		Graph.Run(TEXT("Bend"), TEXT("ControlRig.RigUnit_OffsetTransformForItem"));
		Graph.Link(TEXT("Entry.Item"), TEXT("Bend.Item"));
		Graph.Link(TEXT("Turn.Result"), TEXT("Bend.OffsetTransform.Rotation"));
		Graph.Join(TEXT("Return"), TEXT("ExecuteContext"));
		return Graph.bIsWhole && Library->MarkFunctionAsPublic(CurlName, true, false) ? Function : nullptr;
	}

	// 본 다섯을 돌며 다른 rig의 함수를 부른다. 끝으로 갈수록 더 굽는다. 돈 횟수만큼 끝 본을 옮긴다.
	static bool FillLoop(const FRig& Rig, const URigVMLibraryNode& Function)
	{
		Rig.AddBone(TEXT("root"), nullptr, FVector::ZeroVector);
		Rig.AddChain(TEXT("link"), 5, TEXT("root"), FVector(0.0, 0.0, 20.0), FVector(7.0, 0.0, 0.0));
		Rig.AddBone(TEXT("mark"), TEXT("root"), FVector(0.0, 40.0, 0.0));
		Rig.Editor->AddMemberVariable(TEXT("Bend"), TEXT("double"), true, false, TEXT("0.600000"));

		FGraph Graph = Rig.Forward();
		Graph.Add(TEXT("Each"), TEXT("RigVM.RigVMFunction_ForLoopCount"), {{TEXT("Count"), TEXT("5")}});
		Graph.Join(TEXT("Each"), TEXT("ExecutePin"));
		Graph.Check(Graph.Controller.AddArrayNodeFromObjectPath(ERigVMOpCode::ArrayGetAtIndex, TEXT("FRigElementKey"), KeyPath, Graph.Next(), TEXT("Pick"), false) != nullptr, TEXT("Pick"));
		Graph.Set(TEXT("Pick"), {{TEXT("Array"), BoneList(TEXT("link"), 5)}});
		Graph.Link(TEXT("Each.Index"), TEXT("Pick.Index"));
		Graph.Get(TEXT("GetBend"), TEXT("Bend"));
		Graph.Add(TEXT("Amount"), TEXT("RigVM.RigVMFunction_MathDoubleMul"));
		Graph.Link(TEXT("GetBend.Value"), TEXT("Amount.A"));
		Graph.Link(TEXT("Each.Ratio"), TEXT("Amount.B"));
		Graph.Check(Graph.Controller.AddFunctionReferenceNodeFromDescription(Function.GetFunctionHeader(), Graph.Next(), TEXT("CurlOne"), false) != nullptr, TEXT("CurlOne"));
		Graph.Join(TEXT("CurlOne"), TEXT("ExecuteContext"));
		Graph.Link(TEXT("Pick.Element"), TEXT("CurlOne.Item"));
		Graph.Link(TEXT("Amount.Result"), TEXT("CurlOne.Angle"));
		Graph.From(TEXT("Each.Completed"));
		Graph.Read(TEXT("End"), Bone(TEXT("link5")));
		Graph.Run(TEXT("Mark"), TEXT("ControlRig.RigUnit_SetTranslation"), {{TEXT("Item"), Bone(TEXT("mark"))}});
		Graph.Link(TEXT("End.Transform.Translation"), TEXT("Mark.Value"));
		return Graph.bIsWhole;
	}

	// 커넥터 Base의 요소를 Bend(라디안)만큼 돌리고, Tip의 요소를 그 반만큼 되돌리는 모듈이다.
	static bool FillLimb(const FRig& Rig)
	{
		FRigConnectorSettings Tip;
		Tip.Type = EConnectorType::Secondary;
		Rig.Editor->AddMemberVariable(TEXT("Bend"), TEXT("double"), true, false, TEXT("0.300000"));
		FString Reason;
		if (!Rig.Control->TurnIntoControlRigModule(false, &Reason))
		{
			UE_LOG(LogRocksExport, Error, TEXT("the golden limb cannot be a module: %s"), *Reason);
			return false;
		}

		FString Primary;
		for (const FRigBaseElement* Element : Rig.Hierarchy->GetHierarchy()->GetElementsOfType<FRigBaseElement>())
		{
			Primary = Element->GetType() == ERigElementType::Connector ? Element->GetName() : Primary;
		}

		if (Primary.IsEmpty())
		{
			FRigConnectorSettings Base;
			Base.Type = EConnectorType::Primary;
			Primary = Rig.Hierarchy->AddConnector(TEXT("Base"), Base).Name.ToString();
		}

		Rig.Hierarchy->AddConnector(TEXT("Tip"), Tip);
		// UE는 이 둘을 저장할 때 한다. 저장하기 전에 조립 rig에 끼우려고 지금 한다.
		Rig.Control->UpdateExposedModuleConnectors();
		Rig.Control->SetControlRigType(EControlRigType::RigModule);
		FGraph Graph = Rig.Forward();
		Graph.Get(TEXT("GetBend"), TEXT("Bend"));
		Graph.Add(TEXT("Turn"), TEXT("RigVM.RigVMFunction_MathQuaternionFromAxisAndAngle"), {{TEXT("Axis"), TEXT("(X=0.000000,Y=1.000000,Z=0.000000)")}});
		Graph.Link(TEXT("GetBend.Value"), TEXT("Turn.Angle"));
		Graph.Run(TEXT("Swing"), TEXT("ControlRig.RigUnit_OffsetTransformForItem"), {{TEXT("Item"), Key(TEXT("Connector"), Primary)}});
		Graph.Link(TEXT("Turn.Result"), TEXT("Swing.OffsetTransform.Rotation"));
		Graph.Add(TEXT("Half"), TEXT("RigVM.RigVMFunction_MathDoubleMul"), {{TEXT("B"), TEXT("-0.500000")}});
		Graph.Link(TEXT("GetBend.Value"), TEXT("Half.A"));
		Graph.Add(TEXT("Back"), TEXT("RigVM.RigVMFunction_MathQuaternionFromAxisAndAngle"), {{TEXT("Axis"), TEXT("(X=0.000000,Y=1.000000,Z=0.000000)")}});
		Graph.Link(TEXT("Half.Result"), TEXT("Back.Angle"));
		Graph.Run(TEXT("Return"), TEXT("ControlRig.RigUnit_OffsetTransformForItem"), {{TEXT("Item"), Key(TEXT("Connector"), TEXT("Tip"))}});
		Graph.Link(TEXT("Back.Result"), TEXT("Return.OffsetTransform.Rotation"));
		return Graph.bIsWhole;
	}

	// 다리 둘에 같은 모듈을 끼운다. 왼쪽은 값을 덮어쓰고 오른쪽은 이 rig의 변수를 잇는다.
	static bool FillBody(const FRig& Rig, UControlRigRuntimeAsset& Limb)
	{
		UModularRigController* Controller = Rig.Control->GetModularRigController();
		// 새 조립 rig에는 UE가 Root 모듈을 넣는다.
		TArray<FName> Made;
		Rig.Control->GetModularRigModel().ForEachModule([&Made](const FRigModuleReference* Module)
		{
			Made.Add(Module->GetFName());
			return true;
		});
		for (const FName Name : Made)
		{
			Controller->DeleteModule(Name, false);
		}

		Rig.AddBone(TEXT("root"), nullptr, FVector(0.0, 0.0, 90.0));
		bool bIsWhole = true;
		const FControlRigAssetStrongReference LimbReference(static_cast<UObject*>(&Limb));
		Rig.Editor->AddMemberVariable(TEXT("Lean"), TEXT("double"), true, false, TEXT("0.450000"));
		for (const TCHAR* Side : {TEXT("l"), TEXT("r")})
		{
			const FString Thigh = FString(TEXT("thigh_")) + Side;
			const FString Calf = FString(TEXT("calf_")) + Side;
			const bool bIsLeft = Side[0] == TEXT('l');
			Rig.AddBone(*Thigh, TEXT("root"), FVector(0.0, bIsLeft ? -10.0 : 10.0, -5.0), FRotator(-80.0, 0.0, 0.0));
			Rig.AddBone(*Calf, *Thigh, FVector(40.0, 0.0, 0.0), FRotator(-10.0, 0.0, 0.0));
			const FName Module = Controller->AddModuleFromAssetReference(bIsLeft ? TEXT("Left") : TEXT("Right"), LimbReference, NAME_None, false);
			bool bIsDone = !Module.IsNone();
			const TArray<FRigElementKey> Connectors = bIsDone ? Controller->GetConnectorsForModule(Module) : TArray<FRigElementKey>();
			bIsDone = Connectors.Num() == 2 && bIsDone;
			for (const FRigElementKey& Connector : Connectors)
			{
				// 규칙이 없는 커넥터라 확인하지 않는다. 확인하려면 편집기가 돌리는 rig가 있어야 한다.
				const FString& Target = Connector.Name.ToString().EndsWith(TEXT("/Tip")) ? Calf : Thigh;
				bIsDone = Controller->ConnectConnectorToElement(Connector, FRigElementKey(*Target, ERigElementType::Bone), false, false, false) && bIsDone;
			}

			bIsDone = (bIsLeft ? Controller->SetConfigValueInModule(Module, FControlRigOverrideValue(TEXT("Bend"), LimbReference.GetVariablesStruct(), FString(TEXT("-0.700000")), Module), false) : Controller->BindModuleVariable(Module, TEXT("Bend"), TEXT("Lean"), false)) && bIsDone;
			if (!bIsDone)
			{
				UE_LOG(LogRocksExport, Error, TEXT("the golden body refused the module %s"), *Module.ToString());
			}

			bIsWhole = bIsDone && bIsWhole;
		}

		return bIsWhole;
	}

	static void AppendTransform(const TCHAR* Kind, int32 Frame, const FRigElementKey& Item, const FTransform& Value, FString& Out)
	{
		const FVector T = Value.GetTranslation();
		const FQuat Q = Value.GetRotation();
		const FVector Scale = Value.GetScale3D();
		Out += FString::Printf(TEXT("%s %d %s %.6f %.6f %.6f %.8f %.8f %.8f %.8f %.6f %.6f %.6f\n"), Kind, Frame, *Item.Name.ToString(), T.X, T.Y, T.Z, Q.X, Q.Y, Q.Z, Q.W, Scale.X, Scale.Y, Scale.Z);
	}

	// 본과 컨트롤을 요소의 차례에 따라 다르게 흔든다.
	static void MoveInputs(URigHierarchy& Hierarchy, int32 Frame, FString& Out)
	{
		const double Angle = 2.0 * PI * Frame / FrameCount;
		Hierarchy.ResetPoseToInitial(ERigElementType::Bone);
		int32 Index = 0;
		for (const FRigElementKey& Item : Hierarchy.GetAllKeys(true))
		{
			++Index;
			const double Swing = FMath::Sin(Angle + 0.7 * Index);
			if (Item.Type == ERigElementType::Bone)
			{
				FTransform Local = Hierarchy.GetLocalTransform(Item, true);
				Local.SetRotation((Local.GetRotation() * FQuat(FVector(0.2, 1.0, 0.5).GetSafeNormal(), FMath::DegreesToRadians(4.0 * Swing))).GetNormalized());
				Hierarchy.SetLocalTransform(Item, Local);
				AppendTransform(TEXT("bone"), Frame, Item, Local, Out);
			}
			else if (const FRigControlElement* Element = Hierarchy.Find<FRigControlElement>(Item))
			{
				const FVector Move(5.0 * Swing, 4.0 * FMath::Cos(Angle + Index), 3.0 * FMath::Sin(2.0 * Angle + Index));
				if (Element->Settings.ControlType == ERigControlType::Float)
				{
					const float Value = static_cast<float>(0.7 + 0.3 * Swing);
					Hierarchy.SetControlValue(Item, FRigControlValue::Make<float>(Value));
					Out += FString::Printf(TEXT("float %d %s %.7f\n"), Frame, *Item.Name.ToString(), Value);
				}
				else if (Element->Settings.ControlType == ERigControlType::Position)
				{
					Hierarchy.SetControlValue(Item, FRigControlValue::Make<FVector3f>(FVector3f(Move)));
					Out += FString::Printf(TEXT("position %d %s %.6f %.6f %.6f\n"), Frame, *Item.Name.ToString(), Move.X, Move.Y, Move.Z);
				}
				else
				{
					const FTransform Value(FRotator(10.0 * Swing, 15.0 * FMath::Cos(Angle), 8.0 * Swing), Move);
					Hierarchy.SetLocalTransform(Item, Value);
					AppendTransform(TEXT("transform"), Frame, Item, Value, Out);
				}
			}
		}
	}

	static bool WritePoses(UControlRigRuntimeAsset& Asset, FString& Out)
	{
		UControlRig* Rig = Cast<IControlRigEditorAssetInterface>(Asset.GetEditorAsset())->CreateControlRig();
		if (Rig == nullptr)
		{
			UE_LOG(LogRocksExport, Error, TEXT("cannot run the golden Control Rig %s"), *Asset.GetName());
			return false;
		}

		Out += FString::Printf(TEXT("rig %s\n"), *Asset.GetName());
		// 첫 실행이 만드는 이벤트와 초기화까지 돈다. 상태가 있는 노드가 첫 프레임의 입력에서 시작하도록 실행 전으로 되돌린다.
		Rig->Initialize(true);
		Rig->SetEventQueue({FRigUnit_BeginExecution::EventName});
		float Seconds = 0.0f;
		for (int32 Frame = 0; Frame < FrameCount; ++Frame)
		{
			URigHierarchy* Hierarchy = Rig->GetHierarchy();
			MoveInputs(*Hierarchy, Frame, Out);
			Rig->SetAbsoluteAndDeltaTime(Seconds, FrameSeconds);
			Rig->Evaluate_AnyThread();
			Seconds += FrameSeconds;
			for (const FRigElementKey& Item : Hierarchy->GetAllKeys(true))
			{
				if (Item.Type == ERigElementType::Bone)
				{
					AppendTransform(TEXT("result"), Frame, Item, Hierarchy->GetGlobalTransform(Item), Out);
				}
			}
		}

		return true;
	}
}

bool URocksExportGoldenLibrary::CreateControlRigAssets(const FString& Folder)
{
	using namespace RocksExportGoldenControlRigsPrivate;

	FRig Arm;
	FRig Spine;
	FRig Aim;
	FRig Library;
	FRig Loop;
	FRig Limb;
	FRig Body;
	if (!MakeRig(Folder, ArmName, UControlRig::StaticClass(), Arm) || !MakeRig(Folder, SpineName, UControlRig::StaticClass(), Spine) || !MakeRig(Folder, AimName, UControlRig::StaticClass(), Aim)
		|| !MakeRig(Folder, LibraryName, UControlRig::StaticClass(), Library) || !MakeRig(Folder, LoopName, UControlRig::StaticClass(), Loop) || !MakeRig(Folder, LimbName, UControlRig::StaticClass(), Limb)
		|| !MakeRig(Folder, BodyName, UModularRig::StaticClass(), Body))
	{
		return false;
	}

	const bool bSimple = FillArm(Arm) && FillSpine(Spine) && FillAim(Aim);
	const URigVMLibraryNode* Function = FillLibrary(Library);
	Library.Editor->RecompileVM();
	const bool bLooped = Function != nullptr && FillLoop(Loop, *Function);
	const bool bLimb = FillLimb(Limb);
	Limb.Editor->RecompileVM();
	const bool bBody = bLimb && FillBody(Body, *Limb.Asset);
	for (const FRig* Rig : {&Arm, &Spine, &Aim, &Loop, &Body})
	{
		Rig->Editor->RecompileVM();
	}

	return bSimple && bLooped && bBody;
}

bool URocksExportGoldenLibrary::WriteControlRigPoses(const FString& Folder, const FString& File)
{
	using namespace RocksExportGoldenControlRigsPrivate;

	FString Text;
	for (const TCHAR* Name : PosedRigs)
	{
		UControlRigRuntimeAsset* Asset = LoadObject<UControlRigRuntimeAsset>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), *Folder, Name, Name));
		if (Asset == nullptr || !WritePoses(*Asset, Text))
		{
			UE_LOG(LogRocksExport, Error, TEXT("cannot write the poses of the golden Control Rig %s"), Name);
			return false;
		}
	}

	return FFileHelper::SaveStringToFile(Text, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
