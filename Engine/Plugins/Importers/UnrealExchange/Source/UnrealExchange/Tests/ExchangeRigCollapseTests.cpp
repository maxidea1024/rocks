#include "ExchangeRigGraphTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/NFailAllocator.h>

// 교환 Control Rig가 접은 그래프를 옮기는 시험이다(Docs/Design/UnrealExchange 28.11절): 편 것과
// 같은 결과, 겹친 것, 경계의 값과 성분, 반복의 몸통, 함수 안, 접지 못하는 것, 되풀이한 임포트.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_collapse_tests_file {

namespace {

using Problem = ExchangeRigNodeProblem;

constexpr StringView Add = "/Script/RigVM.RigVMFunction_MathDoubleAdd";
constexpr StringView AddPins = "In A double 0; In B double 1; Out Result double";
constexpr StringView Collapsed = nodegraph::CollapsedNodeTypeName;

// 입력 A에 1을 더해 내고 A를 적는, 접은 그래프 path다.
void WriteStep(RigGraphText& text, StringView path) noexcept {
    text.Entry("Out ExecuteContext exec; Out A double");
    text.Log("Entry.A");
    text.Node("Add", "Unit", Add, AddPins);
    text.Link("Entry.A", "Add.A");
    text.Return("In ExecuteContext exec; In B double 0");
    text.Link("Add.Result", "Return.B");
    text.EndCollapse(path);
}

constexpr StringView StepPins = "IO ExecuteContext exec; In A double 5; Out B double";

// 장면마다 이름의 번호가 다르므로 글로 견준다.
bool IsSameName(RigGraphScene (&scenes)[2], Name left, Name right) noexcept {
    const auto first = scenes[0].names.Acquire(left);
    const auto second = scenes[1].names.Acquire(right);
    return first && second && first.Value().View() == second.Value().View();
}

bool IsSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; index < left.Size() && isSame; ++index) {
        isSame = left[index] == right[index];
    }

    return isSame;
}

bool IsSameGraph(RigGraphScene (&scenes)[2], const nodegraph::Graph& left,
                 const nodegraph::Graph& right) noexcept {
    bool isSame =
        left.id == right.id && left.role == right.role && left.ownerNode == right.ownerNode &&
        left.inputs.Size() == right.inputs.Size() && left.outputs.Size() == right.outputs.Size() &&
        left.nodes.Size() == right.nodes.Size() && left.edges.Size() == right.edges.Size();
    for (usize index = 0; index < left.inputs.Size() && isSame; ++index) {
        isSame = IsSameName(scenes, left.inputs[index].key, right.inputs[index].key);
    }

    for (usize index = 0; index < left.outputs.Size() && isSame; ++index) {
        isSame = IsSameName(scenes, left.outputs[index].key, right.outputs[index].key);
    }

    for (usize index = 0; index < left.nodes.Size() && isSame; ++index) {
        const nodegraph::GraphNode& first = left.nodes[index];
        const nodegraph::GraphNode& second = right.nodes[index];
        isSame = first.id == second.id && IsSameName(scenes, first.type, second.type) &&
                 IsSameBytes(first.properties.bytes.View(), second.properties.bytes.View()) &&
                 first.inputDefaults.Size() == second.inputDefaults.Size();
        for (usize pin = 0; pin < first.inputDefaults.Size() && isSame; ++pin) {
            isSame =
                IsSameName(scenes, first.inputDefaults[pin].pin, second.inputDefaults[pin].pin) &&
                IsSameBytes(first.inputDefaults[pin].value.bytes.View(),
                            second.inputDefaults[pin].value.bytes.View());
        }
    }

    for (usize index = 0; index < left.edges.Size() && isSame; ++index) {
        const nodegraph::GraphEdge& first = left.edges[index];
        const nodegraph::GraphEdge& second = right.edges[index];
        isSame = first.fromNode == second.fromNode && first.toNode == second.toNode &&
                 first.order == second.order && IsSameName(scenes, first.fromPin, second.fromPin) &&
                 IsSameName(scenes, first.toPin, second.toPin);
    }

    return isSame;
}

bool IsSameLayout(const nodegraph::GraphLayout& left,
                  const nodegraph::GraphLayout& right) noexcept {
    bool isSame = left.graph == right.graph && left.title.View() == right.title.View() &&
                  left.nodes.Size() == right.nodes.Size() &&
                  left.comments.Size() == right.comments.Size();
    for (usize index = 0; index < left.nodes.Size() && isSame; ++index) {
        isSame = left.nodes[index].node == right.nodes[index].node &&
                 left.nodes[index].position == right.nodes[index].position;
    }

    for (usize index = 0; index < left.comments.Size() && isSame; ++index) {
        const nodegraph::CommentBox& first = left.comments[index];
        const nodegraph::CommentBox& second = right.comments[index];
        isSame = first.id == second.id && first.position == second.position &&
                 first.size == second.size && first.text.View() == second.text.View();
    }

    return isSame;
}

} // namespace

TEST(UnrealExchangeRigCollapse_FoldsAgain) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Collapse("Step", "G|Step", StepPins);
    text.Log("Step.B");
    text.Collapse("Next", "G|Next", StepPins);
    text.Link("Step.B", "Next.A");
    text.Log("Next.B");
    text.EndGraph();
    WriteStep(text, "G|Step");
    WriteStep(text, "G|Next");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5, 6, 6, 7));
    CHECK(scene.Count(Collapsed) == 2 && scene.Rig().document.graphs.Size() == 3);
    const nodegraph::Graph* const step = scene.GraphOf("Step");
    REQUIRE(step != nullptr);
    CHECK(step->role == nodegraph::GraphRole::Collapsed && step->nodes.Size() > 3 &&
          scene.GraphOf("Next") != nullptr);
}

// 안의 것부터 접는다. 안쪽 그래프는 바깥 그래프에 든다.
TEST(UnrealExchangeRigCollapse_FoldsNestedGraphs) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Collapse("Outer", "G|Outer", StepPins);
    text.Log("Outer.B");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; Out A double");
    text.Collapse("Inner", "G|Outer|Inner", StepPins);
    text.Link("Entry.A", "Inner.A");
    text.LogValue("9");
    text.Return("In ExecuteContext exec; In B double 0");
    text.Link("Inner.B", "Return.B");
    text.EndCollapse("G|Outer");
    WriteStep(text, "G|Outer|Inner");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5, 9, 6));
    const nodegraph::Graph* const outer = scene.GraphOf("Outer");
    REQUIRE(outer != nullptr && scene.GraphOf("Inner") != nullptr);
    const Name type = scene.Text(Collapsed);
    usize count = 0;
    for (const nodegraph::GraphNode& node : outer->nodes) {
        count += node.type == type ? 1 : 0;
    }

    CHECK(count == 1 && scene.Count(Collapsed) == 1);
}

// 실행 핀이 없는 그래프와, 구조의 칸이나 벡터의 성분만 경계를 건너는 것이다.
TEST(UnrealExchangeRigCollapse_CrossesWithParts) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Item", "FItem", R"({"Weight":2.5,"Count":4})");
    text.Variable("Place", "FVector", R"({"X":1,"Y":2,"Z":3})");
    text.Event();
    text.Get("Item", "Item", "FItem");
    text.Get("Place", "Place", "FVector");
    text.Collapse(
        "Mix", "G|Mix",
        R"(In Item FItem {"Weight":0,"Count":0}; In Place FVector {"X":0,"Y":0,"Z":8}; Out Sum double; Out Where FVector; Out Z double)");
    text.Link("Item.Value", "Mix.Item");
    text.Link("Place.Value.Y", "Mix.Place.X");
    text.Log("Mix.Sum");
    text.Log("Mix.Where.Y");
    text.Log("Mix.Z");
    text.EndGraph();
    text.Entry("Out Item FItem; Out Place FVector");
    text.Node("Add", "Unit", Add, AddPins);
    text.Link("Entry.Item.Weight", "Add.A");
    text.Link("Entry.Place.X", "Add.B");
    text.Return(R"(In Sum double 0; In Where FVector {"X":0,"Y":6,"Z":0}; In Z double 0)");
    text.Link("Add.Result", "Return.Sum");
    text.Link("Entry.Place.X", "Return.Where.X");
    // 이어지지 않은 칸은 접은 노드에 적힌 값이다.
    text.Link("Entry.Place.Z", "Return.Z");
    text.EndCollapse("G|Mix");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(4.5, 6, 8));
}

// 값만 지나거나 아무것도 없는 그래프는 접을 노드가 없다.
TEST(UnrealExchangeRigCollapse_PassesThroughEmptyGraphs) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.LogValue("1");
    text.Collapse("Pass", "G|Pass", StepPins);
    text.Log("Pass.B");
    text.Collapse("Nothing", "G|Nothing", "");
    // 안의 실행 줄이 끝에 닿지 않으면 뒤는 돌지 않는다.
    text.Collapse("Stop", "G|Stop", "IO ExecuteContext exec");
    text.LogValue("7");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; Out A double");
    text.Return("In ExecuteContext exec; In B double 0");
    text.Link("Entry.A", "Return.B");
    text.EndCollapse("G|Pass");
    text.EndCollapse("G|Nothing");
    text.Entry("Out ExecuteContext exec");
    text.LogValue("2");
    text.Node("Return", "FunctionReturn", "", "In ExecuteContext exec");
    text.EndCollapse("G|Stop");
    REQUIRE(scene.Import());
    REQUIRE(scene.Load());
    CHECK(scene.Logs(1, 5, 2));
}

// 갈래의 실행 핀이 안에서 나오고, 몸통이 접은 그래프다.
TEST(UnrealExchangeRigCollapse_KeepsLoopsAndBranches) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Node("Loop", "Unit", "/Script/RigVM.RigVMFunction_ForLoopCount",
              "IO ExecuteContext exec; In Count int32 2; Out Index int32; Out Ratio float; Out "
              "Completed exec");
    text.Join("Loop");
    text.Collapse("Body", "G|Body", StepPins);
    text.Log("Body.B");
    text.From("Loop.Completed");
    text.Collapse("Split", "G|Split",
                  "In ExecuteContext exec; In Go bool true; Out Yes exec; Out No exec");
    text.From("Split.Yes");
    text.LogValue("10");
    text.From("Split.No");
    text.LogValue("20");
    text.EndGraph();
    WriteStep(text, "G|Body");
    text.Entry("Out ExecuteContext exec; Out Go bool");
    text.Node("Branch", "Unit", "/Script/RigVM.RigVMFunction_ControlFlowBranch",
              "In ExecuteContext exec; In Condition bool false; Out True exec; Out False exec; "
              "Out Completed exec");
    text.Join("Branch");
    text.Link("Entry.Go", "Branch.Condition");
    text.Node("Return", "FunctionReturn", "", "In Yes exec; In No exec");
    text.Link("Branch.True", "Return.Yes");
    text.Link("Branch.False", "Return.No");
    text.EndCollapse("G|Split");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5, 6, 5, 6, 10) && scene.Count(Collapsed) == 2);
}

TEST(UnrealExchangeRigCollapse_FoldsInFunctions) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Call("Call", "Shift", StepPins);
    text.Log("Call.B");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; Out A double");
    text.Collapse("Step", "Library|Shift|Step", StepPins);
    text.Link("Entry.A", "Step.A");
    text.Return("In ExecuteContext exec; In B double 0");
    text.Link("Step.B", "Return.B");
    text.EndFunction("Shift");
    WriteStep(text, "Library|Shift|Step");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5, 6) && scene.Rig().document.graphs.Size() == 3 &&
          scene.Count(Collapsed) == 0 && scene.GraphOf("Step") != nullptr);
}

// 이벤트가 든 것과 경계의 핀이 너무 많은 것은 펼친 채로 둔다. 결과는 같다.
TEST(UnrealExchangeRigCollapse_StaysOpenWhenItCannotFold) {
    {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Collapse("All", "G|All", "");
        text.EndGraph();
        text.Event();
        text.LogValue("1");
        text.Collapse("Step", "G|All|Step", StepPins);
        text.EndCollapse("G|All");
        WriteStep(text, "G|All|Step");
        REQUIRE(scene.Start());
        CHECK(scene.Logs(1, 5) && scene.GraphOf("All") == nullptr &&
              scene.GraphOf("Step") != nullptr && scene.Count(Collapsed) == 1);
    }

    // 노드 하나의 핀은 1024개까지다.
    for (const uint32 pinCount : {70u, 1030u}) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        StringBuilder<> outer(scene.allocator);
        StringBuilder<> entry(scene.allocator);
        CHECK(outer.TryAppend("IO ExecuteContext exec") &&
              entry.TryAppend("Out ExecuteContext exec"));
        text.Event();
        for (uint32 pin = 0; pin < pinCount; ++pin) {
            CHECK(outer.TryAppendFormat("; In P{} double 0", pin) &&
                  entry.TryAppendFormat("; Out P{} double", pin));
        }

        text.Collapse("Many", "G|Many", outer.View());
        text.Variable("Speed", "double", "3");
        text.Get("Speed", "Speed", "double");
        for (uint32 pin = 0; pin < pinCount; ++pin) {
            // 핀마다 다른 노드에서 온다.
            StringBuilder<> name(scene.allocator);
            StringBuilder<> pins(scene.allocator);
            StringBuilder<> from(scene.allocator);
            StringBuilder<> to(scene.allocator);
            CHECK(name.TryAppendFormat("Add{}", pin) && from.TryAppendFormat("Add{}.Result", pin) &&
                  pins.TryAppendFormat("In A double 0; In B double {}; Out Result double", pin) &&
                  to.TryAppendFormat("Many.P{}", pin));
            text.Node(name.View(), "Unit", Add, pins.View());
            StringBuilder<> input(scene.allocator);
            CHECK(input.TryAppendFormat("Add{}.A", pin));
            text.Link("Speed.Value", input.View());
            text.Link(from.View(), to.View());
        }

        text.EndGraph();
        text.Entry(entry.View());
        for (uint32 pin = 0; pin < pinCount; ++pin) {
            StringBuilder<> place(scene.allocator);
            CHECK(place.TryAppendFormat("Entry.P{}", pin));
            text.Log(place.View());
        }

        text.Return("In ExecuteContext exec");
        text.EndCollapse("G|Many");
        REQUIRE(scene.Start());
        CHECK((scene.GraphOf("Many") != nullptr) == (pinCount == 70));
        scene.Run();
        const Span<const double> logged =
            scene.runner.Variable(scene.program->FindVariable(scene.Text("log"))).Values<double>();
        REQUIRE(logged.Size() == pinCount);
        CHECK(logged[0] == 3.0 && logged[pinCount - 1] == 3.0 + pinCount - 1);
    }
}

// 접은 그래프 안의 옮기지 못한 노드는 그 그래프에 주석으로 남는다.
TEST(UnrealExchangeRigCollapse_CommentsInTheGraph) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Collapse("Step", "G|Step", "IO ExecuteContext exec");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec");
    text.LogValue("1");
    text.Node("Strange", "Unit", "/Script/Other.RigUnit_Unknown", "IO ExecuteContext exec");
    text.Join("Strange");
    text.LogValue("2");
    text.Node("Note", "Comment", "", "",
              R"("text": "Hello", "size": [300, 120], "color": [0.5, 0.25, 1, 1], )");
    text.Return("In ExecuteContext exec");
    text.EndCollapse("G|Step");
    REQUIRE(scene.Import());
    CHECK(scene.Lost("Strange", Problem::NoMatch) && scene.DisabledCount() == 1);
    REQUIRE(scene.Load());
    CHECK(scene.Logs());
    usize inside = 0;
    usize outside = 0;
    for (const nodegraph::GraphLayout& layout : scene.Rig().layout.graphs) {
        const bool isMain = layout.graph == scene.Rig().document.mainGraph;
        (isMain ? outside : inside) += layout.comments.Size();
    }

    // 끊은 이벤트의 주석은 이벤트 옆에 있다.
    CHECK(inside == 2 && outside == 1);
}

namespace {

// 함수, 접은 그래프, 다른 rig의 함수, 숨은 변수가 모두 있는 rig다.
bool WriteEverything(RigGraphScene& scene) noexcept {
    RigGraphText& text = scene.text;
    constexpr StringView Library = "/Game/A/Library.Library";
    text.Variable("Speed", "double", "50");
    text.Entry("Out ExecuteContext exec; OutVar Speed double Speed");
    text.Return("In ExecuteContext exec; In B double 0");
    text.Link("Entry.Speed", "Return.B");
    text.EndFunction("Read");
    if (!scene.KeepAsLibrary(Library)) {
        return false;
    }

    text.Variable("Place", "FVector", R"({"X":4,"Y":2,"Z":3})");
    text.Variable("Other", "double", "7");
    text.Variable("Speed", "double", "6");
    text.Event();
    text.Call("Read", "Read", "IO ExecuteContext exec; Var Speed double Place.X; Out B double",
              Library);
    text.Log("Read.B");
    text.Collapse("Step", "G|Step", StepPins);
    text.Link("Read.B", "Step.A");
    text.Call("Use", "Use", "IO ExecuteContext exec; Var Speed double Other");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; Out A double");
    text.Call("Use", "Use", "IO ExecuteContext exec; Var Speed double Speed");
    text.Node("Strange", "Unit", "/Script/Other.RigUnit_Unknown", "Out Value double");
    text.Return("In ExecuteContext exec; In B double 0");
    text.EndCollapse("G|Step");
    text.Local("Total", "double", "1");
    text.Entry("Out ExecuteContext exec; OutVar Speed double Speed");
    text.Log("Entry.Speed");
    text.Get("Total", "Total", "double", "Local");
    text.Log("Total.Value");
    text.EndFunction("Use");
    return scene.Import();
}

} // namespace

TEST(UnrealExchangeRigCollapse_ImportsTheSameTwice) {
    RigGraphScene scenes[2];
    for (RigGraphScene& scene : scenes) {
        REQUIRE(scene.ready && WriteEverything(scene));
        CHECK(scene.Lost("Strange", Problem::NoMatch) && scene.DisabledCount() == 0);
        REQUIRE(scene.Load());
        CHECK(scene.Logs(4, 6, 1, 7, 1));
    }

    const nodegraph::GraphDocument& first = scenes[0].Rig().document;
    const nodegraph::GraphDocument& second = scenes[1].Rig().document;
    REQUIRE(first.graphs.Size() == 3 && second.graphs.Size() == 3);
    for (usize graph = 0; graph < first.graphs.Size(); ++graph) {
        CHECK(IsSameGraph(scenes, first.graphs[graph], second.graphs[graph]));
    }

    const Array<nodegraph::GraphLayout>& left = scenes[0].Rig().layout.graphs;
    const Array<nodegraph::GraphLayout>& right = scenes[1].Rig().layout.graphs;
    REQUIRE(left.Size() == 3 && right.Size() == 3);
    usize commentCount = 0;
    for (usize graph = 0; graph < left.Size(); ++graph) {
        CHECK(IsSameLayout(left[graph], right[graph]));
        commentCount += left[graph].comments.Size();
    }

    CHECK(commentCount != 0);
}

TEST(UnrealExchangeRigCollapse_AllocationFailures) {
    RigGraphScene scene;
    REQUIRE(scene.ready && WriteEverything(scene));
    test::NFailAllocator failing(scene.allocator);
    const usize live = scene.allocator.Stats().liveAllocations;
    bool isFinished = false;
    // 할당이 많아 앞은 모두, 뒤는 건너뛰며 본다.
    for (uint64 attempt = 1; !isFinished && attempt < 2000000;
         attempt += attempt < 300 ? 1 : 1 + attempt / 40) {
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

} // namespace exchange_rig_collapse_tests_file
