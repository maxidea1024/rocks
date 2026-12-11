#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuFillContext.h>

#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 에디터 명령 등록부 시험이다(Docs/Design/RocksStrata/26-EditorCommands.ko.md 26.6절): 셋 등록·
// 이름 규칙·토큰 놓기·관찰자, 메뉴 채우기 문맥의 명령 목록 여럿, 사용자 단축키 파일(없음·왕복·읽는
// 중 쓰기 없음·깨진 파일 남기기).

namespace editor_commands_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr uint64 TestCommandDomain = 0x54455354434D4453ull;
constexpr Guid FirstCommand{TestCommandDomain, 1};
constexpr Guid SecondCommand{TestCommandDomain, 2};
constexpr ui::KeyChord FirstDefault{.key = input::Key::F5};
constexpr ui::KeyChord FirstOverride{.key = input::Key::F6, .control = true};
// 사람이 고친 듯한 파일(공백·주석 — 읽은 뒤 다시 쓰면 글이 바뀐다).
constexpr StringView HandEditedBindings =
    "// edited by hand\n{\n  version: 1,\n  bindings: [\n    { command: "
    "\"54455354434D44530000000000000001\", primary: { key: \"F7\" }, secondary: null },\n  ],\n}\n";

template <class T>
ErrorCode CommandsErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

struct CountingListener final : EditorCommandsListener {
    void OnCommandSetsChanged(EditorCommands&) noexcept override {
        ++calls;
    }

    uint32 calls = 0;
};

// 단축키 파일 쓰기 결과를 센다(27장 STD95).
struct SaveResultListener final : EditorCommandsListener {
    void OnCommandSetsChanged(EditorCommands&) noexcept override {
    }

    void OnKeyBindingsSaved(EditorCommands&, ErrorCode error) noexcept override {
        ++saves;
        last = error;
    }

    uint32 saves = 0;
    ErrorCode last = ErrorCode::None;
};

// 시험 명령 셋 둘을 정의한다.
bool DefineCommands(ui::CommandSet& set) noexcept {
    return set.Add(FirstCommand, Invariant("First"), Invariant("The first command"),
                   {.primary = FirstDefault, .secondary = {}}, Invariant("Test"))
               .IsOk() &&
           set.Add(SecondCommand, Invariant("Second"), Invariant("The second command"), {},
                   Invariant("Test"))
               .IsOk();
}

// 시험 폴더다(현재 폴더 아래 `rocks-editor-commands-<tag>-<pid>` — 끝나면 지운다).
struct TempCommandFiles {
    explicit TempCommandFiles(const char* tag) noexcept {
        const int count = snprintf(root, sizeof(root), "rocks-editor-commands-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
    }

    ~TempCommandFiles() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        }
    }

    StringView Root() const noexcept {
        return StringView(root, rootBytes);
    }

    char root[96] = {};
    usize rootBytes = 0;
    bool made = false;
};

bool ReadCommandFile(Allocator& allocator, const TempCommandFiles& dir, StringView file,
                     Array<uint8>& out, bool& existed) noexcept {
    StringBuilder<> path(allocator);
    return path.TryAppend(dir.Root()) && path.TryAppend("/") && path.TryAppend(file) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(),
                         editor::MaxKeyBindingsFileBytes, out, existed);
}

bool WriteCommandFile(Allocator& allocator, const TempCommandFiles& dir, StringView file,
                      StringView text) noexcept {
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
    return WriteFileAtomically(platform::PhysicalFileSystem(), allocator, dir.Root(), file, bytes)
        .IsOk();
}

bool SameBytes(const Array<uint8>& bytes, StringView text) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()) == text;
}

} // namespace

TEST(EditorCommands_RegisterRulesAndRelease) {
    SystemAllocator allocator;
    EditorCommands commands(allocator);
    ui::CommandSet set(allocator);
    ui::CommandSet other(allocator);
    REQUIRE(DefineCommands(set));
    CountingListener listener;
    REQUIRE(commands.AddListener(listener).IsOk());
    CHECK(CommandsErrorOf(commands.AddListener(listener)) == ErrorCode::AlreadyExists);

    CHECK(CommandsErrorOf(commands.RegisterSet("", set)) == ErrorCode::InvalidArgument);
    CHECK(CommandsErrorOf(commands.RegisterSet("Has Space", set)) == ErrorCode::InvalidArgument);
    auto token = commands.RegisterSet("Test.Commands", set);
    REQUIRE(token.IsOk());
    CHECK(listener.calls == 1);
    CHECK(CommandsErrorOf(commands.RegisterSet("Test.Commands", other)) ==
          ErrorCode::AlreadyExists);
    CHECK(CommandsErrorOf(commands.RegisterSet("Test.Again", set)) == ErrorCode::AlreadyExists);
    CHECK(commands.FindSet("Test.Commands") == &set);
    REQUIRE(commands.SetCount() == 1);
    CHECK(commands.SetAt(0).name == "Test.Commands");
    CHECK(commands.SetAt(0).set == &set);
    CHECK(commands.SetAt(1).set == nullptr);

    // 등록된 셋은 바인딩 충돌 범위에 든다.
    auto match = commands.Bindings().FindByChord(FirstDefault, set);
    REQUIRE(match.HasValue());
    CHECK(match.Value().command == FirstCommand);

    // 토큰을 옮겨도 등록은 하나다. 놓으면 빠지고 관찰자가 듣는다. 덮어쓰기는 남는다(STD84).
    const ui::CommandInfo& first = *set.Find(FirstCommand);
    REQUIRE(commands.Bindings().SetChord(first, ui::CommandPrimarySlot, FirstOverride).IsOk());
    CommandSetToken moved = Move(token.Value());
    CHECK(!token.Value().IsActive());
    CHECK(moved.IsActive());
    moved.Reset();
    moved.Reset();
    CHECK(listener.calls == 2);
    CHECK(commands.FindSet("Test.Commands") == nullptr);
    CHECK(commands.SetCount() == 0);
    CHECK(commands.Bindings().Chords(first).primary == FirstOverride);
    CHECK(commands.Bindings().DiffersFromDefault(first));

    // 놓은 이름은 다시 쓸 수 있다.
    auto again = commands.RegisterSet("Test.Commands", set);
    CHECK(again.IsOk());
    CHECK(listener.calls == 3);
    // 뗀 관찰자는 더 듣지 않는다.
    commands.RemoveListener(listener);
    again.Value().Reset();
    CHECK(listener.calls == 3);
}

namespace {

// 알림 안에서 자기와 다른 관찰자를 떼고 새 관찰자를 붙인다(26.5절 6 — 알림은 할당하지 않는다).
struct DetachingListener final : EditorCommandsListener {
    void OnCommandSetsChanged(EditorCommands& commands) noexcept override {
        ++calls;
        commands.RemoveListener(*this);
        if (other != nullptr) {
            commands.RemoveListener(*other);
        }

        if (added != nullptr) {
            attached = commands.AddListener(*added).IsOk();
        }
    }

    EditorCommandsListener* other = nullptr;
    EditorCommandsListener* added = nullptr;
    uint32 calls = 0;
    bool attached = false;
};

} // namespace

TEST(EditorCommands_ListenersDetachDuringNotification) {
    SystemAllocator allocator;
    EditorCommands commands(allocator);
    ui::CommandSet set(allocator);
    REQUIRE(DefineCommands(set));
    DetachingListener detaching;
    CountingListener removed;
    CountingListener late;
    CountingListener kept;
    detaching.other = &removed;
    detaching.added = &late;
    REQUIRE(commands.AddListener(detaching).IsOk());
    REQUIRE(commands.AddListener(removed).IsOk());
    REQUIRE(commands.AddListener(kept).IsOk());

    // 뗀 관찰자는 이번 알림을 받지 않고, 붙인 관찰자는 다음 알림부터 받는다.
    auto token = commands.RegisterSet("Test.Commands", set);
    REQUIRE(token.IsOk());
    CHECK(detaching.calls == 1 && detaching.attached);
    CHECK(removed.calls == 0);
    CHECK(late.calls == 0);
    CHECK(kept.calls == 1);
    // 비운 칸은 알림 뒤에 지워져 다시 붙일 수 있다.
    REQUIRE(commands.AddListener(removed).IsOk());
    token.Value().Reset();
    CHECK(detaching.calls == 1);
    CHECK(removed.calls == 1 && late.calls == 1 && kept.calls == 2);
    commands.RemoveListener(removed);
    commands.RemoveListener(late);
    commands.RemoveListener(kept);
}

TEST(EditorCommands_MenuFillContextCommandLists) {
    SystemAllocator allocator;
    EditorCommands commands(allocator);
    ui::CommandSet set(allocator);
    ui::CommandSet other(allocator);
    REQUIRE(DefineCommands(set));
    REQUIRE(
        other
            .Add(Guid{TestCommandDomain, 9}, Invariant("Other"), Invariant("Another set's command"))
            .IsOk());
    ui::CommandList first(allocator, set, commands.Bindings());
    ui::CommandList second(allocator, other, commands.Bindings());
    ui::CommandList shadow(allocator, set, commands.Bindings());

    MenuFillContext context;
    CHECK(context.FindCommands(FirstCommand) == nullptr);
    REQUIRE(context.AddCommands(second).IsOk());
    REQUIRE(context.AddCommands(first).IsOk());
    CHECK(CommandsErrorOf(context.AddCommands(first)) == ErrorCode::AlreadyExists);
    REQUIRE(context.AddCommands(shadow).IsOk());
    // 매핑된 목록이 없으면 넣은 순서로 정의가 있는 첫 목록이다(항목은 꺼진 채 보인다).
    CHECK(context.FindCommands(FirstCommand) == &first);
    CHECK(context.FindCommands(Guid{TestCommandDomain, 9}) == &second);
    CHECK(context.FindCommands(Guid{TestCommandDomain, 99}) == nullptr);
    // 동작이 매핑된 첫 목록이 앞선다(UE GetActionForCommand — 같은 셋 목록이 여럿인 막대 문맥).
    REQUIRE(
        shadow.Map(FirstCommand, {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}));
    CHECK(context.FindCommands(FirstCommand) == &shadow);
    CHECK(context.FindCommands(SecondCommand) == &first);

    // 값으로 복사된다(하위 메뉴가 쓴다).
    const MenuFillContext copy = context;
    CHECK(copy.CommandListCount() == 3);
    CHECK(copy.FindCommands(SecondCommand) == &first);

    ui::CommandList extra(allocator, other, commands.Bindings());
    REQUIRE(context.AddCommands(extra).IsOk());
    CHECK(context.CommandListCount() == MenuCommandListCapacity);
    ui::CommandList overflow(allocator, other, commands.Bindings());
    CHECK(CommandsErrorOf(context.AddCommands(overflow)) == ErrorCode::CapacityExceeded);
}

TEST(EditorCommands_FileMissingThenRoundTrip) {
    SystemAllocator allocator;
    TempCommandFiles dir("roundtrip");
    REQUIRE(dir.made);
    ui::CommandSet set(allocator);
    REQUIRE(DefineCommands(set));
    const ui::CommandInfo* first = set.Find(FirstCommand);
    REQUIRE(first != nullptr);
    {
        EditorCommands commands(allocator);
        auto token = commands.RegisterSet("Test.Commands", set);
        REQUIRE(token.IsOk());
        CHECK(CommandsErrorOf(commands.SaveFile()) == ErrorCode::NotReady);
        // 파일이 없으면 기본이고 아무것도 쓰지 않는다.
        REQUIRE(commands.EnableFile(dir.Root()).IsOk());
        CHECK(CommandsErrorOf(commands.EnableFile(dir.Root())) == ErrorCode::AlreadyExists);
        CHECK(commands.Bindings().Chords(*first).primary == FirstDefault);
        Array<uint8> bytes(allocator);
        bool existed = true;
        REQUIRE(ReadCommandFile(allocator, dir, KeyBindingsFileName, bytes, existed));
        CHECK(!existed);

        // 바꾸면 바로 쓴다.
        REQUIRE(commands.Bindings().SetChord(*first, ui::CommandPrimarySlot, FirstOverride).IsOk());
        REQUIRE(ReadCommandFile(allocator, dir, KeyBindingsFileName, bytes, existed));
        CHECK(existed);
    }

    // 새 등록부가 읽으면 덮어쓰기가 돌아온다.
    EditorCommands reopened(allocator);
    auto token = reopened.RegisterSet("Test.Commands", set);
    REQUIRE(token.IsOk());
    REQUIRE(reopened.EnableFile(dir.Root()).IsOk());
    CHECK(reopened.Bindings().Chords(*first).primary == FirstOverride);
    CHECK(reopened.Bindings().DiffersFromDefault(*first));
}

TEST(EditorCommands_FileLoadDoesNotRewrite) {
    SystemAllocator allocator;
    TempCommandFiles dir("load");
    REQUIRE(dir.made);
    REQUIRE(WriteCommandFile(allocator, dir, KeyBindingsFileName, HandEditedBindings));
    ui::CommandSet set(allocator);
    REQUIRE(DefineCommands(set));
    EditorCommands commands(allocator);
    auto token = commands.RegisterSet("Test.Commands", set);
    REQUIRE(token.IsOk());
    REQUIRE(commands.EnableFile(dir.Root()).IsOk());
    const ui::CommandInfo* first = set.Find(FirstCommand);
    REQUIRE(first != nullptr);
    CHECK(commands.Bindings().Chords(*first).primary == ui::KeyChord{.key = input::Key::F7});

    // 읽어 적용한 바뀜은 쓰지 않는다(사람이 고친 글이 그대로다).
    Array<uint8> bytes(allocator);
    bool existed = false;
    REQUIRE(ReadCommandFile(allocator, dir, KeyBindingsFileName, bytes, existed));
    CHECK(existed);
    CHECK(SameBytes(bytes, HandEditedBindings));
}

TEST(EditorCommands_CorruptFileIsKept) {
    SystemAllocator allocator;
    TempCommandFiles dir("corrupt");
    REQUIRE(dir.made);
    constexpr StringView Garbage = "{ version: 1, bindings: [ { command: ";
    REQUIRE(WriteCommandFile(allocator, dir, KeyBindingsFileName, Garbage));
    ui::CommandSet set(allocator);
    REQUIRE(DefineCommands(set));
    EditorCommands commands(allocator);
    auto token = commands.RegisterSet("Test.Commands", set);
    REQUIRE(token.IsOk());
    REQUIRE(commands.EnableFile(dir.Root()).IsOk());
    const ui::CommandInfo* first = set.Find(FirstCommand);
    REQUIRE(first != nullptr);
    CHECK(commands.Bindings().Chords(*first).primary == FirstDefault);

    Array<uint8> bytes(allocator);
    bool existed = false;
    REQUIRE(ReadCommandFile(allocator, dir, RejectedKeyBindingsFileName, bytes, existed));
    CHECK(existed);
    CHECK(SameBytes(bytes, Garbage));

    // 남긴 뒤에는 저장이 된다(깨진 파일을 새 값으로 바꾼다).
    REQUIRE(commands.Bindings().SetChord(*first, ui::CommandPrimarySlot, FirstOverride).IsOk());
    REQUIRE(ReadCommandFile(allocator, dir, KeyBindingsFileName, bytes, existed));
    CHECK(existed);
    CHECK(!SameBytes(bytes, Garbage));
}

TEST(EditorCommands_UnreadableFileIsNotOverwritten) {
    SystemAllocator allocator;
    TempCommandFiles dir("unreadable");
    REQUIRE(dir.made);
    // 파일 자리에 폴더를 두어 읽지 못하게 한다.
    char blocker[160] = {};
    const int count = snprintf(blocker, sizeof(blocker), "%s/EditorKeyBindings.json", dir.root);
    REQUIRE(count > 0 && static_cast<usize>(count) < sizeof(blocker));
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), blocker,
                                        static_cast<usize>(count)));
    ui::CommandSet set(allocator);
    REQUIRE(DefineCommands(set));
    EditorCommands commands(allocator);
    auto token = commands.RegisterSet("Test.Commands", set);
    REQUIRE(token.IsOk());
    REQUIRE(commands.EnableFile(dir.Root()).IsOk());
    const ui::CommandInfo* first = set.Find(FirstCommand);
    REQUIRE(first != nullptr);
    CHECK(commands.Bindings().Chords(*first).primary == FirstDefault);

    // 바꿔도 쓰지 않고, 직접 저장도 막힌다.
    REQUIRE(commands.Bindings().SetChord(*first, ui::CommandPrimarySlot, FirstOverride).IsOk());
    CHECK(CommandsErrorOf(commands.SaveFile()) == ErrorCode::Unsupported);
    // 폴더가 그대로다(파일로 바뀌지 않았다).
    Array<uint8> bytes(allocator);
    bool existed = false;
    CHECK(!ReadCommandFile(allocator, dir, KeyBindingsFileName, bytes, existed));
}

// 바인딩이 바뀌어 파일을 쓴 결과가 관찰자에게 간다(27장 27.6절 ST5e2): 쓸 수 있으면 None, 읽지
// 못한 파일로 막혔으면 Unsupported. 파일이 꺼진 등록부는 알리지 않는다.
TEST(EditorCommands_SaveResultReachesListeners) {
    SystemAllocator allocator;
    ui::CommandSet set(allocator);
    REQUIRE(DefineCommands(set));
    const ui::CommandInfo* first = set.Find(FirstCommand);
    REQUIRE(first != nullptr);

    {
        EditorCommands commands(allocator);
        auto token = commands.RegisterSet("Test.Commands", set);
        REQUIRE(token.IsOk());
        SaveResultListener listener;
        REQUIRE(commands.AddListener(listener).IsOk());
        REQUIRE(commands.Bindings().SetChord(*first, ui::CommandPrimarySlot, FirstOverride).IsOk());
        CHECK(listener.saves == 0);
        commands.RemoveListener(listener);
    }

    {
        TempCommandFiles dir("saveresult");
        REQUIRE(dir.made);
        EditorCommands commands(allocator);
        auto token = commands.RegisterSet("Test.Commands", set);
        REQUIRE(token.IsOk());
        SaveResultListener listener;
        REQUIRE(commands.AddListener(listener).IsOk());
        REQUIRE(commands.EnableFile(dir.Root()).IsOk());
        REQUIRE(commands.Bindings().SetChord(*first, ui::CommandPrimarySlot, FirstOverride).IsOk());
        CHECK(listener.saves == 1);
        CHECK(listener.last == ErrorCode::None);
        commands.RemoveListener(listener);
    }

    TempCommandFiles dir("saveblocked");
    REQUIRE(dir.made);
    char blocker[160] = {};
    const int count = snprintf(blocker, sizeof(blocker), "%s/EditorKeyBindings.json", dir.root);
    REQUIRE(count > 0 && static_cast<usize>(count) < sizeof(blocker));
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), blocker,
                                        static_cast<usize>(count)));
    EditorCommands commands(allocator);
    auto token = commands.RegisterSet("Test.Commands", set);
    REQUIRE(token.IsOk());
    SaveResultListener listener;
    REQUIRE(commands.AddListener(listener).IsOk());
    REQUIRE(commands.EnableFile(dir.Root()).IsOk());
    REQUIRE(commands.Bindings().SetChord(*first, ui::CommandPrimarySlot, FirstOverride).IsOk());
    CHECK(listener.saves == 1);
    CHECK(listener.last == ErrorCode::Unsupported);
    commands.RemoveListener(listener);
}

} // namespace editor_commands_tests_file
