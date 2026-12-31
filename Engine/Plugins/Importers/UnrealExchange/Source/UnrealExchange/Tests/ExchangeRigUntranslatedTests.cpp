#include "ExchangeRigGraphTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <NodeGraph/GraphValidation.h>
#include <TestSupport/NFailAllocator.h>

// 교환 Control Rig의 옮기지 못한 노드와 되풀이해도 같은 결과를 보는 시험이다(Docs/Design/
// UnrealExchange 28.9절): 멈춘 rig, 앞뒤 잇기, 주석, 다시 이었을 때의 컴파일, id, 할당 실패.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_untranslated_tests_file {

namespace {

using Problem = ExchangeRigNodeProblem;

constexpr StringView UnknownType = "/Script/Other.RigUnit_Unknown";

// 앞이 끊긴 실행 노드 하나에 이벤트를 다시 잇는다. 사람이 하는 일이다.
bool ConnectAgain(RigGraphScene& scene) noexcept {
    nodegraph::Graph& graph = scene.Rig().document.graphs[0];
    const Name forward = scene.documentNodes.Catalog().FindName("Rig.Forward");
    const Name execute = scene.Text("Execute");
    const Name then = scene.Text("Then");
    nodegraph::GraphEdge made;
    made.fromPin = then;
    made.toPin = execute;
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (node.type == forward) {
            made.fromNode = node.id;
        }
    }

    for (const nodegraph::GraphEdge& edge : graph.edges) {
        bool hasPrevious = false;
        for (const nodegraph::GraphEdge& other : graph.edges) {
            hasPrevious = hasPrevious || (other.toNode == edge.fromNode && other.toPin == execute);
        }

        if (edge.fromPin == then && !hasPrevious) {
            made.toNode = edge.fromNode;
        }
    }

    return made.toNode != Guid{} && graph.edges.TryPushBack(made).IsOk() &&
           nodegraph::CanonicalizeGraphDocument(scene.Rig().document, nullptr, scene.names,
                                                scene.allocator)
               .IsOk();
}

bool HasComment(RigGraphScene& scene, StringView part) noexcept {
    for (const nodegraph::CommentBox& comment : scene.Rig().layout.graphs[0].comments) {
        if (comment.text.View().Contains(part)) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(UnrealExchangeRigUntranslated_StopsTheRig) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.LogValue("1");
    text.Node("Strange", "Unit", UnknownType,
              "IO ExecuteContext exec; In Amount double 0.5; Out Value double");
    text.Join("Strange");
    text.Log("Strange.Value", "4");
    REQUIRE(scene.Import());
    CHECK(scene.Lost("Strange", Problem::NoMatch) && scene.DisabledCount() == 1);
    CHECK(scene.attempt->rig.Nodes().isDisabled);
    CHECK(HasComment(scene, "Strange") && HasComment(scene, "Amount = 0.5") &&
          HasComment(scene, "Value -> Log1.Element") && HasComment(scene, "Execute of Log0") &&
          scene.Rig().layout.graphs[0].comments.Size() == 2);
    // 쿠킹할 수 있고 아무것도 하지 않는다.
    REQUIRE(scene.Load());
    CHECK(scene.Logs());
    // 다시 이으면 컴파일되고, 옮기지 못한 자리는 건너뛴다.
    REQUIRE(ConnectAgain(scene) && scene.Load());
    CHECK(scene.Logs(1, 0));
}

TEST(UnrealExchangeRigUntranslated_KeepsWhatIsNotReached) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.LogValue("1");
    text.Node("Loose", "Unit", UnknownType, "In Amount double 0.5; Out Value double");
    // 결과가 자세와 상관없는 노드는 건너뛴다.
    text.Dispatch("Print", "Print",
                  R"(IO ExecuteContext exec; In Prefix FString "a"; In Value double 3)");
    text.Join("Print");
    text.LogValue("2");
    REQUIRE(scene.Import());
    CHECK(scene.Lost("Loose", Problem::NoMatch) && scene.DisabledCount() == 0 &&
          !scene.Lost("Print", Problem::NoMatch));
    REQUIRE(scene.Load());
    CHECK(scene.Logs(1, 2));
}

// 반복은 Completed로 잇고, 입출력 핀은 들어온 값을 그대로 낸다.
TEST(UnrealExchangeRigUntranslated_PassesThrough) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Values", "double[]", "[6]");
    text.Event();
    text.Node("Loop", "Unit", UnknownType,
              "IO ExecuteContext exec; IO Array double[] []; Out Completed exec");
    text.Join("Loop");
    text.Get("Values", "Values", "double[]");
    text.Link("Values.Value", "Loop.Array");
    text.LogValue("5");
    text.From("Loop.Completed");
    text.Dispatch("Add", "ArrayAdd",
                  "IO ExecuteContext exec; IO Array double[] []; In Element double 7; Out Index "
                  "int32");
    text.Join("Add");
    text.Link("Loop.Array", "Add.Array");
    text.Dispatch("Item", "ArrayGetAtIndex",
                  "In Array double[] []; In Index int32 1; Out Element double");
    text.Link("Values.Value", "Item.Array");
    text.Log("Item.Element");
    REQUIRE(scene.Import());
    CHECK(scene.DisabledCount() == 1);
    REQUIRE(ConnectAgain(scene) && scene.Load());
    CHECK(scene.Logs(7));
}

TEST(UnrealExchangeRigUntranslated_Reasons) {
    const struct {
        StringView kind;
        StringView type;
        StringView pins;
        StringView extra;
        Problem problem;
    } cases[] = {
        {"Unit", UnknownType, "IO ExecuteContext exec", R"("isDeprecated": true, )",
         Problem::Deprecated},
        {"FunctionReference", "", "IO ExecuteContext exec",
         R"("function": {"owner": {"objectPath": "/Game/Lib.Lib"}, "name": "Shift"}, )",
         Problem::MissingFunction},
        {"Collapse", "", "IO ExecuteContext exec", R"("graph": "RigVMModel|Collapse", )",
         Problem::NoMatch},
        {"Future", "", "IO ExecuteContext exec", "", Problem::NoMatch},
        {"Variable", "", "IO ExecutePin exec; In Value UObject",
         R"("variable": "Mesh", "isGetter": false, "scope": "Rig", )", Problem::Type},
        {"Variable", "", "IO ExecutePin exec; In Value double 1",
         R"("variable": "Nobody", "isGetter": false, "scope": "Rig", )", Problem::Type},
        {"Dispatch", "/Script/RigVM.RigVMDispatch_ArrayAdd",
         "IO ExecuteContext exec; IO Array UObject[]; In Element UObject; Out Index int32", "",
         Problem::Type},
        {"Dispatch", "/Script/RigVM.RigVMDispatch_ArrayUnion",
         "IO ExecuteContext exec; IO Array FItem[] []; In Other FItem[] []", "", Problem::Type},
    };
    for (const auto& item : cases) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Event();
        text.LogValue("1");
        text.Node("Node", item.kind, item.type, item.pins, item.extra);
        text.Join("Node", item.pins.Contains("ExecutePin") ? StringView("ExecutePin")
                                                           : StringView("ExecuteContext"));
        text.LogValue("2");
        REQUIRE(scene.Import());
        CHECK(scene.Lost("Node", item.problem) && scene.DisabledCount() == 1);
        REQUIRE(scene.Load() && ConnectAgain(scene) && scene.Load());
        CHECK(scene.Logs(1, 2));
    }
}

// 바뀌지 않은 rig는 다시 임포트해도 id와 자리와 차례가 같다.
TEST(UnrealExchangeRigUntranslated_ImportsTheSameTwice) {
    RigGraphScene scenes[2];
    for (RigGraphScene& scene : scenes) {
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Event();
        text.Dispatch("Make", "ArrayMake", "In Values double[] [1,2]; Out Array double[]");
        text.Dispatch("Add", "ArrayAdd",
                      "IO ExecuteContext exec; IO Array double[] []; In Element double 7; Out "
                      "Index int32");
        text.Join("Add");
        text.Link("Make.Array", "Add.Array");
        text.Dispatch("Item", "ArrayGetAtIndex",
                      "In Array double[] []; In Index int32 1; Out Element double");
        text.Link("Make.Array", "Item.Array");
        text.Log("Item.Element");
        text.Node("Strange", "Unit", UnknownType, "IO ExecuteContext exec");
        text.Join("Strange");
        REQUIRE(scene.Import());
    }

    const nodegraph::Graph& first = scenes[0].Rig().document.graphs[0];
    const nodegraph::Graph& second = scenes[1].Rig().document.graphs[0];
    REQUIRE(first.nodes.Size() == second.nodes.Size() && first.edges.Size() == second.edges.Size());
    for (usize index = 0; index < first.nodes.Size(); ++index) {
        CHECK(first.nodes[index].id == second.nodes[index].id &&
              first.nodes[index].inputDefaults.Size() == second.nodes[index].inputDefaults.Size());
    }

    for (usize index = 0; index < first.edges.Size(); ++index) {
        CHECK(first.edges[index].fromNode == second.edges[index].fromNode &&
              first.edges[index].toNode == second.edges[index].toNode);
    }

    const nodegraph::GraphLayout& left = scenes[0].Rig().layout.graphs[0];
    const nodegraph::GraphLayout& right = scenes[1].Rig().layout.graphs[0];
    REQUIRE(left.nodes.Size() == right.nodes.Size() && left.comments.Size() == 2 &&
            right.comments.Size() == 2);
    for (usize index = 0; index < left.nodes.Size(); ++index) {
        CHECK(left.nodes[index].node == right.nodes[index].node &&
              left.nodes[index].position == right.nodes[index].position);
    }

    CHECK(left.comments[0].id == right.comments[0].id &&
          left.comments[1].id == right.comments[1].id &&
          left.comments[0].id != left.comments[1].id);
}

TEST(UnrealExchangeRigUntranslated_AllocationFailures) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Item", "FItem", R"({"Weight": 2.5, "Count": 4})");
    text.Event();
    text.Get("Item", "Item", "FItem");
    text.Dispatch("Make", "ArrayMake", "In Values double[] [1,2]; Out Array double[]");
    text.Link("Item.Value.Weight", "Make.Values.0");
    text.Dispatch("Add", "ArrayAdd",
                  "IO ExecuteContext exec; IO Array double[] []; In Element double 7; Out Index "
                  "int32");
    text.Join("Add");
    text.Link("Make.Array", "Add.Array");
    text.Dispatch("Item0", "ArrayGetAtIndex",
                  "In Array double[] []; In Index int32 1; Out Element double");
    text.Link("Make.Array", "Item0.Array");
    text.Log("Item0.Element");
    text.Node("Strange", "Unit", UnknownType, "IO ExecuteContext exec; In Amount double 1");
    text.Join("Strange");
    text.Node("Back", "Unit", "/Script/ControlRig.RigUnit_InverseExecution",
              "Out ExecuteContext exec");
    text.From("Back.ExecuteContext");
    text.Dispatch("Pick", "ArrayGetAtIndex",
                  "In Array double[] [0,1,2,3]; In Index int32 0; Out Element double");
    text.Link("Add.Index", "Pick.Index");
    text.Log("Pick.Element");
    REQUIRE(scene.Import());

    // 할당이 많아 앞은 모두, 뒤는 건너뛰며 본다.
    test::NFailAllocator failing(scene.allocator);
    const usize live = scene.allocator.Stats().liveAllocations;
    bool isFinished = false;
    for (uint64 attempt = 1; !isFinished && attempt < 200000;
         attempt += attempt < 600 ? 1 : 1 + attempt / 60) {
        ExchangeControlRig rig(failing);
        ExchangeMeshFailure failure;
        failing.FailOnAttempt(attempt);
        const auto built = rig.Build(scene.attempt->input, failure);
        isFinished = failing.Attempts() < attempt;
        CHECK(isFinished ? built.IsOk()
                         : built.Error() == ErrorCode::OutOfMemory &&
                               failure.code == AssetDiagnosticCode::None);
    }

    failing.DisableFailure();
    CHECK(isFinished && scene.allocator.Stats().liveAllocations == live);
}

// 임포터가 태그로 적는 보고다(28.5절). 종류는 하나씩만 적는다.
TEST(UnrealExchangeRigUntranslated_ReportsNodes) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    REQUIRE(scene.Import());
    const ExchangeControlRigNodes& event = scene.attempt->rig.Nodes();
    CHECK(event.count == 1 && event.convertedCount == 1 && !event.isDisabled &&
          event.missingTypes.IsEmpty());

    text.Reset();
    text.Event();
    text.Node("First", "Unit", UnknownType, "In Amount double 0.5; Out Value double");
    text.Node("Second", "Unit", UnknownType, "In Amount double 0.5; Out Value double");
    text.Node("Third", "Unit", "/Script/Other.RigUnit_Else", "Out Value double");
    // 부르는 함수가 없는 것은 모자란 노드가 아니다.
    text.Call("Call", "Shift", "Out Value double", "/Game/Lib.Lib");
    text.Node("Turn", "Reroute", "", "");
    REQUIRE(scene.Import());
    const ExchangeControlRigNodes& nodes = scene.attempt->rig.Nodes();
    CHECK(nodes.count == 5 && nodes.convertedCount == 1 && !nodes.isDisabled);
    REQUIRE(nodes.missingTypes.Size() == 2);
    CHECK(nodes.missingTypes[0] == UnknownType &&
          nodes.missingTypes[1] == StringView("/Script/Other.RigUnit_Else"));
}

// UE의 노드만 센다. 바깥 변수를 읽으려고 더한 노드는 빼고 인자를 읽는 변수 노드는 센다.
TEST(UnrealExchangeRigUntranslated_CountsUnrealNodes) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "9");
    text.Event();
    text.Call("Call", "Use", "IO ExecuteContext exec; Var Speed double Speed; In Value double 1");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; OutVar Speed double Speed; Out Value double");
    text.Get("Speed", "Speed", "double");
    text.Get("Value", "Value", "double", "Argument");
    text.Node("Turn", "Reroute", "", "");
    text.EndFunction("Use");
    REQUIRE(scene.Import() && scene.attempt->Clean());
    const ExchangeControlRigNodes& nodes = scene.attempt->rig.Nodes();
    CHECK(nodes.count == 4 && nodes.convertedCount == 4);

    // 안쪽 그래프가 없는 접은 노드는 옮기지 못한 것이다. 편 것은 안의 노드를 센다.
    text.Reset();
    text.Event();
    text.Collapse("Box", "Box", "IO ExecuteContext exec");
    text.Collapse("Gone", "Gone", "IO ExecuteContext exec");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec");
    text.Return("In ExecuteContext exec");
    text.EndCollapse("Box");
    REQUIRE(scene.Import());
    CHECK(scene.Lost("Gone", Problem::NoMatch));
    const ExchangeControlRigNodes& collapsed = scene.attempt->rig.Nodes();
    CHECK(collapsed.count == 2 && collapsed.convertedCount == 1 && collapsed.isDisabled &&
          collapsed.missingTypes.IsEmpty());
}

TEST(UnrealExchangeRigUntranslated_LimitsTheReport) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    constexpr usize Count = ExchangeControlRigMaxMissingTypes + 1;
    for (usize index = 0; index < Count; ++index) {
        StringBuilder<64> name(scene.allocator);
        StringBuilder<64> type(scene.allocator);
        REQUIRE(name.TryAppendFormat("Node{}", index));
        REQUIRE(type.TryAppendFormat("/Script/Other.RigUnit_{}", index));
        text.Node(name.View(), "Unit", type.View(), "Out Value double");
    }

    REQUIRE(scene.Import());
    const ExchangeControlRigNodes& nodes = scene.attempt->rig.Nodes();
    CHECK(nodes.count == Count + 1 && nodes.convertedCount == 1);
    CHECK(nodes.missingTypes.Size() == ExchangeControlRigMaxMissingTypes);
}

} // namespace exchange_rig_untranslated_tests_file
