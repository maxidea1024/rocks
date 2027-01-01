#include "RichTextTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>

#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MakeCommandAction.h>

namespace rocks::ui {

namespace {

// 편집 칸 시험 글꼴 크기다.
constexpr float CommandEditFontSize = 12.0f;

// 명령 경고를 센다(겹친 단축키·설정 파일 오류 — 34.5절).
class CommandWarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && event.category == "UiFramework.Commands") {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

// 덮어쓰기 항목 하나짜리 JSON5다(command만 GUID로 바꾼다).
String BindingsText(Allocator& allocator, Guid id, StringView fields) noexcept {
    String text(allocator);
    auto guid = TryFormat(allocator, "{}", id);
    const bool written = guid && text.TryAppend("{ version: 1, bindings: [ { command: \"") &&
                         text.TryAppend(guid.Value().View()) && text.TryAppend("\", ") &&
                         text.TryAppend(fields) && text.TryAppend(" } ] }");
    if (!written) {
        text.Clear();
    }

    return text;
}

} // namespace

TEST(UiFramework_CommandsBubbleBeforeGlobalAndIsolatePlayerModifiers) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid id{1, 2};
    const KeyChord controlK{.key = input::Key::K, .control = true};
    REQUIRE(set.Add(id, Invariant("명령"), {}, {controlK, {input::Key::F4}}));
    auto local = SharedPtr<CommandList>::TryMake(allocator, allocator, set, bindings);
    auto global = SharedPtr<CommandList>::TryMake(allocator, allocator, set, bindings);
    auto root = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto leaf = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(local && global && root && leaf);
    int localCalls = 0;
    int globalCalls = 0;
    bool enabled = true;
    REQUIRE(local.Value()->Map(
        id, {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++localCalls; }),
             .canExecute = Delegate<bool()>::CreateLambda([&]() noexcept { return enabled; })}));
    REQUIRE(global.Value()->Map(
        id, {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++globalCalls; })}));
    REQUIRE(root.Value()->TryAddChild(leaf.Value()));
    Application app(allocator);
    app.SetRoot(root.Value());
    REQUIRE(app.SetCommands({}, global.Value()));
    REQUIRE(app.SetCommands(leaf.Value(), local.Value()));
    REQUIRE(app.SetFocus(5, leaf.Value()));
    REQUIRE(app.RouteKey(5, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(!app.RouteKey(0, input::InputEvent::KeyDown(input::Key::K)).Value());
    REQUIRE(app.RouteKey(5, input::InputEvent::KeyDown(input::Key::K)).Value());
    CHECK(localCalls == 1 && globalCalls == 0);
    enabled = false;
    REQUIRE(app.RouteKey(5, input::InputEvent::KeyDown(input::Key::K)).Value());
    CHECK(globalCalls == 1);
    REQUIRE(
        !app.RouteKeyWithin(5, input::InputEvent::KeyDown(input::Key::K), root.Value()).Value());
    CHECK(globalCalls == 1);
    REQUIRE(bindings.Override(*set.Find(id), {{input::Key::F8}, {}}));
    String saved(allocator);
    REQUIRE(bindings.Serialize(saved));
    REQUIRE(bindings.RestoreDefault(id));
    REQUIRE(bindings.Deserialize(saved.View()));
    CHECK(!bindings.Deserialize(StringView(saved.Data(), saved.ByteCount() - 1)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::F8)).Value());
    CHECK(globalCalls == 2);
    REQUIRE(!app.RouteKey(0, input::InputEvent::KeyDown(input::Key::F4)).Value());
}

// 범위를 준 창 단위 목록은 그 요소가 보일 때만 키를 받는다(Docs/Design/RocksStrata 43장 STD394):
// 숨은 동안과 요소가 사라진 뒤에는 다음 목록이 받는다. 범위 없는 목록은 언제나 받는다.
TEST(UiFramework_WindowCommandsFollowTheirScope) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid id{1, 2};
    REQUIRE(set.Add(id, Invariant("Save"), {}, {{.key = input::Key::F4}, {}}));
    auto scoped = SharedPtr<CommandList>::TryMake(allocator, allocator, set, bindings);
    auto whole = SharedPtr<CommandList>::TryMake(allocator, allocator, set, bindings);
    auto root = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto middle = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto level = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(scoped && whole && root && middle && level);
    int scopedCalls = 0;
    int wholeCalls = 0;
    REQUIRE(scoped.Value()->Map(
        id, {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++scopedCalls; })}));
    REQUIRE(whole.Value()->Map(
        id, {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++wholeCalls; })}));
    REQUIRE(middle.Value()->TryAddChild(level.Value()));
    REQUIRE(root.Value()->TryAddChild(middle.Value()));
    Application app(allocator);
    app.SetRoot(root.Value());
    REQUIRE(app.AddWindowCommands(scoped.Value(), level.Value()));
    CHECK(app.AddWindowCommands(scoped.Value()).Error() == ErrorCode::AlreadyExists);
    REQUIRE(app.AddWindowCommands(whole.Value()));
    const auto press = [&app]() noexcept {
        const auto handled = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::F4));
        return handled && handled.Value();
    };

    CHECK(press());
    CHECK(scopedCalls == 1 && wholeCalls == 0);
    // 비활성은 키 범위를 끊지 않는다.
    level.Value()->SetEnabled(false);
    CHECK(press());
    CHECK(scopedCalls == 2 && wholeCalls == 0);
    middle.Value()->SetVisibility(Visibility::Hidden);
    CHECK(press());
    CHECK(scopedCalls == 2 && wholeCalls == 1);
    middle.Value()->SetVisibility(Visibility::Visible);
    CHECK(press());
    CHECK(scopedCalls == 3 && wholeCalls == 1);
    REQUIRE(middle.Value()->RemoveChild(*level.Value()));
    CHECK(press());
    CHECK(scopedCalls == 3 && wholeCalls == 2);
    level.Value() = SharedPtr<Frame>{};
    CHECK(press());
    CHECK(scopedCalls == 3 && wholeCalls == 3);
    app.RemoveWindowCommands(*scoped.Value());
    app.RemoveWindowCommands(*whole.Value());
    CHECK(!press());
}

namespace {

// 같은 키에 묶인 창 명령과 메뉴 가속키다. 명령의 켜짐과 되풀이는 시험이 바꾼다.
struct AcceleratorBench {
    static constexpr Guid CommandId{1, 2};
    static constexpr Guid MenuId{1, 3};
    static constexpr KeyChord Chord{.key = input::Key::F4};

    SystemAllocator allocator;
    CommandSet commandSet{allocator};
    CommandSet menuSet{allocator};
    BindingManager bindings{allocator};
    SharedPtr<CommandList> commands;
    SharedPtr<CommandList> accelerators;
    SharedPtr<Frame> root;
    SharedPtr<Frame> content;
    Application app{allocator};
    bool enabled = true;
    int commandCalls = 0;
    int menuCalls = 0;

    Result<void> MapCommand() noexcept {
        return commands->Map(
            CommandId,
            {.execute = Delegate<void()>::CreateLambda([this]() noexcept { ++commandCalls; }),
             .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept { return enabled; })});
    }

    bool Build() noexcept {
        auto madeCommands =
            SharedPtr<CommandList>::TryMake(allocator, allocator, commandSet, bindings);
        auto madeMenus = SharedPtr<CommandList>::TryMake(allocator, allocator, menuSet, bindings);
        auto madeRoot = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto madeContent = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!madeCommands || !madeMenus || !madeRoot || !madeContent) {
            return false;
        }

        commands = Move(madeCommands.Value());
        accelerators = Move(madeMenus.Value());
        root = Move(madeRoot.Value());
        content = Move(madeContent.Value());
        app.SetRoot(root);
        return commandSet.Add(CommandId, Invariant("Simulate"), {}, {Chord, {}}) &&
               menuSet.Add(MenuId, Invariant("Select"), {}, {Chord, {}}) && MapCommand() &&
               accelerators->Map(MenuId, {.execute = Delegate<void()>::CreateLambda(
                                              [this]() noexcept { ++menuCalls; })}) &&
               root->TryAddChild(content);
    }

    bool Press(bool repeat = false) noexcept {
        const auto handled = app.RouteKey(0, input::InputEvent::KeyDown(Chord.key, repeat));
        return handled && handled.Value();
    }

    // 앞 누름 뒤로 명령과 메뉴가 불린 수가 이것뿐인지 보고 0으로 되돌린다.
    bool TookCalls(int expectedCommands, int expectedMenus) noexcept {
        const bool same = commandCalls == expectedCommands && menuCalls == expectedMenus;
        commandCalls = 0;
        menuCalls = 0;
        return same;
    }
};

} // namespace

// 창 명령의 단축키는 붙인 차례와 상관없이 메뉴 가속키를 이긴다(Docs/Design/UiToolkit 33.21절 3).
TEST(UiFramework_WindowCommandsBeatAcceleratorsInAnyOrder) {
    constexpr bool Orders[] = {true, false};
    for (const bool acceleratorsFirst : Orders) {
        AcceleratorBench bench;
        REQUIRE(bench.Build());
        if (acceleratorsFirst) {
            REQUIRE(bench.app.AddWindowAccelerators(bench.accelerators));
        }

        REQUIRE(bench.app.AddWindowCommands(bench.commands));
        if (!acceleratorsFirst) {
            REQUIRE(bench.app.AddWindowAccelerators(bench.accelerators));
        }

        CHECK(bench.Press() && bench.TookCalls(1, 0));
        // 명령이 없어지면 메뉴가 받는다. 떼기는 두 종류가 같은 함수다.
        bench.app.RemoveWindowCommands(*bench.commands);
        CHECK(bench.Press() && bench.TookCalls(0, 1));
        bench.app.RemoveWindowCommands(*bench.accelerators);
        CHECK(!bench.Press() && bench.TookCalls(0, 0));
    }
}

// 묶인 명령이 꺼져 있거나 되풀이 입력을 받지 않아도 메뉴를 열지 않는다. 키는 처리 안 됨이다.
TEST(UiFramework_DisabledShortcutsDoNotOpenMenus) {
    AcceleratorBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.AddWindowAccelerators(bench.accelerators));
    REQUIRE(bench.app.AddWindowCommands(bench.commands, bench.content));
    bench.enabled = false;
    CHECK(!bench.Press() && bench.TookCalls(0, 0));
    bench.enabled = true;
    CHECK(!bench.Press(true) && bench.TookCalls(0, 0));

    // 범위가 보이지 않는 목록의 명령은 막지 않는다.
    bench.content->SetVisibility(Visibility::Collapsed);
    CHECK(bench.Press() && bench.TookCalls(0, 1));
    bench.content->SetVisibility(Visibility::Visible);
    CHECK(bench.Press() && bench.TookCalls(1, 0));

    // 명령을 떼거나 단축키를 바꾸면 메뉴가 다시 받는다.
    REQUIRE(bench.commands->Unmap(AcceleratorBench::CommandId));
    CHECK(bench.Press() && bench.TookCalls(0, 1));
    REQUIRE(bench.MapCommand());
    CHECK(bench.Press() && bench.TookCalls(1, 0));
    const CommandInfo* command = bench.commandSet.Find(AcceleratorBench::CommandId);
    REQUIRE(command != nullptr &&
            bench.bindings.SetChord(*command, 0, KeyChord{.key = input::Key::F5}));
    CHECK(bench.Press() && bench.TookCalls(0, 1));
}

// 꺼진 전역 명령은 메뉴를 막고, 초점 경로의 꺼진 명령은 막지 않는다.
TEST(UiFramework_AcceleratorsYieldToGlobalNotFocusCommands) {
    AcceleratorBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.AddWindowAccelerators(bench.accelerators));
    bench.enabled = false;
    REQUIRE(bench.app.SetCommands({}, bench.commands));
    CHECK(!bench.Press() && bench.TookCalls(0, 0));
    REQUIRE(bench.app.SetCommands({}, {}));

    auto button = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(button && bench.content->TryAddChild(button.Value()));
    REQUIRE(bench.app.SetCommands(bench.content, bench.commands));
    REQUIRE(bench.app.SetFocus(0, *button.Value()));
    CHECK(bench.Press() && bench.TookCalls(0, 1));
    bench.enabled = true;
    CHECK(bench.Press() && bench.TookCalls(1, 0));
}

// 목록 하나는 명령이나 가속키 가운데 하나로만 붙는다. 명령을 찾는 함수는 가속키를 돌려주지 않는다.
TEST(UiFramework_AcceleratorListsRegisterOnce) {
    AcceleratorBench bench;
    REQUIRE(bench.Build());
    CHECK(bench.app.AddWindowAccelerators({}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.app.AddWindowAccelerators(bench.accelerators));
    REQUIRE(bench.app.AddWindowCommands(bench.commands));
    CHECK(bench.app.AddWindowAccelerators(bench.accelerators).Error() == ErrorCode::AlreadyExists);
    CHECK(bench.app.AddWindowCommands(bench.accelerators).Error() == ErrorCode::AlreadyExists);
    CHECK(bench.app.AddWindowAccelerators(bench.commands).Error() == ErrorCode::AlreadyExists);
    CHECK(!bench.app.FindWindowCommands(*bench.content, AcceleratorBench::MenuId));
    CHECK(bench.app.FindWindowCommands(*bench.content, AcceleratorBench::CommandId) ==
          bench.commands);
}

// 초점 Element가 키를 처리하면 같은 키에 묶인 전역 명령은 돌지 않는다(Docs/Design/UiToolkit 50.1절
// UV9 — UE SlateApplication.cpp 5047행 bubble OnKeyDown 뒤 5071행 미처리 키만 전역 처리기). caret을
// 글자 앞에 둔 EditableText가 Delete로 한 글자를 지우면 전역 Delete 명령은 부르지 않고, 키를
// 처리하지 않는 Button에 초점이 있으면 같은 Delete가 전역 명령으로 간다.
TEST(UiFramework_CommandsHandledKeyBlocksGlobal) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid id{3, 4};
    REQUIRE(set.Add(id, Invariant("지우기"), {}, {{input::Key::Delete}, {}}));
    auto global = SharedPtr<CommandList>::TryMake(allocator, allocator, set, bindings);
    auto root = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(global && root && shaper);
    auto editor =
        SharedPtr<EditableText>::TryMake(allocator, allocator, shaper.Value(), Platform{}, false);
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(editor && button);
    int globalCalls = 0;
    REQUIRE(global.Value()->Map(
        id, {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++globalCalls; })}));
    REQUIRE(root.Value()->TryAddChild(editor.Value()));
    REQUIRE(root.Value()->TryAddChild(button.Value()));
    REQUIRE(editor.Value()->Initialize("ab", CommandEditFontSize));
    editor.Value()->MoveCaret(0, false);
    Application app(allocator);
    app.SetRoot(root.Value());
    REQUIRE(app.SetCommands({}, global.Value()));
    REQUIRE(app.SetFocus(0, editor.Value()));
    auto handled = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Delete));
    REQUIRE(handled);
    CHECK(handled.Value());
    CHECK(editor.Value()->GetText() == "b");
    CHECK(globalCalls == 0);
    REQUIRE(app.SetFocus(0, button.Value()));
    handled = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Delete));
    REQUIRE(handled);
    CHECK(handled.Value() && globalCalls == 1);
    CHECK(editor.Value()->GetText() == "b");
    app.SetRoot({});
}

// 입력 상자는 글자를 만드는 누름을 삼킨다(Docs/Design/RocksStrata 37.17절 3 — UE
// FSlateEditableTextLayout::HandleKeyDown 끝 "Absorb this event so it is not bubbled"). 초점 받은
// EditableText에 W·Shift+W·Space 누름은 처리됨이고 W에 묶인 전역 명령은 돌지 않는다. Ctrl+W는
// 상자가 쓰지 않으므로 위로 가 전역 명령이 된다. 초점이 Button이면 W가 전역 명령이다.
TEST(UiFramework_EditableTextAbsorbsTypingKeys) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid plainId{3, 5};
    constexpr Guid controlId{3, 6};
    REQUIRE(set.Add(plainId, Invariant("W"), {}, {{input::Key::W}, {}}));
    REQUIRE(
        set.Add(controlId, Invariant("Ctrl+W"), {}, {{.key = input::Key::W, .control = true}, {}}));
    auto global = SharedPtr<CommandList>::TryMake(allocator, allocator, set, bindings);
    auto root = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(global && root && shaper);
    auto editor =
        SharedPtr<EditableText>::TryMake(allocator, allocator, shaper.Value(), Platform{}, false);
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(editor && button);
    int plainCalls = 0;
    int controlCalls = 0;
    REQUIRE(global.Value()->Map(
        plainId, {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++plainCalls; })}));
    REQUIRE(global.Value()->Map(controlId, {.execute = Delegate<void()>::CreateLambda(
                                                [&]() noexcept { ++controlCalls; })}));
    REQUIRE(root.Value()->TryAddChild(editor.Value()));
    REQUIRE(root.Value()->TryAddChild(button.Value()));
    REQUIRE(editor.Value()->Initialize("ab", CommandEditFontSize));
    Application app(allocator);
    app.SetRoot(root.Value());
    REQUIRE(app.SetCommands({}, global.Value()));
    REQUIRE(app.SetFocus(0, editor.Value()));
    auto routed = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::W));
    REQUIRE(routed);
    CHECK(routed.Value());
    CHECK(plainCalls == 0);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    routed = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::W));
    REQUIRE(routed);
    CHECK(routed.Value() && plainCalls == 0);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    routed = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Space));
    REQUIRE(routed);
    CHECK(routed.Value());
    // 누름만으로 글자가 들어가지 않는다(글자는 Text 사건 몫이다).
    CHECK(editor.Value()->GetText() == "ab");
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    routed = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::W));
    REQUIRE(routed);
    CHECK(routed.Value() && controlCalls == 1 && plainCalls == 0);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    REQUIRE(app.SetFocus(0, button.Value()));
    routed = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::W));
    REQUIRE(routed);
    CHECK(routed.Value() && plainCalls == 1);
    app.SetRoot({});
}

// 명령 동작이 읽는 마지막 입력 사용자다(Docs/Design/RocksStrata 26장 STD88): 처음엔 0, 키 누름·
// 포인터 누름을 보낸 사용자로 바뀌고, 키 뗌·포인터 이동은 바꾸지 않는다. 키 명령 실행 중에도 그
// 키의 사용자다.
TEST(UiFramework_CommandsLastInputUserFollowsKeyAndPress) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid id{1, 3};
    REQUIRE(set.Add(id, Invariant("Command"), {}, {{input::Key::F6}, {}}));
    auto global = SharedPtr<CommandList>::TryMake(allocator, allocator, set, bindings);
    auto root = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(global && root);
    Application app(allocator);
    app.SetRoot(root.Value());
    uint32 seen = 99;
    REQUIRE(global.Value()->Map(id, {.execute = Delegate<void()>::CreateLambda(
                                         [&]() noexcept { seen = app.LastInputUser(); })}));
    REQUIRE(app.SetCommands({}, global.Value()));
    CHECK(app.LastInputUser() == 0);
    REQUIRE(app.RouteKey(3, input::InputEvent::KeyDown(input::Key::F6)).Value());
    CHECK(seen == 3);
    CHECK(app.LastInputUser() == 3);
    (void)app.RouteKey(1, input::InputEvent::KeyUp(input::Key::F6));
    CHECK(app.LastInputUser() == 3);
    PointerEvent move{PointerEventType::Move, {5, 5}};
    move.userId = 2;
    (void)app.RoutePointer(move);
    CHECK(app.LastInputUser() == 3);
    PointerEvent press{PointerEventType::Down, {5, 5}};
    press.userId = 2;
    (void)app.RoutePointer(press);
    CHECK(app.LastInputUser() == 2);
}

// 명령 기반 보강(Docs/Design/UiToolkit 34.5절): 나열·범주, 칸 단위 지정과 기본값이면 덮어쓰기 지움,
// 바뀜 알림, 문맥 범위 역조회, JSON5 왕복과 모르는 명령 보존·늦은 등록 적용, 겹친 단축키 경고.
TEST(UiFramework_BindingManagerSetsSlotsFindsChordsAndRoundTripsJson5) {
    SystemAllocator allocator;
    CommandSet level(allocator);
    CommandSet editor(allocator);
    CommandSet other(allocator);
    constexpr Guid saveId{7, 1};
    constexpr Guid playId{7, 2};
    constexpr Guid globalId{7, 3};
    constexpr Guid otherId{7, 4};
    const KeyChord ctrlS{.key = input::Key::S, .control = true};
    const KeyChord f5{.key = input::Key::F5};
    REQUIRE(level.Add(saveId, Invariant("Save"), Invariant("Save the level"), {ctrlS, {}},
                      Invariant("Level"), Invariant("File")));
    REQUIRE(level.Add(playId, Invariant("Play"), Invariant("Play in editor"), {},
                      Invariant("Level"), Invariant("Play")));
    REQUIRE(editor.Add(globalId, Invariant("Find"), Invariant("Find anything"), {f5, {}},
                       Invariant("Editor")));
    REQUIRE(other.Add(otherId, Invariant("Other"), Invariant("Unrelated"),
                      {{.key = input::Key::F6}, {}}));
    REQUIRE(level.SetParent(&editor));
    CHECK(!editor.SetParent(&level));
    REQUIRE(level.Commands().Size() == 2);
    CHECK(level.Commands()[0].category.SourcePattern() == "Level" &&
          level.Commands()[1].bundle.SourcePattern() == "Play");
    CHECK(level.IsRelatedTo(editor) && editor.IsRelatedTo(level) && !level.IsRelatedTo(other));

    BindingManager bindings(allocator);
    REQUIRE(bindings.Register(level));
    REQUIRE(bindings.Register(editor));
    REQUIRE(bindings.Register(other));
    CHECK(bindings.Register(level).Error() == ErrorCode::AlreadyExists);
    int changes = 0;
    auto handle = bindings.AddOnChanged(
        BindingManager::ChangedHandler::CreateLambda([&changes]() noexcept { ++changes; }));
    REQUIRE(handle);
    const CommandInfo& save = *level.Find(saveId);
    const CommandInfo& play = *level.Find(playId);

    // 칸 단위 지정: 보조 칸만 바꾸고, 기본과 같아지면 덮어쓰기가 사라진다.
    REQUIRE(bindings.SetChord(save, CommandSecondarySlot, {.key = input::Key::F2}));
    CHECK(bindings.Chords(save).primary == ctrlS && bindings.DiffersFromDefault(save));
    CHECK(changes == 1);
    REQUIRE(bindings.SetChord(save, CommandSecondarySlot, {}));
    CHECK(!bindings.DiffersFromDefault(save) && changes == 2);
    // 같은 값은 알림 없음, 두 칸이 같으면·마우스 chord면 거부.
    REQUIRE(bindings.SetChord(save, CommandPrimarySlot, ctrlS));
    CHECK(changes == 2);
    CHECK(!bindings.SetChord(save, CommandSecondarySlot, ctrlS));
    CHECK(!bindings.SetChord(save, CommandPrimarySlot, {.mouse = input::MouseButton::Left}));
    CHECK(!bindings.SetChord(save, 2, f5));

    // 역조회: 같은·부모 문맥은 찾고 관계없는 문맥은 찾지 않는다(현재 값 기준).
    auto clash = bindings.FindByChord(f5, level);
    REQUIRE(clash);
    CHECK(clash->set == &editor && clash->command == globalId && clash->slot == CommandPrimarySlot);
    CHECK(!bindings.FindByChord({.key = input::Key::F6}, level));
    CHECK(bindings.FindByChord({.key = input::Key::F6}, other));
    REQUIRE(bindings.SetChord(play, CommandPrimarySlot, f5));
    clash = bindings.FindByChord(f5, editor);
    REQUIRE(clash);

    // JSON5 왕복(사람이 고친 주석·끝 쉼표도 읽는다), 해제(null) 보존, 모르는 명령은 건너뛴다.
    REQUIRE(bindings.SetChord(save, CommandPrimarySlot, {}));
    String text(allocator);
    REQUIRE(bindings.Serialize(text));
    bindings.RestoreAllDefaults();
    CHECK(!bindings.DiffersFromDefault(play) && !bindings.DiffersFromDefault(save));
    REQUIRE(bindings.Deserialize(text.View()));
    CHECK(bindings.Chords(play).primary == f5);
    CHECK(bindings.Chords(save).primary == KeyChord{});
    const StringView edited = "{ version: 1, // user edit\n bindings: [ { command: "
                              "\"00000000000000090000000000000009\", primary: { key: \"F9\" }, "
                              "secondary: null }, ], }";
    REQUIRE(bindings.Deserialize(edited));
    CHECK(!bindings.DiffersFromDefault(play));
    // 모르는 명령의 항목은 쥐고 있다가 저장에 함께 쓰고, 그 셋이 늦게 등록되면 적용된다(UE).
    String kept(allocator);
    REQUIRE(bindings.Serialize(kept));
    CHECK(kept.View().Contains("00000000-0000-0009-0000-000000000009"));
    CommandSet late(allocator);
    constexpr Guid lateId{9, 9};
    REQUIRE(late.Add(lateId, Invariant("Late"), Invariant("Registered after loading"), {}));
    REQUIRE(bindings.Register(late));
    const CommandInfo& lateCommand = *late.Find(lateId);
    CHECK(bindings.Chords(lateCommand).primary == KeyChord{.key = input::Key::F9});
    CHECK(bindings.DiffersFromDefault(lateCommand));
    bindings.Unregister(late);
    CHECK(bindings.Chords(lateCommand).primary == KeyChord{.key = input::Key::F9});
    // 늦게 등록된 셋의 기본과 같은 항목은 등록 때 지운다(DiffersFromDefault = 항목 유무).
    CommandSet sameDefault(allocator);
    REQUIRE(sameDefault.Add(lateId, Invariant("Late"), Invariant("Default F9"),
                            {{.key = input::Key::F9}, {}}));
    REQUIRE(bindings.Register(sameDefault));
    String pruned(allocator);
    REQUIRE(bindings.Serialize(pruned));
    CHECK(!pruned.View().Contains("00000000-0000-0009-0000-000000000009"));
    bindings.Unregister(sameDefault);
    CHECK(bindings.Deserialize("{ version: 2, bindings: [] }").Error() == ErrorCode::Unsupported);
    CHECK(bindings.Deserialize("{ version: 1 }").Error() == ErrorCode::CorruptData);
    bindings.RemoveOnChanged(handle.Value());
    const int before = changes;
    REQUIRE(bindings.SetChord(play, CommandPrimarySlot, f5));
    CHECK(changes == before);
}

// 원자적 다시 지정·칸 이동(34.5·34.6절)과 알림 안 구독 추가·제거(MulticastDelegate).
// 명령 정의는 Text를 쥔다(Docs/Design/Localization 9.2c절 LZ2c1a): 빈 label(무효·빈 원문)은
// InvalidArgument이고 아무것도 더하지 않는다. 쥔 Text는 넘긴 것과 같은 노드다.
TEST(UiFramework_CommandSetHoldsTextAndRejectsEmptyLabel) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    constexpr Guid emptyId{8, 9};
    constexpr Guid saveId{8, 10};
    CHECK(set.Add(emptyId, Text(), {}).Error() == ErrorCode::InvalidArgument);
    // 빈 Invariant는 컴파일 시점에 막히므로 실행 중 값으로 빈 원문을 만든다.
    CHECK(set.Add(emptyId, Text::FromValue(""), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(set.Commands().Size() == 0);
    const Text label = Invariant("Save");
    const Text description = Invariant("Save the level");
    REQUIRE(set.Add(saveId, label, description));
    REQUIRE(set.Commands().Size() == 1);
    CHECK(set.Commands()[0].label.IsIdentical(label));
    CHECK(set.Commands()[0].description.IsIdentical(description));
}

TEST(UiFramework_CommandListDescribesState) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid playId{8, 11};
    constexpr Guid stopId{8, 12};
    constexpr Guid otherId{8, 13};
    REQUIRE(set.Add(playId, Invariant("Play"), Invariant("Plays the sound")));
    REQUIRE(set.Add(stopId, Invariant("Stop"), Invariant("Stops the sound")));
    CommandList list(allocator, set, bindings);
    bool broken = true;
    REQUIRE(list.Map(playId, {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                              .describe = Delegate<Text()>::CreateLambda([&broken]() noexcept {
                                  return broken ? Text(Invariant("It has errors")) : Text();
                              })}));
    REQUIRE(list.Map(stopId, {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}));
    CHECK(list.Describe(playId).SourcePattern() == "It has errors");
    broken = false;
    CHECK(list.Describe(playId).IsEmpty());
    // 말이 없는 동작과 매핑되지 않은 명령이다.
    CHECK(list.Describe(stopId).IsEmpty() && list.Describe(otherId).IsEmpty());
    const CommandDelegates delegates = MakeCommandAction(list, playId);
    broken = true;
    REQUIRE(delegates.describe.IsBound());
    CHECK(delegates.describe.Execute().SourcePattern() == "It has errors");
}

// 숨김은 메뉴와 툴바의 자리만 정한다. 숨긴 명령도 단축키와 Execute로 돌고, 막는 것은 canExecute다.
TEST(UiFramework_HiddenCommandStillRuns) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid playId{8, 31};
    constexpr KeyChord chord{.key = input::Key::P, .alt = true};
    REQUIRE(set.Add(playId, Invariant("Play"), Invariant("Plays"),
                    {.primary = chord, .secondary = {}}));
    CommandList list(allocator, set, bindings);
    uint32 calls = 0;
    bool enabled = true;
    REQUIRE(list.Map(
        playId,
        {.execute = Delegate<void()>::CreateLambda([&calls]() noexcept { ++calls; }),
         .canExecute = Delegate<bool()>::CreateLambda([&enabled]() noexcept { return enabled; }),
         .isVisible = Delegate<bool()>::CreateLambda([]() noexcept { return false; })}));
    CHECK(!list.IsVisible(playId));
    CHECK(list.IsEnabled(playId));
    CHECK(list.Process(chord, false) && calls == 1);
    CHECK(list.Execute(playId) && calls == 2);
    enabled = false;
    CHECK(!list.Process(chord, false) && !list.Execute(playId) && calls == 2);
}

// 글이 상태에 따라 바뀌는 명령이다. 묶지 않았거나 빈 글이면 명령 이름이다.
TEST(UiFramework_CommandListLabelOf) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid paintId{8, 21};
    constexpr Guid plainId{8, 22};
    constexpr Guid unmappedId{8, 23};
    constexpr Guid missingId{8, 24};
    REQUIRE(set.Add(paintId, Invariant("Enable Paint"), Invariant("Toggles painting")));
    REQUIRE(set.Add(plainId, Invariant("Plain"), Invariant("Plain")));
    REQUIRE(set.Add(unmappedId, Invariant("Unmapped"), Invariant("Unmapped")));
    CommandList list(allocator, set, bindings);
    StringView live = "Activate";
    REQUIRE(list.Map(paintId, {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                               .label = Delegate<Text()>::CreateLambda([&live]() noexcept {
                                   return live.IsEmpty() ? Text() : Text::FromValue(live);
                               })}));
    REQUIRE(list.Map(plainId, {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}));
    CHECK(list.LabelOf(paintId).IsIdentical(Text::FromValue("Activate")));
    live = "Deactivate";
    CHECK(list.LabelOf(paintId).IsIdentical(Text::FromValue("Deactivate")));
    live = {};
    CHECK(list.LabelOf(paintId).SourcePattern() == "Enable Paint");
    CHECK(list.LabelOf(plainId).SourcePattern() == "Plain");
    CHECK(list.LabelOf(unmappedId).SourcePattern() == "Unmapped");
    CHECK(list.LabelOf(missingId).IsEmpty());
    CHECK(list.HasLiveLabel(paintId) && !list.HasLiveLabel(plainId) &&
          !list.HasLiveLabel(unmappedId));
    CHECK(MakeCommandAction(list, paintId).label.IsBound());
    CHECK(!MakeCommandAction(list, plainId).label.IsBound());
}

TEST(UiFramework_BindingManagerReassignsAtomicallyAndNotifiesReentrantly) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    constexpr Guid saveId{8, 1};
    constexpr Guid openId{8, 2};
    const KeyChord ctrlS{.key = input::Key::S, .control = true};
    const KeyChord ctrlO{.key = input::Key::O, .control = true};
    const KeyChord f2{.key = input::Key::F2};
    REQUIRE(set.Add(saveId, Invariant("Save"), {}, {ctrlS, f2}));
    REQUIRE(set.Add(openId, Invariant("Open"), {}, {ctrlO, {}}));
    BindingManager bindings(allocator);
    REQUIRE(bindings.Register(set));
    const CommandInfo& save = *set.Find(saveId);
    const CommandInfo& open = *set.Find(openId);

    // 알림 안에서 자기 구독을 떼고 새 구독을 더한다 — 다음 알림은 새 구독만 받는다.
    int first = 0;
    int second = 0;
    DelegateHandle firstHandle{};
    DelegateHandle secondHandle{};
    auto added = bindings.AddOnChanged(BindingManager::ChangedHandler::CreateLambda([&]() noexcept {
        ++first;
        bindings.RemoveOnChanged(firstHandle);
        auto next = bindings.AddOnChanged(
            BindingManager::ChangedHandler::CreateLambda([&second]() noexcept { ++second; }));
        if (next) {
            secondHandle = next.Value();
        }
    }));
    REQUIRE(added);
    firstHandle = added.Value();

    // Override: Save 주 칸만 비우고 Open 주 칸에 넣는다(보조 F2는 그대로) — 알림 한 번.
    REQUIRE(bindings.Reassign(save, CommandPrimarySlot, open, CommandPrimarySlot, ctrlS));
    CHECK(bindings.Chords(save).primary == KeyChord{} && bindings.Chords(save).secondary == f2);
    CHECK(bindings.Chords(open).primary == ctrlS);
    CHECK(first == 1 && second == 0);

    // 같은 명령 다른 칸 이동: 보조 F2를 주 칸으로.
    REQUIRE(bindings.Reassign(save, CommandSecondarySlot, save, CommandPrimarySlot, f2));
    CHECK(bindings.Chords(save).primary == f2 && bindings.Chords(save).secondary == KeyChord{});
    CHECK(first == 1 && second == 1);

    // 규칙에 어긋나면 아무것도 바꾸지 않는다(to의 다른 칸과 같은 chord, 마우스 chord, 같은 칸).
    CHECK(bindings.Reassign(save, CommandPrimarySlot, open, CommandSecondarySlot, ctrlS).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!bindings.Reassign(save, CommandPrimarySlot, open, CommandSecondarySlot,
                             {.mouse = input::MouseButton::Left}));
    CHECK(!bindings.Reassign(save, CommandPrimarySlot, save, CommandPrimarySlot, ctrlS));
    CHECK(bindings.Chords(save).primary == f2 && bindings.Chords(open).primary == ctrlS);
    CHECK(second == 1);
    bindings.RemoveOnChanged(secondHandle);
}

// JSON5 보조 키 플래그 왕복, 항목 오류(빠진 칸 키·모르는 키·두 칸 같음·같은 GUID)는 지금 값을
// 두고 경고, 기본과 같은 항목은 버림, 겹친 단축키 경고(34.5절).
TEST(UiFramework_BindingManagerJson5ErrorsWarnAndKeepState) {
    SystemAllocator allocator;
    CommandWarningSink sink;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Trace;
    LogSystem logs(allocator, config);
    REQUIRE(logs.AddSink(sink));
    REQUIRE(logs.Start());
    {
        LogInstallScope installed(logs);
        CommandSet set(allocator);
        constexpr Guid saveId{9, 1};
        constexpr Guid openId{9, 2};
        const KeyChord ctrlS{.key = input::Key::S, .control = true};
        REQUIRE(set.Add(saveId, Invariant("Save"), {}, {ctrlS, {}}));
        REQUIRE(set.Add(openId, Invariant("Open"), {}, {}));
        BindingManager bindings(allocator);
        REQUIRE(bindings.Register(set));
        const CommandInfo& save = *set.Find(saveId);
        const CommandInfo& open = *set.Find(openId);

        const KeyChord all{
            .key = input::Key::K, .shift = true, .control = true, .alt = true, .super = true};
        REQUIRE(bindings.SetChord(open, CommandSecondarySlot, all));
        String text(allocator);
        REQUIRE(bindings.Serialize(text));
        bindings.RestoreAllDefaults();
        REQUIRE(bindings.Deserialize(text.View()));
        CHECK(bindings.Chords(open).secondary == all);
        (void)logs.Pump();
        const uint32 before = sink.warnings;

        const StringView broken[] = {"primary: null",
                                     "primary: { key: \"NoSuchKey\" }, secondary: null",
                                     "primary: { key: \"F3\" }, secondary: { key: \"F3\" }",
                                     "primary: { key: \"F3\", shift: 1 }, secondary: null"};
        for (StringView fields : broken) {
            const String entry = BindingsText(allocator, openId, fields);
            REQUIRE(!entry.IsEmpty());
            CHECK(bindings.Deserialize(entry.View()).Error() == ErrorCode::CorruptData);
            CHECK(bindings.Chords(open).secondary == all);
        }

        String twice(allocator);
        auto guid = TryFormat(allocator, "{}", openId);
        REQUIRE(guid);
        REQUIRE(twice.TryAppend("{ version: 1, bindings: [ { command: \""));
        REQUIRE(twice.TryAppend(guid.Value().View()));
        REQUIRE(twice.TryAppend("\", primary: null, secondary: null }, { command: \""));
        REQUIRE(twice.TryAppend(guid.Value().View()));
        REQUIRE(twice.TryAppend("\", primary: null, secondary: null } ] }"));
        CHECK(bindings.Deserialize(twice.View()).Error() == ErrorCode::CorruptData);
        CHECK(bindings.Deserialize("{ bindings: [] }").Error() == ErrorCode::CorruptData);
        (void)logs.Pump();
        CHECK(sink.warnings == before + 6);

        // 기본과 같은 항목은 남기지 않는다.
        const String same = BindingsText(allocator, saveId,
                                         "primary: { key: \"S\", control: true }, secondary: null");
        REQUIRE(bindings.Deserialize(same.View()));
        CHECK(!bindings.DiffersFromDefault(save) && !bindings.DiffersFromDefault(open));

        // 겹친 단축키: 첫 명령을 실행하고 경고한다.
        int saves = 0;
        int opens = 0;
        REQUIRE(bindings.Override(open, {ctrlS, {}}));
        CommandList commands(allocator, set, bindings);
        REQUIRE(commands.Map(
            saveId, {.execute = Delegate<void()>::CreateLambda([&saves]() noexcept { ++saves; })}));
        REQUIRE(commands.Map(
            openId, {.execute = Delegate<void()>::CreateLambda([&opens]() noexcept { ++opens; })}));
        (void)logs.Pump();
        const uint32 overlapBefore = sink.warnings;
        CHECK(commands.Process(ctrlS, false));
        (void)logs.Pump();
        CHECK(saves == 1 && opens == 0);
        CHECK(sink.warnings == overlapBefore + 1);
    }

    logs.Stop();
}

TEST(UiFramework_CommandsCommandKeyRunsControlShortcutOnMac) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid saveId{7, 1};
    constexpr Guid findId{7, 2};
    REQUIRE(set.Add(saveId, Invariant("Save"), {}, {{.key = input::Key::S, .control = true}, {}}));
    REQUIRE(set.Add(findId, Invariant("Find"), {}, {{.key = input::Key::F, .super = true}, {}}));
    CommandList list(allocator, set, bindings);
    int saves = 0;
    int finds = 0;
    REQUIRE(
        list.Map(saveId, {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++saves; })}));
    REQUIRE(
        list.Map(findId, {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++finds; })}));
    // Ctrl은 어디서나 그대로 맞는다.
    CHECK(list.Process({.key = input::Key::S, .control = true}, false));
    CHECK(saves == 1);
    // Command(super)는 Mac에서만 Ctrl 단축키를 부른다(주 명령 modifier — MacPlatform 5.2절).
    CHECK(list.Process({.key = input::Key::S, .super = true}, false) == (ROCKS_PLATFORM_MAC != 0));
    CHECK(saves == (ROCKS_PLATFORM_MAC != 0 ? 2 : 1));
    // Command 자체로 묶은 단축키가 먼저다.
    CHECK(list.Process({.key = input::Key::F, .super = true}, false));
    CHECK(finds == 1);
    CHECK(!list.Process({.key = input::Key::S, .alt = true}, false));
    // Command 단축키 명령이 꺼져 있으면 같은 키의 Ctrl 명령으로 넘어가지 않는다.
    constexpr Guid closeId{7, 3};
    constexpr Guid closeTabId{7, 4};
    REQUIRE(set.Add(closeId, Invariant("Close"), {}, {{.key = input::Key::W, .super = true}, {}}));
    REQUIRE(set.Add(closeTabId, Invariant("Close Tab"), {},
                    {{.key = input::Key::W, .control = true}, {}}));
    int closeTabs = 0;
    REQUIRE(list.Map(
        closeId, {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                  .canExecute = Delegate<bool()>::CreateLambda([]() noexcept { return false; })}));
    REQUIRE(list.Map(closeTabId,
                     {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++closeTabs; })}));
    CHECK(!list.Process({.key = input::Key::W, .super = true}, false));
    CHECK(closeTabs == 0);
}

} // namespace rocks::ui
