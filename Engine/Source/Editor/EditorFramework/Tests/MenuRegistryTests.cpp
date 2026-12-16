#include <EditorFramework/Menus/MenuRegistry.h>

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 메뉴 등록부 시험이다(Docs/Design/RocksStrata/25-MenuRegistry.ko.md — UE UToolMenus): 자리 규칙
// 다섯과 늦게 온 대상·없는 대상, 등록 전 확장, 같은 이름(같은·다른 소유자), 소유자 놓기, 부모
// 합치기와 고리, 입력 검사, revision·관찰자, 메뉴 막대 목록. 위젯 채우기(Fill·FillToolBar)는 셸
// self-test가 실제 메뉴로 본다(25.6절).
using namespace rocks;

namespace menu_registry_tests_file {

using editor::MenuDesc;
using editor::MenuEntryDesc;
using editor::MenuEntryKind;
using editor::MenuInsert;
using editor::MenuInsertPosition;
using editor::MenuKind;
using editor::MenuOutlineItem;
using editor::MenuOutlineKind;
using editor::MenuOwnerToken;
using editor::MenuRegistry;
using editor::MenuRegistryListener;
using editor::MenuSectionDesc;
using editor::MenuSectionFill;

namespace {

constexpr StringView TestMenu = "Test.Menu";

template <class T>
ErrorCode MenuErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

struct Bench {
    SystemAllocator allocator;
    MenuRegistry registry{allocator};
    MenuOwnerToken shell;
    MenuOwnerToken module;

    bool Start() noexcept {
        auto first = registry.CreateOwner("Shell");
        auto second = registry.CreateOwner("Module");
        if (!first || !second) {
            return false;
        }

        shell = Move(first.Value());
        module = Move(second.Value());
        return true;
    }

    // 항목 이름 순서다(묶음 시작은 "[이름]", 동적 채우기는 "{이름}").
    bool OutlineIs(StringView menu, std::initializer_list<StringView> expected) noexcept {
        Array<MenuOutlineItem> items(allocator);
        if (!registry.Outline(menu, items) || items.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (StringView want : expected) {
            const MenuOutlineItem& item = items[index++];
            StringView shown = item.name;
            if (item.kind == MenuOutlineKind::Section) {
                if (want.IsEmpty() || want.Data()[0] != '[') {
                    return false;
                }

                want = want.SliceBytes(1, want.ByteCount() - 2);
            } else if (item.kind == MenuOutlineKind::DynamicFill) {
                if (want.IsEmpty() || want.Data()[0] != '{') {
                    return false;
                }

                want = want.SliceBytes(1, want.ByteCount() - 2);
            }

            if (shown != want) {
                return false;
            }
        }

        return true;
    }
};

MenuSectionDesc Section(StringView name, MenuInsertPosition position = MenuInsertPosition::Default,
                        StringView target = {}) noexcept {
    return MenuSectionDesc{.name = name, .insert = {.position = position, .target = target}};
}

MenuEntryDesc Action(StringView name, MenuInsertPosition position = MenuInsertPosition::Default,
                     StringView target = {}) noexcept {
    return MenuEntryDesc{.kind = MenuEntryKind::Action,
                         .name = name,
                         .label = Text::FromValue(name),
                         .insert = {.position = position, .target = target}};
}

MenuEntryDesc SubMenu(StringView name, StringView menu) noexcept {
    return MenuEntryDesc{.kind = MenuEntryKind::SubMenu,
                         .name = name,
                         .label = Text::FromValue(name),
                         .subMenu = menu};
}

struct CountingListener final : MenuRegistryListener {
    uint32 calls = 0;
    uint64 last = 0;

    void OnMenusChanged(MenuRegistry&, uint64 revision) noexcept override {
        ++calls;
        last = revision;
    }
};

} // namespace

// 묶음 자리 규칙(UE FindInsertIndex): First는 앞, Last는 끝, Default는 Last 앞, Before·After는 대상
// 기준이고 같은 자리 지정끼리는 등록 순서다. 대상이 늦게 와도 기다렸다 놓는다.
TEST(MenuRegistry_SectionPlacementRules) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    REQUIRE(registry.RegisterMenu(bench.shell, TestMenu));
    REQUIRE(registry.AddSection(bench.shell, TestMenu, Section("A")));
    REQUIRE(registry.AddSection(bench.shell, TestMenu, Section("Z", MenuInsertPosition::Last)));
    REQUIRE(
        registry.AddSection(bench.module, TestMenu, Section("First", MenuInsertPosition::First)));
    REQUIRE(registry.AddSection(bench.module, TestMenu,
                                Section("BeforeA", MenuInsertPosition::Before, "A")));
    REQUIRE(registry.AddSection(bench.module, TestMenu,
                                Section("AfterA", MenuInsertPosition::After, "A")));
    REQUIRE(registry.AddSection(bench.module, TestMenu,
                                Section("AfterA2", MenuInsertPosition::After, "A")));
    REQUIRE(registry.AddSection(bench.module, TestMenu,
                                Section("Late", MenuInsertPosition::After, "Later")));
    REQUIRE(registry.AddSection(bench.shell, TestMenu, Section("Later")));
    CHECK(bench.OutlineIs(TestMenu, {"[First]", "[BeforeA]", "[A]", "[AfterA]", "[AfterA2]",
                                     "[Later]", "[Late]", "[Z]"}));

    // 끝내 없는 대상은 Warning 뒤 끝이다(UE 기본 Fallback Insert·Log).
    REQUIRE(registry.AddSection(bench.module, TestMenu,
                                Section("Orphan", MenuInsertPosition::Before, "Missing")));
    CHECK(bench.OutlineIs(TestMenu, {"[First]", "[BeforeA]", "[A]", "[AfterA]", "[AfterA2]",
                                     "[Later]", "[Late]", "[Z]", "[Orphan]"}));
}

// 항목 자리도 같은 규칙이다(묶음 안). 다른 소유자가 남의 항목 앞뒤에 넣는다.
TEST(MenuRegistry_EntryPlacementRules) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    REQUIRE(registry.RegisterMenu(bench.shell, TestMenu));
    REQUIRE(registry.AddEntry(bench.shell, TestMenu, "File", Action("Save")));
    REQUIRE(
        registry.AddEntry(bench.shell, TestMenu, "File", Action("Exit", MenuInsertPosition::Last)));
    REQUIRE(registry.AddEntry(bench.module, TestMenu, "File",
                              Action("Import", MenuInsertPosition::Before, "Exit")));
    REQUIRE(registry.AddEntry(bench.module, TestMenu, "File",
                              Action("New", MenuInsertPosition::First)));
    REQUIRE(
        registry.AddEntry(bench.module, TestMenu, "File",
                          {.kind = MenuEntryKind::Separator,
                           .insert = {.position = MenuInsertPosition::After, .target = "Save"}}));
    CHECK(bench.OutlineIs(TestMenu, {"[File]", "New", "Save", "", "Import", "Exit"}));
}

// 등록 전 확장은 보관했다가 등록되면 보인다(UE ExtendMenu). 등록 전 Outline은 NotFound다.
TEST(MenuRegistry_ExtendBeforeRegister) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    REQUIRE(registry.AddEntry(bench.module, TestMenu, "Tools", Action("Probe")));
    CHECK(!registry.IsRegistered(TestMenu));
    Array<MenuOutlineItem> items(bench.allocator);
    CHECK(MenuErrorOf(registry.Outline(TestMenu, items)) == ErrorCode::NotFound);
    CHECK(MenuErrorOf(registry.KindOf(TestMenu)) == ErrorCode::NotFound);

    REQUIRE(registry.RegisterMenu(bench.shell, TestMenu, {.kind = MenuKind::ToolBar}));
    CHECK(registry.IsRegistered(TestMenu));
    CHECK(registry.KindOf(TestMenu).Value() == MenuKind::ToolBar);
    CHECK(bench.OutlineIs(TestMenu, {"[Tools]", "Probe"}));
}

// 같은 이름: 같은 소유자는 자리에서 바꾸고, 다른 소유자는 AlreadyExists다(UE는 덮어쓴다). 메뉴
// 등록· 동적 묶음도 같다.
TEST(MenuRegistry_SameNameOwnership) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    REQUIRE(registry.RegisterMenu(bench.shell, TestMenu));
    REQUIRE(registry.AddEntry(bench.shell, TestMenu, "S", Action("One")));
    REQUIRE(registry.AddEntry(bench.shell, TestMenu, "S", Action("Two")));
    REQUIRE(registry.AddEntry(bench.shell, TestMenu, "S", Action("One")));
    CHECK(bench.OutlineIs(TestMenu, {"[S]", "One", "Two"}));
    CHECK(MenuErrorOf(registry.AddEntry(bench.module, TestMenu, "S", Action("One"))) ==
          ErrorCode::AlreadyExists);
    CHECK(MenuErrorOf(registry.RegisterMenu(bench.module, TestMenu)) == ErrorCode::AlreadyExists);
    REQUIRE(registry.RegisterMenu(bench.shell, TestMenu, {.kind = MenuKind::MenuBar}));
    CHECK(registry.KindOf(TestMenu).Value() == MenuKind::MenuBar);

    MenuSectionFill fill;
    fill.menu = editor::MenuDynamicFill::CreateLambda(
        [](ui::MenuBuilder&, const editor::MenuFillContext&) noexcept {
            return Result<void>::Success();
        });
    REQUIRE(registry.AddDynamicSection(bench.shell, TestMenu, Section("Live"), Move(fill)));
    MenuSectionFill other;
    other.menu = editor::MenuDynamicFill::CreateLambda(
        [](ui::MenuBuilder&, const editor::MenuFillContext&) noexcept {
            return Result<void>::Success();
        });
    CHECK(MenuErrorOf(registry.AddDynamicSection(bench.module, TestMenu, Section("Live"),
                                                 Move(other))) == ErrorCode::AlreadyExists);
    CHECK(bench.OutlineIs(TestMenu, {"[S]", "One", "Two", "[Live]", "{Live}"}));
}

// 소유자 놓기: 그 소유자의 항목·동적 묶음·빈 자기 묶음이 빠지고, 남의 항목이 남은 묶음은 남는다.
// 메뉴를 등록한 소유자를 놓으면 자리 메뉴로 돌아가고, 다시 등록하면 남은 확장이 보인다.
TEST(MenuRegistry_ReleaseOwner) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    REQUIRE(registry.RegisterMenu(bench.shell, TestMenu));
    REQUIRE(registry.AddEntry(bench.shell, TestMenu, "Shared", Action("ShellItem")));
    REQUIRE(registry.AddEntry(bench.module, TestMenu, "Shared", Action("ModuleItem")));
    REQUIRE(registry.AddEntry(bench.module, TestMenu, "Own", Action("OwnItem")));
    MenuSectionFill fill;
    fill.menu = editor::MenuDynamicFill::CreateLambda(
        [](ui::MenuBuilder&, const editor::MenuFillContext&) noexcept {
            return Result<void>::Success();
        });
    // 암묵 묶음 Shared는 처음 선언(동적 묶음) 때 선언 순서 자리로 옮겨 Own 뒤다(STD75).
    REQUIRE(registry.AddDynamicSection(bench.module, TestMenu, Section("Shared"), Move(fill)));
    CHECK(bench.OutlineIs(TestMenu,
                          {"[Own]", "OwnItem", "[Shared]", "{Shared}", "ShellItem", "ModuleItem"}));

    bench.module.Reset();
    CHECK(!bench.module.IsActive());
    CHECK(bench.OutlineIs(TestMenu, {"[Shared]", "ShellItem"}));

    // 등록한 소유자를 놓으면 자리 메뉴다 — 남의 확장은 남아 다시 등록하면 보인다.
    auto late = registry.CreateOwner("Late");
    REQUIRE(late);
    REQUIRE(registry.AddEntry(late.Value(), TestMenu, "Shared", Action("LateItem")));
    bench.shell.Reset();
    CHECK(!registry.IsRegistered(TestMenu));
    auto again = registry.CreateOwner("Again");
    REQUIRE(again);
    REQUIRE(registry.RegisterMenu(again.Value(), TestMenu));
    CHECK(bench.OutlineIs(TestMenu, {"[Shared]", "LateItem"}));
    late.Value().Reset();
    again.Value().Reset();
}

// 부모 합치기: 부모 묶음 뒤에 자식 묶음, 같은 이름 묶음은 합치고 자식 항목은 자리 규칙대로
// 들어간다. 부모 사슬 고리는 Warning 뒤 멈춘다.
TEST(MenuRegistry_ParentHierarchy) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    REQUIRE(registry.RegisterMenu(bench.shell, "Test.Base"));
    REQUIRE(registry.AddEntry(bench.shell, "Test.Base", "S", Action("Base1")));
    REQUIRE(registry.AddEntry(bench.shell, "Test.Base", "S", Action("Base2")));
    REQUIRE(registry.RegisterMenu(bench.module, "Test.Child", {.parent = "Test.Base"}));
    REQUIRE(registry.AddEntry(bench.module, "Test.Child", "S",
                              Action("Child", MenuInsertPosition::After, "Base1")));
    REQUIRE(
        registry.AddSection(bench.module, "Test.Child", Section("Top", MenuInsertPosition::First)));
    REQUIRE(registry.AddEntry(bench.module, "Test.Child", "Top", Action("TopItem")));
    CHECK(bench.OutlineIs("Test.Child", {"[Top]", "TopItem", "[S]", "Base1", "Child", "Base2"}));
    CHECK(bench.OutlineIs("Test.Base", {"[S]", "Base1", "Base2"}));

    REQUIRE(registry.RegisterMenu(bench.shell, "Test.Loop1", {.parent = "Test.Loop2"}));
    REQUIRE(registry.RegisterMenu(bench.shell, "Test.Loop2", {.parent = "Test.Loop1"}));
    REQUIRE(registry.AddEntry(bench.shell, "Test.Loop1", "S", Action("Looped")));
    CHECK(bench.OutlineIs("Test.Loop1", {"[S]", "Looped"}));
}

// 입력 검사: 이름 규칙, 자리 대상, 종류별 필수 값, 이 등록부의 활성 소유자.
TEST(MenuRegistry_RejectsInvalidInput) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    CHECK(MenuErrorOf(registry.RegisterMenu(bench.shell, "")) == ErrorCode::InvalidArgument);
    CHECK(MenuErrorOf(registry.RegisterMenu(bench.shell, "Has Space")) ==
          ErrorCode::InvalidArgument);
    CHECK(MenuErrorOf(registry.RegisterMenu(bench.shell, TestMenu, {.parent = "Bad Parent"})) ==
          ErrorCode::InvalidArgument);
    CHECK(MenuErrorOf(registry.AddSection(bench.shell, TestMenu,
                                          Section("S", MenuInsertPosition::After))) ==
          ErrorCode::InvalidArgument);
    CHECK(MenuErrorOf(registry.AddEntry(bench.shell, TestMenu, "S",
                                        {.kind = MenuEntryKind::Action, .name = "NoLabel"})) ==
          ErrorCode::InvalidArgument);
    CHECK(MenuErrorOf(registry.AddEntry(bench.shell, TestMenu, "S",
                                        {.kind = MenuEntryKind::Command, .name = "NoId"})) ==
          ErrorCode::InvalidArgument);
    CHECK(
        MenuErrorOf(registry.AddEntry(
            bench.shell, TestMenu, "S",
            {.kind = MenuEntryKind::SubMenu, .name = "NoMenu", .label = Text::FromValue("Sub")})) ==
        ErrorCode::InvalidArgument);
    CHECK(MenuErrorOf(registry.AddDynamicSection(bench.shell, TestMenu, Section("D"),
                                                 MenuSectionFill{})) == ErrorCode::InvalidArgument);

    MenuOwnerToken empty;
    CHECK(MenuErrorOf(registry.RegisterMenu(empty, TestMenu)) == ErrorCode::InvalidArgument);
    MenuRegistry other(bench.allocator);
    auto foreign = other.CreateOwner("Foreign");
    REQUIRE(foreign);
    CHECK(MenuErrorOf(registry.RegisterMenu(foreign.Value(), TestMenu)) ==
          ErrorCode::InvalidArgument);
    foreign.Value().Reset();
    CHECK(!registry.IsRegistered(TestMenu));
}

// revision·관찰자: 바꿀 때마다 오르고 알린다(놓기 포함). 빼면 더 알리지 않는다.
TEST(MenuRegistry_RevisionAndListener) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    CountingListener listener;
    REQUIRE(registry.AddListener(listener));
    CHECK(MenuErrorOf(registry.AddListener(listener)) == ErrorCode::AlreadyExists);
    const uint64 start = registry.Revision();
    REQUIRE(registry.RegisterMenu(bench.shell, TestMenu));
    REQUIRE(registry.AddEntry(bench.module, TestMenu, "S", Action("Item")));
    bench.module.Reset();
    CHECK(listener.calls == 3 && registry.Revision() == start + 3 &&
          listener.last == registry.Revision());

    registry.RemoveListener(listener);
    REQUIRE(registry.AddSection(bench.shell, TestMenu, Section("T")));
    CHECK(listener.calls == 3 && registry.Revision() == start + 4);
}

// 메뉴 막대 목록: 하위 메뉴 항목만 순서대로(다른 종류는 Warning 뒤 뺀다), 글자와 메뉴 이름.
TEST(MenuRegistry_CollectBarMenus) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    REQUIRE(registry.RegisterMenu(bench.shell, "Test.Bar", {.kind = MenuKind::MenuBar}));
    REQUIRE(registry.AddEntry(bench.shell, "Test.Bar", "", SubMenu("File", "Test.Bar.File")));
    REQUIRE(registry.AddEntry(bench.shell, "Test.Bar", "",
                              {.kind = MenuEntryKind::SubMenu,
                               .name = "Help",
                               .label = Text::FromValue("Help"),
                               .subMenu = "Test.Bar.Help",
                               .insert = {.position = MenuInsertPosition::Last}}));
    REQUIRE(
        registry.AddEntry(bench.module, "Test.Bar", "",
                          {.kind = MenuEntryKind::SubMenu,
                           .name = "Tools",
                           .label = Text::FromValue("Tools"),
                           .subMenu = "Test.Bar.Tools",
                           .insert = {.position = MenuInsertPosition::After, .target = "File"}}));
    REQUIRE(registry.AddEntry(bench.module, "Test.Bar", "", Action("Stray")));

    Array<editor::MenuBarItem> items(bench.allocator);
    REQUIRE(registry.CollectBarMenus("Test.Bar", items));
    REQUIRE(items.Size() == 3);
    CHECK(items[0].menu == "Test.Bar.File" && items[1].menu == "Test.Bar.Tools" &&
          items[2].menu == "Test.Bar.Help");
    Array<editor::MenuBarItem> missing(bench.allocator);
    CHECK(MenuErrorOf(registry.CollectBarMenus("Test.None", missing)) == ErrorCode::NotFound);
}

namespace {

// 묶음 name의 머리글 원문이다(없으면 빈 값).
StringView HeadingOf(Bench& bench, StringView menu, StringView section) noexcept {
    Array<MenuOutlineItem> items(bench.allocator);
    if (!bench.registry.Outline(menu, items)) {
        return {};
    }

    for (const MenuOutlineItem& item : items) {
        if (item.kind == MenuOutlineKind::Section && item.name == section && item.heading) {
            return item.heading->SourcePattern();
        }
    }

    return {};
}

// 알림 안에서 자기를 떼는 관찰자다.
struct SelfRemovingMenuListener final : MenuRegistryListener {
    uint32 calls = 0;

    void OnMenusChanged(MenuRegistry& registry, uint64) noexcept override {
        ++calls;
        registry.RemoveListener(*this);
    }
};

// 경고를 센다(EditorFramework 범주).
class MenuWarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && event.category == "EditorFramework") {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

} // namespace

// 이미 있는 묶음에 AddSection(UE UToolMenu::AddSection): 기능 모듈 AddEntry가 Default 자리로 먼저
// 만든 묶음도 셸의 머리글·Last 자리를 받고 소유가 셸로 넘어간다 — 모듈을 놓아도 머리글이 남고,
// 다시 올려도 같은 자리다(Edit 메뉴 Configuration 순서, 25.5절 1).
TEST(MenuRegistry_DeclaredSectionOverridesImplicit) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    REQUIRE(registry.RegisterMenu(bench.shell, TestMenu));
    REQUIRE(registry.AddEntry(bench.module, TestMenu, "Configuration", Action("Settings")));
    REQUIRE(registry.AddEntry(bench.shell, TestMenu, "History", Action("Undo")));
    MenuSectionDesc configuration = Section("Configuration", MenuInsertPosition::Last);
    configuration.heading = Text::FromValue("Configuration");
    REQUIRE(registry.AddSection(bench.shell, TestMenu, configuration));
    CHECK(bench.OutlineIs(TestMenu, {"[History]", "Undo", "[Configuration]", "Settings"}));
    CHECK(HeadingOf(bench, TestMenu, "Configuration") == "Configuration");

    // 다른 머리글로 다시 AddSection하면 덮어쓰고, Default 자리는 앞 자리를 지우지 않는다.
    MenuSectionDesc renamed = Section("Configuration");
    renamed.heading = Text::FromValue("Setup");
    REQUIRE(registry.AddSection(bench.module, TestMenu, renamed));
    CHECK(HeadingOf(bench, TestMenu, "Configuration") == "Setup");
    CHECK(bench.OutlineIs(TestMenu, {"[History]", "Undo", "[Configuration]", "Settings"}));

    // 모듈을 놓아도 셸 묶음이라 남고(빈 묶음), 다시 올린 항목은 같은 자리에 든다.
    bench.module.Reset();
    CHECK(bench.OutlineIs(TestMenu, {"[History]", "Undo", "[Configuration]"}));
    auto reloaded = registry.CreateOwner("Reloaded");
    REQUIRE(reloaded);
    REQUIRE(registry.AddEntry(reloaded.Value(), TestMenu, "Configuration", Action("Settings")));
    CHECK(bench.OutlineIs(TestMenu, {"[History]", "Undo", "[Configuration]", "Settings"}));
    CHECK(HeadingOf(bench, TestMenu, "Configuration") == "Setup");
    reloaded.Value().Reset();

    // 암묵 묶음은 자리가 없다: 모듈이 먼저 Content에 더해도 셸이 Default로 File·Content·Play를
    // 선언하면 그 순서다(주 툴바 Sparks 콤보, 41.6절).
    constexpr StringView toolBar = "Test.ToolBar";
    REQUIRE(registry.RegisterMenu(bench.shell, toolBar));
    auto feature = registry.CreateOwner("Feature");
    REQUIRE(feature);
    REQUIRE(registry.AddEntry(feature.Value(), toolBar, "Content",
                              Action("Sparks", MenuInsertPosition::After, "Add")));
    for (const StringView section :
         {StringView("File"), StringView("Content"), StringView("Play")}) {
        REQUIRE(registry.AddSection(bench.shell, toolBar, Section(section)));
    }

    REQUIRE(registry.AddEntry(bench.shell, toolBar, "File", Action("Save")));
    REQUIRE(registry.AddEntry(bench.shell, toolBar, "Content", Action("Add")));
    REQUIRE(registry.AddEntry(bench.shell, toolBar, "Play", Action("Play")));
    CHECK(bench.OutlineIs(toolBar,
                          {"[File]", "Save", "[Content]", "Add", "Sparks", "[Play]", "Play"}));
    feature.Value().Reset();
}

// 묶음 소유자가 먼저 놓이면 주인 없는 묶음이 되고, 남은 항목 소유자가 놓이면 지워진다(빈 묶음이
// 남지 않는다).
TEST(MenuRegistry_OrphanSectionRemovedWhenEmpty) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    REQUIRE(registry.RegisterMenu(bench.shell, TestMenu));
    REQUIRE(registry.AddEntry(bench.shell, TestMenu, "Keep", Action("Anchor")));
    auto declarer = registry.CreateOwner("Declarer");
    REQUIRE(declarer);
    REQUIRE(registry.AddSection(declarer.Value(), TestMenu, Section("Shared")));
    REQUIRE(registry.AddEntry(bench.module, TestMenu, "Shared", Action("Item")));
    declarer.Value().Reset();
    CHECK(bench.OutlineIs(TestMenu, {"[Keep]", "Anchor", "[Shared]", "Item"}));
    bench.module.Reset();
    CHECK(bench.OutlineIs(TestMenu, {"[Keep]", "Anchor"}));
}

// 부모 사슬에서 같은 이름 항목은 자식이 대신한다(UE AssembleMenuSection): Default 자리면 부모 자리
// 그대로, 자리를 정했으면 부모 것을 빼고 새 자리에 놓는다. 없는 부모는 Warning 뒤 사슬을 끊는다.
TEST(MenuRegistry_ChildEntriesOverrideParentAndMissingParentWarns) {
    SystemAllocator allocator;
    MenuWarningSink sink;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Trace;
    LogSystem logs(allocator, config);
    REQUIRE(logs.AddSink(sink));
    REQUIRE(logs.Start());
    {
        LogInstallScope installed(logs);
        Bench bench;
        REQUIRE(bench.Start());
        MenuRegistry& registry = bench.registry;
        REQUIRE(registry.RegisterMenu(bench.shell, "Test.Base"));
        REQUIRE(registry.AddEntry(bench.shell, "Test.Base", "S", Action("A")));
        REQUIRE(registry.AddEntry(bench.shell, "Test.Base", "S", Action("B")));
        REQUIRE(registry.AddEntry(bench.shell, "Test.Base", "S", Action("C")));
        REQUIRE(registry.RegisterMenu(bench.module, "Test.Child", {.parent = "Test.Base"}));
        MenuEntryDesc replacement = Action("B");
        replacement.label = Text::FromValue("Child B");
        REQUIRE(registry.AddEntry(bench.module, "Test.Child", "S", Move(replacement)));
        REQUIRE(registry.AddEntry(bench.module, "Test.Child", "S",
                                  Action("A", MenuInsertPosition::Last)));
        CHECK(bench.OutlineIs("Test.Child", {"[S]", "B", "C", "A"}));
        CHECK(bench.OutlineIs("Test.Base", {"[S]", "A", "B", "C"}));

        REQUIRE(registry.RegisterMenu(bench.module, "Test.Orphan", {.parent = "Test.Missing"}));
        REQUIRE(registry.AddEntry(bench.module, "Test.Orphan", "S", Action("Own")));
        (void)logs.Pump();
        const uint32 before = sink.warnings;
        CHECK(bench.OutlineIs("Test.Orphan", {"[S]", "Own"}));
        (void)logs.Pump();
        CHECK(sink.warnings == before + 1);
    }
}

// 알림 안에서 관찰자가 자기를 떼도 다음 관찰자는 이번 알림을 받는다.
TEST(MenuRegistry_ListenerRemovalDuringNotificationSkipsNone) {
    Bench bench;
    REQUIRE(bench.Start());
    MenuRegistry& registry = bench.registry;
    SelfRemovingMenuListener first;
    CountingListener second;
    REQUIRE(registry.AddListener(first));
    REQUIRE(registry.AddListener(second));
    REQUIRE(registry.RegisterMenu(bench.shell, TestMenu));
    CHECK(first.calls == 1 && second.calls == 1);
    REQUIRE(registry.AddSection(bench.shell, TestMenu, Section("T")));
    CHECK(first.calls == 1 && second.calls == 2);
    registry.RemoveListener(second);
}

} // namespace menu_registry_tests_file
