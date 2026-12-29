#include "RocksRigGraphWriter.h"

#include "RigVMCore/RigVMDispatchFactory.h"
#include "RigVMCore/RigVMExternalVariable.h"
#include "RigVMCore/RigVMVariableDescription.h"
#include "RigVMDeveloperModule.h"
#include "RigVMEditorAsset.h"
#include "RigVMModel/Nodes/RigVMAggregateNode.h"
#include "RigVMModel/Nodes/RigVMCollapseNode.h"
#include "RigVMModel/Nodes/RigVMCommentNode.h"
#include "RigVMModel/Nodes/RigVMDispatchNode.h"
#include "RigVMModel/Nodes/RigVMEnumNode.h"
#include "RigVMModel/Nodes/RigVMFunctionEntryNode.h"
#include "RigVMModel/Nodes/RigVMFunctionReferenceNode.h"
#include "RigVMModel/Nodes/RigVMFunctionReturnNode.h"
#include "RigVMModel/Nodes/RigVMInvokeEntryNode.h"
#include "RigVMModel/Nodes/RigVMRerouteNode.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "RigVMModel/Nodes/RigVMVariableNode.h"
#include "RigVMModel/RigVMClient.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMFunctionLibrary.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/RigVMLink.h"
#include "RigVMModel/RigVMPin.h"
#include "RigVMModel/RigVMSchema.h"
#include "RocksAssetBody.h"
#include "RocksControlRigExtractor.h"
#include "RocksExportCommon.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "UObject/Package.h"

namespace RocksRigGraphWriterPrivate
{
	static const TCHAR* const EventRole = TEXT("Event");
	static const TCHAR* const FunctionRole = TEXT("Function");
	static const TCHAR* const CollapseRole = TEXT("Collapse");
	static const TCHAR* const PathSeparator = TEXT("|");
	static const TCHAR* const CopyPackage = TEXT("/Temp/RocksExportControlRig");
	static const TCHAR* const EditableProperty = TEXT("bEditable");

	static bool IsUtf8Less(const FString& Left, const FString& Right)
	{
		return FRocksJsonWriter::CompareUtf8(Left, Right) < 0;
	}

	static FString ContainedPath(const FString& Path, const URigVMNode& Node)
	{
		return Path + PathSeparator + Node.GetName();
	}

	// 안에 그래프가 있고 그 그래프를 따로 쓰는 노드다. 묶음 노드(Aggregate)도 접은 노드의 하위 클래스지만 노드 하나로 쓴다.
	static const URigVMCollapseNode* AsCollapse(const URigVMNode* Node)
	{
		const URigVMCollapseNode* Collapse = Cast<URigVMCollapseNode>(Node);
		return Collapse != nullptr && Collapse->GetContainedGraph() != nullptr && !Collapse->IsA<URigVMAggregateNode>() ? Collapse : nullptr;
	}

	static const TCHAR* KindOf(const URigVMNode& Node)
	{
		if (Node.IsA<URigVMAggregateNode>())
		{
			return TEXT("Aggregate");
		}

		if (Node.IsA<URigVMFunctionReferenceNode>())
		{
			return TEXT("FunctionReference");
		}

		if (Node.IsA<URigVMFunctionEntryNode>())
		{
			return TEXT("FunctionEntry");
		}

		if (Node.IsA<URigVMFunctionReturnNode>())
		{
			return TEXT("FunctionReturn");
		}

		if (Node.IsA<URigVMCollapseNode>())
		{
			return TEXT("Collapse");
		}

		if (Node.IsA<URigVMDispatchNode>())
		{
			return TEXT("Dispatch");
		}

		if (Node.IsA<URigVMUnitNode>())
		{
			return TEXT("Unit");
		}

		if (Node.IsA<URigVMVariableNode>())
		{
			return TEXT("Variable");
		}

		if (Node.IsA<URigVMRerouteNode>())
		{
			return TEXT("Reroute");
		}

		if (Node.IsA<URigVMCommentNode>())
		{
			return TEXT("Comment");
		}

		if (Node.IsA<URigVMEnumNode>())
		{
			return TEXT("Enum");
		}

		return Node.IsA<URigVMInvokeEntryNode>() ? TEXT("InvokeEntry") : TEXT("Unknown");
	}

	// 노드의 계산을 정하는 구조의 경로다. 플러그인이 없어 구조를 찾지 못하면 빈 글이다.
	static FString TypeOf(const URigVMNode& Node)
	{
		if (const URigVMAggregateNode* Aggregate = Cast<URigVMAggregateNode>(&Node))
		{
			const URigVMNode* Inner = Aggregate->GetFirstInnerNode();
			return Inner != nullptr ? TypeOf(*Inner) : FString();
		}

		const UObject* Type = nullptr;
		if (const URigVMDispatchNode* Dispatch = Cast<URigVMDispatchNode>(&Node))
		{
			const FRigVMDispatchFactory* Factory = Dispatch->GetFactory();
			Type = Factory != nullptr ? Factory->GetScriptStruct() : nullptr;
		}
		else if (const URigVMUnitNode* Unit = Cast<URigVMUnitNode>(&Node))
		{
			Type = Unit->GetScriptStruct();
		}
		else if (const URigVMEnumNode* Enum = Cast<URigVMEnumNode>(&Node))
		{
			Type = Enum->GetEnum();
		}

		return Type != nullptr ? Type->GetPathName() : FString();
	}
}

FRocksRigGraphWriter::FRocksRigGraphWriter(IRigVMEditorAssetInterface& InAsset, const FString& InAssetPath, FRocksPropertyDumper& InDumper, FRocksRigTypeTable& InTypes, FRocksAssetBody& InBody)
	: Asset(InAsset)
	, AssetPath(InAssetPath)
	, Values(InDumper, InTypes)
	, Body(InBody)
{
}

void FRocksRigGraphWriter::Warn(const TCHAR* Code, const FString& Message)
{
	Body.Diagnostics.Add({Code, RocksExport::SeverityWarning, Message});
}

void FRocksRigGraphWriter::Write(FRocksJsonWriter& Writer)
{
	using namespace RocksRigGraphWriterPrivate;

	TArray<FEntry> Entries;
	for (URigVMGraph* Root : Asset.GetRigVMClient()->GetAllModels(true, false))
	{
		if (Root == nullptr)
		{
			continue;
		}

		const URigVMGraph* Graph = UpgradedCopy(*Root);
		const FString Path = Graph->GetName();
		const URigVMFunctionLibrary* Library = Cast<URigVMFunctionLibrary>(Graph);
		if (Library == nullptr)
		{
			Collect(*Graph, Path, EventRole, nullptr, Entries);
			continue;
		}

		// 라이브러리 자신은 쓰지 않는다. 안의 노드 하나가 함수 하나다.
		for (const URigVMLibraryNode* Function : Library->GetFunctions())
		{
			if (Function->GetContainedGraph() != nullptr)
			{
				Collect(*Function->GetContainedGraph(), ContainedPath(Path, *Function), FunctionRole, Function, Entries);
			}
		}
	}

	Entries.StableSort([](const FEntry& Left, const FEntry& Right) { return IsUtf8Less(Left.Path, Right.Path); });
	Writer.BeginArray();
	for (const FEntry& Entry : Entries)
	{
		WriteGraph(Entry, Writer);
	}

	Writer.EndArray();
}

void FRocksRigGraphWriter::Collect(const URigVMGraph& Graph, const FString& Path, const TCHAR* Role, const URigVMLibraryNode* Function, TArray<FEntry>& OutEntries) const
{
	using namespace RocksRigGraphWriterPrivate;

	OutEntries.Add({Path, Role, &Graph, Function});
	for (const URigVMNode* Node : Graph.GetNodes())
	{
		if (const URigVMCollapseNode* Collapse = AsCollapse(Node))
		{
			Collect(*Collapse->GetContainedGraph(), ContainedPath(Path, *Collapse), CollapseRole, nullptr, OutEntries);
		}
	}
}

URigVMGraph* FRocksRigGraphWriter::UpgradedCopy(URigVMGraph& Root)
{
	using namespace RocksRigGraphWriterPrivate;

	// 그래프마다 새 패키지를 쓴다. 이름이 겹치지 않아 사본의 이름과 노드의 경로가 원본과 같다.
	UPackage* Package = NewObject<UPackage>(nullptr, MakeUniqueObjectName(nullptr, UPackage::StaticClass(), CopyPackage), RF_Transient);
	URigVMGraph* Copy = Cast<URigVMGraph>(StaticDuplicateObject(&Root, Package, Root.GetFName(), RF_AllFlags & ~(RF_Standalone | RF_Public)));
	if (Copy == nullptr)
	{
		Warn(TEXT("RigUpgradeFailed"), FString::Printf(TEXT("the graph %s could not be copied, so its deprecated nodes are exported as they are"), *Root.GetName()));
		return &Root;
	}

	Kept.Emplace(Copy);
	if (!Upgrade(*Copy))
	{
		Warn(TEXT("RigUpgradeFailed"), FString::Printf(TEXT("a deprecated node in the graph %s could not be upgraded, so the graph is exported as it is"), *Root.GetName()));
		return &Root;
	}

	return Copy;
}

bool FRocksRigGraphWriter::Upgrade(URigVMGraph& Graph)
{
	using namespace RocksRigGraphWriterPrivate;

	// 안쪽부터 올린다. UpgradeNodes는 접은 그래프의 안으로 내려가지 않는다.
	TArray<URigVMNode*> Deprecated;
	for (URigVMNode* Node : Graph.GetNodes())
	{
		if (const URigVMCollapseNode* Collapse = AsCollapse(Node); Collapse != nullptr && !Upgrade(*Collapse->GetContainedGraph()))
		{
			return false;
		}

		// 핀 안에 숨은 노드는 그 핀의 노드를 올릴 때 UE가 떼었다가 다시 붙인다.
		if (!Node->IsInjected() && Node->CanBeUpgraded())
		{
			Deprecated.Add(Node);
		}
	}

	if (Deprecated.IsEmpty())
	{
		return true;
	}

	// UE의 컨트롤러는 고칠 수 있다고 표시된 그래프만 고친다. 이 값은 사본에만 쓴다.
	const FBoolProperty* Editable = FindFProperty<FBoolProperty>(URigVMGraph::StaticClass(), EditableProperty);
	check(Editable != nullptr);
	Editable->SetPropertyValue_InContainer(&Graph, true);

	URigVMController* Controller = NewObject<URigVMController>(Graph.GetPackage(), NAME_None, RF_Transient);
	Kept.Emplace(Controller);
	Controller->SetSchemaClass(Graph.GetSchemaClass());
	Controller->SetGraph(&Graph);
	Controller->GetExternalVariablesDelegate.BindLambda([this](URigVMGraph*) -> TArray<FRigVMExternalVariable>
		{
			TArray<FRigVMExternalVariable> Variables;
			for (const FRigVMGraphVariableDescription& Variable : Asset.GetAssetVariables())
			{
				Variables.Add(Variable.ToExternalVariable());
			}

			return Variables;
		});

	const int32 LinksBefore = Graph.GetLinks().Num();
	const TArray<URigVMNode*> Upgraded = Controller->UpgradeNodes(Deprecated, true, false);
	Controller->GetExternalVariablesDelegate.Unbind();
	if (Upgraded.Num() != Deprecated.Num())
	{
		return false;
	}

	if (const int32 Lost = LinksBefore - Graph.GetLinks().Num(); Lost > 0)
	{
		Warn(TEXT("RigLinkLost"), FString::Printf(TEXT("%d links of the graph %s have no pin on the upgraded nodes and are not exported"), Lost, *Graph.GetNodePath()));
	}

	return true;
}

void FRocksRigGraphWriter::WriteGraph(const FEntry& Entry, FRocksJsonWriter& Writer)
{
	using namespace RocksRigGraphWriterPrivate;

	Writer.BeginObject();
	Writer.Key(TEXT("path"));
	Writer.String(Entry.Path);
	Writer.Key(TEXT("role"));
	Writer.String(Entry.Role);
	if (Entry.Function != nullptr)
	{
		WriteFunction(Entry, Writer);
	}

	TArray<const URigVMNode*> Nodes;
	for (const URigVMNode* Node : Entry.Graph->GetNodes())
	{
		Nodes.Add(Node);
	}

	Nodes.StableSort([](const URigVMNode& Left, const URigVMNode& Right) { return IsUtf8Less(Left.GetName(), Right.GetName()); });
	Writer.Key(TEXT("nodes"));
	Writer.BeginArray();
	for (const URigVMNode* Node : Nodes)
	{
		WriteNode(Entry, *Node, Writer);
	}

	Writer.EndArray();
	Writer.Key(TEXT("links"));
	WriteLinks(Entry, Writer);
	Writer.EndObject();
}

void FRocksRigGraphWriter::WriteFunction(const FEntry& Entry, FRocksJsonWriter& Writer)
{
	const URigVMLibraryNode& Function = *Entry.Function;
	const URigVMFunctionLibrary* Library = Function.GetLibrary();
	Writer.Key(TEXT("function"));
	Writer.BeginObject();
	Writer.Key(TEXT("name"));
	Writer.String(Function.GetName());
	Writer.Key(TEXT("category"));
	Writer.String(Function.GetNodeCategory());
	Writer.Key(TEXT("keywords"));
	Writer.String(Function.GetNodeKeywords());
	Writer.Key(TEXT("description"));
	Writer.String(Function.GetNodeDescription());
	Writer.Key(TEXT("isPublic"));
	Writer.Bool(Library != nullptr && Library->IsFunctionPublic(Function.GetFName()));
	Writer.Key(TEXT("isPure"));
	Writer.Bool(Function.IsPure());
	Writer.Key(TEXT("variables"));
	Writer.BeginArray();
	for (const FRigVMGraphVariableDescription& Variable : Entry.Graph->GetLocalVariables(false))
	{
		if (!Values.WriteVariable(Variable, Writer))
		{
			Warn(TEXT("UnreadableRigValue"), FString::Printf(TEXT("the value of the local variable %s in the function %s could not be read"), *Variable.Name.ToString(), *Function.GetName()));
		}
	}

	Writer.EndArray();

	// 부르는 노드에 적지 않은 입력의 기본값은 라이브러리 노드의 핀에만 있다.
	WritePins(Entry, Function, false, Writer);
	Writer.EndObject();
}

void FRocksRigGraphWriter::WriteNode(const FEntry& Entry, const URigVMNode& Node, FRocksJsonWriter& Writer)
{
	using namespace RocksRigGraphWriterPrivate;

	const FVector2D Position = Node.GetPosition();
	Writer.BeginObject();
	Writer.Key(TEXT("name"));
	Writer.String(Node.GetName());
	Writer.Key(TEXT("kind"));
	Writer.String(KindOf(Node));
	Writer.Key(TEXT("type"));
	Writer.String(TypeOf(Node));
	Writer.Key(TEXT("position"));
	Writer.BeginArray();
	Writer.Double(Position.X);
	Writer.Double(Position.Y);
	Writer.EndArray();
	if (Node.IsOutDated())
	{
		Writer.Key(TEXT("isDeprecated"));
		Writer.Bool(true);
	}

	WriteNodeDetails(Entry, Node, Writer);

	const URigVMFunctionReferenceNode* Reference = Cast<URigVMFunctionReferenceNode>(&Node);
	const bool bSameAssetFunction = Reference != nullptr && FRocksControlRigExtractor::AssetPathOf(Reference->GetReferencedFunctionHeader().LibraryPointer.HostObject) == AssetPath;
	WritePins(Entry, Node, bSameAssetFunction, Writer);
	Writer.EndObject();
}

void FRocksRigGraphWriter::WriteNodeDetails(const FEntry& Entry, const URigVMNode& Node, FRocksJsonWriter& Writer)
{
	using namespace RocksRigGraphWriterPrivate;

	if (const URigVMVariableNode* Variable = Cast<URigVMVariableNode>(&Node))
	{
		Writer.Key(TEXT("variable"));
		Writer.String(Variable->GetVariableName().ToString());
		Writer.Key(TEXT("isGetter"));
		Writer.Bool(Variable->IsGetter());
		Writer.Key(TEXT("scope"));
		Writer.String(Variable->IsLocalVariable() ? TEXT("Local") : (Variable->IsInputArgument() ? TEXT("Argument") : TEXT("Rig")));
	}
	else if (const URigVMFunctionReferenceNode* Reference = Cast<URigVMFunctionReferenceNode>(&Node))
	{
		const FRigVMGraphFunctionIdentifier& Identifier = Reference->GetReferencedFunctionHeader().LibraryPointer;
		const FString Owner = FRocksControlRigExtractor::AssetPathOf(Identifier.HostObject);
		Writer.Key(TEXT("function"));
		Writer.BeginObject();
		Writer.Key(TEXT("owner"));
		Writer.BeginObject();
		Writer.Key(TEXT("objectPath"));
		Writer.String(Owner);
		Writer.EndObject();
		Writer.Key(TEXT("name"));
		Writer.String(Identifier.GetFunctionName());
		Writer.EndObject();
		if (!Owner.IsEmpty() && Owner != AssetPath)
		{
			// UE에는 soft 경로지만 이것 없이는 rig를 옮길 수 없다(27.2절).
			Body.References.Add({Owner, true});
		}
	}
	else if (AsCollapse(&Node) != nullptr)
	{
		Writer.Key(TEXT("graph"));
		Writer.String(ContainedPath(Entry.Path, Node));
	}
	else if (const URigVMInvokeEntryNode* Invoke = Cast<URigVMInvokeEntryNode>(&Node))
	{
		Writer.Key(TEXT("entry"));
		Writer.String(Invoke->GetEntryName().ToString());
	}
	else if (const URigVMCommentNode* Comment = Cast<URigVMCommentNode>(&Node))
	{
		const FVector2D Size = Comment->GetSize();
		const FLinearColor Color = Comment->GetNodeColor();
		Writer.Key(TEXT("text"));
		Writer.String(Comment->GetCommentText());
		Writer.Key(TEXT("size"));
		Writer.BeginArray();
		Writer.Double(Size.X);
		Writer.Double(Size.Y);
		Writer.EndArray();
		Writer.Key(TEXT("color"));
		Writer.BeginArray();
		for (const float Channel : {Color.R, Color.G, Color.B, Color.A})
		{
			Writer.Float(Channel);
		}

		Writer.EndArray();
	}
}

void FRocksRigGraphWriter::WritePins(const FEntry& Entry, const URigVMNode& Node, bool bSameAssetFunction, FRocksJsonWriter& Writer)
{
	Writer.Key(TEXT("pins"));
	Writer.BeginArray();
	for (const URigVMPin* Pin : Node.GetPins())
	{
		if (Pin->GetDirection() != ERigVMPinDirection::Hidden && Pin->GetDirection() != ERigVMPinDirection::Invalid)
		{
			WritePin(Entry, *Pin, bSameAssetFunction, Writer);
		}
	}

	Writer.EndArray();
}

void FRocksRigGraphWriter::WritePin(const FEntry& Entry, const URigVMPin& Pin, bool bSameAssetFunction, FRocksJsonWriter& Writer)
{
	Writer.BeginObject();
	Writer.Key(TEXT("name"));
	Writer.String(Pin.GetName());
	Writer.Key(TEXT("direction"));
	Writer.String(StaticEnum<ERigVMPinDirection>()->GetNameStringByValue(int64(Pin.GetDirection())));
	Values.WriteType(Pin.GetCPPType(), Pin.GetCPPTypeObject(), Writer);

	const bool bExecute = Pin.IsExecuteContext();
	const bool bWildcard = Pin.IsWildCard();
	if (bExecute)
	{
		Writer.Key(TEXT("isExecute"));
		Writer.Bool(true);
	}

	if (bWildcard)
	{
		Writer.Key(TEXT("isWildcard"));
		Writer.Bool(true);
	}

	if (Pin.IsDefinedAsInputVariable())
	{
		// 같은 에셋의 함수는 잇지 않은 바깥 변수를 이름이 같은 rig의 변수로 읽는다(URigVMFunctionReferenceNode::GetOuterVariablePath).
		const FString Bound = Pin.GetBoundVariablePath();
		Writer.Key(TEXT("isInputVariable"));
		Writer.Bool(true);
		Writer.Key(TEXT("boundVariable"));
		Writer.String(Bound.IsEmpty() && bSameAssetFunction ? Pin.GetName() : Bound);
	}

	// 이어지지 않은 입력은 기본값이어도 적는다. 두 엔진의 기본값이 다르다. 일부만 이어진 핀은 전체를 적고 이어진 칸은 읽는 쪽이 고른다.
	const bool bTakesValue = Pin.GetDirection() != ERigVMPinDirection::Output && !bExecute && !bWildcard && Pin.GetSourceLinks(false).IsEmpty();
	if (bTakesValue && !Values.WritePin(Pin, Writer))
	{
		Warn(TEXT("UnreadableRigValue"), FString::Printf(TEXT("the value of the pin %s in the graph %s could not be read"), *Pin.GetPinPath(), *Entry.Path));
	}

	Writer.EndObject();
}

void FRocksRigGraphWriter::WriteLinks(const FEntry& Entry, FRocksJsonWriter& Writer)
{
	using namespace RocksRigGraphWriterPrivate;

	TArray<TPair<FString, FString>> Links;
	for (const URigVMLink* Link : Entry.Graph->GetLinks())
	{
		const URigVMPin* Source = Link->GetSourcePin();
		const URigVMPin* Target = Link->GetTargetPin();
		if (Source == nullptr || Target == nullptr || Source->IsOrphanPin() || Target->IsOrphanPin())
		{
			Warn(TEXT("RigLinkLost"), FString::Printf(TEXT("the link %s in the graph %s ends at a pin that no longer exists and is not exported"), *Link->GetPinPathRepresentation(), *Entry.Path));
			continue;
		}

		Links.Emplace(Source->GetPinPath(), Target->GetPinPath());
	}

	Links.StableSort([](const TPair<FString, FString>& Left, const TPair<FString, FString>& Right)
		{
			const int32 Order = FRocksJsonWriter::CompareUtf8(Left.Key, Right.Key);
			return Order != 0 ? Order < 0 : IsUtf8Less(Left.Value, Right.Value);
		});
	Writer.BeginArray();
	for (const TPair<FString, FString>& Link : Links)
	{
		Writer.BeginArray();
		Writer.String(Link.Key);
		Writer.String(Link.Value);
		Writer.EndArray();
	}

	Writer.EndArray();
}
