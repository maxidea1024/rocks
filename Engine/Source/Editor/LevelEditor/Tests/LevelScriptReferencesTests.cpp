#include "../Private/LevelScript/LevelScriptReferences.h"
#include "LevelScriptStageTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 고른 Actor를 레벨 스크립트에 넣는 명령의 시험이다(Docs/Design/LevelScript 11.10절 "참조와 이벤트
// 추가"): 필드 넣기와 지정, 겹친 이름, 이름 묻기, 있는 필드와 기다리는 필드 쓰기, 이벤트, 할 수
// 없는 까닭.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_script_references_tests_file {

using namespace level_script_test;
using editor::LevelScriptActorEvent;
using editor::LevelScriptReferences;

namespace {

constexpr usize AddButton = 0;
constexpr usize CancelButton = 1;
constexpr StringView CannotEditNotice = "Could not edit the level script";
constexpr StringView AskReference = "levelScript/addReference";
constexpr StringView AskEvent = "levelScript/addEvent";
constexpr StringView GateReference = "\"name\":\"Gate\",\"type\":\"Actor\"";
constexpr StringView ActorEvent = "TriggerEntered";
// 이름에 쓸 수 없는 한글 이름이다.
constexpr StringView KoreanLabel = "\xEB\xAC\xB8";

struct ReferencesBench {
    explicit ReferencesBench(AssetEnv& env, StageGate where = StageGate::Script) noexcept
        : stage(env, where), references(env.allocator) {
    }

    ~ReferencesBench() noexcept {
        references.Detach();
    }

    LevelScriptBench& Bench() noexcept {
        return stage.bench;
    }

    void Add(ObjectHandle actor, StringView event = {}) noexcept {
        references.Add(Bench().context, *Bench().context.window, actor, event);
    }

    bool Refused(StringView reason) noexcept {
        const usize count = Bench().list->Count();
        return count != 0 && NoticeText(*Bench().list, count - 1) == CannotEditNotice &&
               NoticeSubText(*Bench().list, count - 1).Contains(reason);
    }

    bool Because(StringView reason) noexcept {
        const Text why = LevelScriptReferences::WhyNot(Bench().context, stage.gate);
        return why.SourcePattern() == reason;
    }

    StageBench stage;
    LevelScriptReferences references;
};

} // namespace

TEST(LevelScriptReferences_AddsAFieldAndSetsIt) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReferencesBench adds(env);
    CHECK(LevelScriptReferences::WhyNot(adds.Bench().context, adds.stage.gate).IsEmpty());
    adds.Add(adds.stage.gate);
    CHECK(adds.references.Dialog() == nullptr);
    CHECK(adds.Bench().launcher.launches == 1);
    CHECK(adds.stage.Asked(AskReference, GateReference));
    // 클래스에 필드가 이미 있으므로 바로 지정한다.
    CHECK(adds.references.WaitCount() == 0);
    CHECK(adds.stage.Pointed() == adds.stage.gate);
    CHECK(adds.Bench().list->Count() == 0);
}

TEST(LevelScriptReferences_ReusesTheWaitingField) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReferencesBench adds(env, StageGate::None);
    adds.Add(adds.stage.gate);
    CHECK(adds.references.WaitCount() == 1);
    REQUIRE(adds.Bench().list->Count() == 1);
    CHECK(NoticeText(*adds.Bench().list, 0) ==
          "Waiting for the level script field Gate to compile");

    // 같은 Actor는 기다리는 필드를 쓴다.
    adds.Add(adds.stage.gate, ActorEvent);
    CHECK(adds.references.WaitCount() == 1);
    CHECK(adds.Bench().launcher.launches == 2);
    CHECK(adds.stage.Asked(AskEvent, "\"field\":\"Gate\",\"event\":\"TriggerEntered\""));
    CHECK(adds.stage.Asked(AskEvent, GateReference));

    // 이름이 같은 다른 Actor는 번호를 붙인다. 원문을 저장하지 않았어도 겹치지 않는다.
    adds.Add(adds.stage.Spawn("Gate"));
    CHECK(adds.references.WaitCount() == 2);
    CHECK(adds.stage.Asked(AskReference, "\"name\":\"Gate2\""));

    // 대소문자만 다른 이름도 겹친다. Sparks는 대소문자를 무시하고 견준다.
    adds.Add(adds.stage.Spawn("GATE"));
    CHECK(adds.references.WaitCount() == 3);
    CHECK(adds.stage.Asked(AskReference, "\"name\":\"GATE3\""));

    // 레벨을 닫으면 모두 끝난다.
    REQUIRE(adds.Bench().scene.levels->Close(true));
    adds.references.Update();
    CHECK(adds.references.WaitCount() == 0);
    CHECK(!adds.references.NeedsFrames());
}

TEST(LevelScriptReferences_NumbersATakenName) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReferencesBench adds(env);
    adds.stage.Write("class Main : LevelScript {\n    var Gate: int = 1;\n}\n");
    adds.Add(adds.stage.gate);
    CHECK(adds.stage.Asked(AskReference, "\"name\":\"Gate2\""));
    CHECK(adds.references.WaitCount() == 1);

    // 보이는 타입의 이름도 필드 이름으로 쓸 수 없다.
    adds.Add(adds.stage.Spawn("Actor"));
    CHECK(adds.stage.Asked(AskReference, "\"name\":\"Actor2\""));

    // 원문에 이미 있는 같은 필드도 다른 Actor의 것일 수 있어 쓰지 않는다.
    adds.references.Detach();
    adds.stage.Write(StageGateSource);
    adds.Add(adds.stage.gate);
    CHECK(adds.stage.Asked(AskReference, "\"name\":\"Gate2\""));
}

TEST(LevelScriptReferences_UsesTheFieldOfTheActor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReferencesBench adds(env);
    adds.stage.Write(StageGateSource);
    adds.stage.Point(adds.stage.gate);
    adds.Add(adds.stage.gate);
    CHECK(adds.Bench().launcher.launches == 1);
    CHECK(adds.stage.Asked(AskReference, GateReference));
    CHECK(adds.references.WaitCount() == 0);

    adds.Add(adds.stage.gate, ActorEvent);
    CHECK(adds.stage.Asked(AskEvent, "\"field\":\"Gate\",\"event\":\"TriggerEntered\""));
    CHECK(adds.references.WaitCount() == 0);
    CHECK(adds.Bench().list->Count() == 0);
}

TEST(LevelScriptReferences_UsesANativeFieldSparksKnows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReferencesBench adds(env, StageGate::Native);
    adds.stage.ExposeBase();
    adds.stage.Write(StageBaseSource);
    adds.stage.Point(adds.stage.gate);
    // 원문에 넣을 것이 없다. 파일만 연다.
    adds.Add(adds.stage.gate);
    CHECK(adds.Bench().launcher.launches == 1);
    CHECK(adds.stage.Asked(AskReference, GateReference));
    adds.Add(adds.stage.gate, ActorEvent);
    CHECK(adds.Bench().launcher.launches == 2);
    CHECK(adds.stage.Asked(AskEvent, "\"field\":\"Gate\",\"event\":\"TriggerEntered\""));
    CHECK(adds.references.WaitCount() == 0);
    CHECK(adds.Bench().list->Count() == 0);
}

TEST(LevelScriptReferences_SkipsANativeFieldSparksCannotSee) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReferencesBench adds(env, StageGate::Native);
    adds.stage.Point(adds.stage.gate);
    // 같은 이름의 필드를 넣은 클래스는 등록되지 않으므로 번호를 붙인다.
    adds.Add(adds.stage.gate);
    CHECK(adds.stage.Asked(AskReference, "\"name\":\"Gate2\""));
    CHECK(adds.references.WaitCount() == 1);
}

TEST(LevelScriptReferences_NumbersAHookName) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReferencesBench adds(env, StageGate::None);
    adds.Add(adds.stage.Spawn("Start"));
    CHECK(adds.stage.Asked(AskReference, "\"name\":\"Start2\""));
    CHECK(adds.references.WaitCount() == 1);
}

TEST(LevelScriptReferences_AsksForTheName) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReferencesBench adds(env, StageGate::None);
    const ObjectHandle door = adds.stage.Spawn(KoreanLabel);
    adds.Add(door, ActorEvent);
    REQUIRE(adds.references.Dialog() != nullptr);
    CHECK(adds.Bench().launcher.launches == 0);
    // 창이 떠 있으면 다른 명령을 받지 않는다.
    adds.Add(adds.stage.gate);
    CHECK(adds.Bench().launcher.launches == 0);
    REQUIRE(adds.references.Dialog()->Dialog()->PressButton(CancelButton));
    CHECK(adds.references.Dialog() == nullptr);
    CHECK(adds.references.WaitCount() == 0);

    adds.Add(door, ActorEvent);
    REQUIRE(adds.references.Dialog() != nullptr);
    adds.references.Dialog()->NameBox()->Editor().SelectAllText();
    for (const char letter : {'D', 'o', 'o', 'r'}) {
        CHECK(adds.Bench().window.dialogApp.RouteKey(
            0, input::InputEvent::Text(static_cast<uint32>(letter))));
    }

    REQUIRE(adds.references.Dialog()->Dialog()->PressButton(AddButton));
    CHECK(adds.references.Dialog() == nullptr);
    CHECK(adds.stage.Asked(AskEvent, "\"field\":\"Door\",\"event\":\"TriggerEntered\""));
    CHECK(adds.references.WaitCount() == 1);

    // 창이 떠 있는 동안 Actor가 사라졌다.
    const ObjectHandle lost = adds.stage.Spawn(KoreanLabel);
    adds.Add(lost);
    REQUIRE(adds.references.Dialog() != nullptr);
    adds.stage.Destroy(lost);
    REQUIRE(adds.references.Dialog()->Dialog()->PressButton(AddButton));
    CHECK(adds.Refused("The level or the actor changed while the dialog was open."));
    CHECK(adds.references.WaitCount() == 1);
}

TEST(LevelScriptReferences_ListsTheEvents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReferencesBench adds(env);
    Array<LevelScriptActorEvent> events(env.allocator);
    Text problem;
    auto listed =
        adds.references.ListEvents(adds.Bench().context, adds.stage.gate, events, problem);
    REQUIRE(listed && listed.Value());
    CHECK(problem.IsEmpty());
    bool found = false;
    for (const LevelScriptActorEvent& event : events) {
        CHECK(event.owner.View() == "Actor");
        found = found || event.name.View() == ActorEvent;
    }

    CHECK(found);
    // 파일을 열거나 바꾸지 않는다.
    CHECK(adds.Bench().launcher.launches == 0);

    adds.Bench().sparks.enabled = false;
    listed = adds.references.ListEvents(adds.Bench().context, adds.stage.gate, events, problem);
    REQUIRE(listed);
    CHECK(!listed.Value() && events.IsEmpty() && !problem.IsEmpty());
}

TEST(LevelScriptReferences_SaysWhyItCannotAdd) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReferencesBench adds(env);
    LevelScriptBench& bench = adds.Bench();
    CHECK(!LevelScriptReferences::WhyNot({}, adds.stage.gate).IsEmpty());
    CHECK(!LevelScriptReferences::WhyNot(bench.context, bench.Script()).IsEmpty());
    CHECK(!LevelScriptReferences::WhyNot(bench.context, {}).IsEmpty());

    // 고르는 데는 저장 컴파일이 상관없지만 넣지는 못한다.
    bench.sparks.enabled = false;
    CHECK(adds.Because(""));
    adds.Add(adds.stage.gate);
    CHECK(adds.Refused("Sparks compiles are off"));
    bench.sparks.enabled = true;

    adds.stage.Write("class Other : LevelScript {\n}\n");
    adds.Add(adds.stage.gate);
    CHECK(adds.Refused("The file has no class 'Main'."));
    adds.stage.RemoveSource();
    adds.Add(adds.stage.gate);
    CHECK(adds.Refused("no Sparks file for the class Levels.Maps.Main.Main"));
    adds.stage.Write(StageSource);

    // 편집기를 열지 못하면 기다리지 않는다. 알림은 소스 편집기 쪽이 하나만 띄운다.
    bench.launcher.fails = true;
    const usize notices = bench.list->Count();
    adds.Add(adds.stage.gate);
    CHECK(adds.references.WaitCount() == 0);
    CHECK(bench.list->Count() == notices + 1);
    CHECK(!adds.Refused(""));
    bench.launcher.fails = false;

    bench.tryout.inProgress = true;
    CHECK(adds.Because("Stop the Tryout to edit the level script."));
    adds.Add(adds.stage.gate);
    CHECK(bench.list->Count() == notices + 1);
    bench.tryout.inProgress = false;

    adds.stage.SetScript(ClassRef<LevelScript>::Of<LevelScript>());
    CHECK(adds.Because("The level script is a C++ class. Only Sparks level scripts can be edited "
                       "here."));
    adds.stage.SetScript({});
    CHECK(adds.Because("The level has no level script. Create one with Open Level Script in the "
                       "Sparks menu."));
    CHECK(bench.launcher.launches == 0);
}

} // namespace level_script_references_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
