#include "ExchangeRigGraphTestSupport.h"

#include <Base/InitializerList.h>

// 반복의 출력을 끝난 뒤에 읽는 시험이다(Docs/Design/UnrealExchange 28.7절). 기대값은 UE의
// RigVMFunction_ForLoop와 RigVMDispatch_ArrayIterator가 메모리에 남기는 값이다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_loop_tests_file {

namespace {

// 정수를 double로 바꿔 적는다. 0부터 9까지다.
void LogInt(RigGraphText& text, StringView from) noexcept {
    StringBuilder<> name(text.allocator);
    CHECK(name.TryAppendFormat("Pick{}", text.logCount));
    text.Dispatch(name.View(), "ArrayGetAtIndex",
                  "In Array double[] [0,1,2,3,4,5,6,7,8,9]; In Index int32 0; Out Element double");
    StringBuilder<> index(text.allocator);
    StringBuilder<> element(text.allocator);
    CHECK(index.TryAppendFormat("{}.Index", name.View()) &&
          element.TryAppendFormat("{}.Element", name.View()));
    text.Link(from, index.View());
    text.Log(element.View());
}

void AddLoop(RigGraphText& text, StringView count) noexcept {
    StringBuilder<> pins(text.allocator);
    CHECK(pins.TryAppendFormat("IO ExecuteContext exec; In Count int32 {}; Out Index int32; Out "
                               "Ratio float; Out Completed exec",
                               count));
    text.Node("Loop", "Unit", "/Script/RigVM.RigVMFunction_ForLoopCount", pins.View());
    text.Join("Loop");
}

void AddEach(RigGraphText& text, StringView type, StringView values) noexcept {
    StringBuilder<> pins(text.allocator);
    CHECK(pins.TryAppendFormat("IO ExecuteContext exec; In Array {}[] {}; Out Element {}; Out "
                               "Index int32; Out Count int32; Out Ratio float; Out Completed exec",
                               type, values, type));
    text.Dispatch("Loop", "ArrayIterator", pins.View());
    text.Join("Loop");
}

void AddBranch(RigGraphText& text, StringView name, StringView condition) noexcept {
    text.Node(name, "Unit", "/Script/RigVM.RigVMFunction_ControlFlowBranch",
              "In ExecuteContext exec; In Condition bool false; Out True exec; Out False exec; "
              "Out Completed exec");
    text.Join(name);
    StringBuilder<> place(text.allocator);
    CHECK(place.TryAppendFormat("{}.Condition", name));
    text.Link(condition, place.View());
}

// Loop의 몸통에서 번호가 value일 때 멈춘다. 뒤의 노드는 Completed에 이어진다.
void BreakAt(RigGraphText& text, StringView value) noexcept {
    StringBuilder<> pins(text.allocator);
    CHECK(pins.TryAppendFormat("In A int32 0; In B int32 {}; Out Result bool", value));
    text.Dispatch("IsLast", "CoreEquals", pins.View());
    text.Link("Loop.Index", "IsLast.A");
    AddBranch(text, "Stop", "IsLast.Result");
    text.From("Stop.True");
    text.Node("Leave", "Unit", "/Script/RigVM.RigVMFunction_BreakFromLoop",
              "In ExecuteContext exec");
    text.Join("Leave");
    text.From("Loop.Completed");
}

} // namespace

TEST(UnrealExchangeRigLoop_ForLoopResults) {
    struct Case {
        StringView count;
        // 비면 멈추지 않는다.
        StringView last;
        double index;
        double ratio;
    };

    const Case cases[] = {
        {"5", "2", 2, 0.5}, {"5", "0", 0, 0}, {"5", "", 5, 1}, {"1", "", 1, 0}, {"0", "", 0, 0},
    };
    for (const Case& each : cases) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Event();
        AddLoop(text, each.count);
        if (each.last.IsEmpty()) {
            text.From("Loop.Completed");
        } else {
            BreakAt(text, each.last);
        }

        LogInt(text, "Loop.Index");
        text.Log("Loop.Ratio");
        REQUIRE(scene.Start());
        CHECK(scene.Logs(each.index, each.ratio) && scene.Logs(each.index, each.ratio));
    }
}

// 멈춘 For Each는 번호가 하나 더 오르고 원소도 다음 것이다. 다음 것이 없으면 그대로다.
TEST(UnrealExchangeRigLoop_ForEachResults) {
    struct Case {
        StringView last;
        double index;
        double element;
    };

    const Case cases[] = {{"1", 2, 3.5}, {"2", 3, 3.5}, {"0", 1, 2.5}, {"", 3, 3.5}};
    for (const Case& each : cases) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Event();
        AddEach(text, "double", "[1.5,2.5,3.5]");
        if (each.last.IsEmpty()) {
            text.From("Loop.Completed");
        } else {
            BreakAt(text, each.last);
        }

        LogInt(text, "Loop.Index");
        text.Log("Loop.Element");
        REQUIRE(scene.Start());
        CHECK(scene.Logs(each.index, each.element) && scene.Logs(each.index, each.element));
    }
}

// Completed 뒤가 아니어도, 반복까지 가지 않은 프레임에도 남은 값을 읽는다.
TEST(UnrealExchangeRigLoop_KeepsResults) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Flag", "bool", "true");
    text.Event();
    text.Node("Steps", "Aggregate", "/Script/RigVM.RigVMFunction_Sequence",
              "In ExecuteContext exec; Out A exec; Out B exec");
    text.Join("Steps");
    text.From("Steps.A");
    text.Get("Flag", "Flag", "bool");
    AddBranch(text, "Branch", "Flag.Value");
    text.From("Branch.True");
    AddLoop(text, "3");
    LogInt(text, "Loop.Index");
    text.From("Steps.B");
    LogInt(text, "Loop.Index");
    text.Set("Close", "Flag", "bool", "false");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(0, 1, 2, 3) && scene.Logs(3));
}

// 몸통이 배열을 고쳐도 원소의 모든 칸과 길이는 UE가 베낀 때의 것이다.
TEST(UnrealExchangeRigLoop_KeepsElementsWhileEditing) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Items", "FItem[]", R"([{"Weight":1,"Count":3},{"Weight":2,"Count":4}])");
    text.Event();
    text.Get("Items", "Items", "FItem[]");
    AddEach(text, "FItem", "[]");
    text.Link("Items.Value", "Loop.Array");
    text.Dispatch("Edit", "ArraySetAtIndex",
                  R"(IO ExecuteContext exec; IO Array FItem[] []; In Index int32 0; )"
                  R"(In Element FItem {"Weight":9,"Count":9})");
    text.Join("Edit");
    text.Link("Items.Value", "Edit.Array");
    text.Link("Loop.Index", "Edit.Index");
    text.Log("Loop.Element.Weight");
    LogInt(text, "Loop.Element.Count");
    text.From("Loop.Completed");
    text.Dispatch("Reset", "ArrayReset", "IO ExecuteContext exec; IO Array FItem[] []");
    text.Join("Reset");
    text.Link("Items.Value", "Reset.Array");
    LogInt(text, "Loop.Count");
    LogInt(text, "Loop.Element.Count");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1, 3, 2, 4, 2, 4));
}

} // namespace exchange_rig_loop_tests_file
