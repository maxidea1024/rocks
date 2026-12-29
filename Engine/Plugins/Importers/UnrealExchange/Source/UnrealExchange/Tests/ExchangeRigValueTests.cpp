#include "ExchangeRigGraphTestSupport.h"

#include <Base/InitializerList.h>

// 교환 Control Rig의 값을 옮기는 시험이다(Docs/Design/UnrealExchange 27.6절, 27.8절): 변수, 구조의
// 칸, 일부만 이어진 핀, 고르고 견주는 노드, 배열. 옮긴 그래프를 돌려 값을 본다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_value_tests_file {

namespace {

using Problem = ExchangeRigNodeProblem;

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

// 참이면 yes, 거짓이면 no를 적는다.
void LogBool(RigGraphText& text, StringView from, StringView yes, StringView no) noexcept {
    StringBuilder<> name(text.allocator);
    StringBuilder<> pins(text.allocator);
    CHECK(name.TryAppendFormat("Bool{}", text.logCount) &&
          pins.TryAppendFormat("In Condition bool false; In True double {}; In False double {}; "
                               "Out Result double",
                               yes, no));
    text.Dispatch(name.View(), "If", pins.View());
    StringBuilder<> condition(text.allocator);
    StringBuilder<> result(text.allocator);
    CHECK(condition.TryAppendFormat("{}.Condition", name.View()) &&
          result.TryAppendFormat("{}.Result", name.View()));
    text.Link(from, condition.View());
    text.Log(result.View());
}

} // namespace

TEST(UnrealExchangeRigValue_Variables) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Item", "FItem", R"({"Weight": 2.5, "Count": 4})");
    text.Variable("Place", "FVector", R"({"X": 1, "Y": 2, "Z": 3})");
    text.Variable("Speed", "double", "7");
    text.Event();
    // 구조의 변수는 칸마다 변수다. 읽기도 칸마다다.
    text.Get("Item", "Item", "FItem");
    text.Log("Item.Value.Weight");
    LogInt(text, "Item.Value.Count");
    // 칸 하나만 이으면 나머지 칸은 적힌 값이다.
    text.Get("Speed", "speed", "double");
    text.Set("SetItem", "Item", "FItem", R"({"Weight":0,"Count":6})");
    text.Link("Speed.Value", "SetItem.Value.Weight");
    text.Log("Item.Value.Weight");
    LogInt(text, "Item.Value.Count");
    text.Set("SetPlace", "Place", "FVector", R"({"X":0,"Y":8,"Z":9})");
    text.Link("Speed.Value", "SetPlace.Value.X");
    text.Get("Place", "Place", "FVector");
    text.Log("Place.Value.X");
    text.Log("Place.Value.Y");
    // 통째로 이은 것도 칸마다 옮긴다.
    text.Set("SetWhole", "Item", "FItem");
    text.Link("Item.Value", "SetWhole.Value");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2.5, 4, 7, 6, 7, 8));
    // 변수는 다음 프레임까지 남는다.
    CHECK(scene.Logs(7, 6, 7, 6, 7, 8));
}

// 변환의 회전에는 성분 핀이 없어 바꾸는 노드를 끼운다.
TEST(UnrealExchangeRigValue_TransformParts) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    constexpr StringView Start =
        R"({"Rotation":{"X":0,"Y":0,"Z":1,"W":0},"Translation":{"X":1,"Y":2,"Z":3},)"
        R"("Scale3D":{"X":1,"Y":4,"Z":1}})";
    text.Variable("Pose", "FTransform", Start);
    text.Variable("Speed", "double", "5");
    text.Event();
    text.Get("Pose", "Pose", "FTransform");
    text.Get("Speed", "Speed", "double");
    text.Log("Pose.Value.Translation.Y");
    text.Log("Pose.Value.Scale3D.Y");
    text.Log("Pose.Value.Rotation.Z");
    text.Set("SetPose", "Pose", "FTransform", Start);
    text.Link("Speed.Value", "SetPose.Value.Translation.Z");
    text.Link("Pose.Value.Rotation", "SetPose.Value.Rotation");
    text.Log("Pose.Value.Translation.Z");
    text.Log("Pose.Value.Translation.X");
    text.Log("Pose.Value.Rotation.Z");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2, 4, 1, 5, 1, 1));
}

TEST(UnrealExchangeRigValue_ChoosesAndCompares) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Flag", "bool", "true");
    text.Variable("Item", "FItem", R"({"Weight": 2.5, "Count": 4})");
    text.Variable("Index", "int32", "1");
    text.Event();
    text.Get("Flag", "Flag", "bool");
    text.Get("Item", "Item", "FItem");
    text.Get("Index", "Index", "int32");
    text.Dispatch("If", "If",
                  R"(In Condition bool false; In True FItem {"Weight":0,"Count":0}; )"
                  R"(In False FItem {"Weight":9,"Count":9}; Out Result FItem)");
    text.Link("Flag.Value", "If.Condition");
    text.Link("Item.Value", "If.True");
    text.Log("If.Result.Weight");
    LogInt(text, "If.Result.Count");
    constexpr StringView SelectPins =
        "In Index int32 0; In Values double[] [10,20,30]; Out Result double";
    text.Dispatch("Select", "SelectInt32", SelectPins);
    text.Link("Index.Value", "Select.Index");
    text.Link("Item.Value.Weight", "Select.Values.2");
    text.Log("Select.Result");
    text.Set("SetIndex", "Index", "int32", "2");
    // 값 노드는 처음 쓸 때 한 번 셈한다.
    text.Log("Select.Result");
    text.Dispatch("Later", "SelectInt32", SelectPins);
    text.Link("Index.Value", "Later.Index");
    text.Link("Item.Value.Weight", "Later.Values.2");
    text.Log("Later.Result");
    // 범위 밖이면 0번이다.
    text.Set("SetFar", "Index", "int32", "-1");
    text.Dispatch("Far", "SelectInt32", SelectPins);
    text.Link("Index.Value", "Far.Index");
    text.Log("Far.Result");
    text.Dispatch("Same", "CoreEquals",
                  R"(In A FItem {"Weight":2.5,"Count":4}; In B FItem {"Weight":0,"Count":0}; )"
                  "Out Result bool");
    text.Link("Item.Value", "Same.B");
    LogBool(text, "Same.Result", "1", "0");
    text.Dispatch("Differs", "CoreNotEquals",
                  R"(In A FItem {"Weight":2.5,"Count":5}; In B FItem {"Weight":0,"Count":0}; )"
                  "Out Result bool");
    text.Link("Item.Value", "Differs.B");
    LogBool(text, "Differs.Result", "1", "0");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2.5, 4, 20, 20, 2.5, 10, 1, 1));
}

// 노드가 되지 않고 식으로 풀리는 것들이다.
TEST(UnrealExchangeRigValue_Expressions) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "5");
    text.Event();
    text.Get("Speed", "Speed", "double");
    text.Dispatch("Make", "MakeStruct",
                  R"(In Elements FItem {"Weight":1,"Count":3}; Out Struct FItem)");
    text.Link("Speed.Value", "Make.Elements.Weight");
    text.Node("Bend", "Reroute", "", "IO Value FItem");
    text.Link("Make.Struct", "Bend.Value");
    text.Dispatch("Break", "BreakStruct", "In Struct FItem; Out Elements FItem");
    text.Link("Bend.Value", "Break.Struct");
    text.Log("Break.Elements.Weight");
    LogInt(text, "Break.Elements.Count");
    text.Node("Mode", "Enum", "", R"(Const EnumValue EMode "High"; Out EnumIndex int32)");
    LogInt(text, "Mode.EnumIndex");
    text.Dispatch("Cast", "CastEnumToInt", R"(In Value ESmall "Two"; Out Result int32)");
    LogInt(text, "Cast.Result");
    text.Dispatch("Constant", "Constant", "IO Value double 6");
    text.Log("Constant.Value");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5, 3, 5, 2, 6));
    // 재경유와 구조의 조립은 노드를 남기지 않는다. 변수를 읽는 칸은 묶을 때의 값으로 굳힌다.
    CHECK(scene.Count("Rig.GetVariable") == 6 && scene.Count("Rig.Array.Make") == 0);
}

// 이어진 상수만 받은 Any는 UE의 타입을 정한다. 요소는 이름이 이어지면 Make Item으로 만든다.
TEST(UnrealExchangeRigValue_Elements) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Name", "FName", R"("hand")");
    text.Event();
    text.Get("Name", "Name", "FName");
    text.Dispatch("Same", "CoreEquals",
                  R"(In A FRigElementKey {"Type":"Bone","Name":"root"}; )"
                  R"(In B FRigElementKey {"Type":"Bone","Name":"hand"}; Out Result bool)");
    text.Link("Name.Value", "Same.A.Name");
    LogBool(text, "Same.Result", "1", "0");
    text.Dispatch("Plain", "CoreEquals",
                  R"(In A FRigElementKey {"Type":"Bone","Name":"root"}; )"
                  R"(In B FRigElementKey {"Type":"Bone","Name":"hand"}; Out Result bool)");
    LogBool(text, "Plain.Result", "1", "0");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1, 0) && scene.Count("Rig.MakeItem") == 1);

    // 종류가 이어진 요소는 만들지 못한다.
    RigGraphScene kind;
    REQUIRE(kind.ready);
    kind.text.Event();
    kind.text.Dispatch("Kind", "Constant",
                       R"(IO Value FRigElementKey {"Type":"Bone","Name":"hand"})");
    kind.text.Dispatch("Other", "ArrayGetAtIndex",
                       R"(In Array FRigElementKey[] [{"Type":"Bone","Name":"a"}]; )"
                       "In Index int32 0; Out Element FRigElementKey");
    kind.text.Dispatch("Same", "CoreEquals",
                       R"(In A FRigElementKey {"Type":"Bone","Name":"root"}; )"
                       R"(In B FRigElementKey {"Type":"Bone","Name":"hand"}; Out Result bool)");
    kind.text.Link("Other.Element.Type", "Same.A.Type");
    kind.text.Link("Kind.Value.Name", "Same.B.Name");
    LogBool(kind.text, "Same.Result", "1", "0");
    REQUIRE(kind.Import());
    CHECK(kind.Lost("Same", Problem::Type) && kind.DisabledCount() == 1);
}

TEST(UnrealExchangeRigValue_EditsArrays) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Values", "double[]", "[1,2,3]");
    text.Event();
    text.Get("Values", "Values", "double[]");
    const struct {
        StringView type;
        StringView pins;
    } edits[] = {
        // 1 2 3 → 1 9 3
        {"ArraySetAtIndex", "; In Index int32 1; In Element double 9"},
        // 1 9 8 3
        {"ArrayInsert", "; In Index int32 2; In Element double 8"},
        // 9 8 3
        {"ArrayRemove", "; In Index int32 0"},
        // 3 8 9
        {"ArrayReverse", ""},
        // 3 8 9 4 3
        {"ArrayAppend", "; In Other double[] [4,3]"},
        // 3 8 9 4 5
        {"ArrayUnion", "; In Other double[] [9,5]"},
        // 3 8 9 4
        {"ArraySetNum", "; In Num int32 4"},
    };
    uint32 number = 0;
    for (const auto& edit : edits) {
        StringBuilder<> name(scene.allocator);
        StringBuilder<> pins(scene.allocator);
        StringBuilder<> array(scene.allocator);
        CHECK(name.TryAppendFormat("Edit{}", number++) &&
              pins.TryAppendFormat("IO ExecuteContext exec; IO Array double[] []{}", edit.pins) &&
              array.TryAppendFormat("{}.Array", name.View()));
        text.Dispatch(name.View(), edit.type, pins.View());
        text.Join(name.View());
        // 어느 노드에 이어도 고치는 것은 같은 변수다.
        text.Link(number % 2 == 0 ? StringView("Edit0.Array") : StringView("Values.Value"),
                  array.View());
    }

    text.Dispatch("Each", "ArrayIterator",
                  "IO ExecuteContext exec; In Array double[] []; Out Element double; Out Index "
                  "int32; Out Count int32; Out Ratio float; Out Completed exec");
    text.Join("Each");
    text.Link("Values.Value", "Each.Array");
    text.Log("Each.Element");
    text.From("Each.Completed");
    text.Dispatch("Init", "ArrayInit",
                  "IO ExecuteContext exec; IO Array double[] []; In Num int32 2; In Element "
                  "double 6");
    text.Join("Init");
    text.Link("Values.Value", "Init.Array");
    text.Dispatch("Item", "ArrayGetAtIndex",
                  "In Array double[] []; In Index int32 1; Out Element double");
    text.Link("Values.Value", "Item.Array");
    text.Log("Item.Element");
    text.Dispatch("Reset", "ArrayReset", "IO ExecuteContext exec; IO Array double[] []");
    text.Join("Reset");
    text.Link("Values.Value", "Reset.Array");
    text.Dispatch("Empty", "ArrayIsEmpty", "In Array double[] []; Out IsEmpty bool");
    text.Link("Values.Value", "Empty.Array");
    LogBool(text, "Empty.IsEmpty", "1", "0");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(3, 8, 9, 4, 6, 1));
}

TEST(UnrealExchangeRigValue_ReadsArrays) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "5");
    text.Event();
    text.Get("Speed", "Speed", "double");
    text.Dispatch("Make", "ArrayMake", "In Values double[] [1,2,3]; Out Array double[]");
    text.Link("Speed.Value", "Make.Values.1");
    text.Dispatch("Clone", "ArrayClone", "In Array double[] []; Out Clone double[]");
    text.Link("Make.Array", "Clone.Array");
    text.Dispatch("Find", "ArrayFind",
                  "In Array double[] []; In Element double 5; Out Index int32; Out Success bool");
    text.Link("Clone.Clone", "Find.Array");
    LogInt(text, "Find.Index");
    LogBool(text, "Find.Success", "1", "0");
    text.Dispatch("Shared", "ArrayIntersection",
                  "In Array double[] []; In Other double[] [3,1,7]; Out Result double[]");
    text.Link("Make.Array", "Shared.Array");
    text.Dispatch("SharedNum", "ArrayGetNum", "In Array double[] []; Out Num int32");
    text.Link("Shared.Result", "SharedNum.Array");
    LogInt(text, "SharedNum.Num");
    // 한쪽에만 있는 것이다: 5와 7이다.
    text.Dispatch("Single", "ArrayDifference",
                  "In Array double[] []; In Other double[] [3,1,7]; Out Result double[]");
    text.Link("Make.Array", "Single.Array");
    text.Dispatch("SingleNum", "ArrayGetNum", "In Array double[] []; Out Num int32");
    text.Link("Single.Result", "SingleNum.Array");
    LogInt(text, "SingleNum.Num");
    // 구조의 배열은 칸마다 배열이다. 원소 하나의 칸 하나만 이을 수 있다.
    text.Dispatch("Items", "ArrayMake",
                  R"(In Values FItem[] [{"Weight":1,"Count":1},{"Weight":2,"Count":2}]; )"
                  "Out Array FItem[]");
    text.Link("Speed.Value", "Items.Values.1.Weight");
    text.Dispatch("Second", "ArrayGetAtIndex",
                  "In Array FItem[] []; In Index int32 1; Out Element FItem");
    text.Link("Items.Array", "Second.Array");
    text.Log("Second.Element.Weight");
    LogInt(text, "Second.Element.Count");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1, 1, 2, 2, 5, 2));
}

// 한 노드로 이을 수 있는 원소보다 많으면 나눠 만들어 잇는다.
TEST(UnrealExchangeRigValue_MakesLongArrays) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "5");
    text.Event();
    text.Get("Speed", "Speed", "double");
    StringBuilder<> pins(scene.allocator);
    CHECK(pins.TryAppend("In Values double[] [0"));
    for (uint32 index = 1; index < 130; ++index) {
        CHECK(pins.TryAppendFormat(",{}", index));
    }

    CHECK(pins.TryAppend("]; Out Array double[]"));
    text.Dispatch("Make", "ArrayMake", pins.View());
    text.Link("Speed.Value", "Make.Values.64");
    for (const uint32 index : {63u, 64u, 128u, 129u}) {
        StringBuilder<> name(scene.allocator);
        StringBuilder<> item(scene.allocator);
        StringBuilder<> array(scene.allocator);
        StringBuilder<> element(scene.allocator);
        CHECK(name.TryAppendFormat("Item{}", index) &&
              item.TryAppendFormat("In Array double[] []; In Index int32 {}; Out Element double",
                                   index) &&
              array.TryAppendFormat("Item{}.Array", index) &&
              element.TryAppendFormat("Item{}.Element", index));
        text.Dispatch(name.View(), "ArrayGetAtIndex", item.View());
        text.Link("Make.Array", array.View());
        text.Log(element.View());
    }

    REQUIRE(scene.Start());
    CHECK(scene.Logs(63, 5, 128, 129) && scene.Count("Rig.Array.Make") == 3 &&
          scene.Count("Rig.Array.Join") == 2);
}

} // namespace exchange_rig_value_tests_file
