#include "ControlRigCollapsedGraph.h"
#include "ControlRigEditScene.h"

#include <Base/InitializerList.h>
#include <NodeGraph/GraphFold.h>

// 접은 노드와 접힌 그래프의 출력에 적은 값을 시험한다(Docs/Design/ControlRig 16.6절).
namespace rocks::rig_tools_test {

// 값은 바로 이은 핀, 핀의 성분, 재경유 너머, 여러 핀에 모두 닿는다. 적지 않으면 안의 핀의 값이다.
TEST(ControlRigCollapsed_ValuesReachEveryKindOfPin) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool isWritten : {true, false}) {
        CompileScene scene(env);
        scene.AddBone("hand");
        Inner inner(scene, 1);
        inner.Input("Run", "Execution");
        inner.Input("Amount", "Float");
        inner.Output("Done", "Execution");
        inner.Output("Sum", "Float");
        const Guid echo = inner.Add("Test.Echo");
        const Guid place = inner.Add("Test.Place");
        const Guid reroute = inner.Add(nodegraph::RerouteNodeTypeName);
        const Guid add = inner.Add("Test.Add");
        inner.Connect(inner.entry, "Run", echo, "Execute");
        inner.Connect(inner.entry, "Amount", echo, "Value");
        inner.Connect(echo, "Then", place, "Execute");
        inner.Connect(inner.entry, "Amount", place, "Place.Y");
        inner.Connect(place, "Then", inner.exit, "Done");
        inner.Connect(inner.entry, "Amount", reroute, "In");
        inner.Connect(reroute, "Out", add, "B");
        inner.Connect(echo, "Result", add, "A");
        inner.Connect(add, "Result", inner.exit, "Sum");
        const double preset = 2.0;
        scene.SetPinIn(inner.graph, echo, "Value", Span<const double>(&preset, 1));
        const double spot[] = {7.0, 8.0, 9.0};
        scene.SetPinIn(inner.graph, place, "Place", spot);
        const double bone = static_cast<double>(RigElementKind::Bone);
        const StringView hand = "hand";
        scene.SetPinIn(inner.graph, place, "Item", Span<const double>(&bone, 1),
                       Span<const StringView>(&hand, 1));

        const Guid owner = inner.Close(scene.Main());
        Store(scene, inner);
        scene.Connect(scene.lineNode, "Then", owner, "Run");
        if (isWritten) {
            scene.SetNumber(owner, "Amount", 5.0);
        }

        scene.From(owner, "Done");
        scene.Log(owner, "Sum");
        const Guid read = scene.ReadBone("hand");
        scene.Log(read, "Place.X");
        scene.Log(read, "Place.Y");
        REQUIRE(scene.Start());
        CHECK(isWritten ? scene.Logs(10.0, 7.0, 5.0) : scene.Logs(2.0, 7.0, 8.0));
        // 값의 노드는 프로그램에 들어가지 않는다.
        CHECK(scene.map.nodes.Size() == 7);
    }
}

// 안쪽에서 이어지지 않은 출력에 적은 값도, 두 번 접은 그래프를 지나는 값도 같다.
TEST(ControlRigCollapsed_ValuesOfOutputsAndNestedGraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    Inner outer(scene, 1);
    outer.Input("Amount", "Float");
    outer.Output("Sum", "Float");
    outer.Output("Fixed", "Float");
    outer.Output("Through", "Float");
    Inner inner(scene, 2);
    inner.Input("Left", "Float");
    inner.Input("Right", "Float");
    inner.Output("Sum", "Float");
    const Guid add = inner.Add("Test.Add");
    inner.Connect(inner.entry, "Left", add, "A");
    inner.Connect(inner.entry, "Right", add, "B");
    inner.Connect(add, "Result", inner.exit, "Sum");
    const Guid nested = inner.Close(outer.graph);
    const double three = 3.0;
    scene.SetPinIn(outer.graph, nested, "Right", Span<const double>(&three, 1));
    outer.Connect(outer.entry, "Amount", nested, "Left");
    outer.Connect(nested, "Sum", outer.exit, "Sum");
    outer.Connect(outer.entry, "Amount", outer.exit, "Through");
    const double fixed = 11.0;
    scene.SetPinIn(outer.graph, outer.exit, "Fixed", Span<const double>(&fixed, 1));
    const Guid owner = outer.Close(scene.Main());
    Store(scene, outer);
    Store(scene, inner);
    scene.SetNumber(owner, "Amount", 4.0);
    // 이은 입력에 남은 값은 쓰지 않는다.
    const Guid other = scene.Add("Test.Pass");
    scene.Connect(owner, "Fixed", other, "Value");
    scene.SetNumber(other, "Value", 90.0);
    scene.Log(owner, "Sum");
    scene.Log(owner, "Through");
    scene.Log(other, "Result");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(7.0, 4.0, 11.0));
}

// Any 핀의 타입은 적은 값의 타입도 정한다. Float에 이으면 어긋난다고 알린다.
TEST(ControlRigCollapsed_ValuesDecideTheTypeOfAnyPins) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    Inner inner(scene, 1);
    inner.Input("Spot", "Vec3");
    inner.Output("Result", "Float");
    const Guid pass = inner.Add("Test.Pass");
    inner.Connect(inner.entry, "Spot", pass, "Value");
    inner.Connect(pass, "Result", inner.exit, "Result");
    const Guid owner = inner.Close(scene.Main());
    Store(scene, inner);
    const double spot[] = {1.0, 2.0, 3.0};
    scene.SetPin(owner, "Spot", spot);
    const Guid log = scene.Log(owner, "Result");
    CHECK(scene.Compile() == ErrorCode::InvalidArgument);
    CHECK(scene.diagnostics.items.Size() == 2);
    CHECK(scene.Has(Code::AnyTypeConflict, pass, "Value"));
    CHECK(scene.Has(Code::AnyTypeConflict, log, "Value"));
}

// 경계를 건너는 Any 핀도 접힌다. 타입은 접은 그래프의 건너편이 정하고 결과는 그대로다.
TEST(ControlRigCollapsed_FoldsNodesWithAnyPins) {
    ToolsEnv env;
    REQUIRE(env.ready);
    // 더하기, 첫째, 둘째 가운데 first부터 count개를 접는다.
    const struct {
        usize first;
        usize count;
    } cases[] = {{0, 1}, {0, 2}, {1, 1}, {1, 2}, {2, 1}, {0, 3}};
    for (const auto& item : cases) {
        CompileScene scene(env);
        const Guid nodes[] = {scene.Add("Test.Add"), scene.Add("Test.Pass"),
                              scene.Add("Test.Pass")};
        scene.SetNumber(nodes[0], "A", 3.0);
        scene.SetNumber(nodes[0], "B", 4.0);
        scene.Connect(nodes[0], "Result", nodes[1], "Value");
        scene.Connect(nodes[1], "Result", nodes[2], "Value");
        scene.Log(nodes[2], "Result");
        EditScene edit(scene);
        REQUIRE(edit.ready);
        nodegraph::GraphCommandList list(env.allocator);
        REQUIRE(nodegraph::BuildCollapseCommands(edit.mutator.View(), &edit.layout, scene.Main().id,
                                                 Span<const Guid>(nodes + item.first, item.count),
                                                 edit.ids, list));
        CHECK(edit.Execute(list) && scene.document.graphs.Size() == 2);
        REQUIRE(scene.Start());
        CHECK(scene.Logs(7.0));
    }
}

// 배열도 되고, 받는 핀의 타입이 다르면 이은 것과 같은 규칙으로 바꾼다.
TEST(ControlRigCollapsed_ArraysAndConversions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    Inner inner(scene, 1);
    inner.Input("Whole", "Int");
    inner.Input("List", "Float[]");
    inner.Output("Sum", "Float");
    inner.Output("Items", "Float[]");
    const Guid add = inner.Add("Test.Add");
    const Guid list = inner.Add("Test.PassArray");
    inner.Connect(inner.entry, "Whole", add, "A");
    inner.Connect(add, "Result", inner.exit, "Sum");
    inner.Connect(inner.entry, "List", list, "Values");
    inner.Connect(list, "Results", inner.exit, "Items");
    const Guid owner = inner.Close(scene.Main());
    Store(scene, inner);
    scene.SetNumber(owner, "Whole", 6.0);
    const double numbers[] = {4.0, 5.0};
    scene.SetPin(owner, "List", numbers);
    scene.Connect(owner, "Items", scene.Set("log", RigValueType::Float, true), "Value");
    scene.Log(owner, "Sum");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(4.0, 5.0, 6.0));
}

// 틀린 값은 값을 적은 노드와 핀에 알린다. 안의 노드도, 만들어 넣은 노드도 아니다.
TEST(ControlRigCollapsed_InvalidValuesAreReportedWhereTheyAreWritten) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    Inner inner(scene, 1);
    inner.Input("Whole", "Int");
    inner.Output("Sum", "Float");
    const Guid add = inner.Add("Test.Add");
    inner.Connect(inner.entry, "Whole", add, "A");
    inner.Connect(inner.entry, "Whole", add, "B");
    inner.Connect(add, "Result", inner.exit, "Sum");
    const Guid owner = inner.Close(scene.Main());
    Store(scene, inner);
    scene.SetNumber(owner, "Whole", 1.5);
    scene.Log(owner, "Sum");
    CHECK(scene.FailsWith(Code::InvalidPinValue, owner, "Whole"));
    CHECK(scene.diagnostics.items[0].graph == MainGraphId);
}

// 경계의 타입이 Any면 값의 타입을 모른다. 받는 핀에 바로 적고, 적을 수 없는 자리면 알린다.
TEST(ControlRigCollapsed_ValuesOfAnyBoundaries) {
    enum class Route : uint8 {
        Pin,
        Component,
        Reroute
    };

    ToolsEnv env;
    REQUIRE(env.ready);
    for (const Route route : {Route::Pin, Route::Component, Route::Reroute}) {
        CompileScene scene(env);
        Inner inner(scene, 1);
        inner.Input("Run", "Execution");
        inner.Input("Amount", "Any");
        inner.Output("Done", "Execution");
        const bool isPlace = route == Route::Component;
        const Guid step = inner.Add(isPlace ? "Test.Place" : "Test.Echo");
        const StringView target = isPlace ? "Place.X" : "Value";
        inner.Connect(inner.entry, "Run", step, "Execute");
        inner.Connect(step, "Then", inner.exit, "Done");
        if (route == Route::Reroute) {
            const Guid reroute = inner.Add(nodegraph::RerouteNodeTypeName);
            inner.Connect(inner.entry, "Amount", reroute, "In");
            inner.Connect(reroute, "Out", step, target);
        } else {
            inner.Connect(inner.entry, "Amount", step, target);
        }

        if (!isPlace) {
            inner.Output("Sum", "Float");
            inner.Connect(step, "Result", inner.exit, "Sum");
        }

        const Guid innerGraph = inner.graph.id;
        const Guid owner = inner.Close(scene.Main());
        Store(scene, inner);
        scene.Connect(scene.lineNode, "Then", owner, "Run");
        scene.SetNumber(owner, "Amount", 5.0);
        scene.From(owner, "Done");
        const Guid log = scene.LogNode();
        if (route == Route::Pin) {
            scene.Connect(owner, "Sum", log, "Value");
            REQUIRE(scene.Start());
            CHECK(scene.Logs(5.0));
            continue;
        }

        CHECK(scene.FailsWith(Code::CollapsedInvalid, step, target));
        CHECK(scene.diagnostics.items[0].graph == innerGraph);
    }
}

// 접은 노드의 출력을 자기 입력에 이으면 순환이다. 안에 계산하는 노드가 있으면 그 노드에, 값이
// 지나가기만 하면 접은 노드에 난다.
TEST(ControlRigCollapsed_NodeThatFeedsItselfIsACycle) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool computes : {true, false}) {
        CompileScene scene(env);
        Inner inner(scene, 1);
        inner.Input("Amount", "Float");
        inner.Output("Sum", "Float");
        Guid add{};
        if (computes) {
            add = inner.Add("Test.Add");
            inner.Connect(inner.entry, "Amount", add, "A");
            inner.Connect(add, "Result", inner.exit, "Sum");
        } else {
            inner.Connect(inner.entry, "Amount", inner.exit, "Sum");
        }

        const Guid innerGraph = inner.graph.id;
        const Guid owner = inner.Close(scene.Main());
        Store(scene, inner);
        scene.Connect(owner, "Sum", owner, "Amount");
        scene.Log(owner, "Sum");
        CHECK(scene.FailsWith(Code::Cycle, computes ? add : owner));
        REQUIRE(scene.diagnostics.items.Size() == 1);
        CHECK((scene.diagnostics.items[0].graph == innerGraph) == computes);
    }
}

// 함수 안의 고리는 함수의 접은 노드에 한 번, 부르는 노드마다 한 번 난다.
TEST(ControlRigCollapsed_LoopInsideAFunctionIsACycle) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph function(scene, 1);
    Inner inner(scene, 1);
    inner.Input("Amount", "Float");
    inner.Output("Sum", "Float");
    inner.Connect(inner.entry, "Amount", inner.exit, "Sum");
    const Guid owner = inner.Close(function.graph);
    scene.ConnectIn(function.graph, owner, "Sum", owner, "Amount");
    function.Store();
    Store(scene, inner);
    const Guid first = scene.Call(1);
    const Guid second = scene.Call(1);
    CHECK(scene.Compile() == ErrorCode::InvalidArgument);
    CHECK(scene.Has(Code::Cycle, first) && scene.Has(Code::Cycle, second));
    CHECK(scene.Has(Code::Cycle, owner));
    CHECK(scene.diagnostics.items.Size() == 3);
}

} // namespace rocks::rig_tools_test
