#include "ExchangeRigGraphTestSupport.h"

#include <Base/InitializerList.h>

// 교환 Control Rig의 옮기지 못하는 함수를 보는 시험이다(Docs/Design/UnrealExchange 27.11절): 없는
// 함수와 핀, 옮기지 못한 노드가 든 함수, Rocks에 없는 타입의 핀, 깨진 문서.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_function_failure_tests_file {

namespace {

using Problem = ExchangeRigNodeProblem;

constexpr StringView UnknownType = "/Script/Other.RigUnit_Unknown";

void WriteEmpty(RigGraphText& text, StringView name) noexcept {
    text.Entry("Out ExecuteContext exec; Out Value double");
    text.LogValue("9");
    text.Return("In ExecuteContext exec; In Result double 1");
    text.EndFunction(name);
}

} // namespace

TEST(UnrealExchangeRigFunctionFailure_FindsWrongCalls) {
    const struct {
        StringView function;
        StringView pins;
    } cases[] = {
        {"Nobody", "IO ExecuteContext exec; In Value double 1; Out Result double"},
        // 실행 핀이 없다.
        {"Shift", "In Value double 1; Out Result double"},
        // 핀의 이름, 타입, 방향이 다르다.
        {"Shift", "IO ExecuteContext exec; In Other double 1; Out Result double"},
        {"Shift", "IO ExecuteContext exec; In Value int32 1; Out Result double"},
        {"Shift", "IO ExecuteContext exec; In Value double[] [1]; Out Result double"},
        {"Shift", "IO ExecuteContext exec; In Value double 1; In Result double 1"},
    };
    for (const auto& item : cases) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Event();
        text.LogValue("1");
        text.Call("Call", item.function, item.pins);
        if (item.pins.Contains("Out Result")) {
            text.Log("Call.Result");
        }

        text.EndGraph();
        WriteEmpty(text, "Shift");
        REQUIRE(scene.Import());
        CHECK(scene.Lost("Call", Problem::MissingFunction));
        REQUIRE(scene.Load());
        CHECK(scene.Logs());
    }
}

// 부르지 않는 함수는 rig를 멈추지 않는다. 이벤트가 닿는 함수의 것은 센다.
TEST(UnrealExchangeRigFunctionFailure_StopsOnlyWhatIsCalled) {
    for (const bool isCalled : {false, true}) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Event();
        text.LogValue("1");
        if (isCalled) {
            text.Call("Call", "Outer", "IO ExecuteContext exec");
        }

        text.EndGraph();
        text.Entry("Out ExecuteContext exec");
        text.Call("Inner", "Inner", "IO ExecuteContext exec");
        text.EndFunction("Outer");
        text.Entry("Out ExecuteContext exec");
        text.Node("Strange", "Unit", UnknownType, "IO ExecuteContext exec; Out Value double");
        text.Join("Strange");
        text.Log("Strange.Value");
        text.Node("Loose", "Unit", UnknownType, "Out Value double");
        text.EndFunction("Inner");
        REQUIRE(scene.Import());
        CHECK(scene.Lost("Strange", Problem::NoMatch) && scene.Lost("Loose", Problem::NoMatch));
        CHECK(scene.DisabledCount() == (isCalled ? 1u : 0u));
        REQUIRE(scene.Load());
        CHECK(isCalled ? scene.Logs() : scene.Logs(1));
    }
}

// 핀의 타입이 Rocks에 없으면 그 핀을 뺀다. 그 핀을 읽는 노드만 옮기지 못한다.
TEST(UnrealExchangeRigFunctionFailure_LeavesOutPinsWithoutType) {
    for (const bool isRead : {false, true}) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Event();
        text.Call("Call", "Take", "IO ExecuteContext exec; In Mesh UObject; Out Result double");
        text.Log("Call.Result");
        text.EndGraph();
        text.Entry("Out ExecuteContext exec; Out Mesh UObject");
        if (isRead) {
            text.Dispatch("Same", "CoreEquals", "In A UObject; In B UObject; Out Result bool");
            text.Link("Entry.Mesh", "Same.A");
            text.Dispatch("Pick", "If",
                          "In Condition bool false; In True double 1; In False double 2; Out "
                          "Result double");
            text.Link("Same.Result", "Pick.Condition");
            text.Log("Pick.Result");
        }

        text.Return("In ExecuteContext exec; In Result double 6");
        text.EndFunction("Take");
        REQUIRE(scene.Import());
        CHECK(scene.attempt->Has("Mesh", ExchangeControlRigRow::Graphs));
        CHECK(scene.DisabledCount() == (isRead ? 1u : 0u));
        REQUIRE(scene.Load());
        CHECK(isRead ? scene.Logs() : scene.Logs(6));
    }
}

TEST(UnrealExchangeRigFunctionFailure_RejectsBrokenGraphs) {
    const StringView graphs[] = {
        // 이름이 없다.
        R"({"path": "F", "role": "Function", "nodes": [{"name": "Entry", "kind": "FunctionEntry", "type": "", "pins": []}], "links": []})",
        R"({"path": "F", "role": "Function", "function": {"name": ""}, "nodes": [{"name": "Entry", "kind": "FunctionEntry", "type": "", "pins": []}], "links": []})",
        // 시작이 없거나 둘이다.
        R"({"path": "F", "role": "Function", "function": {"name": "F"}, "nodes": [], "links": []})",
        R"({"path": "F", "role": "Function", "function": {"name": "F"}, "nodes": [{"name": "A", "kind": "FunctionEntry", "type": "", "pins": []}, {"name": "B", "kind": "FunctionEntry", "type": "", "pins": []}], "links": []})",
        // 핀의 목록이 배열이 아니다.
        R"({"path": "F", "role": "Function", "function": {"name": "F", "pins": 1}, "nodes": [{"name": "Entry", "kind": "FunctionEntry", "type": "", "pins": []}], "links": []})",
        // 이름이 같은 함수가 둘이다.
        R"({"path": "F", "role": "Function", "function": {"name": "F"}, "nodes": [{"name": "Entry", "kind": "FunctionEntry", "type": "", "pins": []}], "links": []},
           {"path": "G", "role": "Function", "function": {"name": "f"}, "nodes": [{"name": "Entry", "kind": "FunctionEntry", "type": "", "pins": []}], "links": []})",
        // 같은 그래프를 두 노드가 접었다.
        R"({"path": "E", "role": "Event", "nodes": [{"name": "A", "kind": "Collapse", "type": "", "graph": "C", "pins": []}, {"name": "B", "kind": "Collapse", "type": "", "graph": "C", "pins": []}], "links": []},
           {"path": "C", "role": "Collapse", "nodes": [], "links": []})",
        // 접은 노드의 핀이 안의 시작에 없다.
        R"({"path": "E", "role": "Event", "nodes": [{"name": "A", "kind": "Collapse", "type": "", "graph": "C", "pins": [{"name": "V", "direction": "Input", "type": "double", "typeObject": "", "isArray": false}]}], "links": []},
           {"path": "C", "role": "Collapse", "nodes": [], "links": []})",
        // 경로가 같은 그래프가 둘이다.
        R"({"path": "E", "role": "Event", "nodes": [], "links": []}, {"path": "E", "role": "Event", "nodes": [], "links": []})",
    };
    for (const StringView graph : graphs) {
        ControlRigImportScene scene;
        REQUIRE(scene.ready);
        StringBuilder<> list(scene.allocator);
        CHECK(list.TryAppendFormat("[{}]", graph));
        ControlRigAttempt attempt(scene, {.graphs = list.View()});
        CHECK(attempt.Rejected(ExchangeControlRigRow::Graphs));
    }
}

// 옛 에셋의 이벤트 그래프에는 함수의 시작과 끝이 남아 있을 수 있다.
TEST(UnrealExchangeRigFunctionFailure_LeavesOutBoundariesOfEvents) {
    for (const bool isReached : {false, true}) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Entry("Out ExecuteContext exec");
        text.LogValue("9");
        text.Event();
        text.LogValue("1");
        if (isReached) {
            text.Join("Return");
        }

        text.Node("Return", "FunctionReturn", "", "In ExecuteContext exec");
        text.Node("Second", "FunctionReturn", "", "In ExecuteContext exec");
        REQUIRE(scene.Import());
        CHECK(scene.Lost("Entry", Problem::NoMatch) && scene.Lost("Return", Problem::NoMatch) &&
              scene.DisabledCount() == (isReached ? 1u : 0u));
        REQUIRE(scene.Load());
        CHECK(isReached ? scene.Logs() : scene.Logs(1));
    }
}

// 자기를 담은 접은 그래프는 어느 이벤트에도 닿지 않는다.
TEST(UnrealExchangeRigFunctionFailure_IgnoresGraphsThatHoldThemselves) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.LogValue("1");
    text.EndGraph();
    text.Node("Self", "Collapse", "", "", R"("graph": "Ring", )");
    text.EndCollapse("Ring");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1));
}

} // namespace exchange_rig_function_failure_tests_file
