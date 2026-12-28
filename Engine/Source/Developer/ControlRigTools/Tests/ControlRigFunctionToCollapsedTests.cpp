#include "ControlRigConversionScene.h"
#include "ControlRigRandomGraph.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 부르는 노드를 접은 그래프로 펴는 명령의 시험이다(Docs/Design/ControlRig 16.8절).
namespace rocks::rig_tools_test {

namespace {

using Problem = ControlRigConversionProblem;

constexpr Guid ThirdRig{0x5249474f54484552ull, 8};

// 문서 둘과 그 배치를 아는 곳이다.
class TwoRigs final : public ControlRigFunctionSource {
public:
    explicit TwoRigs(GraphScene& first, GraphScene* second = nullptr) noexcept
        : first_(first), second_(second) {
        RecordCalls(first, OtherRig, this);
        first.Canonicalize();
        if (second != nullptr) {
            RecordCalls(*second, ThirdRig, this);
            second->Canonicalize();
        }
    }

    const nodegraph::GraphDocument* Find(Guid rig) const noexcept override {
        return rig == OtherRig                         ? &first_.document
               : rig == ThirdRig && second_ != nullptr ? &second_->document
                                                       : nullptr;
    }

    const nodegraph::GraphDocumentLayout* FindLayout(Guid rig) const noexcept override {
        return rig == OtherRig ? layout : nullptr;
    }

    const nodegraph::GraphDocumentLayout* layout = nullptr;

private:
    GraphScene& first_;
    GraphScene* second_;
};

// graph의 경계의 이름을 차례대로 쉼표로 이은 것이다.
String Boundaries(const GraphScene& scene, Guid graph, bool isInput) noexcept {
    String names(scene.env.allocator);
    const nodegraph::Graph& found = GraphOf(scene, graph);
    for (const nodegraph::GraphBoundaryPin& pin : isInput ? found.inputs : found.outputs) {
        auto name = scene.env.names.Acquire(pin.key);
        CHECK(name);
        CHECK(names.IsEmpty() || names.TryAppend(","));
        CHECK(names.TryAppend(name ? name.Value().View() : StringView()));
    }

    return names;
}

usize CountType(const GraphScene& scene, Guid graph, StringView type) noexcept {
    usize count = 0;
    for (const nodegraph::GraphNode& node : GraphOf(scene, graph).nodes) {
        count += node.type == scene.env.N(type) ? 1 : 0;
    }

    return count;
}

// 받은 값을 Echo로 지나 두 배로 내는 함수다. 적지 않은 입력은 2다.
Guid AddDouble(GraphScene& scene, uint64 number) noexcept {
    FunctionGraph reach(scene, number);
    const double two = 2.0;
    reach.Input(1, RigValueType::Float, false, Span<const double>(&two, 1));
    reach.Output(11);
    const Guid echo = reach.Step("Test.Echo");
    reach.Connect(reach.entry, PinKey(1), echo, "Value");
    const Guid add = reach.Add("Test.Add");
    reach.Connect(echo, "Result", add, "A");
    reach.Connect(echo, "Result", add, "B");
    reach.Return(11, add, "Result");
    reach.Store();
    return echo;
}

} // namespace

// 하는 일이 그대로다. 함수는 남고 안의 노드는 새 id를 받는다. 되돌리면 앞의 문서다.
TEST(ControlRigToCollapsed_KeepsTheResult) {
    ToolsEnv env;
    REQUIRE(env.ready);
    enum class Source : uint8 {
        Written,
        Connected,
        Preset
    };

    for (const Source source : {Source::Written, Source::Connected, Source::Preset}) {
        CompileScene scene(env);
        const Guid echo = AddDouble(scene, 1);
        const Guid call = scene.Call(1);
        if (source == Source::Written) {
            scene.SetNumber(call, PinKey(1), 4.0);
        } else if (source == Source::Connected) {
            const Guid add = scene.Add("Test.Add");
            scene.SetNumber(add, "A", 4.0);
            scene.Connect(add, "Result", call, PinKey(1));
        }

        const double expected = source == Source::Preset ? 4.0 : 8.0;
        scene.Log(call, PinKey(11));
        REQUIRE(scene.Start() && scene.Logs(expected));
        Conversion conversion(scene);
        const Array<uint8> before = conversion.edit.Bytes();
        REQUIRE(conversion.edit.ready && conversion.ToCollapsed(MainGraphId, call));
        const Guid made = conversion.result.graph;
        CHECK(GraphOf(scene, made).ownerNode == conversion.result.node);
        CHECK(Boundaries(scene, made, true).View() == "Execute,Amount");
        CHECK(Boundaries(scene, made, false).View() == "Then,Amount_1");
        CHECK(scene.document.graphs.Size() == 3 && CountType(scene, made, "Test.Echo") == 1);
        CHECK(NodeOf(scene, echo).type == env.N("Test.Echo"));
        CHECK(GraphOf(scene, FunctionId(1)).nodes.Size() == 4);
        // 이은 핀에는 값을 적지 않는다.
        CHECK(HasValue(conversion.edit, conversion.result.node, "Amount") ==
              (source != Source::Connected));
        CHECK(scene.Start() && scene.Logs(expected));
        CHECK(conversion.edit.Undo());
        CHECK(EditScene::IsSame(conversion.edit.Bytes(), before));
        CHECK(scene.Start() && scene.Logs(expected));
    }
}

// Pure 함수에는 실행 핀이 없다. 이어지지 않은 출력은 함수에 적은 값이거나 핀의 기본값이다.
TEST(ControlRigToCollapsed_PureFunctions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph reach(scene, 1, true);
    const double numbers[] = {4.0, 5.0};
    reach.Input(1);
    reach.Input(2, RigValueType::Float, true, numbers);
    reach.Output(11);
    reach.Output(12);
    reach.Output(13, RigValueType::Float, false, Span<const double>(numbers, 1));
    reach.Output(14, RigValueType::Float, true);
    reach.Output(15, RigValueType::Float, true, numbers);
    reach.Connect(reach.entry, PinKey(1), reach.exit, PinKey(11));
    reach.SetNumber(reach.exit, PinKey(12), 9.0);
    reach.Connect(reach.entry, PinKey(2), reach.exit, PinKey(14));
    reach.Store();
    const Guid call = scene.AddCall(1);
    scene.SetNumber(call, PinKey(1), 3.0);
    scene.Connect(call, PinKey(14), scene.Set("log", RigValueType::Float, true), "Value");
    scene.Log(call, PinKey(11));
    scene.Log(call, PinKey(12));
    scene.Log(call, PinKey(13));
    REQUIRE(scene.Start() && scene.Logs(4.0, 5.0, 3.0, 9.0, 4.0));
    Conversion conversion(scene);
    REQUIRE(conversion.ToCollapsed(MainGraphId, call));
    CHECK(!HasPin(conversion.edit, MainGraphId, conversion.result.node, "Execute"));
    CHECK(Boundaries(scene, conversion.result.graph, true).View() == "Amount,Amount_1");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(4.0, 5.0, 3.0, 9.0, 4.0));
}

// 이어지지 않은 배열 출력은 함수에 적은 기본값이다.
TEST(ControlRigToCollapsed_KeepsArrayDefaults) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph reach(scene, 1, true);
    const double numbers[] = {4.0, 5.0};
    reach.Output(11, RigValueType::Float, true, numbers);
    reach.Store();
    const Guid call = scene.AddCall(1);
    scene.Connect(call, PinKey(11), scene.Set("log", RigValueType::Float, true), "Value");
    REQUIRE(scene.Start() && scene.Logs(4.0, 5.0));
    Conversion conversion(scene);
    REQUIRE(conversion.ToCollapsed(MainGraphId, call));
    CHECK(scene.Start() && scene.Logs(4.0, 5.0));
}

// 성분에 이은 것은 Constant 노드를 거친다. 잇지 않은 성분은 적은 값이다.
TEST(ControlRigToCollapsed_ConnectedParts) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const double preset[] = {10.0, 20.0, 30.0};
    FunctionGraph reach(scene, 1, true);
    reach.Input(1, RigValueType::Vec3);
    reach.Output(11, RigValueType::Vec3, false, preset);
    reach.Output(12, RigValueType::Vec3);
    // 안에서 성분을 읽고 성분에 쓴다.
    reach.Connect(reach.entry, PinKey(1, 'Y'), reach.exit, PinKey(11, 'X'));
    reach.Connect(reach.entry, PinKey(1), reach.exit, PinKey(12));
    reach.Store();
    const Guid call = scene.AddCall(1);
    const double written[] = {1.0, 2.0, 3.0};
    scene.SetPin(call, PinKey(1), written);
    // 바깥에서도 그렇다.
    const Guid five = scene.Add("Test.Add");
    scene.SetNumber(five, "A", 5.0);
    scene.Connect(five, "Result", call, PinKey(1, 'Y'));
    scene.Log(call, PinKey(11, 'X'));
    scene.Log(call, PinKey(11, 'Z'));
    scene.Log(call, PinKey(12, 'X'));
    scene.Log(call, PinKey(12, 'Y'));
    REQUIRE(scene.Start() && scene.Logs(5.0, 30.0, 1.0, 5.0));
    Conversion conversion(scene);
    REQUIRE(conversion.ToCollapsed(MainGraphId, call));
    CHECK(CountType(scene, conversion.result.graph, ControlRigConstantNodeKey) == 2);
    CHECK(CountType(scene, MainGraphId, ControlRigConstantNodeKey) == 3);
    CHECK(scene.Start() && scene.Logs(5.0, 30.0, 1.0, 5.0));
}

// 전체를 잇고 성분도 이은 핀이다. 성분이 이긴다.
TEST(ControlRigToCollapsed_WholeAndPart) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const double place[] = {1.0, 2.0, 3.0};
    scene.AddVariable("place", RigValueType::Vec3, false, place);
    FunctionGraph reach(scene, 1, true);
    reach.Input(1, RigValueType::Vec3);
    reach.Input(2);
    reach.Output(11, RigValueType::Vec3);
    reach.Connect(reach.entry, PinKey(1), reach.exit, PinKey(11));
    reach.Connect(reach.entry, PinKey(2), reach.exit, PinKey(11, 'Z'));
    reach.Store();
    const Guid call = scene.AddCall(1);
    scene.SetNumber(call, PinKey(2), 8.0);
    scene.Connect(scene.Get("place", RigValueType::Vec3), "Value", call, PinKey(1));
    const Guid five = scene.Add("Test.Add");
    scene.SetNumber(five, "A", 5.0);
    scene.Connect(five, "Result", call, PinKey(1, 'Y'));
    scene.Log(call, PinKey(11, 'X'));
    scene.Log(call, PinKey(11, 'Y'));
    scene.Log(call, PinKey(11, 'Z'));
    REQUIRE(scene.Start() && scene.Logs(1.0, 5.0, 8.0));
    Conversion conversion(scene);
    REQUIRE(conversion.ToCollapsed(MainGraphId, call));
    CHECK(scene.Start() && scene.Logs(1.0, 5.0, 8.0));
}

// Function Output에 닿지 않고 끝나는 함수 뒤에도 실행이 이어진다.
TEST(ControlRigToCollapsed_LinesWithoutAnOutput) {
    ToolsEnv env;
    REQUIRE(env.ready);
    enum class Shape : uint8 {
        // Function Output이 없다.
        NoOutput,
        // 갈라진 곳에서 Function Output에 닿는다.
        InsideBranch,
        Empty
    };

    for (const Shape shape : {Shape::NoOutput, Shape::InsideBranch, Shape::Empty}) {
        CompileScene scene(env);
        FunctionGraph reach(scene, 1);
        reach.hasExit = shape == Shape::InsideBranch;
        if (shape != Shape::Empty) {
            reach.SetNumber(reach.LogNode(), "Value", 1.0);
        }

        if (shape == Shape::InsideBranch) {
            reach.Output(11);
            (void)reach.Join(reach.Add(ControlRigBranchNodeKey), "True");
            reach.Return();
        }

        reach.Store();
        const Guid call = scene.Call(1);
        scene.Log(2.0);
        const usize warnings =
            scene.Compile() == ErrorCode::None ? scene.diagnostics.items.Size() : 0;
        const auto runs = [&]() noexcept {
            return shape == Shape::Empty ? scene.Logs(2.0) : scene.Logs(1.0, 2.0);
        };
        REQUIRE(scene.Start(warnings) && runs());
        Conversion conversion(scene);
        REQUIRE(conversion.ToCollapsed(MainGraphId, call));
        CHECK(Boundaries(scene, conversion.result.graph, false).View() == "Then");
        REQUIRE(scene.Compile() == ErrorCode::None);
        CHECK(scene.Start(scene.diagnostics.items.Size()) && runs());
    }
}

// 함수 안의 접힌 그래프도 복사한다. 자리와 제목과 주석도 옮긴다.
TEST(ControlRigToCollapsed_NestedGraphsAndLayout) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph reach(scene, 1);
    reach.name = "Lift";
    reach.Input(1);
    reach.Output(11);
    Inner nested(scene, 1);
    nested.Input("Run", "Execution");
    nested.Input("Height", "Float");
    nested.Output("Done", "Execution");
    nested.Output("Up", "Float");
    const Guid echo = nested.Add("Test.Echo");
    nested.Connect(nested.entry, "Run", echo, "Execute");
    nested.Connect(echo, "Then", nested.exit, "Done");
    nested.Connect(nested.entry, "Height", echo, "Value");
    nested.Connect(echo, "Result", nested.exit, "Up");
    const Guid nestedGraph = nested.graph.id;
    const Guid owner = nested.Close(reach.graph);
    reach.Connect(reach.entry, "Then", owner, "Run");
    reach.Connect(reach.entry, PinKey(1), owner, "Height");
    reach.From(owner, "Done");
    reach.Return(11, owner, "Up");
    const Guid entry = reach.entry;
    reach.Store();
    Store(scene, nested);
    const Guid call = scene.Call(1);
    scene.SetNumber(call, PinKey(1), 6.0);
    scene.Log(call, PinKey(11));
    REQUIRE(scene.Start() && scene.Logs(6.0));
    Conversion conversion(scene);
    nodegraph::GraphCommandList place(env.allocator);
    nodegraph::NodeLayout at(env.allocator);
    at.position = Vec2(300.0f, 40.0f);
    CHECK(place.SetLayout(MainGraphId, call, at));
    at.position = Vec2(-90.0f, 10.0f);
    CHECK(place.SetLayout(FunctionId(1), entry, at));
    at.position = Vec2(120.0f, 70.0f);
    CHECK(place.SetLayout(nestedGraph, echo, at));
    CHECK(place.RenameGraph(nestedGraph, "Inside"));
    nodegraph::CommentBox comment(env.allocator);
    comment.id = Guid{1, 77};
    CHECK(comment.text.TryAssign("Lift the hand"));
    CHECK(place.AddComment(nestedGraph, comment));
    comment.id = Guid{1, 78};
    CHECK(place.AddComment(FunctionId(1), comment));
    REQUIRE(conversion.edit.Execute(place));
    REQUIRE(conversion.ToCollapsed(MainGraphId, call));
    CHECK(scene.document.graphs.Size() == 5);
    CHECK(scene.Start() && scene.Logs(6.0));
    uint32 placed = 0;
    uint32 titled = 0;
    for (const nodegraph::GraphLayout& graph : conversion.edit.layout.graphs) {
        const bool isCopy = graph.graph != FunctionId(1) && graph.graph != nestedGraph;
        const bool isRoot = graph.graph == conversion.result.graph;
        for (const nodegraph::NodeLayout& node : graph.nodes) {
            const float x = node.position.x;
            placed += (node.node == conversion.result.node && x == 300.0f) ||
                              (isRoot && x == -90.0f) || (isCopy && !isRoot && x == 120.0f)
                          ? 1
                          : 0;
        }

        titled += isCopy && graph.comments.Size() == 1 &&
                          graph.title.View() == (isRoot ? StringView("Lift") : StringView("Inside"))
                      ? 1
                      : 0;
    }

    CHECK(placed == 3 && titled == 2);
}

// 다른 rig의 함수다. 변수는 이은 이름이 되고, 안에서 부르던 함수는 그대로 부른다.
TEST(ControlRigToCollapsed_FunctionsOfAnotherRig) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene third(env);
    FunctionGraph distant(third, 3);
    distant.SetNumber(distant.Set("c"), "Value", 7.0);
    distant.Store();
    GraphScene library(env);
    FunctionGraph sibling(library, 2);
    sibling.SetNumber(sibling.Set("speed"), "Value", 5.0);
    sibling.Store();
    FunctionGraph reach(library, 1);
    reach.Output(11);
    reach.Join(reach.Call(2));
    reach.Join(reach.Call(2, OtherRig));
    const Guid read = reach.Get("speed");
    reach.Log(read, "Value");
    const VariableLink toThird{"c", "speed"};
    reach.Join(reach.Call(3, ThirdRig, Span<const VariableLink>(&toThird, 1)));
    const VariableLink toMain[] = {{"fast", "speed"}, {"unused", ""}};
    reach.Join(reach.Call(5, RigAssetId, toMain));
    reach.Return(11, read, "Value");
    const Guid entry = reach.entry;
    reach.Store();
    TwoRigs functions(library, &third);
    nodegraph::GraphDocumentLayout layout(env.allocator);
    nodegraph::GraphLayout graphLayout(env.allocator);
    graphLayout.graph = FunctionId(1);
    nodegraph::NodeLayout at(env.allocator);
    at.node = entry;
    at.position = Vec2(-90.0f, 10.0f);
    CHECK(graphLayout.nodes.TryPushBack(Move(at)));
    CHECK(layout.graphs.TryPushBack(Move(graphLayout)));
    functions.layout = &layout;

    CompileScene scene(env);
    scene.functions = &functions;
    scene.AddVariable("fast", RigValueType::Float);
    FunctionGraph own(scene, 5);
    const Guid add = own.Add("Test.Add");
    own.Connect(own.Get("fast"), "Value", add, "A");
    own.SetNumber(add, "B", 1.0);
    own.Connect(add, "Result", own.Set("fast"), "Value");
    own.Store();
    const VariableLink links[] = {{"speed", "fast"}, {"log", "log"}};
    const Guid call = scene.Call(1, OtherRig, links);
    scene.Log(call, PinKey(11));
    REQUIRE(scene.Start() && scene.Logs(5.0, 8.0));
    Conversion conversion(scene);
    REQUIRE(conversion.ToCollapsed(MainGraphId, call));
    CHECK(scene.document.graphs.Size() == 3);
    CHECK(CountType(scene, conversion.result.graph, ControlRigCallFunctionNodeKey) == 4);
    bool isPlaced = false;
    for (const nodegraph::GraphLayout& graph : conversion.edit.layout.graphs) {
        for (const nodegraph::NodeLayout& node : graph.nodes) {
            isPlaced = isPlaced || node.position.x == -90.0f;
        }
    }

    CHECK(isPlaced);
    CHECK(scene.Start() && scene.Logs(5.0, 8.0));
}

// 다른 rig의 함수를 펼 수 없는 까닭은 그 rig의 자리를 알린다.
TEST(ControlRigToCollapsed_RefusesTheLinks) {
    ToolsEnv env;
    REQUIRE(env.ready);
    enum class Shape : uint8 {
        Variable,
        Nested,
        Otherwise,
        Local
    };

    for (const Shape shape : {Shape::Variable, Shape::Nested, Shape::Otherwise, Shape::Local}) {
        GraphScene library(env);
        FunctionGraph reach(library, 1);
        reach.Local("held", RigValueType::Float);
        Guid at;
        Problem problem = Problem::VariableNotLinked;
        if (shape == Shape::Variable) {
            at = reach.Get("lost");
        } else if (shape == Shape::Local) {
            at = reach.GetLocal("held");
            problem = Problem::UsesLocalVariable;
        } else {
            const bool isNested = shape == Shape::Nested;
            const VariableLink link{"fast", isNested ? StringView("lost") : StringView("speed")};
            at = reach.Join(reach.Call(5, RigAssetId, Span<const VariableLink>(&link, 1)));
            problem = isNested ? problem : Problem::VariableLinkedOtherwise;
        }

        reach.Return();
        reach.Store();
        const TwoRigs functions(library);
        CompileScene scene(env);
        scene.functions = &functions;
        const VariableLink links[] = {{"speed", "slow"}, {"lost", ""}};
        const Guid call = scene.Call(1, OtherRig, links);
        (void)scene.Compile();
        Conversion conversion(scene);
        REQUIRE(conversion.edit.ready);
        CHECK(conversion.RefusesCall(MainGraphId, call, problem, at, {}, OtherRig));
    }
}

TEST(ControlRigToCollapsed_RefusesTheFunction) {
    ToolsEnv env;
    REQUIRE(env.ready);
    enum class Shape : uint8 {
        Local,
        NestedLocal,
        CallsItself,
        InsideItself,
        Missing,
        OtherMissing,
        Conditional,
        EndsInside,
        UnknownEnum,
        OrphanInside,
        OrphanValue,
        OrphanEdge
    };

    for (const Shape shape :
         {Shape::Local, Shape::NestedLocal, Shape::CallsItself, Shape::InsideItself, Shape::Missing,
          Shape::OtherMissing, Shape::Conditional, Shape::EndsInside, Shape::UnknownEnum,
          Shape::OrphanInside, Shape::OrphanValue, Shape::OrphanEdge}) {
        CompileScene scene(env);
        FunctionGraph reach(scene, 1);
        reach.Local("held", RigValueType::Float);
        reach.Output(11);
        Inner nested(scene, 1);
        nested.Input("Run", "Execution");
        Guid at;
        StringView pin;
        Problem problem = Problem::UsesLocalVariable;
        const auto orphan = [&]() noexcept {
            nodegraph::RetainedPin gone(env.allocator);
            gone.key = env.N("Gone");
            const double value = 1.0;
            const Array<uint8> record = reach.Value(Span<const double>(&value, 1), {});
            CHECK(gone.value.bytes.TryAppend(record.View()));
            return gone;
        };
        bool hasNested = false;
        if (shape == Shape::Local) {
            at = reach.GetLocal("held");
        } else if (shape == Shape::NestedLocal) {
            at = scene.AddTo(nested.graph, ControlRigGetVariableNodeKey,
                             reach.VariableNode("held", RigValueType::Float, false, true));
            hasNested = true;
        } else if (shape == Shape::CallsItself || shape == Shape::InsideItself) {
            at = reach.Join(reach.Call(1));
            problem = Problem::FunctionCallsItself;
        } else if (shape == Shape::Conditional) {
            (void)reach.Join(reach.Add(ControlRigBranchNodeKey), "True");
            at = reach.exit;
            problem = Problem::OutputIsConditional;
        } else if (shape == Shape::EndsInside) {
            // 접은 그래프 안에서 끝난다.
            at = nested.Add("Test.Echo");
            nested.Connect(nested.entry, "Run", at, "Execute");
            pin = "Then";
            hasNested = true;
            reach.hasExit = false;
            problem = Problem::ExecutionEndsInside;
        } else if (shape == Shape::OrphanInside) {
            CHECK(GraphScene::NodeIn(reach.graph, reach.entry).retainedPins.TryPushBack(orphan()));
            at = reach.entry;
            pin = "Gone";
            problem = Problem::HasOrphanedPin;
        } else if (shape == Shape::UnknownEnum) {
            reach.Input(2, RigValueType::Enum);
            at = reach.entry;
            problem = Problem::TypeUnknown;
        }

        const Guid owner = nested.Close(reach.graph);
        if (hasNested) {
            reach.Connect(reach.entry, "Then", owner, "Run");
        } else {
            reach.Return();
        }

        reach.Store();
        Store(scene, nested);
        const bool isMissing = shape == Shape::Missing || shape == Shape::OtherMissing;
        Guid call = scene.Call(isMissing ? 9 : 1, shape == Shape::OtherMissing ? OtherRig : Guid{});
        const Guid after = scene.Log(3.0);
        if (isMissing) {
            at = call;
            problem = Problem::FunctionMissing;
        } else if (shape == Shape::Conditional) {
            scene.Connect(call, PinKey(11), after, "Value");
        } else if (shape == Shape::OrphanValue) {
            CHECK(GraphScene::NodeIn(scene.Main(), call).retainedPins.TryPushBack(orphan()));
            at = call;
            pin = "Gone";
            problem = Problem::HasOrphanedPin;
        }

        (void)scene.Compile();
        if (shape == Shape::OrphanEdge) {
            // 부르는 노드에 적힌 핀이 함수보다 옛것이다.
            scene.Connect(call, PinKey(11), after, "Value");
            for (nodegraph::Graph& graph : scene.document.graphs) {
                if (graph.id == FunctionId(1)) {
                    GraphScene::NodeIn(graph, reach.exit).properties.bytes =
                        env.Properties<ControlRigFunctionOutputProperties>([](auto&) noexcept {});
                }
            }

            at = call;
            problem = Problem::HasOrphanedPin;
        }

        Conversion conversion(scene);
        REQUIRE(conversion.edit.ready);
        const PinKey output(11);
        const PinKey unknown(2);
        pin = shape == Shape::OrphanEdge    ? StringView(output)
              : shape == Shape::UnknownEnum ? StringView(unknown)
                                            : pin;
        Guid graph = MainGraphId;
        if (shape == Shape::InsideItself) {
            // 자기 안의 부르는 노드를 편다. 함수의 내용을 볼 때 먼저 걸린다.
            graph = FunctionId(1);
            call = at;
        }

        const bool isRefused = conversion.RefusesCall(graph, call, problem, at, pin);
        if (!isRefused) {
            printf("  shape %u\n", static_cast<uint32>(shape));
        }

        CHECK(isRefused);
    }
}

// 부르는 노드가 아니면 오류다.
TEST(ControlRigToCollapsed_NeedsACall) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    (void)AddDouble(scene, 1);
    const Guid call = scene.Call(1);
    const Guid log = scene.Log(1.0);
    REQUIRE(scene.Start());
    EditScene edit(scene);
    nodegraph::GraphCommandList commands(env.allocator);
    const auto build = [&](Guid graph, Guid node) noexcept {
        return BuildFunctionToCollapsedCommands(edit.mutator.View(), nullptr, env.Catalog(),
                                                RigAssetId, nullptr, graph, node, edit.ids,
                                                commands)
            .Error();
    };
    CHECK(build(MainGraphId, log) == ErrorCode::NotFound);
    CHECK(build(FunctionId(1), call) == ErrorCode::NotFound);
    CHECK(build(FunctionId(8), call) == ErrorCode::NotFound);
    CHECK(commands.Size() == 0);
    // 배치가 없어도 된다.
    CHECK(build(MainGraphId, call) == ErrorCode::None);
    CHECK(edit.Execute(commands));
}

TEST(ControlRigToCollapsed_AllocationFailures) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene library(env);
    FunctionGraph sibling(library, 2);
    sibling.Store();
    FunctionGraph reach(library, 1);
    reach.Input(1, RigValueType::Vec3);
    reach.Output(11, RigValueType::Vec3);
    reach.Join(reach.Call(2));
    reach.Connect(reach.entry, PinKey(1, 'X'), reach.exit, PinKey(11, 'Y'));
    (void)reach.Get("speed");
    reach.Return();
    reach.Store();
    const TwoRigs functions(library);
    CompileScene scene(env);
    scene.functions = &functions;
    scene.AddVariable("fast", RigValueType::Float);
    const VariableLink link{"speed", "fast"};
    const Guid call = scene.Call(1, OtherRig, Span<const VariableLink>(&link, 1));
    const Guid five = scene.Add("Test.Add");
    scene.Connect(five, "Result", call, PinKey(1, 'Y'));
    scene.Log(call, PinKey(11, 'Y'));
    REQUIRE(scene.Start());
    EditScene edit(scene);
    test::NFailAllocator failing(env.allocator);
    const auto build = [&](nodegraph::GraphCommandList& list) noexcept {
        nodegraph::SeededGraphIdSource ids(TestIdSeed, TestAssetId);
        return BuildFunctionToCollapsedCommands(edit.mutator.View(), &edit.layout, env.Catalog(),
                                                RigAssetId, &functions, MainGraphId, call, ids,
                                                list);
    };
    failing.DisableFailure();
    nodegraph::GraphCommandList commands(failing);
    REQUIRE(build(commands));
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 50);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        nodegraph::GraphCommandList list(failing);
        failing.FailOnAttempt(attempt);
        const auto made = build(list);
        failing.DisableFailure();
        CHECK(!made && made.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(edit.Execute(commands));
}

// 무작위 그래프의 부르는 노드를 모두 폈다가 함수로 되돌려도 결과가 규칙과 같다. 함수로 되돌리면
// 입력은 다시 부를 때 계산한다.
TEST(ControlRigConversion_RandomRoundTrips) {
    ToolsEnv env;
    REQUIRE(env.ready);
    uint32 converted = 0;
    uint32 refused = 0;
    for (uint32 seed = 1; seed <= 200; ++seed) {
        RandomGraph graph(env, seed, 8 + seed % 40, 0, 4);
        CompileScene& scene = graph.scene;
        REQUIRE(scene.Compile() == ErrorCode::None);
        struct Call {
            Guid graph;
            Guid node;
        };

        Array<Call> calls(env.allocator);
        for (const nodegraph::Graph& each : scene.document.graphs) {
            for (const nodegraph::GraphNode& node : each.nodes) {
                if (node.type == env.N(ControlRigCallFunctionNodeKey)) {
                    CHECK(calls.TryPushBack(Call{each.id, node.id}));
                }
            }
        }

        Conversion conversion(scene);
        REQUIRE(conversion.edit.ready);
        for (const Call& call : calls) {
            conversion.commands.Clear();
            REQUIRE(conversion.Take(BuildFunctionToCollapsedCommands(
                conversion.edit.mutator.View(), &conversion.edit.layout, env.Catalog(), RigAssetId,
                nullptr, call.graph, call.node, conversion.edit.ids, conversion.commands)));
            const Problem problem = conversion.result.problem;
            if (problem != Problem::None) {
                CHECK(problem == Problem::UsesLocalVariable ||
                      problem == Problem::OutputIsConditional ||
                      problem == Problem::ExecutionEndsInside);
                ++refused;
                continue;
            }

            REQUIRE(conversion.edit.Execute(conversion.commands));
            const bool isBack = conversion.ToFunction(call.graph, conversion.result.node);
            if (!isBack) {
                printf("  seed %u\n", seed);
            }

            REQUIRE(isBack);
            ++converted;
        }

        const ErrorCode compiled = scene.Compile();
        if (compiled != ErrorCode::None) {
            scene.PrintDiagnostics();
        }

        REQUIRE(compiled == ErrorCode::None);
        REQUIRE(scene.Start(scene.diagnostics.items.Size()));
        graph.Evaluate();
        const uint32 failures = scene.Run().failureCount;
        const Span<const double> found = scene.Variable("log").Values<double>();
        // 읽지 않는 출력은 경계를 만들지 않으므로 덜 계산할 수 있다.
        bool isSame = failures <= graph.probes && found.Size() == graph.log.Size();
        for (usize index = 0; isSame && index < found.Size(); ++index) {
            isSame = found[index] == graph.log[index];
        }

        if (!isSame) {
            printf("  seed %u: %u failures, expected %u\n", seed, failures, graph.probes);
        }

        CHECK(isSame);
    }

    printf("  %u converted, %u refused\n", converted, refused);
    CHECK(converted > 200 && refused > 20);
}

} // namespace rocks::rig_tools_test
