#include "../../../../../../Source/Developer/AssetCommandlets/Tests/AssetCommandletTestSupport.h"
#include "../../../../../../Source/Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../../../../../Source/Runtime/UiWidget/Tests/WarningCapture.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/ScopeExit.h>
#include <Core/Text/StringBuilder.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputKey.h>
#include <Localization/TextContext.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <UiCore/NavigationConfig.h>
#include <UiAssetTools/EditorPackageWidgetAssetSource.h>
#include <UiAssetTools/UiValidateCommandlet.h>
#include <UiFramework/Application/Application.h>
#include <UiInventorySample/InventoryItemViewModel.generated.h>
#include <UiInventorySample/InventorySampleNames.h>
#include <UiInventorySample/InventoryScreen.generated.h>
#include <UiInventorySample/InventoryViewModel.generated.h>
#include <UiInventorySampleTools/InventorySampleAssets.h>
#include <UiInventorySampleTools/InventorySampleContentCommandlet.h>
#include <UiScreens/ScreenContainer.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>
#include <UiWidget/Core/WidgetTemplate.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

// ui-inventory-content 명령 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.5절 6항 c — UH3e3): 플러그인을 켠 프로젝트에 에셋 다섯을 쓰고 validate --ui가 깨끗함, 다시
// 부르면 DuplicatePath, --replace는 같은 id로 다시 씀, 플러그인을 켜지 않은 프로젝트는 NotEnabled로
// 아무것도 쓰지 않음, 쓴 화면을 열면 두 목록이 1만 항목을 받고 사용·보기 전환이 동작함.
using namespace rocks;
namespace inventory_sample_content_tests_file {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;
using namespace rocks::inventory_sample;

namespace {

constexpr StringView InventoryProjectDescriptor =
    "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ { \"name\": "
    "\"UiInventorySample\", \"enabled\": true } ] "
    "}\n";
constexpr StringView InventoryScreenFile = "Content/Ui/W_Inventory.rasset";
constexpr StringView InventoryUseFile = "Content/Input/IA_InventoryUse.rasset";
// 화면 시험의 항목 수와 화면 크기(px)다.
constexpr uint32 InventoryItemCount = 10000;
constexpr Vec2 InventoryArea{1280, 720};
// 화면에 보이는 엔트리 수의 위쪽 한계다(목록 높이 약 580 / 줄 40 = 15줄 + 위아래 여유).
constexpr usize InventoryRowEntryLimit = 24;
// 화면을 여는 게임 Registry 문맥이다.
constexpr ContextId InventoryGameContext{0x494e5647414d4531ull, 1};

struct InventoryRun {
    explicit InventoryRun(Allocator& allocator) noexcept : captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        // UiWorld의 의존 폐포가 Widget·화면·입력 타입을 모두 든다. 견본 타입은 프로젝트가 켠
        // 플러그인에서 온다.
        context.typeModule = "UiWorld";
    }

    template <class Command>
    int32 Call(Command* command, Span<const StringView> args) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = command(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    StringView Out() const noexcept {
        return captured.out.View();
    }
    StringView Error() const noexcept {
        return captured.error.View();
    }

    AssetCommandContext context;
    Captured captured;
};

// `--project=<장면>` 인자다.
struct ProjectOption {
    explicit ProjectOption(const CommandScene& scene) noexcept : builder(Span<char>(text)) {
        ready = static_cast<bool>(builder.TryAppendFormat("--project={}", scene.root.Root()));
    }

    char text[512] = {};
    FixedStringBuilder builder;
    bool ready = false;
};

// owner 트리에서 이름이 name인 Widget이다(없으면 빈 handle).
ObjectHandle FindInTree(ObjectRegistry& objects, ObjectHandle owner, StringView name) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    auto widget = objects.Resolve<ui::UserWidget>(access, owner);
    if (!widget) {
        return {};
    }

    auto tree = objects.Resolve<ui::WidgetTree>(access, widget.Value().Get().Value()->Tree());
    if (!tree) {
        return {};
    }

    auto found = tree.Value().Get().Value()->FindWidget(objects, name);
    return found ? found.Value() : ObjectHandle{};
}

// 화면 screen의 목록 name이 가진 항목 수·보이는 엔트리 수·고른 항목이다.
struct ListFacts {
    bool found = false;
    usize items = 0;
    usize entries = 0;
    ObjectHandle selected{};
    ObjectHandle firstEntry{};
};

ListFacts ReadList(ObjectRegistry& objects, ObjectHandle screen, StringView name) noexcept {
    ListFacts facts;
    auto list = objects.Resolve<ui::ListViewWidget>(objects.OwnerAccess(),
                                                    FindInTree(objects, screen, name));
    if (!list) {
        return facts;
    }

    const ui::ListViewWidget& value = *list.Value().Get().Value();
    Array<ObjectHandle> entries(objects.ObjectAllocator());
    facts.found = static_cast<bool>(value.DisplayedEntryWidgets(entries));
    facts.items = value.Items().Size();
    facts.entries = entries.Size();
    facts.selected = value.SelectedItem();
    facts.firstEntry = entries.IsEmpty() ? ObjectHandle{} : entries[0];
    return facts;
}

// 엔트리 entry의 글자 Widget name이 text를 보이는지다.
bool EntryShows(ObjectRegistry& objects, ObjectHandle entry, StringView name,
                StringView text) noexcept {
    auto label = objects.Resolve<ui::TextLabelWidget>(objects.OwnerAccess(),
                                                      FindInTree(objects, entry, name));
    if (!label) {
        return false;
    }

    // 수량은 숫자 이력이라 저장 형태가 없다. 화면이 보이는 글자로 비교한다.
    auto shown = ResolveText(label.Value().Get().Value()->GetText(), TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == text;
}

// 엔트리 entry의 Widget name이 배치된 크기다(없거나 배치 전이면 0).
Vec2 EntryPartSize(ObjectRegistry& objects, ObjectHandle entry, StringView name) noexcept {
    auto part =
        objects.Resolve<ui::Widget>(objects.OwnerAccess(), FindInTree(objects, entry, name));
    const SharedPtr<ui::Element> element =
        part ? part.Value().Get().Value()->CachedElement() : SharedPtr<ui::Element>{};
    return element ? element->GetGeometry().size : Vec2{};
}

// 항목 item의 수량이다(읽지 못하면 -1).
int32 QuantityOf(ObjectRegistry& objects, ObjectHandle item) noexcept {
    auto value = objects.Resolve<InventoryItemViewModel>(objects.OwnerAccess(), item);
    return value ? value.Value().Get().Value()->Quantity() : -1;
}

} // namespace

TEST(UiInventoryContent_WritesValidAssets) {
    SystemAllocator allocator;
    CommandScene scene("ui-inventory-content-write");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteFile("Scene.rocksproject", InventoryProjectDescriptor));
    const ProjectOption project(scene);
    REQUIRE(project.ready);
    InventoryRun run(allocator);

    const StringView write[] = {project.builder.View()};
    CHECK(run.Call(&RunInventoryContentCommand, write) == 0);
    CHECK(run.Error() == StringView());
    char expected[1024] = {};
    FixedStringBuilder lines{Span<char>(expected)};
    REQUIRE(lines.TryAppendFormat(
        "{} {}\n{} {}\n{} {}\n{} {}\n{} {}\n", InventoryUseActionPath,
        AssetId{InventoryUseActionId}, InventoryViewActionPath, AssetId{InventoryViewActionId},
        InventoryInputContextPath, AssetId{InventoryInputContextId}, InventoryEntryAssetPath,
        InventoryEntryAssetId, InventoryScreenAssetPath, InventoryScreenAssetId));
    CHECK(run.Out() == lines.View());

    // 두 위젯 에셋이 Compile 규칙(결합 필드·변환 함수·엔트리 ViewModel)을 모두 지킨다.
    const StringView validate[] = {"--ui", project.builder.View()};
    CHECK(run.Call(&RunUiValidateCommand, validate) == 0);
    CHECK(run.Error() == StringView());
    CHECK(run.Out() == "validate: 2 widget assets, 0 failed\n");

    // 이미 있으면 쓰지 않고, --replace면 같은 id로 다시 쓴다.
    CHECK(run.Call(&RunInventoryContentCommand, write) == 1);
    CHECK(run.Error().Contains("ui-inventory-content: DuplicatePath"));
    const StringView replace[] = {project.builder.View(), "--replace"};
    CHECK(run.Call(&RunInventoryContentCommand, replace) == 0);
    CHECK(run.Out() == lines.View());
    CHECK(run.Call(&RunUiValidateCommand, validate) == 0);

    // 입력 context는 두 액션을 잇고 key 넷을 묶는다.
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "inventory-content-test", scene.root.Root(), {}, {},
                        false, session, failure));
    EditorPackageSet& set = session.service->Packages();
    auto package = set.Open(AssetId{InventoryInputContextId});
    REQUIRE(package);
    ObjectRegistry& objects = set.Registry();
    ObjectAccessScope scope(objects.OwnerAccess());
    auto handle = objects.FindChild(objects.OwnerAccess(), package.Value(), StringView());
    REQUIRE(handle);
    auto context = objects.Resolve<input::InputContext>(objects.OwnerAccess(), handle.Value());
    REQUIRE(context);
    const input::InputContext& value = *context.Value().Get().Value();
    CHECK(value.actions.Size() == 2);
    REQUIRE(value.data.bindings.Size() == 4);
    CHECK(value.data.bindings[0].action == InventoryUseActionId);
    CHECK(value.data.bindings[0].key.View() == InventoryUseKeys[0]);
    CHECK(value.data.bindings[3].action == InventoryViewActionId);
    CHECK(value.data.bindings[3].key.View() == InventoryViewKeys[1]);
}

// 열린 화면은 목록이 초점을 갖고, navigation key는 대상을 못 찾아도 처리된 key라 화면 동작까지 오지
// 않는다(Tab이 그랬다). 동작 key가 navigation key가 아님을 본다.
TEST(UiInventoryContent_ActionKeysAreNotNavigationKeys) {
    const ui::NavigationConfig& navigation = ui::NavigationConfig::Default();
    const auto navigates = [&](StringView name) noexcept {
        const Result<input::InputKey> key = input::ParseInputKey(name);
        if (!key) {
            return true;
        }

        switch (key.Value().kind) {
        case input::InputKeyKind::Keyboard:
            return navigation
                .DirectionFromKey(
                    input::InputEvent::KeyDown(static_cast<input::Key>(key.Value().code)),
                    ui::KeyChord{})
                .HasValue();
        case input::InputKeyKind::GamepadButton:
            return navigation
                .DirectionFromGamepad(static_cast<input::GamepadButton>(key.Value().code))
                .HasValue();
        default:
            return true;
        }
    };
    CHECK(navigates("Tab"));
    for (const StringView name : InventoryUseKeys) {
        CHECK(!navigates(name));
    }

    for (const StringView name : InventoryViewKeys) {
        CHECK(!navigates(name));
    }
}

TEST(UiInventoryContent_NeedsEnabledPlugin) {
    SystemAllocator allocator;
    CommandScene scene("ui-inventory-content-disabled");
    REQUIRE(scene.ready);
    const ProjectOption project(scene);
    REQUIRE(project.ready);
    InventoryRun run(allocator);
    const StringView write[] = {project.builder.View()};
    CHECK(run.Call(&RunInventoryContentCommand, write) == 1);
    CHECK(run.Out() == StringView());
    CHECK(run.Error().StartsWith("ui-inventory-content: NotEnabled: ",
                                 StringComparison::CaseSensitive));
    CHECK(run.Error().Contains("does not enable the UiInventorySample plugin"));
    CHECK(!scene.Exists(InventoryUseFile));
    CHECK(!scene.Exists(InventoryScreenFile));

    // 사용법 위반은 2와 사용법이고, --help는 0이다.
    const StringView unknown[] = {"extra"};
    CHECK(run.Call(&RunInventoryContentCommand, unknown) == 2);
    CHECK(run.Error().StartsWith("usage: ui-inventory-content", StringComparison::CaseSensitive));
    const StringView help[] = {"--help"};
    CHECK(run.Call(&RunInventoryContentCommand, help) == 0);
    CHECK(run.Out().StartsWith("usage: ui-inventory-content", StringComparison::CaseSensitive));
}

// 쓴 화면을 화면 스택에 올린다: 두 목록이 1만 항목을 받고 엔트리는 보이는 수만큼만 만들며, 첫
// 항목이 골라져 있고, 사용은 그 항목의 수량과 엔트리 글자를 하나 줄이고, 보기 전환은 고른 항목을
// 다른 목록으로 옮긴다.
TEST(UiInventoryContent_ScreenShowsAndUsesItems) {
    SystemAllocator allocator;
    CommandScene scene("ui-inventory-content-screen");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteFile("Scene.rocksproject", InventoryProjectDescriptor));
    const ProjectOption project(scene);
    REQUIRE(project.ready);
    InventoryRun run(allocator);
    const StringView write[] = {project.builder.View()};
    REQUIRE(run.Call(&RunInventoryContentCommand, write) == 0);

    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "inventory-content-test", scene.root.Root(), {}, {},
                        false, session, failure));
    ui_asset_tools::EditorPackageWidgetAssetSource source(session.service->Packages());
    ui::WidgetTemplateLibrary library(source, allocator);
    ui::WidgetCompileDiagnostic why(allocator);
    auto compiled = library.FindOrCompile(InventoryScreenAssetId, &why);
    REQUIRE(compiled);

    ui::test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ObjectRegistry objects(allocator, session.service->Packages().Registry().Types(),
                           InventoryGameContext);
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto model =
        objects.NewObject<InventoryViewModel>(access, GeneratedType<InventoryViewModel>::Id());
    REQUIRE(model);
    REQUIRE(
        InventoryViewModel::Populate(objects, access, model.Value().Handle(), InventoryItemCount));
    ObjectHandle first{};
    {
        auto inventory = objects.Resolve<InventoryViewModel>(access, model.Value().Handle());
        REQUIRE(inventory);
        first = inventory.Value().Get().Value()->Items()[0];
    }

    auto made = compiled.Value()->Instantiate(objects, {}, "Inventory");
    REQUIRE(made);
    const ObjectHandle screen = made.Value().Handle();
    auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    {
        auto widget = objects.ResolveForWrite<ui::UserWidget>(access, screen);
        REQUIRE(widget);
        auto tree =
            objects.ResolveForWrite<ui::WidgetTree>(access, widget.Value().Get().Value()->Tree());
        REQUIRE(tree);
        tree.Value().Get().Value()->SetTextShaper(shaper.Value());
        REQUIRE(widget.Value().Get().Value()->SetViewModel(objects, InventoryViewModelName,
                                                           model.Value().Handle()));
    }

    ui::Application app(allocator);
    // 컨테이너가 부서지며 미룬 통지를 넣으므로 앱보다 먼저 그 통지를 돌린다(UiToolkit 21.4절).
    ROCKS_ON_SCOPE_EXIT {
        app.Shutdown();
    };
    auto stack = SharedPtr<ui::ScreenStack>::TryMake(allocator, objects, 0u);
    REQUIRE(stack);
    app.SetRoot(stack.Value());
    REQUIRE(stack.Value()->AddScreen(screen));
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(InventoryArea, {}), 1));
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(InventoryArea, {}), 2));

    auto borrowed = objects.ResolveForWrite<InventoryScreen>(access, screen);
    REQUIRE(borrowed);
    InventoryScreen& value = *borrowed.Value().Get().Value();
    CHECK(value.InputMapping() == AssetId{InventoryInputContextId});
    CHECK(value.DisplayBackInActionBar());
    CHECK(value.FocusTarget() == FindInTree(objects, screen, InventoryRowsName));
    CHECK(value.ActiveView() == InventoryRowsIndex);
    ListFacts rows = ReadList(objects, screen, InventoryRowsName);
    REQUIRE(rows.found);
    CHECK(rows.items == InventoryItemCount);
    CHECK(rows.entries > 0);
    CHECK(rows.entries <= InventoryRowEntryLimit);
    CHECK(rows.selected == first);
    CHECK(ReadList(objects, screen, InventoryTilesName).items == InventoryItemCount);
    CHECK(EntryShows(objects, rows.firstEntry, InventoryEntryNameName, "Item 0"));
    CHECK(EntryShows(objects, rows.firstEntry, InventoryEntryQuantityName, "1"));
    // 색 칸(그림 없는 Image)이 자리를 차지한다 — 크기 0이면 종류 색이 보이지 않는다.
    CHECK(EntryPartSize(objects, rows.firstEntry, InventoryEntryIconName) == Vec2(20, 20));

    // 사용: 첫 항목 수량 1 → 0이고 엔트리 글자가 따른다. 0이면 그대로다(누름은 먹는다).
    CHECK(value.UseSelected());
    CHECK(QuantityOf(objects, first) == 0);
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(InventoryArea, {}), 3));
    CHECK(EntryShows(objects, rows.firstEntry, InventoryEntryQuantityName, "0"));
    CHECK(value.UseSelected());
    CHECK(QuantityOf(objects, first) == 0);

    // 보기 전환: 타일이 보이고 고른 항목과 초점 대상이 따라간다. 한 번 더 누르면 돌아온다.
    CHECK(value.ToggleView());
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(InventoryArea, {}), 4));
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(InventoryArea, {}), 5));
    CHECK(value.ActiveView() == InventoryTilesIndex);
    CHECK(value.FocusTarget() == FindInTree(objects, screen, InventoryTilesName));
    const ListFacts tiles = ReadList(objects, screen, InventoryTilesName);
    CHECK(tiles.entries > 0);
    CHECK(tiles.selected == first);
    CHECK(EntryShows(objects, tiles.firstEntry, InventoryEntryNameName, "Item 0"));
    CHECK(value.ToggleView());
    CHECK(value.ActiveView() == InventoryRowsIndex);
    CHECK(warnings.UiWarnings() == 0);

    REQUIRE(value.Dismiss());
    app.SetRoot({});
}

} // namespace inventory_sample_content_tests_file
