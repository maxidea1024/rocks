#include "ExchangeRigGraphTestSupport.h"

#include <Base/InitializerList.h>

// 교환 Control Rig의 실행 줄을 옮기는 시험이다(Docs/Design/UnrealExchange 28.8절): 이벤트, 갈래,
// 반복, 스위치. 옮긴 그래프를 컴파일하고 돌려 적힌 차례를 견준다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_flow_tests_file {

namespace {

using Problem = ExchangeRigNodeProblem;

constexpr StringView BranchType = "/Script/RigVM.RigVMFunction_ControlFlowBranch";
constexpr StringView SequenceType = "/Script/RigVM.RigVMFunction_Sequence";
constexpr StringView ForLoopType = "/Script/RigVM.RigVMFunction_ForLoopCount";
constexpr StringView BreakType = "/Script/RigVM.RigVMFunction_BreakFromLoop";
constexpr StringView ContinueType = "/Script/RigVM.RigVMFunction_ContinueLoop";

// name이 value인지 견주는 값 노드다. 출력은 Result다.
void AddEquals(RigGraphText& text, StringView name, StringView from, StringView value) noexcept {
    StringBuilder<> pins(text.allocator);
    CHECK(pins.TryAppendFormat("In A int32 0; In B int32 {}; Out Result bool", value));
    text.Dispatch(name, "CoreEquals", pins.View());
    StringBuilder<> place(text.allocator);
    CHECK(place.TryAppendFormat("{}.A", name));
    text.Link(from, place.View());
}

void AddBranch(RigGraphText& text, StringView name, StringView condition) noexcept {
    text.Node(name, "Unit", BranchType,
              "In ExecuteContext exec; In Condition bool false; Out True exec; Out False exec; "
              "Out Completed exec");
    text.Join(name);
    StringBuilder<> place(text.allocator);
    CHECK(place.TryAppendFormat("{}.Condition", name));
    text.Link(condition, place.View());
}

void AddLoop(RigGraphText& text, StringView name, StringView count) noexcept {
    StringBuilder<> pins(text.allocator);
    CHECK(pins.TryAppendFormat("IO ExecuteContext exec; In Count int32 {}; Out Index int32; Out "
                               "Ratio float; Out Completed exec",
                               count));
    text.Node(name, "Unit", ForLoopType, pins.View());
    text.Join(name);
}

// int32를 double로 바꾸는 UE 노드는 다음 단계에서 옮긴다. 여기서는 배열의 원소로 바꾼다.
void AddPick(RigGraphText& text, StringView name, StringView index) noexcept {
    StringBuilder<> pins(text.allocator);
    CHECK(
        pins.TryAppend("In Array double[] [10,11,12,13,14]; In Index int32 0; Out Element double"));
    text.Dispatch(name, "ArrayGetAtIndex", pins.View());
    StringBuilder<> place(text.allocator);
    CHECK(place.TryAppendFormat("{}.Index", name));
    text.Link(index, place.View());
}

} // namespace

TEST(UnrealExchangeRigFlow_RunsInOrder) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Node("Steps", "Aggregate", SequenceType,
              "In ExecuteContext exec; Out A exec; Out B exec; Out C exec");
    text.Join("Steps");
    text.From("Steps.C");
    text.LogValue("3");
    text.From("Steps.A");
    text.LogValue("1");
    text.LogValue("2");
    // B에는 아무것도 잇지 않았다.
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1, 2, 3) && scene.Logs(1, 2, 3));
}

// 출력이 한도를 넘으면 Sequence를 겹친다.
TEST(UnrealExchangeRigFlow_SplitsLongSequences) {
    for (const uint32 count : {64u, 65u, 130u}) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Event();
        StringBuilder<> pins(scene.allocator);
        CHECK(pins.TryAppend("In ExecuteContext exec"));
        for (uint32 index = 0; index < count; ++index) {
            CHECK(pins.TryAppendFormat("; Out P{} exec", index));
        }

        text.Node("Steps", "Aggregate", SequenceType, pins.View());
        text.Join("Steps");
        const uint32 used[] = {0, 62, 63, count - 1};
        for (uint32 step = 0; step < (count == 64 ? 3u : 4u); ++step) {
            StringBuilder<> place(scene.allocator);
            StringBuilder<> value(scene.allocator);
            CHECK(place.TryAppendFormat("Steps.P{}", used[step]) &&
                  value.TryAppendFormat("{}", used[step]));
            text.From(place.View());
            text.LogValue(value.View());
        }

        REQUIRE(scene.Start());
        CHECK(count == 64 ? scene.Logs(0, 62, 63) : scene.Logs(0, 62, 63, count - 1));
        CHECK(scene.Count("Rig.Sequence") == (count == 64 ? 1u : (count == 65 ? 2u : 3u)));
    }
}

TEST(UnrealExchangeRigFlow_BranchesAndLoops) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    AddLoop(text, "Loop", "5");
    AddEquals(text, "IsOne", "Loop.Index", "1");
    AddBranch(text, "Skip", "IsOne.Result");
    text.From("Skip.True");
    text.Node("Next", "Unit", ContinueType, "In ExecuteContext exec");
    text.Join("Next");
    text.From("Skip.Completed");
    AddEquals(text, "IsThree", "Loop.Index", "3");
    AddBranch(text, "Stop", "IsThree.Result");
    text.From("Stop.True");
    text.Node("Leave", "Unit", BreakType, "In ExecuteContext exec");
    text.Join("Leave");
    text.From("Stop.False");
    AddPick(text, "Pick", "Loop.Index");
    text.Log("Pick.Element");
    text.From("Loop.Completed");
    text.LogValue("99");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(10, 12, 99));
}

// UE의 Index는 반복이 끝난 뒤 Count다. 몸통 안에서는 그때의 번호다.
TEST(UnrealExchangeRigFlow_ReadsIndexAfterTheLoop) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    AddLoop(text, "Loop", "2");
    AddPick(text, "Inside", "Loop.Index");
    text.Log("Inside.Element");
    text.From("Loop.Completed");
    AddPick(text, "After", "Loop.Index");
    text.Log("After.Element");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(10, 11, 12));
}

TEST(UnrealExchangeRigFlow_WalksArrays) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    // 구조의 배열은 칸마다 배열이다. 뒤의 칸도 번호로 꺼낸다.
    text.Dispatch("Each", "ArrayIterator",
                  R"(IO ExecuteContext exec; In Array FItem[] )"
                  R"([{"Weight":1.5,"Count":3},{"Weight":2.5,"Count":0}]; Out Element FItem; )"
                  R"(Out Index int32; Out Count int32; Out Ratio float; Out Completed exec)");
    text.Join("Each");
    text.Log("Each.Element.Weight");
    AddPick(text, "Picked", "Each.Element.Count");
    text.Log("Picked.Element");
    text.From("Each.Completed");
    AddPick(text, "Total", "Each.Count");
    text.Log("Total.Element");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.5, 13, 2.5, 10, 12));
}

TEST(UnrealExchangeRigFlow_Switches) {
    constexpr uint32 NoItem = 0xFFFFFFFF;
    struct Case {
        StringView type;
        StringView index;
        StringView kind;
        // 이은 갈래다. NoItem은 잇지 않는다.
        uint32 items[3];
        // 고른 값이다. 없는 값이면 Completed로만 간다.
        double logged;
        bool isChain;
    };

    const Case cases[] = {
        {"SwitchInt32", "2", "int32", {0, 2, 5}, 2, false},
        {"SwitchInt32", "1", "int32", {0, 2, 5}, -1, false},
        {"SwitchInt32", "-3", "int32", {0, 2, 5}, -1, false},
        {"SwitchInt32", "70", "int32", {0, 2, 70}, 70, true},
        {"SwitchInt32", "2", "int32", {0, 2, 70}, 2, true},
        {"SwitchInt32", "9", "int32", {0, 2, 70}, -1, true},
        // 갈래의 번호는 열거자의 차례이고 값이 아니다.
        {"SwitchEnum", R"("Two")", "ESmall", {0, 1, NoItem}, 0, false},
        {"SwitchEnum", R"("One")", "ESmall", {0, 1, NoItem}, 1, false},
        {"SwitchEnum", R"("Far")", "EMode", {0, 1, 2}, 2, true},
        {"SwitchEnum", R"("High")", "EMode", {0, 1, 2}, 1, true},
    };
    for (const Case& item : cases) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Event();
        StringBuilder<> pins(scene.allocator);
        CHECK(pins.TryAppendFormat("In ExecuteContext exec; In Index {} {}; Out Cases exec[]; Out "
                                   "Completed exec",
                                   item.kind, item.index));
        text.Dispatch("Switch", item.type, pins.View());
        text.Join("Switch");
        for (const uint32 number : item.items) {
            if (number == NoItem) {
                continue;
            }

            StringBuilder<> place(scene.allocator);
            StringBuilder<> value(scene.allocator);
            CHECK(place.TryAppendFormat("Switch.Cases.{}", number) &&
                  value.TryAppendFormat("{}", number));
            text.From(place.View());
            text.LogValue(value.View());
        }

        text.From("Switch.Completed");
        text.LogValue("50");
        REQUIRE(scene.Start());
        CHECK(item.logged < 0 ? scene.Logs(50) : scene.Logs(item.logged, 50));
        CHECK((scene.Count("Rig.Switch") == 0) == item.isChain);
    }
}

TEST(UnrealExchangeRigFlow_Events) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    const struct {
        StringView type;
        RigEvent event;
        double value;
    } events[] = {
        {"/Script/ControlRig.RigUnit_BeginExecution", RigEvent::Forward, 1},
        {"/Script/ControlRig.RigUnit_PreBeginExecution", RigEvent::PreForward, 2},
        {"/Script/ControlRig.RigUnit_PostBeginExecution", RigEvent::PostForward, 3},
        {"/Script/ControlRig.RigUnit_InteractionExecution", RigEvent::Interaction, 4},
        {"/Script/ControlRig.RigUnit_InverseExecution", RigEvent::Backward, 5},
        {"/Script/ControlRig.RigUnit_PrepareForExecution", RigEvent::Construction, 6},
        {"/Script/ControlRig.RigUnit_PostPrepareForExecution", RigEvent::PostConstruction, 7},
        {"/Script/ControlRig.RigUnit_ConnectorExecution", RigEvent::Connect, 8},
    };
    for (const auto& item : events) {
        StringBuilder<> name(scene.allocator);
        StringBuilder<> value(scene.allocator);
        CHECK(name.TryAppendFormat("Event{}", static_cast<uint32>(item.value)) &&
              value.TryAppendFormat("{}", static_cast<uint32>(item.value)));
        text.Event(name.View(), item.type);
        text.LogValue(value.View());
    }

    REQUIRE(scene.Start());
    for (const auto& item : events) {
        scene.Run(item.event);
        CHECK(scene.TakeLog(item.value));
    }
}

TEST(UnrealExchangeRigFlow_NamedEvents) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.UserEvent("Mine", "Arm/Reset");
    text.LogValue("7");
    text.Event();
    // UE의 이름은 대소문자를 가리지 않는다.
    text.Node("Call", "InvokeEntry", "", "IO ExecuteContext exec", R"("entry": "arm/reset", )");
    text.Join("Call");
    text.LogValue("8");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(7, 8));
    scene.Run(RigEvent::Named, "Arm_Reset");
    CHECK(scene.TakeLog(7));

    // 스스로 도는 이벤트나 없는 이벤트는 부르지 못한다.
    RigGraphScene missing;
    REQUIRE(missing.ready);
    missing.text.Event();
    missing.text.Node("Call", "InvokeEntry", "", "IO ExecuteContext exec",
                      R"("entry": "Forwards Solve", )");
    missing.text.Join("Call");
    missing.text.LogValue("8");
    REQUIRE(missing.Import());
    CHECK(missing.Lost("Call", Problem::MissingFunction) && missing.DisabledCount() == 1);
}

// 이벤트 그래프가 여럿이면 주 그래프 하나에 아래로 놓는다. UE의 주석도 옮긴다.
TEST(UnrealExchangeRigFlow_JoinsGraphs) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.LogValue("1");
    text.Node("Note", "Comment", "", "",
              R"("text": "Hello", "size": [300, 120], "color": [0.5, 0.25, 1, 1], )");
    text.EndGraph("RigVMModel");
    // 이름은 그래프마다 따로다.
    text.Event("Begin", "/Script/ControlRig.RigUnit_InverseExecution");
    text.logCount = 0;
    text.LogValue("2");
    text.EndGraph("RigVMModel_1");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1));
    scene.Run(RigEvent::Backward);
    CHECK(scene.TakeLog(2));

    const nodegraph::GraphLayout& layout = scene.Rig().layout.graphs[0];
    REQUIRE(layout.comments.Size() == 1);
    const nodegraph::CommentBox& note = layout.comments[0];
    CHECK(note.text.View() == StringView("Hello") && note.size == Vec2(300.0f, 120.0f) &&
          note.color.g == 0.25f);
    usize below = 0;
    for (const nodegraph::NodeLayout& placed : layout.nodes) {
        below += placed.position.y >= 400.0f ? 1 : 0;
    }

    CHECK(layout.nodes.Size() == scene.Rig().document.graphs[0].nodes.Size() &&
          below * 2 == layout.nodes.Size());
}

} // namespace exchange_rig_flow_tests_file
