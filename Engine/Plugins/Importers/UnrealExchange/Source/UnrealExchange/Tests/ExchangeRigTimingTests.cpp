#include "ExchangeRigGraphTestSupport.h"

// 교환 Control Rig의 읽는 때를 맞추는 시험이다(Docs/Design/UnrealExchange 27.7절): 함께 쓰는 배열,
// 반복이 거듭 고치는 값, 다른 이벤트의 출력, 돌지 않을 수 있는 노드의 출력.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_timing_tests_file {

namespace {

constexpr StringView AddPins =
    "IO ExecuteContext exec; IO Array double[] []; In Element double 5; Out Index int32";
constexpr StringView CountPins = "In Array double[] []; Out Num int32";

// 배열 from의 길이를 적는다.
void LogLength(RigGraphText& text, StringView from) noexcept {
    StringBuilder<> length(text.allocator);
    StringBuilder<> pick(text.allocator);
    CHECK(length.TryAppendFormat("Length{}", text.logCount) &&
          pick.TryAppendFormat("Pick{}", text.logCount));
    text.Dispatch(length.View(), "ArrayGetNum", CountPins);
    text.Dispatch(pick.View(), "ArrayGetAtIndex",
                  "In Array double[] [0,1,2,3,4,5,6,7,8,9]; In Index int32 0; Out Element double");
    const auto place = [&](StringBuilderBase& out, StringView node, StringView pin) noexcept {
        CHECK(out.TryAppendFormat("{}.{}", node, pin));
        return out.View();
    };
    StringBuilder<> array(text.allocator);
    StringBuilder<> number(text.allocator);
    StringBuilder<> index(text.allocator);
    StringBuilder<> element(text.allocator);
    text.Link(from, place(array, length.View(), "Array"));
    text.Link(place(number, length.View(), "Num"), place(index, pick.View(), "Index"));
    text.Log(place(element, pick.View(), "Element"));
}

void AddTo(RigGraphText& text, StringView name, StringView array) noexcept {
    text.Dispatch(name, "ArrayAdd", AddPins);
    text.Join(name);
    StringBuilder<> place(text.allocator);
    CHECK(place.TryAppendFormat("{}.Array", name));
    text.Link(array, place.View());
}

void AddLoop(RigGraphText& text, StringView name) noexcept {
    text.Node(name, "Unit", "/Script/RigVM.RigVMFunction_ForLoopCount",
              "IO ExecuteContext exec; In Count int32 3; Out Index int32; Out Ratio float; Out "
              "Completed exec");
    text.Join(name);
}

// 임포터가 더한 변수의 수다. log를 뺀다.
usize HiddenCount(RigGraphScene& scene, usize known = 1) noexcept {
    usize count = 0;
    for (const ControlRigVariable& variable : scene.Rig().variables) {
        count += variable.isPublic ? 0 : 1;
    }

    CHECK(count + known == scene.Rig().variables.Size());
    return count;
}

} // namespace

// UE에서는 노드가 이어진 출력을 그 자리에서 고친다. 그 출력을 읽는 다른 노드도 고친 값을 본다.
TEST(UnrealExchangeRigTiming_SharesEditedOutputs) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Dispatch("Make", "ArrayMake", "In Values double[] [1,2]; Out Array double[]");
    LogLength(text, "Make.Array");
    AddTo(text, "Add", "Make.Array");
    LogLength(text, "Make.Array");
    LogLength(text, "Add.Array");
    // 값 노드로 셈하는 것도 되적는다.
    text.Dispatch("Union", "ArrayUnion",
                  "IO ExecuteContext exec; IO Array double[] []; In Other double[] [1,8,9]");
    text.Join("Union");
    text.Link("Add.Array", "Union.Array");
    LogLength(text, "Make.Array");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2, 3, 3, 5) && scene.Logs(2, 3, 3, 5));
    CHECK(HiddenCount(scene) == 1);
}

// 나눠 쓰는 것이 없으면 변수를 만들지 않는다.
TEST(UnrealExchangeRigTiming_ChainsWithoutVariables) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Dispatch("Make", "ArrayMake", "In Values double[] [1,2]; Out Array double[]");
    AddTo(text, "First", "Make.Array");
    text.Node("Bend", "Reroute", "", "IO Value double[]");
    text.Link("First.Array", "Bend.Value");
    AddTo(text, "Second", "Bend.Value");
    LogLength(text, "Second.Array");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(4) && scene.Logs(4) && HiddenCount(scene) == 0);
}

TEST(UnrealExchangeRigTiming_EditsInLoops) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    // 반복 앞의 실행 노드가 낸 배열에는 거듭 더해진다.
    text.Dispatch("Init", "ArrayInit",
                  "IO ExecuteContext exec; IO Array double[] []; In Num int32 1; In Element "
                  "double 0");
    text.Join("Init");
    AddLoop(text, "Loop");
    AddTo(text, "Add", "Init.Array");
    // 값 노드는 몸통이 돌 때마다 다시 셈한다.
    text.Dispatch("Make", "ArrayMake", "In Values double[] [1,2]; Out Array double[]");
    AddTo(text, "Fresh", "Make.Array");
    LogLength(text, "Fresh.Array");
    text.From("Loop.Completed");
    LogLength(text, "Add.Array");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(3, 3, 3, 4) && scene.Logs(3, 3, 3, 4));
}

// 여러 이벤트가 같은 값 노드의 출력을 고친다.
TEST(UnrealExchangeRigTiming_SharesAcrossEvents) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Dispatch("Make", "ArrayMake", "In Values double[] [1,2]; Out Array double[]");
    text.Event();
    AddTo(text, "Forward", "Make.Array");
    LogLength(text, "Forward.Array");
    text.Event("Back", "/Script/ControlRig.RigUnit_InverseExecution");
    AddTo(text, "Backward", "Make.Array");
    AddTo(text, "Again", "Backward.Array");
    LogLength(text, "Again.Array");
    // 고치지 않고 읽기만 하는 이벤트도 자기 것을 셈한다.
    text.Event("Setup", "/Script/ControlRig.RigUnit_PrepareForExecution");
    LogLength(text, "Make.Array");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(3) && HiddenCount(scene) == 1);
    scene.Run(RigEvent::Backward);
    CHECK(scene.TakeLog(4));
    scene.Run(RigEvent::Construction);
    CHECK(scene.TakeLog(2));
}

// 다른 이벤트의 출력은 그 이벤트가 앞에 적은 값이다.
TEST(UnrealExchangeRigTiming_ReadsOtherEvents) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Values", "double[]", "[1,2,3]");
    text.Event("Back", "/Script/ControlRig.RigUnit_InverseExecution");
    text.Get("Values", "Values", "double[]");
    AddTo(text, "Add", "Values.Value");
    text.Event();
    text.Dispatch("Pick", "ArrayGetAtIndex",
                  "In Array double[] [0,1,2,3,4,5,6,7,8,9]; In Index int32 0; Out Element double");
    text.Link("Add.Index", "Pick.Index");
    text.Log("Pick.Element");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(0));
    scene.Run(RigEvent::Backward);
    CHECK(scene.Logs(3));
    scene.Run(RigEvent::Backward);
    scene.Run(RigEvent::Backward);
    CHECK(scene.Logs(5) && HiddenCount(scene, 2) == 1);
}

// 갈래의 노드가 돌지 않으면 앞 프레임의 값이 남아 있다.
TEST(UnrealExchangeRigTiming_ReadsBranches) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Values", "double[]", "[1,2,3]");
    text.Variable("Flag", "bool", "true");
    text.Event();
    text.Get("Values", "Values", "double[]");
    text.Get("Flag", "Flag", "bool");
    text.Node("Branch", "Unit", "/Script/RigVM.RigVMFunction_ControlFlowBranch",
              "In ExecuteContext exec; In Condition bool false; Out True exec; Out False exec; "
              "Out Completed exec");
    text.Join("Branch");
    text.Link("Flag.Value", "Branch.Condition");
    text.From("Branch.True");
    AddTo(text, "Add", "Values.Value");
    text.From("Branch.Completed");
    text.Dispatch("Pick", "ArrayGetAtIndex",
                  "In Array double[] [0,1,2,3,4,5,6,7,8,9]; In Index int32 0; Out Element double");
    text.Link("Add.Index", "Pick.Index");
    text.Log("Pick.Element");
    text.Set("Close", "Flag", "bool", "false");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(3) && scene.Logs(3));
}

} // namespace exchange_rig_timing_tests_file
