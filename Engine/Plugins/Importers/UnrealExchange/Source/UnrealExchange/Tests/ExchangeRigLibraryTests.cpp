#include "ExchangeRigGraphTestSupport.h"

#include <Base/InitializerList.h>

// 교환 Control Rig가 다른 rig의 함수를 부르는 시험이다(Docs/Design/UnrealExchange 27.11절): 부르기,
// 비공개 함수와 없는 rig, 변수 잇기의 표.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_library_tests_file {

namespace {

using Problem = ExchangeRigNodeProblem;

constexpr StringView Library = "/Game/A/Library.Library";
constexpr StringView Add = "/Script/RigVM.RigVMFunction_MathDoubleAdd";
constexpr StringView ShiftPins = "IO ExecuteContext exec; In Value double 5; Out Result double";

// 받은 값에 number를 더해 내는 함수다.
void WriteShift(RigGraphText& text, StringView name, StringView number,
                bool isPublic = true) noexcept {
    StringBuilder<> pins(text.allocator);
    CHECK(pins.TryAppendFormat("In A double 0; In B double {}; Out Result double", number));
    text.Entry("Out ExecuteContext exec; Out Value double");
    text.Node("Add", "Unit", Add, pins.View());
    text.Link("Entry.Value", "Add.A");
    text.Return("In ExecuteContext exec; In Result double 0");
    text.Link("Add.Result", "Return.Result");
    text.EndFunction(name, ShiftPins, isPublic);
}

// 변수 Speed를 적고 1을 더하는 함수 Use가 든 rig를 만든다. isPure면 값만 낸다.
bool KeepUse(RigGraphScene& scene, bool isPure) noexcept {
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "50");
    text.Entry(isPure ? StringView("OutVar Speed double Speed")
                      : StringView("Out ExecuteContext exec; OutVar Speed double Speed"));
    text.Get("Speed", "Speed", "double");
    if (!isPure) {
        text.Node("Add", "Unit", Add, "In A double 0; In B double 1; Out Result double");
        text.Link("Speed.Value", "Add.A");
        text.Set("Keep", "Speed", "double", "0");
        text.Link("Add.Result", "Keep.Value");
    }

    text.Return(isPure ? StringView("In Result double 0")
                       : StringView("In ExecuteContext exec; In Result double 0"));
    text.Link("Speed.Value", "Return.Result");
    text.EndFunction("Use");
    return scene.KeepAsLibrary(Library);
}

} // namespace

TEST(UnrealExchangeRigLibrary_CallsOtherRigs) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    WriteShift(text, "Ten", "10");
    REQUIRE(scene.KeepAsLibrary("/Game/A/Base.Base"));

    // 라이브러리의 함수가 자기 비공개 함수와 또 다른 rig의 함수를 부른다.
    text.Entry("Out ExecuteContext exec; Out Value double");
    text.Call("Ten", "Ten", ShiftPins, "/Game/A/Base.Base");
    text.Link("Entry.Value", "Ten.Value");
    text.Call("One", "One", ShiftPins, Library);
    text.Link("Ten.Result", "One.Value");
    text.Return("In ExecuteContext exec; In Result double 0");
    text.Link("One.Result", "Return.Result");
    text.EndFunction("Eleven");
    WriteShift(text, "One", "1", false);
    REQUIRE(scene.KeepAsLibrary(Library));

    text.Event();
    text.Call("Call", "Eleven", ShiftPins, Library);
    text.Log("Call.Result");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(16) && scene.Rig().document.graphs.Size() == 1);
}

TEST(UnrealExchangeRigLibrary_FindsWrongCalls) {
    const struct {
        StringView owner;
        StringView function;
        StringView pins;
    } cases[] = {
        {"/Game/A/Nobody.Nobody", "One", ShiftPins},
        {Library, "Nobody", ShiftPins},
        {Library, "Private", ShiftPins},
        // 옮기지 못한 노드가 든 함수는 공개하지 않는다.
        {Library, "Broken", ShiftPins},
        {Library, "CallsBroken", ShiftPins},
        {Library, "One", "IO ExecuteContext exec; In Value double 1; Out Other double"},
    };
    for (const auto& item : cases) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        WriteShift(text, "One", "1");
        WriteShift(text, "Private", "1", false);
        text.Entry("Out ExecuteContext exec; Out Value double");
        text.Node("Strange", "Unit", "/Script/Other.RigUnit_Unknown", "IO ExecuteContext exec");
        text.Join("Strange");
        text.Return("In ExecuteContext exec; In Result double 0");
        text.EndFunction("Broken");
        text.Entry("Out ExecuteContext exec; Out Value double");
        text.Call("Broken", "Broken", ShiftPins, Library);
        text.Return("In ExecuteContext exec; In Result double 0");
        text.EndFunction("CallsBroken");
        REQUIRE(scene.KeepAsLibrary(Library));

        text.Event();
        text.Call("Call", item.function, item.pins, item.owner);
        REQUIRE(scene.Import());
        CHECK(scene.Lost("Call", Problem::MissingFunction) && scene.DisabledCount() == 1);
        REQUIRE(scene.Load());
        CHECK(scene.Logs());
    }
}

// 묶은 바깥 변수의 표다. Use는 Speed에 1을 더하고 그 값을 낸다.
TEST(UnrealExchangeRigLibrary_BindsVariables) {
    const struct {
        StringView bound;
        double seen;
        // 부른 뒤의 값이다. 처음에는 Other가 7, Item.Weight가 1.5, Place.X가 1이다.
        double other;
        double weight;
        double x;
        bool isLost;
        bool isCopied;
    } cases[] = {
        {"Other", 8, 8, 1.5, 1, false, false},
        // 구조 변수의 칸은 Rocks에서 변수다.
        {"Item.Weight", 2.5, 7, 2.5, 1, false, false},
        // 그 밖의 성분은 베껴서 넘긴다. 함수가 고친 값은 돌아오지 않는다.
        {"Place.X", 2, 7, 1.5, 1, false, true},
        {"", 0, 0, 0, 0, true, false},
        // 함수가 든 rig의 변수는 이 rig에 없다.
        {"Speed", 0, 0, 0, 0, true, false},
        {"Item", 0, 0, 0, 0, true, false},
        {"Place", 0, 0, 0, 0, true, false},
        {"Place.W", 0, 0, 0, 0, true, false},
        {"Number", 0, 0, 0, 0, true, false},
    };
    for (const auto& item : cases) {
        RigGraphScene scene;
        REQUIRE(scene.ready && KeepUse(scene, false));
        RigGraphText& text = scene.text;
        text.Variable("Other", "double", "7");
        text.Variable("Number", "int32", "7");
        text.Variable("Item", "FItem", R"({"Weight":1.5,"Count":2})");
        text.Variable("Place", "FVector", R"({"X":1,"Y":2,"Z":3})");
        text.Event();
        StringBuilder<> pins(scene.allocator);
        CHECK(pins.TryAppendFormat("IO ExecuteContext exec; Var Speed double {}; Out Result double",
                                   item.bound));
        text.Call("Use", "Use", pins.View(), Library);
        text.Log("Use.Result");
        text.Get("Other", "Other", "double");
        text.Get("Item", "Item", "FItem");
        text.Get("Place", "Place", "FVector");
        text.Log("Other.Value");
        text.Log("Item.Value.Weight");
        text.Log("Place.Value.X");
        REQUIRE(scene.Import());
        if (item.isLost) {
            CHECK(scene.Lost("Use", Problem::Type) && scene.DisabledCount() == 1);
            continue;
        }

        CHECK(scene.attempt->Has("Use", ExchangeControlRigRow::Graphs) == item.isCopied &&
              scene.attempt->rig.Warnings().Size() == (item.isCopied ? 1u : 0u));
        REQUIRE(scene.Load());
        CHECK(scene.Logs(item.seen, item.other, item.weight, item.x));
    }
}

// 값 함수는 변수만 이을 수 있다. 앞에서 담을 자리가 없다.
TEST(UnrealExchangeRigLibrary_BindsVariablesOfValues) {
    for (const bool isPart : {false, true}) {
        RigGraphScene scene;
        REQUIRE(scene.ready && KeepUse(scene, true));
        RigGraphText& text = scene.text;
        text.Variable("Other", "double", "7");
        text.Variable("Place", "FVector", R"({"X":1,"Y":2,"Z":3})");
        text.Event();
        text.Call("Use", "Use",
                  isPart ? StringView("Var Speed double Place.X; Out Result double")
                         : StringView("Var Speed double Other; Out Result double"),
                  Library);
        text.Log("Use.Result");
        REQUIRE(scene.Import());
        CHECK(scene.Lost("Use", Problem::Type) == isPart);
        REQUIRE(scene.Load());
        CHECK(isPart ? scene.Logs() : scene.Logs(7));
    }
}

// 구조 변수를 통째로 묶으면 칸마다 잇는다. 지역 변수에는 묶을 수 없다.
TEST(UnrealExchangeRigLibrary_BindsStructs) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Item", "FItem", R"({"Weight":0,"Count":0})");
    text.Entry("Out ExecuteContext exec; OutVar Item FItem Item");
    text.Get("Item", "Item", "FItem");
    text.Return("In ExecuteContext exec; In Result double 0");
    text.Link("Item.Value.Weight", "Return.Result");
    text.EndFunction("Weigh");
    REQUIRE(scene.KeepAsLibrary(Library));

    text.Variable("Box", "FItem", R"({"Weight":1.5,"Count":2})");
    text.Event();
    text.Call("Weigh", "Weigh", "IO ExecuteContext exec; Var Item FItem Box; Out Result double",
              Library);
    text.Log("Weigh.Result");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec");
    text.Local("Box", "FItem", R"({"Weight":9,"Count":2})");
    text.Call("Hidden", "Weigh", "IO ExecuteContext exec; Var Item FItem Box; Out Result double",
              Library);
    text.EndFunction("Unused");
    REQUIRE(scene.Import());
    CHECK(scene.Lost("Hidden", Problem::Type) && scene.DisabledCount() == 0);
    REQUIRE(scene.Load());
    CHECK(scene.Logs(1.5));
}

} // namespace exchange_rig_library_tests_file
