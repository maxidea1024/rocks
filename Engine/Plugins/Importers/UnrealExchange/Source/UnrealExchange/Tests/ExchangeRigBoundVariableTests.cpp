#include "ExchangeRigGraphTestSupport.h"

#include <Base/InitializerList.h>

// 교환 Control Rig의 함수가 rig의 변수를 바깥 변수로 쓰는 시험이다(Docs/Design/UnrealExchange
// 27.11절): 바꿔치는 동안의 입력, 이름이 같은 지역 변수, 값으로도 준 변수, 공개하지 않는 함수.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_bound_variable_tests_file {

namespace {

using Problem = ExchangeRigNodeProblem;

constexpr StringView Library = "/Game/A/Library.Library";
constexpr StringView Add = "/Script/RigVM.RigVMFunction_MathDoubleAdd";

// rig의 Speed를 적고 20으로 바꾸는 함수 Use다.
void WriteUse(RigGraphText& text) noexcept {
    text.Entry("Out ExecuteContext exec; OutVar Speed double Speed");
    text.Get("Speed", "Speed", "double");
    text.Log("Speed.Value");
    text.Set("Keep", "Speed", "double", "20");
    text.EndFunction("Use");
}

bool HasWarning(const RigGraphScene& scene, StringView node) noexcept {
    return scene.attempt->Has(node, ExchangeControlRigRow::Graphs);
}

} // namespace

// 바꿔치기 앞에서 입력을 읽는다. 이어진 변수가 바꿔치는 변수여도 부르기 전의 값이다.
TEST(UnrealExchangeRigBoundVariable_ReadsInputsBeforeTheSwap) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "2");
    text.Variable("Other", "double", "7");
    text.Variable("Third", "double", "3");
    text.Variable("Item", "FItem", R"({"Weight":1.5,"Count":4})");
    text.Event();
    text.Get("Speed", "Speed", "double");
    text.Get("Third", "Third", "double");
    text.Get("Item", "Item", "FItem");
    text.Node("Sum", "Unit", Add, "In A double 0; In B double 100; Out Result double");
    text.Link("Speed.Value", "Sum.A");
    text.Call("Use", "Use",
              "IO ExecuteContext exec; Var Speed double Other; In Value double 0; In Sum double 0; "
              "In Item FItem; In Rest double 6; IO Amount double 0");
    text.Link("Speed.Value", "Use.Value");
    text.Link("Sum.Result", "Use.Sum");
    text.Link("Item.Value", "Use.Item");
    text.Link("Third.Value", "Use.Amount");
    text.Get("After", "Third", "double");
    text.Get("Kept", "Speed", "double");
    text.Log("After.Value");
    text.Log("Kept.Value");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; OutVar Speed double Speed; Out Value double; Out Sum "
               "double; Out Item FItem; Out Rest double; Out Amount double");
    text.Get("Speed", "Speed", "double");
    text.Log("Speed.Value");
    text.Log("Entry.Value");
    text.Log("Entry.Sum");
    text.Log("Entry.Item.Weight");
    text.Log("Entry.Rest");
    text.Node("Next", "Unit", Add, "In A double 0; In B double 1; Out Result double");
    text.Link("Entry.Amount", "Next.A");
    text.Return("In ExecuteContext exec; In Amount double 0");
    text.Link("Next.Result", "Return.Amount");
    text.EndFunction("Use");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(7, 2, 102, 1.5, 6, 4, 2) && scene.Logs(7, 2, 102, 1.5, 6, 5, 2));
}

// 함수의 지역 변수가 이름이 같은 rig의 변수를 가려도, rig의 것으로 적힌 노드는 rig의 변수다.
TEST(UnrealExchangeRigBoundVariable_ReachesRigVariablesBehindLocals) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "2");
    text.Event();
    text.Call("Call", "Outer", "IO ExecuteContext exec; Var Speed double Speed");
    text.Get("After", "Speed", "double");
    text.Log("After.Value");
    text.EndGraph();
    text.Entry("Out ExecuteContext exec; OutVar Speed double Speed");
    text.Local("Speed", "double", "9");
    // rig의 log에 더하는 되적기도 지역 변수로 가지 않는다.
    text.Local("log", "double[]", "[]");
    text.Collapse("Box", "Box", "IO ExecuteContext exec");
    text.Get("Local", "Speed", "double", "Local");
    text.Log("Local.Value");
    text.EndFunction("Outer");
    // 접은 그래프에는 지역 변수가 없어 모두 rig의 변수다.
    text.Entry("Out ExecuteContext exec");
    text.Get("Speed", "Speed", "double");
    text.Log("Speed.Value");
    text.Set("Keep", "Speed", "double", "5");
    text.Return("In ExecuteContext exec");
    text.EndCollapse("Box");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2, 9, 5) && scene.Logs(5, 9, 5));
}

// 부르는 함수에 함수의 바깥 변수와 이름이 같은 지역 변수가 있다.
TEST(UnrealExchangeRigBoundVariable_BindsBehindLocals) {
    const struct {
        StringView bound;
        double seen;
        double speed;
        double other;
    } cases[] = {{"Speed", 2, 20, 7}, {"", 2, 20, 7}, {"Other", 7, 2, 20}};
    for (const auto& item : cases) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Variable("Speed", "double", "2");
        text.Variable("Other", "double", "7");
        text.Event();
        text.Call("Call", "Outer", "IO ExecuteContext exec; Var Other double Other");
        text.Get("Speed", "Speed", "double");
        text.Get("Other", "Other", "double");
        text.Log("Speed.Value");
        text.Log("Other.Value");
        text.EndGraph();
        text.Entry("Out ExecuteContext exec; OutVar Other double Other");
        text.Local("Speed", "double", "9");
        StringBuilder<> pins(scene.allocator);
        CHECK(pins.TryAppendFormat("IO ExecuteContext exec; Var Speed double {}", item.bound));
        text.Call("Use", "Use", pins.View());
        text.Get("Local", "Speed", "double", "Local");
        text.Log("Local.Value");
        text.EndFunction("Outer", {}, false);
        WriteUse(text);
        REQUIRE(scene.Start());
        CHECK(scene.Logs(item.seen, 9, item.speed, item.other));
    }
}

// 변수를 값과 바깥 변수로 함께 주면 UE의 입력은 변수 자신이다. 함수가 그 변수를 고치면 알린다.
TEST(UnrealExchangeRigBoundVariable_WarnsAboutValuesThatShareAVariable) {
    enum class Body : uint8 {
        Reads,
        Sets,
        Appends,
        CallsSetter,
        CallsReader
    };
    const struct {
        Body body;
        // 값으로 준 변수다.
        StringView given;
        StringView bound;
        bool isWarned;
    } cases[] = {
        {Body::Reads, "List", "List", false},       {Body::Sets, "List", "List", true},
        {Body::Appends, "List", "List", true},      {Body::CallsSetter, "List", "List", true},
        {Body::CallsReader, "List", "List", false}, {Body::Sets, "Rest", "List", false},
        {Body::Sets, "Rest", "Rest", true},
    };
    constexpr StringView Pins = "IO ExecuteContext exec; Var List double[] List";
    for (const auto& item : cases) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Variable("List", "double[]", "[1]");
        text.Variable("Rest", "double[]", "[2]");
        text.Event();
        text.Get("Given", item.given, "double[]");
        // Reroute는 변수를 그대로 건넨다.
        text.Node("Way", "Reroute", "", "IO Value double[] []");
        text.Link("Given.Value", "Way.Value");
        StringBuilder<> pins(scene.allocator);
        CHECK(pins.TryAppendFormat(
            "IO ExecuteContext exec; Var List double[] {}; In Value double[] []", item.bound));
        text.Call("Use", "Use", pins.View());
        text.Link("Way.Value", "Use.Value");
        text.EndGraph();

        text.Entry("Out ExecuteContext exec; OutVar List double[] List; Out Value double[]");
        text.Get("List", "List", "double[]");
        switch (item.body) {
        case Body::Reads:
            text.Set("Copy", "Rest", "double[]");
            text.Link("List.Value", "Copy.Value");
            break;
        case Body::Sets:
            text.Set("Keep", "List", "double[]", "[3]");
            break;
        case Body::Appends:
            text.Dispatch("More", "ArrayAdd",
                          "IO ExecuteContext exec; IO Array double[] []; In Element double 7; Out "
                          "Index int32");
            text.Join("More");
            text.Link("List.Value", "More.Array");
            break;
        case Body::CallsSetter:
            text.Call("Set", "Set", Pins);
            break;
        case Body::CallsReader:
            text.Call("Read", "Read", Pins);
            break;
        }

        text.EndFunction("Use");
        text.Entry("Out ExecuteContext exec; OutVar List double[] List");
        text.Set("Keep", "List", "double[]", "[3]");
        text.EndFunction("Set");
        text.Entry("Out ExecuteContext exec; OutVar List double[] List");
        text.Get("List", "List", "double[]");
        text.Set("Copy", "Rest", "double[]");
        text.Link("List.Value", "Copy.Value");
        text.EndFunction("Read");
        REQUIRE(scene.Import());
        CHECK(HasWarning(scene, "Use") == item.isWarned);
        CHECK(scene.DisabledCount() == 0);
        REQUIRE(scene.Load());
    }
}

// 다른 rig의 함수는 변수를 고치는지 보지 않고 알린다.
TEST(UnrealExchangeRigBoundVariable_WarnsAboutSharedValuesOfOtherRigs) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Variable("Speed", "double", "50");
    text.Entry("Out ExecuteContext exec; OutVar Speed double Speed; Out Value double");
    text.Get("Speed", "Speed", "double");
    text.Log("Speed.Value");
    text.Log("Entry.Value");
    text.EndFunction("Use");
    REQUIRE(scene.KeepAsLibrary(Library));

    text.Variable("Other", "double", "7");
    text.Variable("Third", "double", "8");
    text.Event();
    text.Get("Other", "Other", "double");
    for (const StringView name : {StringView("Shared"), StringView("Apart")}) {
        const bool isShared = name == "Shared";
        text.Call(name, "Use",
                  isShared ? StringView("IO ExecuteContext exec; Var Speed double Other; Var log "
                                        "double[] log; In Value double 0")
                           : StringView("IO ExecuteContext exec; Var Speed double Third; Var log "
                                        "double[] log; In Value double 0"),
                  Library);
        text.Link("Other.Value", isShared ? StringView("Shared.Value") : StringView("Apart.Value"));
    }

    REQUIRE(scene.Import());
    CHECK(HasWarning(scene, "Shared") && !HasWarning(scene, "Apart"));
    REQUIRE(scene.Load());
    CHECK(scene.Logs(7, 7, 8, 7));
}

// UE에서 쓰지 않던 변수를 쓰게 된 함수와 그것을 부르는 함수는 다른 rig가 부를 수 없다.
TEST(UnrealExchangeRigBoundVariable_HidesFunctionsThatNeedOtherVariables) {
    const struct {
        StringView function;
        StringView pins;
        bool isPublic;
    } cases[] = {
        // Speed를 바꿔치지만 그것이 바깥 변수가 아니다.
        {"Swaps", "IO ExecuteContext exec; Var Other double First; Var log double[] log", false},
        {"CallsSwaps", "IO ExecuteContext exec; Var Other double First; Var log double[] log",
         false},
        // Speed도 바깥 변수다.
        {"Gives",
         "IO ExecuteContext exec; Var Speed double Second; Var Other double First; Var log "
         "double[] log",
         true},
        {"Use", "IO ExecuteContext exec; Var Speed double First; Var log double[] log", true},
    };
    for (const auto& item : cases) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        RigGraphText& text = scene.text;
        text.Variable("Speed", "double", "50");
        text.Variable("Other", "double", "60");
        WriteUse(text);
        text.Entry("Out ExecuteContext exec; OutVar Other double Other");
        text.Call("Use", "Use", "IO ExecuteContext exec; Var Speed double Other", Library);
        text.EndFunction("Swaps");
        text.Entry("Out ExecuteContext exec; OutVar Other double Other");
        text.Call("Inner", "Swaps", "IO ExecuteContext exec; Var Other double Other", Library);
        text.EndFunction("CallsSwaps");
        text.Entry("Out ExecuteContext exec; OutVar Speed double Speed; OutVar Other double Other");
        text.Call("Use", "Use", "IO ExecuteContext exec; Var Speed double Other", Library);
        text.EndFunction("Gives");
        REQUIRE(scene.KeepAsLibrary(Library));
        CHECK(HasWarning(scene, "Swaps") && HasWarning(scene, "CallsSwaps") &&
              !HasWarning(scene, "Gives") && !HasWarning(scene, "Use"));

        text.Variable("First", "double", "1");
        text.Variable("Second", "double", "2");
        text.Event();
        text.Call("Call", item.function, item.pins, Library);
        text.Get("First", "First", "double");
        text.Get("Second", "Second", "double");
        text.Log("First.Value");
        text.Log("Second.Value");
        REQUIRE(scene.Import());
        CHECK(scene.Lost("Call", Problem::MissingFunction) != item.isPublic);
        REQUIRE(scene.Load());
        CHECK(item.isPublic ? scene.Logs(1, 20, 2) : scene.Logs());
    }
}

} // namespace exchange_rig_bound_variable_tests_file
