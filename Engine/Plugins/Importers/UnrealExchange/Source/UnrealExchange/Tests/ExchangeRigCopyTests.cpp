#include "ExchangeRigGraphTestSupport.h"

#include <Base/InitializerList.h>

// UE가 값을 베끼는 때를 지키는 시험이다(Docs/Design/UnrealExchange 28.6절, 28.7절): 배열의 복제,
// 자기 칸으로 다시 만드는 구조, 처음 쓰는 자리, 구조 변수의 칸, 오차 안의 비교, 깨진 연결.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_copy_tests_file {

namespace {

using Problem = ExchangeRigNodeProblem;

constexpr StringView AddPins =
    "IO ExecuteContext exec; IO Array double[] []; In Element double 5; Out Index int32";

// 배열 from의 길이를 적는다. 9까지다.
void LogLength(RigGraphText& text, StringView from) noexcept {
    StringBuilder<> length(text.allocator);
    StringBuilder<> pick(text.allocator);
    CHECK(length.TryAppendFormat("Length{}", text.logCount) &&
          pick.TryAppendFormat("Pick{}", text.logCount));
    text.Dispatch(length.View(), "ArrayGetNum", "In Array double[] []; Out Num int32");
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

// 두 상수를 견준 결과를 1이나 0으로 적는다.
void LogCompare(RigGraphText& text, StringView type, StringView valueType, StringView a,
                StringView b) noexcept {
    StringBuilder<> name(text.allocator);
    StringBuilder<> choice(text.allocator);
    StringBuilder<> pins(text.allocator);
    CHECK(name.TryAppendFormat("Same{}", text.logCount) &&
          choice.TryAppendFormat("Bool{}", text.logCount) &&
          pins.TryAppendFormat("In A {} {}; In B {} {}; Out Result bool", valueType, a, valueType,
                               b));
    text.Dispatch(name.View(), type, pins.View());
    text.Dispatch(choice.View(), "If",
                  "In Condition bool false; In True double 1; In False double 0; Out Result "
                  "double");
    StringBuilder<> from(text.allocator);
    StringBuilder<> to(text.allocator);
    StringBuilder<> result(text.allocator);
    CHECK(from.TryAppendFormat("{}.Result", name.View()) &&
          to.TryAppendFormat("{}.Condition", choice.View()) &&
          result.TryAppendFormat("{}.Result", choice.View()));
    text.Link(from.View(), to.View());
    text.Log(result.View());
}

} // namespace

// 복제를 고쳐도 원본 변수는 그대로이고, 원본을 고쳐도 앞서 만든 복제는 그대로다.
TEST(UnrealExchangeRigCopy_ClonesVariables) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Values", "double[]", "[1,2,3]");
    text.Event();
    text.Get("Values", "Values", "double[]");
    text.Dispatch("Clone", "ArrayClone", "In Array double[] []; Out Clone double[]");
    text.Link("Values.Value", "Clone.Array");
    AddTo(text, "Add", "Clone.Clone");
    LogLength(text, "Values.Value");
    LogLength(text, "Add.Array");
    text.Dispatch("Old", "ArrayClone", "In Array double[] []; Out Clone double[]");
    text.Link("Values.Value", "Old.Array");
    LogLength(text, "Old.Clone");
    AddTo(text, "Grow", "Values.Value");
    LogLength(text, "Old.Clone");
    LogLength(text, "Values.Value");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(3, 4, 3, 3, 4) && scene.Logs(4, 5, 4, 4, 5));
}

// 구조를 통째로 만든 뒤에 적는다. 앞에 적은 칸을 뒤의 칸이 읽지 않는다.
TEST(UnrealExchangeRigCopy_SwapsFields) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Pair", "FPair", R"({"X":1,"Y":2})");
    text.Event();
    text.Get("Pair", "Pair", "FPair");
    text.Dispatch("Make", "MakeStruct", R"(In Elements FPair {"X":0,"Y":0}; Out Struct FPair)");
    text.Link("Pair.Value.Y", "Make.Elements.X");
    text.Link("Pair.Value.X", "Make.Elements.Y");
    text.Set("Swap", "Pair", "FPair", R"({"X":0,"Y":0})");
    text.Link("Make.Struct", "Swap.Value");
    text.Log("Pair.Value.X");
    text.Log("Pair.Value.Y");
    // 칸마다 바로 이으면 UE도 차례대로 적는다.
    text.Set("Copy", "Pair", "FPair", R"({"X":0,"Y":0})");
    text.Link("Pair.Value.Y", "Copy.Value.X");
    text.Link("Pair.Value.X", "Copy.Value.Y");
    text.Log("Pair.Value.X");
    text.Log("Pair.Value.Y");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2, 1, 1, 1));
}

// 함께 고치는 값 노드의 출력은 언제나 먼저 도는 갈래에서 처음 쓸 때 셈한다.
TEST(UnrealExchangeRigCopy_ReadsAtTheFirstUse) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "1");
    text.Event();
    text.Get("Speed", "Speed", "double");
    text.Dispatch("Make", "ArrayMake", "In Values double[] [0,2]; Out Array double[]");
    text.Link("Speed.Value", "Make.Values.0");
    text.Node("Steps", "Aggregate", "/Script/RigVM.RigVMFunction_Sequence",
              "In ExecuteContext exec; Out A exec; Out B exec");
    text.Join("Steps");
    text.From("Steps.A");
    text.Set("Fast", "Speed", "double", "7");
    AddTo(text, "Add", "Make.Array");
    text.From("Steps.B");
    text.Dispatch("First", "ArrayGetAtIndex",
                  "In Array double[] []; In Index int32 0; Out Element double");
    text.Link("Make.Array", "First.Array");
    text.Log("First.Element");
    LogLength(text, "Make.Array");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(7, 3) && scene.Logs(7, 3));
}

// 구조 변수의 칸은 Rocks에서도 변수라 제자리에서 고친다. 경고하지 않는다.
TEST(UnrealExchangeRigCopy_EditsFieldsOfVariables) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Bag", "FBag", R"({"Size":1,"Values":[1,2]})");
    text.Event();
    text.Get("Bag", "Bag", "FBag");
    AddTo(text, "Add", "Bag.Value.Values");
    AddTo(text, "Again", "Add.Array");
    LogLength(text, "Bag.Value.Values");
    LogLength(text, "Add.Array");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(4, 4) && scene.Logs(6, 6));
}

// 다른 배열이 비면 UE는 겹친 원소를 그대로 둔다.
TEST(UnrealExchangeRigCopy_UnionWithNothing) {
    for (const bool isEmpty : {true, false}) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Event();
        text.Dispatch("Union", "ArrayUnion",
                      isEmpty ? StringView("IO ExecuteContext exec; IO Array double[] [1,1,2]; In "
                                           "Other double[] []")
                              : StringView("IO ExecuteContext exec; IO Array double[] [1,1,2]; In "
                                           "Other double[] [2]"));
        text.Join("Union");
        LogLength(text, "Union.Array");
        REQUIRE(scene.Start());
        CHECK(isEmpty ? scene.Logs(3) : scene.Logs(2));
    }
}

TEST(UnrealExchangeRigCopy_ComparesWithTolerance) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    LogCompare(text, "CoreEquals", "FVector", R"({"X":1,"Y":2,"Z":3})",
               R"({"X":1.00005,"Y":2,"Z":3})");
    LogCompare(text, "CoreEquals", "FVector", R"({"X":1,"Y":2,"Z":3})",
               R"({"X":1.001,"Y":2,"Z":3})");
    LogCompare(text, "CoreNotEquals", "FVector", R"({"X":1,"Y":2,"Z":3})",
               R"({"X":1.00005,"Y":2,"Z":3})");
    // 한 바퀴를 돈 각도는 같다.
    LogCompare(text, "CoreEquals", "FRotator", R"({"Pitch":0,"Yaw":0,"Roll":0})",
               R"({"Pitch":0,"Yaw":360,"Roll":0})");
    // 수는 정확히 견준다.
    LogCompare(text, "CoreEquals", "double", "1", "1.00005");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1, 0, 0, 1, 0));
}

// 덤프가 적는 칸의 차례와 상관없이 이은 칸과 상수 칸이 제자리에 놓인다.
TEST(UnrealExchangeRigCopy_PartsOfEulerTransforms) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Place", "FVector", R"({"X":1,"Y":2,"Z":3})");
    text.Event();
    text.Get("Place", "Place", "FVector");
    constexpr StringView Turned =
        R"({"Location":{"X":1,"Y":2,"Z":3},"Rotation":{"Pitch":0,"Yaw":90,"Roll":0},)"
        R"("Scale":{"X":2,"Y":2,"Z":2}})";
    LogCompare(text, "CoreEquals", "FEulerTransform",
               R"({"Location":{"X":0,"Y":0,"Z":0},"Rotation":{"Pitch":0,"Yaw":90,"Roll":0},)"
               R"("Scale":{"X":2,"Y":2,"Z":2}})",
               Turned);
    text.Link("Place.Value", "Same0.A.Location");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1));
}

// 수를 거쳐 다른 열거형이 된 상수는 이름이 아니라 값으로 찾는다.
TEST(UnrealExchangeRigCopy_CastsBetweenEnums) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Dispatch("Number", "CastEnumToInt", R"(In Value ESmall "Two"; Out Result int32)");
    text.Dispatch("Other", "CastIntToEnum", "In Value int32 0; Out Result EOther");
    text.Link("Number.Result", "Other.Value");
    LogCompare(text, "CoreEquals", "EOther", R"("Two")", R"("Second")");
    text.Link("Other.Result", "Same0.A");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1));
}

// 값을 적지 못한 배열 핀에도 이어진 원소가 있다. 없는 앞 원소는 기본값이다.
TEST(UnrealExchangeRigCopy_LinkedItemsWithoutValues) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "5");
    text.Event();
    text.Get("Speed", "Speed", "double");
    text.Dispatch("Make", "ArrayMake", "In Values double[]; Out Array double[]");
    text.Link("Speed.Value", "Make.Values.10");
    text.Link("Speed.Value", "Make.Values.2");
    text.Dispatch("Item", "ArrayGetAtIndex",
                  "In Array double[] []; In Index int32 10; Out Element double");
    text.Link("Make.Array", "Item.Array");
    text.Log("Item.Element");
    text.Dispatch("Before", "ArrayGetAtIndex",
                  "In Array double[] []; In Index int32 1; Out Element double");
    text.Link("Make.Array", "Before.Array");
    text.Log("Before.Element");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5, 0));
}

// UE에는 없는 고리다. 끝내고, 읽은 노드를 옮기지 못했다고 알린다.
TEST(UnrealExchangeRigCopy_StopsAtCycles) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Node("Bend", "Reroute", "", "IO Value FVector");
    for (const StringView part : {"X", "Y", "Z"}) {
        StringBuilder<> place(scene.allocator);
        CHECK(place.TryAppendFormat("Bend.Value.{}", part));
        text.Link("Bend.Value", place.View());
    }

    LogCompare(text, "CoreEquals", "FVector", R"({"X":1,"Y":2,"Z":3})", R"({"X":1,"Y":2,"Z":3})");
    text.Link("Bend.Value", "Same0.A");
    REQUIRE(scene.Import());
    CHECK(scene.Lost("Same0", Problem::Type) && scene.DisabledCount() == 1);
}

// 이어진 원소가 많아도 한 번에 읽는다.
TEST(UnrealExchangeRigCopy_ManyLinkedItems) {
    constexpr uint32 Count = 1000;
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "5");
    text.Event();
    text.Get("Speed", "Speed", "double");
    text.Dispatch("Make", "ArrayMake", "In Values double[]; Out Array double[]");
    for (uint32 index = 0; index < Count; ++index) {
        StringBuilder<> place(scene.allocator);
        CHECK(place.TryAppendFormat("Make.Values.{}", index));
        text.Link("Speed.Value", place.View());
    }

    text.Dispatch("Item", "ArrayGetAtIndex",
                  "In Array double[] []; In Index int32 999; Out Element double");
    text.Link("Make.Array", "Item.Array");
    text.Log("Item.Element");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5) && scene.Count("Rig.Array.Make") == 16);
}

} // namespace exchange_rig_copy_tests_file
