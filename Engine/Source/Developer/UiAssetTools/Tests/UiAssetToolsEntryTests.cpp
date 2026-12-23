#include "../../../Runtime/UiWidget/Tests/WarningCapture.h"
#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiAssetTools/EditorPackageWidgetAssetSource.h>
#include <UiAssetTools/UiValidateCommandlet.h>
#include <UiWidget/Binding/WidgetEventIds.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiWidget/Text/RichTextStyleSheet.generated.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>
#include <UiWidget/ViewModel/ViewModelDefinition.h>

// UI 에셋 도구의 목록 엔트리 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.3절 UH3c3):
//   - validate --ui가 라이브러리로 엔트리 에셋을 풀어 RUI1020(엔트리 Compile 실패)·RUI1021(없는
//     이름·Manual 아닌 정의) 줄을 쓴다, 좋은 목록은 통과한다
//   - 저장·불러오기 왕복(entryWidgetAsset·entryViewModel·정의), 패키지 의존 테이블의 Soft 항목,
//     에디터 패키지 소스의 NotFound
using namespace rocks;
namespace ui_asset_tools_entry_tests_file {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;
using namespace rocks::ui;
using rocks::ui_asset_tools::EditorPackageWidgetAssetSource;

namespace {

constexpr uint64 EntryToolIdHigh = 0x5549454e54525900ull;
constexpr AssetId EntryToolEntry{Guid{EntryToolIdHigh, 1}};
constexpr AssetId EntryToolListOk{Guid{EntryToolIdHigh, 2}};
constexpr AssetId EntryToolListMissing{Guid{EntryToolIdHigh, 3}};
constexpr AssetId EntryToolListCreated{Guid{EntryToolIdHigh, 4}};
constexpr AssetId EntryToolBrokenEntry{Guid{EntryToolIdHigh, 5}};
constexpr AssetId EntryToolListBroken{Guid{EntryToolIdHigh, 6}};
constexpr AssetId EntryToolUnknown{Guid{EntryToolIdHigh, 7}};
constexpr AssetId EntryToolListLost{Guid{EntryToolIdHigh, 8}};
constexpr AssetId EntryToolEventEntry{Guid{EntryToolIdHigh, 9}};
constexpr AssetId EntryToolListEvent{Guid{EntryToolIdHigh, 10}};
constexpr AssetId SheetToolSheet{Guid{EntryToolIdHigh, 11}};
constexpr AssetId SheetToolOk{Guid{EntryToolIdHigh, 12}};
constexpr AssetId SheetToolWrong{Guid{EntryToolIdHigh, 13}};
constexpr AssetId SheetToolLost{Guid{EntryToolIdHigh, 14}};
// 이벤트 결합의 controller 함수 ID다(카탈로그가 없으므로 아무 값이나 된다).
constexpr Guid EntryToolEventMethod{EntryToolIdHigh, 0x21};
// navigation 대상이 없는 안정 ID다(트리에 없는 값).
constexpr Guid EntryToolMissingTarget{EntryToolIdHigh, 0x99};
// 엔트리 ViewModel 정의 이름이다(Manual·CreateInstance).
constexpr StringView EntryToolManualModel = "Item";
constexpr StringView EntryToolCreatedModel = "Auto";

struct EntryValidateRun {
    explicit EntryValidateRun(Allocator& allocator) noexcept : captured(allocator) {
        context.allocator = &allocator;
        context.modules = &rocks::test::ProcessModules();
        context.typeModule = "UiWidget";
    }

    int32 Call(Span<const StringView> args) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = RunUiValidateCommand(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    AssetCommandContext context;
    Captured captured;
};

// asset을 초기화하고 트리 root에 rootType Widget "Root"를 둔다. root의 handle이다(실패면 null).
ObjectHandle EntryToolRoot(ObjectRegistry& objects, ObjectHandle asset, TypeId rootType) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    auto widgetAsset = objects.ResolveForWrite<WidgetAsset>(access, asset);
    if (!widgetAsset || !widgetAsset.Value().Get().Value()->Initialize(objects)) {
        return ObjectHandle{};
    }

    auto tree =
        objects.ResolveForWrite<WidgetTree>(access, widgetAsset.Value().Get().Value()->Tree());
    if (!tree) {
        return ObjectHandle{};
    }

    auto root = tree.Value().Get().Value()->ConstructWidget(objects, rootType, "Root");
    if (!root || !tree.Value().Get().Value()->SetRoot(objects, root.Value().Handle())) {
        return ObjectHandle{};
    }

    return root.Value().Handle();
}

// 엔트리 에셋에 ViewModel 정의 둘(Item Manual, Auto CreateInstance — 클래스 CheckBox)을 더한다.
bool EntryToolAddModels(ObjectRegistry& objects, Allocator& allocator,
                        ObjectHandle asset) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    auto widgetAsset = objects.ResolveForWrite<WidgetAsset>(access, asset);
    if (!widgetAsset) {
        return false;
    }

    auto data = widgetAsset.Value().Get().Value()->CreateExtension(
        objects, GeneratedType<ViewModelAssetData>::Id());
    if (!data) {
        return false;
    }

    auto models = objects.ResolveForWrite<ViewModelAssetData>(access, data.Value().Handle());
    if (!models) {
        return false;
    }

    const struct {
        StringView name;
        ViewModelCreation creation;
        uint64 id;
    } definitions[] = {{EntryToolManualModel, ViewModelCreation::Manual, 0x11},
                       {EntryToolCreatedModel, ViewModelCreation::CreateInstance, 0x12}};
    for (const auto& item : definitions) {
        ViewModelDefinition definition(allocator);
        definition.id = Guid{EntryToolIdHigh, item.id};
        definition.type = GeneratedType<CheckBoxWidget>::Id();
        definition.creation = item.creation;
        if (!definition.name.TryAssign(item.name) ||
            !models.Value().Get().Value()->AddDefinition(definition)) {
            return false;
        }
    }

    return true;
}

// 저장할 에셋 하나다: entry가 있으면 root가 목록(엔트리 에셋 entry, 엔트리 ViewModel model), 없으면
// root가 CheckBox(broken이면 대상 없는 Explicit 규칙, models면 ViewModel 정의 둘, events면 Box 변경
// 이벤트 결합)다.
struct EntryToolAsset {
    StringView path;
    AssetId id;
    AssetId entry;
    StringView model;
    bool broken;
    bool models;
    bool events;
};

// 에셋 하나를 asset에 만든다.
bool EntryToolBuild(ObjectRegistry& objects, Allocator& allocator, ObjectHandle asset,
                    const EntryToolAsset& item) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    if (!item.entry.IsNull()) {
        const ObjectHandle list =
            EntryToolRoot(objects, asset, GeneratedType<ListViewWidget>::Id());
        if (list.IsNull()) {
            return false;
        }

        auto view = objects.ResolveForWrite<ListViewWidget>(access, list);
        return view && view.Value().Get().Value()->SetEntryWidgetAsset(item.entry) &&
               view.Value().Get().Value()->SetEntryViewModel(item.model);
    }

    const ObjectHandle box = EntryToolRoot(objects, asset, GeneratedType<CheckBoxWidget>::Id());
    if (box.IsNull()) {
        return false;
    }

    if (item.broken) {
        auto widget = objects.ResolveForWrite<Widget>(access, box);
        if (!widget || !widget.Value().Get().Value()->SetNavigationRule(FocusDirection::Down,
                                                                        NavigationRule::Explicit,
                                                                        EntryToolMissingTarget)) {
            return false;
        }
    }

    if (item.events) {
        auto widget = objects.Resolve<Widget>(access, box);
        auto widgetAsset = objects.ResolveForWrite<WidgetAsset>(access, asset);
        if (!widget || !widgetAsset ||
            !widgetAsset.Value().Get().Value()->AddEventBinding(
                {widget.Value().Get().Value()->StableId(), widgetEvents::CheckBoxChanged,
                 EntryToolEventMethod, widgetSignatures::Boolean})) {
            return false;
        }
    }

    return !item.models || EntryToolAddModels(objects, allocator, asset);
}

// 프로젝트에 엔트리 에셋 셋(W_Entry — 정의 둘, W_BrokenEntry — RUI1009, W_EventEntry — 이벤트
// 결합)과 목록 화면 여섯(W_ListOk — Item, W_ListMissing — 없는 이름, W_ListCreated — CreateInstance
// 정의, W_ListBroken — 깨진 엔트리, W_ListLost — 색인에 없는 엔트리, W_ListEvent — 이벤트 결합
// 엔트리)을 저장한다. 엔트리 에셋을 먼저 저장한다.
void WriteEntryProject(Allocator& allocator, EntryValidateRun& run, StringView project) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-asset-tools-entry-test", project, {}, {}, true,
                        session, failure));
    EditorPackageSet& set = session.service->Packages();
    ObjectRegistry& objects = set.Registry();
    const EntryToolAsset assets[] = {
        {"/Game/Ui/W_Entry", EntryToolEntry, {}, {}, false, true, false},
        {"/Game/Ui/W_BrokenEntry", EntryToolBrokenEntry, {}, {}, true, false, false},
        {"/Game/Ui/W_EventEntry", EntryToolEventEntry, {}, {}, false, false, true},
        {"/Game/Ui/W_ListOk", EntryToolListOk, EntryToolEntry, EntryToolManualModel, false, false,
         false},
        {"/Game/Ui/W_ListMissing", EntryToolListMissing, EntryToolEntry, "Nope", false, false,
         false},
        {"/Game/Ui/W_ListCreated", EntryToolListCreated, EntryToolEntry, EntryToolCreatedModel,
         false, false, false},
        {"/Game/Ui/W_ListBroken",
         EntryToolListBroken,
         EntryToolBrokenEntry,
         {},
         false,
         false,
         false},
        {"/Game/Ui/W_ListLost", EntryToolListLost, EntryToolUnknown, {}, false, false, false},
        {"/Game/Ui/W_ListEvent", EntryToolListEvent, EntryToolEventEntry, {}, false, false, false}};
    for (const EntryToolAsset& item : assets) {
        auto path = ParseLogicalPath(allocator, item.path);
        REQUIRE(path);
        auto package = set.Create(path.Value(), GeneratedType<WidgetAsset>::Id(), item.id);
        REQUIRE(package);
        {
            ObjectAccessScope scope(objects.OwnerAccess());
            auto asset = objects.FindChild(objects.OwnerAccess(), package.Value(), StringView());
            REQUIRE(asset);
            REQUIRE(EntryToolBuild(objects, allocator, asset.Value(), item));
        }

        REQUIRE(set.Save(item.id, session.lock, EditorSaveOptions{}, &session.warnings));
    }
}

// dependencies에 asset의 kind 항목이 있는가.
bool EntryToolHasDependency(const AssetIndexEntry& entry, AssetId asset,
                            PackageDependencyKind kind) noexcept {
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        if (dependency.asset == asset && dependency.kind == kind) {
            return true;
        }
    }

    return false;
}

// output에서 "validate: RUI<code>: <path>: "로 시작하는 줄을 준다(줄 끝 개행 제외, 없으면 빈 값).
StringView EntryToolLine(StringView output, StringView path) noexcept {
    StringView rest = output;
    while (!rest.IsEmpty()) {
        const usize end = rest.Find("\n", StringComparison::CaseSensitive);
        const usize bytes = end == StringView::NotFound ? rest.ByteCount() : end;
        const StringView line(rest.Data(), bytes);
        if (line.Contains(path, StringComparison::CaseSensitive) &&
            line.StartsWith("validate: RUI", StringComparison::CaseSensitive)) {
            return line;
        }

        if (end == StringView::NotFound) {
            break;
        }

        rest = StringView(rest.Data() + end + 1, rest.ByteCount() - end - 1);
    }

    return {};
}

} // namespace

// validate --ui(53.7.3절 UH3c3): 라이브러리가 엔트리 에셋을 풀어 깨진 엔트리는 화면의 RUI1020(원인
// RUI1009)과 엔트리 자신의 RUI1009, 색인에 없는 엔트리는 RUI1020 NotFound, 없는 엔트리 ViewModel
// 이름은 RUI1021 NotFound, Manual 아닌 정의는 RUI1021 InvalidArgument다. 이벤트 결합 엔트리는
// 엔트리와 그 화면 모두 건너뛴다. 좋은 목록은 줄이 없고, 경로로 그 화면만 보면 0이다. 엔트리
// Compile 실패 Warning은 한 번이다.
TEST(UiAssetTools_ValidateResolvesListEntries) {
    SystemAllocator allocator;
    EntryValidateRun run(allocator);
    CommandScene scene("ui-asset-tools-validate-entries");
    REQUIRE(scene.ready);
    WriteEntryProject(allocator, run, scene.root.Root());
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));

    ui::test::WarningCapture warnings;
    REQUIRE(warnings.started);
    warnings.Watch("UiWidget.TemplateLibrary", "A list entry widget asset did not compile");
    const StringView all[] = {"--ui", projectOption.View()};
    CHECK(run.Call(all) == 1);
    const StringView error(run.captured.error.View());
    const StringView broken = EntryToolLine(error, "/Game/Ui/W_ListBroken: ");
    CHECK(broken.StartsWith("validate: RUI1020: /Game/Ui/W_ListBroken: ListEntryInvalid: widget ",
                            StringComparison::CaseSensitive));
    CHECK(broken.EndsWith(": error NotFound: entry RUI1009 NavigationTargetMissing",
                          StringComparison::CaseSensitive));
    CHECK(EntryToolLine(error, "/Game/Ui/W_BrokenEntry: ")
              .StartsWith("validate: RUI1009: /Game/Ui/W_BrokenEntry: NavigationTargetMissing: "
                          "widget ",
                          StringComparison::CaseSensitive));
    const StringView lost = EntryToolLine(error, "/Game/Ui/W_ListLost: ");
    CHECK(lost.StartsWith("validate: RUI1020: /Game/Ui/W_ListLost: ListEntryInvalid: widget ",
                          StringComparison::CaseSensitive));
    CHECK(lost.EndsWith(": error NotFound", StringComparison::CaseSensitive));
    const StringView missing = EntryToolLine(error, "/Game/Ui/W_ListMissing: ");
    CHECK(missing.StartsWith(
        "validate: RUI1021: /Game/Ui/W_ListMissing: ListEntryViewModelInvalid: widget ",
        StringComparison::CaseSensitive));
    CHECK(missing.EndsWith(": error NotFound", StringComparison::CaseSensitive));
    const StringView created = EntryToolLine(error, "/Game/Ui/W_ListCreated: ");
    CHECK(created.StartsWith(
        "validate: RUI1021: /Game/Ui/W_ListCreated: ListEntryViewModelInvalid: widget ",
        StringComparison::CaseSensitive));
    CHECK(created.EndsWith(": error InvalidArgument", StringComparison::CaseSensitive));
    CHECK(error.Contains(
        "validate: /Game/Ui/W_EventEntry: skipped (event bindings need the game event catalog)"));
    CHECK(error.Contains("validate: /Game/Ui/W_ListEvent: skipped (a list entry's event bindings "
                         "need the game event catalog)"));
    CHECK(!error.Contains("W_ListOk"));
    CHECK(!error.Contains("/Game/Ui/W_Entry:"));
    CHECK(StringView(run.captured.out.View()) ==
          "validate: 9 widget assets, 5 failed, 2 skipped\n");
    CHECK(warnings.Watched() == 1);

    const StringView good[] = {"--ui", projectOption.View(), "/Game/Ui/W_ListOk"};
    CHECK(run.Call(good) == 0);
    CHECK(run.captured.error.IsEmpty());
    CHECK(StringView(run.captured.out.View()) == "validate: 1 widget assets, 0 failed\n");
}

// 저장·불러오기 왕복(53.7.3절 5항): 다시 연 목록이 엔트리 에셋·엔트리 ViewModel 이름을 그대로 쥐고,
// 색인(저장한 패키지의 의존 테이블)에 엔트리 에셋이 Soft 의존으로 있다. 에디터 패키지 소스는 엔트리
// 에셋을 한 번 열어 주고, 색인에 없는 에셋은 visit 없이 NotFound다.
TEST(UiAssetTools_ListEntryRoundTripAndSoftDependency) {
    SystemAllocator allocator;
    EntryValidateRun run(allocator);
    CommandScene scene("ui-asset-tools-entry-roundtrip");
    REQUIRE(scene.ready);
    WriteEntryProject(allocator, run, scene.root.Root());

    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-asset-tools-entry-test", scene.root.Root(), {}, {},
                        false, session, failure));
    auto path = ParseLogicalPath(allocator, "/Game/Ui/W_ListOk");
    REQUIRE(path);
    auto indexed = session.service->Index().FindByPath(path.Value());
    REQUIRE(indexed);
    CHECK(EntryToolHasDependency(*indexed.Value(), EntryToolEntry, PackageDependencyKind::Soft));
    CHECK(!EntryToolHasDependency(*indexed.Value(), EntryToolEntry, PackageDependencyKind::Hard));

    EditorPackageSet& set = session.service->Packages();
    ObjectRegistry& objects = set.Registry();
    auto package = set.Open(EntryToolListOk);
    REQUIRE(package);
    {
        const ObjectAccessContext access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto asset = objects.FindChild(access, package.Value(), StringView());
        REQUIRE(asset);
        auto widgetAsset = objects.Resolve<WidgetAsset>(access, asset.Value());
        REQUIRE(widgetAsset);
        auto tree = objects.Resolve<WidgetTree>(access, widgetAsset.Value().Get().Value()->Tree());
        REQUIRE(tree);
        auto list =
            objects.Resolve<ListViewWidget>(access, tree.Value().Get().Value()->RootWidget());
        REQUIRE(list);
        CHECK(list.Value().Get().Value()->EntryWidgetAsset() == EntryToolEntry);
        CHECK(list.Value().Get().Value()->EntryViewModel() == EntryToolManualModel);
    }

    EditorPackageWidgetAssetSource source(set, &session.warnings);
    int32 visits = 0;
    auto visit = [&](ObjectRegistry& visited, ObjectHandle asset) noexcept -> Result<void> {
        ++visits;
        CHECK(&visited == &objects);
        CHECK(!asset.IsNull());
        return Result<void>::Success();
    };
    CHECK(source.WithAsset(EntryToolEntry, GeneratedType<WidgetAsset>::Id(),
                           WidgetAssetSource::Visit(visit)));
    CHECK(visits == 1);
    // 다른 타입으로 열면 visit을 부르지 않는다(스타일 시트 자리에 위젯 에셋 — 53.9.2절 3항).
    auto wrong = source.WithAsset(EntryToolEntry, GeneratedType<RichTextStyleSheet>::Id(),
                                  WidgetAssetSource::Visit(visit));
    CHECK(!wrong && wrong.Error() == ErrorCode::TypeMismatch);
    CHECK(visits == 1);
    auto unknown = source.WithAsset(EntryToolUnknown, GeneratedType<WidgetAsset>::Id(),
                                    WidgetAssetSource::Visit(visit));
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);
    CHECK(visits == 1);
}

// validate --ui(53.9.2절 3항): 저장한 스타일 시트를 읽어 검사한다. 좋은 화면은 줄이 없고, 시트
// 자리에 위젯 에셋이 있으면 RUI1022 TypeMismatch, 색인에 없는 시트는 RUI1022 NotFound다. 시트의
// 글꼴 항목은 저장하고 다시 열어도 그대로다.
TEST(UiAssetTools_ValidateResolvesStyleSheets) {
    constexpr float SheetToolSize = 24;
    SystemAllocator allocator;
    EntryValidateRun run(allocator);
    CommandScene scene("ui-asset-tools-validate-sheets");
    REQUIRE(scene.ready);
    {
        EditSession session(run.context);
        Result<int32> failure = Result<int32>::Success(1);
        CommandletOutput output = run.captured.Output();
        REQUIRE(OpenSession(output, allocator, "ui-asset-tools-sheet-test", scene.root.Root(), {},
                            {}, true, session, failure));
        EditorPackageSet& set = session.service->Packages();
        ObjectRegistry& objects = set.Registry();
        const ObjectAccessContext access = objects.OwnerAccess();
        const struct {
            StringView path;
            AssetId id;
            AssetId sheet;
        } assets[] = {{"/Game/Ui/T_Sheet", SheetToolSheet, {}},
                      {"/Game/Ui/W_SheetOk", SheetToolOk, SheetToolSheet},
                      {"/Game/Ui/W_SheetWrong", SheetToolWrong, SheetToolOk},
                      {"/Game/Ui/W_SheetLost", SheetToolLost, EntryToolUnknown}};
        for (const auto& item : assets) {
            const bool isSheet = item.sheet.IsNull();
            auto path = ParseLogicalPath(allocator, item.path);
            REQUIRE(path);
            auto package = set.Create(path.Value(),
                                      isSheet ? GeneratedType<RichTextStyleSheet>::Id()
                                              : GeneratedType<WidgetAsset>::Id(),
                                      item.id);
            REQUIRE(package);
            {
                ObjectAccessScope scope(access);
                auto asset = objects.FindChild(access, package.Value(), StringView());
                REQUIRE(asset);
                if (isSheet) {
                    auto sheet = objects.ResolveForWrite<RichTextStyleSheet>(access, asset.Value());
                    REQUIRE(sheet);
                    auto row = sheet.Value().Get().Value()->styles.TryEmplaceBack(allocator);
                    REQUIRE(row);
                    REQUIRE(row.Value()->name.TryAssign("title"));
                    row.Value()->overrideTypeface = true;
                    row.Value()->typeface = WidgetTypeface::BoldCondensed;
                    row.Value()->overrideFontSize = true;
                    row.Value()->fontSize = SheetToolSize;
                } else {
                    const ObjectHandle rich = EntryToolRoot(
                        objects, asset.Value(), GeneratedType<RichTextBlockWidget>::Id());
                    REQUIRE(!rich.IsNull());
                    auto widget = objects.ResolveForWrite<RichTextBlockWidget>(access, rich);
                    REQUIRE(widget);
                    REQUIRE(widget.Value().Get().Value()->SetStyleSheetAsset(item.sheet));
                }
            }

            REQUIRE(set.Save(item.id, session.lock, EditorSaveOptions{}, &session.warnings));
        }
    }

    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    const StringView all[] = {"--ui", projectOption.View()};
    CHECK(run.Call(all) == 1);
    const StringView error(run.captured.error.View());
    const StringView wrong = EntryToolLine(error, "/Game/Ui/W_SheetWrong: ");
    CHECK(
        wrong.StartsWith("validate: RUI1022: /Game/Ui/W_SheetWrong: TextStyleSheetInvalid: widget ",
                         StringComparison::CaseSensitive));
    CHECK(wrong.EndsWith(": error TypeMismatch", StringComparison::CaseSensitive));
    const StringView lost = EntryToolLine(error, "/Game/Ui/W_SheetLost: ");
    CHECK(lost.StartsWith("validate: RUI1022: /Game/Ui/W_SheetLost: TextStyleSheetInvalid: widget ",
                          StringComparison::CaseSensitive));
    CHECK(lost.EndsWith(": error NotFound", StringComparison::CaseSensitive));
    CHECK(!error.Contains("W_SheetOk: "));
    CHECK(StringView(run.captured.out.View()) == "validate: 3 widget assets, 2 failed\n");

    // 저장한 시트를 새 세션에서 다시 읽는다.
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-asset-tools-sheet-test", scene.root.Root(), {}, {},
                        true, session, failure));
    ObjectAccessScope scope(session.service->Packages().Registry().OwnerAccess());
    EditorPackageWidgetAssetSource source(session.service->Packages(), &session.warnings);
    int32 visits = 0;
    auto visit = [&](ObjectRegistry& objects, ObjectHandle object) noexcept -> Result<void> {
        ++visits;
        auto sheet = objects.Resolve<RichTextStyleSheet>(objects.OwnerAccess(), object);
        if (!sheet) {
            return Result<void>::Failure(sheet.Error());
        }

        const auto& styles = sheet.Value().Get().Value()->styles;
        CHECK(styles.Size() == 1);
        CHECK(!styles.IsEmpty() && styles[0].name.View() == "title" && styles[0].overrideTypeface &&
              styles[0].typeface == WidgetTypeface::BoldCondensed && styles[0].overrideFontSize &&
              styles[0].fontSize == SheetToolSize && styles[0].overrideTint);
        return Result<void>::Success();
    };
    CHECK(source.WithAsset(SheetToolSheet, GeneratedType<RichTextStyleSheet>::Id(),
                           WidgetAssetSource::Visit(visit)));
    CHECK(visits == 1);
}

} // namespace ui_asset_tools_entry_tests_file
