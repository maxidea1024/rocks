#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>

namespace rocks::ui {

TEST(UiFramework_CommandsBubbleBeforeGlobalAndIsolatePlayerModifiers) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid id{1, 2};
    const KeyChord controlK{.key = input::Key::K, .control = true};
    REQUIRE(set.Add(id, "명령", "", {controlK, {input::Key::F4}}));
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

// 명령 기반 보강(Docs/Design/UiToolkit 34.5절): 나열·범주, 칸 단위 지정과 기본값이면 덮어쓰기 지움,
// 바뀜 알림, 문맥 범위 역조회, JSON5 왕복과 모르는 명령 건너뜀, 겹친 단축키 경고.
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
    REQUIRE(level.Add(saveId, "Save", "Save the level", {ctrlS, {}}, "Level", "File"));
    REQUIRE(level.Add(playId, "Play", "Play in editor", {}, "Level", "Play"));
    REQUIRE(editor.Add(globalId, "Find", "Find anything", {f5, {}}, "Editor"));
    REQUIRE(other.Add(otherId, "Other", "Unrelated", {{.key = input::Key::F6}, {}}));
    REQUIRE(level.SetParent(&editor));
    CHECK(!editor.SetParent(&level));
    REQUIRE(level.Commands().Size() == 2);
    CHECK(level.Commands()[0].category.View() == "Level" &&
          level.Commands()[1].bundle.View() == "Play");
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
                              "\"00000000000000090000000000000009\", primary: { key: \"F9\" } "
                              "}, ], }";
    REQUIRE(bindings.Deserialize(edited));
    CHECK(!bindings.DiffersFromDefault(play));
    CHECK(bindings.Deserialize("{ version: 2, bindings: [] }").Error() == ErrorCode::Unsupported);
    CHECK(bindings.Deserialize("{ version: 1 }").Error() == ErrorCode::CorruptData);
    bindings.RemoveOnChanged(handle.Value());
    const int before = changes;
    REQUIRE(bindings.SetChord(play, CommandPrimarySlot, f5));
    CHECK(changes == before);
}

} // namespace rocks::ui
