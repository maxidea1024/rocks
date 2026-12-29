#include "ExchangeRigGraphTestSupport.h"

#include <Base/InitializerList.h>
#include <ControlRigTools/ControlRigFunctionInputProperties.generated.h>

// 교환 Control Rig가 자기 함수를 옮기는 시험이다(Docs/Design/UnrealExchange 27.11절): 실행 함수와
// 값 함수, 구조 핀, 지역 변수와 숨은 변수, 닿지 않는 끝, 되적는 핀, 묶은 바깥 변수.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_function_tests_file {

namespace {

using Problem = ExchangeRigNodeProblem;

constexpr StringView Add = "/Script/RigVM.RigVMFunction_MathDoubleAdd";
constexpr StringView AddPins = "In A double 0; In B double 0; Out Result double";
constexpr StringView Branch = "/Script/RigVM.RigVMFunction_ControlFlowBranch";
constexpr StringView BranchPins =
    "In ExecuteContext exec; In Condition bool false; Out True exec; Out False exec; Out "
    "Completed exec";

// from + number를 셈하는 값 노드다. 출력은 Result다.
void AddNumber(RigGraphText& text, StringView name, StringView from, StringView number) noexcept {
    StringBuilder<> pins(text.allocator);
    StringBuilder<> place(text.allocator);
    CHECK(pins.TryAppendFormat("In A double 0; In B double {}; Out Result double", number) &&
          place.TryAppendFormat("{}.A", name));
    text.Node(name, "Unit", Add, pins.View());
    text.Link(from, place.View());
}

// 값 하나를 받아 1을 더해 내는 실행 함수 Shift다.
void WriteShift(RigGraphText& text) noexcept {
    text.Entry("Out ExecuteContext exec; Out Value double");
    text.Log("Entry.Value");
    AddNumber(text, "Next", "Entry.Value", "1");
    text.Return("In ExecuteContext exec; In Result double 0");
    text.Link("Next.Result", "Return.Result");
    text.EndFunction("Shift", "IO ExecuteContext exec; In Value double 40; Out Result double");
}

constexpr StringView ShiftPins = "IO ExecuteContext exec; In Value double 5; Out Result double";

} // namespace

TEST(UnrealExchangeRigFunction_RunsInTheLine) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Call("First", "Shift", ShiftPins);
    // 이름의 대소문자는 가리지 않는다.
    text.Call("Second", "shift", ShiftPins);
    text.Link("First.Result", "Second.Value");
    text.Log("Second.Result");
    text.EndGraph();
    WriteShift(text);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5, 6, 7) && scene.Logs(5, 6, 7));
    CHECK(scene.Rig().document.graphs.Size() == 2 && scene.Count("Rig.CallFunction") == 2 &&
          scene.GraphOf("Shift") != nullptr);
}

// 부르는 노드에 값이 없으면 라이브러리에 적힌 기본값이다.
TEST(UnrealExchangeRigFunction_UsesTheDefaultsOfTheLibrary) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Call("Shift", "Shift", "IO ExecuteContext exec; In Value double; Out Result double");
    text.Log("Shift.Result");
    text.EndGraph();
    WriteShift(text);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(40, 41));
}

TEST(UnrealExchangeRigFunction_ComputesValues) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    constexpr StringView Pins = "In A double 3; In B double 4; Out Sum double";
    text.Event();
    text.Call("Sum", "Sum", Pins);
    text.Call("Again", "Sum", Pins);
    text.Link("Sum.Sum", "Again.A");
    text.Log("Again.Sum");
    text.EndGraph();
    text.Entry("Out A double; Out B double");
    text.Node("Add", "Unit", Add, AddPins);
    text.Link("Entry.A", "Add.A");
    // 시작 노드의 핀을 변수로 읽기도 한다.
    text.Get("GetB", "B", "double", "Argument");
    text.Link("GetB.Value", "Add.B");
    text.Return("In Sum double 0");
    text.Link("Add.Result", "Return.Sum");
    text.EndFunction("Sum", Pins);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(11) && scene.Count("Rig.CallFunction") == 2);
}

// 구조는 칸마다 핀이 된다. 칸 하나에만 이을 수 있다.
TEST(UnrealExchangeRigFunction_SplitsStructs) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    constexpr StringView Pins =
        R"(IO ExecuteContext exec; In Item FItem {"Weight":2.5,"Count":4}; In Place FVector {"X":1,"Y":2,"Z":3}; Out Result FItem; Out Where FVector)";
    text.Variable("Speed", "double", "9");
    text.Event();
    text.Get("Speed", "Speed", "double");
    text.Call("Pass", "Pass", Pins);
    text.Link("Speed.Value", "Pass.Place.Y");
    text.Log("Pass.Result.Weight");
    text.Log("Pass.Where.Y");
    text.Log("Pass.Where.Z");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; Out Item FItem; Out Place FVector");
    text.Return(
        R"(In ExecuteContext exec; In Result FItem {"Weight":0,"Count":0}; In Where FVector {"X":0,"Y":0,"Z":7})");
    text.Link("Entry.Item", "Return.Result");
    text.Link("Entry.Place.Y", "Return.Where.Y");
    text.EndFunction("Pass", Pins);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2.5, 9, 7));
}

// 지역 변수는 이름이 같은 rig의 변수를 가리고, 부를 때마다 처음 값이다.
TEST(UnrealExchangeRigFunction_KeepsLocalVariables) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Total", "double", "100");
    text.Event();
    text.Call("First", "Count", "IO ExecuteContext exec");
    text.Call("Second", "Count", "IO ExecuteContext exec");
    text.Get("Total", "Total", "double");
    text.Log("Total.Value");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec");
    text.Get("Total", "Total", "double", "Local");
    AddNumber(text, "Next", "Total.Value", "1");
    text.Set("Keep", "Total", "double", "0", "Local");
    text.Link("Next.Result", "Keep.Value");
    text.Log("Total.Value");
    text.Local("Total", "double", "5");
    text.Local("Item", "FItem", R"({"Weight":1.5,"Count":2})");
    text.Get("Item", "Item", "FItem", "Local");
    text.Log("Item.Value.Weight");
    text.Return("In ExecuteContext exec");
    text.EndFunction("Count");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(6, 1.5, 6, 1.5, 100) && scene.Logs(6, 1.5, 6, 1.5, 100));
}

// 돌지 않을 수 있는 노드의 출력을 담는 변수는 함수의 지역 변수다.
TEST(UnrealExchangeRigFunction_HidesVariablesInTheFunction) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Call("Yes", "Maybe", "IO ExecuteContext exec; In Condition bool true");
    text.Call("No", "Maybe", "IO ExecuteContext exec; In Condition bool false");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; Out Condition bool");
    text.Node("Branch", "Unit", Branch, BranchPins);
    text.Join("Branch");
    text.Link("Entry.Condition", "Branch.Condition");
    text.From("Branch.True");
    text.Dispatch("Add", "ArrayAdd",
                  "IO ExecuteContext exec; IO Array double[] [1,2,3]; In Element double 5; Out "
                  "Index int32");
    text.Join("Add");
    text.From("Branch.Completed");
    text.Dispatch("Pick", "ArrayGetAtIndex",
                  "In Array double[] [10,11,12,13,14]; In Index int32 0; Out Element double");
    text.Link("Add.Index", "Pick.Index");
    text.Log("Pick.Element");
    text.EndFunction("Maybe");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(13, 10) && scene.Rig().variables.Size() == 1);
}

// 끝이 줄에 닿지 않거나 갈래에만 있으면 출력은 기본값이다.
TEST(UnrealExchangeRigFunction_GivesDefaultsWithoutReturn) {
    for (const bool isBranched : {false, true}) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Event();
        text.Call("Call", "Lost", "IO ExecuteContext exec; In Go bool false; Out Result double");
        text.Log("Call.Result");
        text.Call("Go", "Lost", "IO ExecuteContext exec; In Go bool true; Out Result double");
        text.Log("Go.Result");
        text.EndGraph();
        text.Entry("Out ExecuteContext exec; Out Go bool");
        text.LogValue("3");
        text.Node("Branch", "Unit", Branch, BranchPins);
        text.Join("Branch");
        text.Link("Entry.Go", "Branch.Condition");
        if (isBranched) {
            text.From("Branch.True");
            text.Return("In ExecuteContext exec; In Result double 8");
        } else {
            text.Node("Return", "FunctionReturn", "", "In ExecuteContext exec; In Result double 8");
        }

        text.EndFunction("Lost");
        REQUIRE(scene.Import() && scene.attempt->Clean() && scene.Load());
        // 갈래에만 있는 끝은 컴파일러가 알린다. 결과는 UE와 같다.
        CHECK(scene.diagnostics.items.Size() == (isBranched ? 1u : 0u));
        CHECK(isBranched ? scene.Logs(3, 0, 3, 8) : scene.Logs(3, 0, 3, 0));
    }
}

// 입출력 핀에 이은 변수는 부른 뒤에 바뀐다.
TEST(UnrealExchangeRigFunction_WritesBack) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "2");
    text.Event();
    text.Get("Speed", "Speed", "double");
    text.Call("Grow", "Grow", "IO ExecuteContext exec; IO Value double 0");
    text.Link("Speed.Value", "Grow.Value");
    text.Log("Grow.Value");
    text.Log("Speed.Value");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; Out Value double");
    AddNumber(text, "Next", "Entry.Value", "1");
    text.Return("In ExecuteContext exec; In Value double 0");
    text.Link("Next.Result", "Return.Value");
    text.EndFunction("Grow", "IO ExecuteContext exec; IO Value double 0");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(3, 3) && scene.Logs(4, 4));
}

TEST(UnrealExchangeRigFunction_CallsOtherFunctions) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Call("Twice", "Twice", ShiftPins);
    text.Log("Twice.Result");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; Out Value double");
    text.Call("One", "Shift", ShiftPins);
    text.Link("Entry.Value", "One.Value");
    text.Call("Two", "Shift", ShiftPins);
    text.Link("One.Result", "Two.Value");
    text.Return("In ExecuteContext exec; In Result double 0");
    text.Link("Two.Result", "Return.Result");
    text.EndFunction("Twice");
    WriteShift(text);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5, 6, 7) && scene.Rig().document.graphs.Size() == 3);
}

// 묶은 바깥 변수의 표다(27.11절). 함수 Use는 Speed를 적고 1을 더한다.
TEST(UnrealExchangeRigFunction_BindsVariables) {
    const struct {
        StringView bound;
        // 부른 뒤의 Speed와 Other다. Speed는 2, Other는 7로 시작한다.
        double speed;
        double other;
        double seen;
        bool isLost;
    } cases[] = {
        {"Speed", 3, 7, 2, false},         {"speed", 3, 7, 2, false},  {"", 3, 7, 2, false},
        {"Other", 2, 8, 7, false},         {"Nobody", 0, 0, 0, true},  {"Item", 0, 0, 0, true},
        {"Item.Weight", 2, 7, 1.5, false}, {"Place.X", 0, 0, 0, true},
    };
    for (const auto& item : cases) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Variable("Speed", "double", "2");
        text.Variable("Other", "double", "7");
        text.Variable("Item", "FItem", R"({"Weight":1.5,"Count":2})");
        text.Variable("Place", "FVector", R"({"X":1,"Y":2,"Z":3})");
        text.Event();
        StringBuilder<> pins(scene.allocator);
        CHECK(pins.TryAppendFormat("IO ExecuteContext exec; Var Speed double {}", item.bound));
        text.Call("Use", "Use", pins.View());
        text.Get("Speed", "Speed", "double");
        text.Get("Other", "Other", "double");
        text.Get("Item", "Item", "FItem");
        text.Log("Speed.Value");
        text.Log("Other.Value");
        text.Log("Item.Value.Weight");
        text.EndGraph();
        text.Entry("Out ExecuteContext exec; OutVar Speed double Speed");
        text.Get("Speed", "Speed", "double");
        text.Log("Speed.Value");
        AddNumber(text, "Next", "Speed.Value", "1");
        text.Set("Keep", "Speed", "double", "0");
        text.Link("Next.Result", "Keep.Value");
        text.Return("In ExecuteContext exec");
        text.EndFunction("Use");
        if (item.isLost) {
            REQUIRE(scene.Import());
            CHECK(scene.Lost("Use", Problem::Type) && scene.DisabledCount() == 1);
            continue;
        }

        REQUIRE(scene.Start());
        CHECK(
            scene.Logs(item.seen, item.speed, item.other, item.bound == "Item.Weight" ? 2.5 : 1.5));
    }
}

TEST(UnrealExchangeRigFunction_RejectsBindingsItCannotKeep) {
    // 값 함수는 부르기 앞뒤에 변수를 바꿀 자리가 없다.
    {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Variable("Speed", "double", "2");
        text.Variable("Other", "double", "7");
        text.Event();
        text.Call("Same", "Read", "Out Result double; Var Speed double Speed");
        text.Log("Same.Result");
        text.Call("Read", "Read", "Out Result double; Var Speed double Other");
        text.Log("Read.Result");
        text.EndGraph();
        text.Entry("OutVar Speed double Speed");
        text.Get("Speed", "Speed", "double");
        text.Return("In Result double 0");
        text.Link("Speed.Value", "Return.Result");
        text.EndFunction("Read");
        REQUIRE(scene.Import());
        CHECK(scene.Lost("Read", Problem::Type) && !scene.Lost("Same", Problem::Type) &&
              scene.DisabledCount() == 1);
    }

    // 두 변수를 한 변수에 묶으면 되돌려 적을 값이 둘이다.
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "2");
    text.Variable("Other", "double", "7");
    text.Variable("Third", "double", "8");
    text.Event();
    text.Call("Use", "Use",
              "IO ExecuteContext exec; Var Speed double Third; Var Other double Third");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; OutVar Speed double Speed; OutVar Other double Other");
    text.EndFunction("Use");
    REQUIRE(scene.Import());
    CHECK(scene.Lost("Use", Problem::Type));
}

// 두 변수를 서로 바꿔 묶는다.
TEST(UnrealExchangeRigFunction_SwapsBoundVariables) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "2");
    text.Variable("Other", "double", "7");
    text.Event();
    text.Call("Use", "Use",
              "IO ExecuteContext exec; Var Speed double Other; Var Other double Speed");
    text.Get("Speed", "Speed", "double");
    text.Get("Other", "Other", "double");
    text.Log("Speed.Value");
    text.Log("Other.Value");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; OutVar Speed double Speed; OutVar Other double Other");
    text.Get("Speed", "Speed", "double");
    text.Get("Other", "Other", "double");
    text.Log("Speed.Value");
    text.Log("Other.Value");
    text.Set("Keep", "Speed", "double", "20");
    text.EndFunction("Use");
    REQUIRE(scene.Start());
    // 함수의 Speed는 rig의 Other다.
    CHECK(scene.Logs(7, 2, 2, 20));
}

// 사람이 정한 바깥 변수는 rig에 없을 수 있다.
TEST(UnrealExchangeRigFunction_AddsMissingOuterVariables) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "2");
    text.Event();
    text.Call("Use", "Use", "IO ExecuteContext exec; Var Amount double Speed");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; OutVar Amount double Amount");
    text.Log("Entry.Amount");
    text.EndFunction("Use");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2));
    usize count = 0;
    for (const ControlRigVariable& variable : scene.Rig().variables) {
        count += variable.name == scene.Text("Amount") && !variable.isPublic ? 1 : 0;
    }

    CHECK(count == 1);
}

} // namespace exchange_rig_function_tests_file
