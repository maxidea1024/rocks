#include "WarningCapture.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiWidget/Binding/WidgetEventCatalog.h>
#include <UiWidget/Binding/WidgetEventIds.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetAssetSource.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/SpacerWidget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiWidget/Text/RichTextStyleSheet.generated.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>
#include <UiWidget/ViewModel/ViewModelDefinition.h>
#include <UiWidgetTestFixtures/ListEntryFixtureWidget.generated.h>
#include <UiWidgetTestFixtures/UiWidgetTestFixtures.module.generated.h>

namespace rocks::ui {

using ui_widget_fixture::ListEntryFixtureWidget;

namespace {

constexpr Guid LibraryEntryAsset{0x4c49425245, 1};
constexpr Guid LibraryScreenAsset{0x4c49425245, 2};
constexpr Guid LibraryMissingAsset{0x4c49425245, 3};
constexpr Guid LibraryNotWidgetAsset{0x4c49425245, 4};
constexpr Guid LibraryBrokenEntryAsset{0x4c49425245, 5};
constexpr Guid LibraryCycleA{0x4c49425245, 6};
constexpr Guid LibraryCycleB{0x4c49425245, 7};
constexpr Guid LibraryMissingNavigationTarget{0x4c49425245, 99};
constexpr Guid LibraryModelEntryAsset{0x4c49425245, 30};
constexpr Guid LibraryModelMissingScreen{0x4c49425245, 31};
constexpr Guid LibraryCreatedEntryAsset{0x4c49425245, 32};
constexpr Guid LibraryCreatedScreen{0x4c49425245, 33};
constexpr Guid LibrarySheetAsset{0x4c49425245, 40};
constexpr Guid LibraryRichScreenA{0x4c49425245, 41};
constexpr Guid LibraryRichScreenB{0x4c49425245, 42};

// 같은 Registry의 객체를 에셋 ID로 여는 시험 소스다(열린 횟수를 센다).
class LibraryMemorySource final : public WidgetAssetSource {
public:
    LibraryMemorySource(ObjectRegistry& objects, Allocator& allocator) noexcept
        : objects_(objects), assets_(allocator) {
    }

    bool Add(AssetId asset, ObjectHandle object) noexcept {
        return static_cast<bool>(assets_.InsertOrAssign(asset, object));
    }

    Result<void> WithAsset(AssetId asset, TypeId, Visit visit) noexcept override {
        const ObjectHandle* found = assets_.Find(asset);
        if (found == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        ++opens;
        return visit(objects_, *found);
    }

    int32 opens = 0;

private:
    ObjectRegistry& objects_;
    HashMap<AssetId, ObjectHandle, SeededHash<AssetId>> assets_;
};

// 위젯 에셋을 메모리에 만드는 재료다.
struct LibraryBench {
    LibraryBench() noexcept : types(allocator), registration(types, allocator) {
    }

    bool Build(uint32 seed) noexcept {
        if (!RegisterWidgetTypes(registration) ||
            !generated::UiWidgetTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x4c4942, seed});
        if (!made) {
            return false;
        }

        objects = Move(made.Value());
        auto source = UniquePtr<LibraryMemorySource>::TryMake(allocator, *objects, allocator);
        if (!source) {
            return false;
        }

        memory = Move(source.Value());
        return true;
    }

    // controller 에셋을 만들고 root에 type Widget을 둔다(root는 rootOut으로 준다).
    ObjectHandle MakeAsset(ClassRef<UserWidget> controller, TypeId rootType,
                           ObjectHandle* rootOut = nullptr) noexcept {
        const auto access = objects->OwnerAccess();
        auto created = objects->NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
        if (!created) {
            return {};
        }

        auto asset = objects->ResolveForWrite<WidgetAsset>(access, created.Value().Handle());
        if (!asset || !asset.Value().Get().Value()->Initialize(*objects)) {
            return {};
        }

        asset.Value().Get().Value()->SetController(controller);
        auto tree =
            objects->ResolveForWrite<WidgetTree>(access, asset.Value().Get().Value()->Tree());
        if (!tree) {
            return {};
        }

        auto root = tree.Value().Get().Value()->ConstructWidget(*objects, rootType, "Root");
        if (!root || !tree.Value().Get().Value()->SetRoot(*objects, root.Value().Handle())) {
            return {};
        }

        if (rootOut != nullptr) {
            *rootOut = root.Value().Handle();
        }

        auto pinned = objects->TryPin<Object>(access, created.Value().Handle());
        if (!pinned || !roots.TryPushBack(Move(pinned.Value()))) {
            return {};
        }

        return roots.Last().Handle();
    }

    // root가 목록이고 그 엔트리가 entry 에셋인 화면 에셋을 만들어 id로 등록한다.
    ObjectHandle MakeScreen(AssetId id, AssetId entry, ObjectHandle* listOut = nullptr) noexcept {
        ObjectHandle list;
        const ObjectHandle asset = MakeAsset(ClassRef<UserWidget>::Of<UserWidget>(),
                                             GeneratedType<ListViewWidget>::Id(), &list);
        if (asset.IsNull()) {
            return {};
        }

        auto view = objects->ResolveForWrite<ListViewWidget>(objects->OwnerAccess(), list);
        if (!view || !view.Value().Get().Value()->SetEntryWidgetAsset(entry) ||
            !memory->Add(id, asset)) {
            return {};
        }

        if (listOut != nullptr) {
            *listOut = list;
        }

        return asset;
    }

    // Default 행 하나(색 tint)인 스타일 시트 에셋을 만들어 id로 등록한다.
    ObjectHandle MakeStyleSheet(AssetId id, LinearColor tint) noexcept {
        const auto access = objects->OwnerAccess();
        auto created =
            objects->NewObject<RichTextStyleSheet>(access, GeneratedType<RichTextStyleSheet>::Id());
        if (!created) {
            return {};
        }

        auto sheet = objects->ResolveForWrite<RichTextStyleSheet>(access, created.Value().Handle());
        if (!sheet) {
            return {};
        }

        auto row = sheet.Value().Get().Value()->styles.TryEmplaceBack(allocator);
        if (!row || !row.Value()->name.TryAssign(RichTextStyleSheetData::DefaultStyleName)) {
            return {};
        }

        row.Value()->tint = tint;
        auto pinned = objects->TryPin<Object>(access, created.Value().Handle());
        if (!pinned || !roots.TryPushBack(Move(pinned.Value())) ||
            !memory->Add(id, roots.Last().Handle())) {
            return {};
        }

        return roots.Last().Handle();
    }

    // root가 서식 텍스트이고 그 스타일 시트가 sheet인 화면 에셋을 만들어 id로 등록한다.
    ObjectHandle MakeRichScreen(AssetId id, AssetId sheet,
                                ObjectHandle* richOut = nullptr) noexcept {
        ObjectHandle rich;
        const ObjectHandle asset = MakeAsset(ClassRef<UserWidget>::Of<UserWidget>(),
                                             GeneratedType<RichTextBlockWidget>::Id(), &rich);
        if (asset.IsNull()) {
            return {};
        }

        auto widget = objects->ResolveForWrite<RichTextBlockWidget>(objects->OwnerAccess(), rich);
        if (!widget || !widget.Value().Get().Value()->SetStyleSheetAsset(sheet) ||
            !memory->Add(id, asset)) {
            return {};
        }

        if (richOut != nullptr) {
            *richOut = rich;
        }

        return asset;
    }

    // template으로 만든 화면의 root 서식 텍스트가 쥔 시트다(실패면 null).
    SharedPtr<const RichTextStyleSheetData> SheetOf(ObjectHandle screen) noexcept {
        const auto access = objects->OwnerAccess();
        auto user = objects->Resolve<UserWidget>(access, screen);
        if (!user) {
            return {};
        }

        auto tree = objects->Resolve<WidgetTree>(access, user.Value().Get().Value()->Tree());
        if (!tree) {
            return {};
        }

        auto rich =
            objects->Resolve<RichTextBlockWidget>(access, tree.Value().Get().Value()->RootWidget());
        return rich ? rich.Value().Get().Value()->StyleSheet()
                    : SharedPtr<const RichTextStyleSheetData>{};
    }

    // 엔트리 에셋(controller ListEntryFixtureWidget, root Spacer)을 만들어 id로 등록한다.
    ObjectHandle MakeEntry(AssetId id, ObjectHandle* rootOut = nullptr) noexcept {
        const ObjectHandle asset = MakeAsset(ClassRef<UserWidget>::Of<ListEntryFixtureWidget>(),
                                             GeneratedType<SpacerWidget>::Id(), rootOut);
        return !asset.IsNull() && memory->Add(id, asset) ? asset : ObjectHandle{};
    }

    // 엔트리 에셋에 ViewModel 정의 하나(이름 name, 클래스 Spacer, 생성 방식 creation)를 더한다.
    bool AddEntryViewModel(ObjectHandle entryAsset, StringView name,
                           ViewModelCreation creation) noexcept {
        const auto access = objects->OwnerAccess();
        auto asset = objects->ResolveForWrite<WidgetAsset>(access, entryAsset);
        if (!asset) {
            return false;
        }

        auto data = asset.Value().Get().Value()->CreateExtension(
            *objects, GeneratedType<ViewModelAssetData>::Id());
        if (!data) {
            return false;
        }

        auto models = objects->ResolveForWrite<ViewModelAssetData>(access, data.Value().Handle());
        if (!models) {
            return false;
        }

        ViewModelDefinition definition(allocator);
        definition.id = Guid{0x4c4942564d, static_cast<uint64>(creation) + 1};
        definition.type = GeneratedType<SpacerWidget>::Id();
        definition.creation = creation;
        return definition.name.TryAssign(name) &&
               models.Value().Get().Value()->AddDefinition(definition);
    }

    // 목록의 엔트리 ViewModel 이름을 둔다.
    bool SetListViewModel(ObjectHandle list, StringView name) noexcept {
        auto view = objects->ResolveForWrite<ListViewWidget>(objects->OwnerAccess(), list);
        return view && view.Value().Get().Value()->SetEntryViewModel(name);
    }

    // 자기 root 없이 parent를 부모로 둔 파생 에셋을 만들어 id로 등록한다.
    ObjectHandle MakeDerived(AssetId id, ObjectHandle parent) noexcept {
        const auto access = objects->OwnerAccess();
        auto created = objects->NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
        if (!created) {
            return {};
        }

        auto asset = objects->ResolveForWrite<WidgetAsset>(access, created.Value().Handle());
        if (!asset || !asset.Value().Get().Value()->Initialize(*objects) ||
            !asset.Value().Get().Value()->SetParentAsset(*objects, parent)) {
            return {};
        }

        auto pinned = objects->TryPin<Object>(access, created.Value().Handle());
        if (!pinned || !roots.TryPushBack(Move(pinned.Value()))) {
            return {};
        }

        return memory->Add(id, roots.Last().Handle()) ? roots.Last().Handle() : ObjectHandle{};
    }

    Guid StableIdOf(ObjectHandle widget) noexcept {
        auto borrowed = objects->Resolve<Widget>(objects->OwnerAccess(), widget);
        return borrowed ? borrowed.Value().Get().Value()->StableId() : Guid{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    UniquePtr<ObjectRegistry> objects;
    UniquePtr<LibraryMemorySource> memory;
    Array<RootRef<Object>> roots{allocator};
};

} // namespace

// 에셋 엔트리 목록(53.7.3절 2항): 라이브러리가 화면과 엔트리 에셋을 Compile하고 엔트리 template을
// 실어 Instantiate한 목록이 엔트리 에셋의 controller로 엔트리를 만든다. 같은 ID는 캐시의 같은
// template이고 다시 열지 않는다. 무효화하면 새 template을 만들고 앞서 만든 인스턴스는 그대로다.
TEST(UiWidget_TemplateLibraryResolvesEntryAssets) {
    constexpr uint32 LibraryItems = 8;
    constexpr Vec2 LibraryArea{100, 50};
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    LibraryBench bench;
    REQUIRE(bench.Build(1));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    REQUIRE(!bench.MakeEntry(AssetId{LibraryEntryAsset}).IsNull());
    REQUIRE(!bench.MakeScreen(AssetId{LibraryScreenAsset}, AssetId{LibraryEntryAsset}).IsNull());

    WidgetTemplateLibrary library(*bench.memory, bench.allocator);
    WidgetCompileDiagnostic why(bench.allocator);
    auto made = library.FindOrCompile(AssetId{LibraryScreenAsset}, &why);
    REQUIRE(made);
    CHECK(!made.Value()->HasUnresolvedAssets());
    CHECK(library.CachedCount() == 2 && bench.memory->opens == 2);

    // 같은 ID는 같은 template이다(다시 열지 않는다). 엔트리 에셋도 캐시에 있다.
    auto again = library.FindOrCompile(AssetId{LibraryScreenAsset});
    REQUIRE(again);
    CHECK(again.Value().Get() == made.Value().Get() && bench.memory->opens == 2);
    auto entryOnly = library.FindOrCompile(AssetId{LibraryEntryAsset});
    REQUIRE(entryOnly);
    CHECK(bench.memory->opens == 2);

    // 인스턴스의 목록은 엔트리 에셋의 controller로 엔트리를 만든다.
    auto screen = made.Value()->Instantiate(*bench.objects);
    REQUIRE(screen);
    ObjectHandle listId;
    {
        auto user = bench.objects->Resolve<UserWidget>(access, screen.Value().Handle());
        REQUIRE(user);
        auto tree = bench.objects->Resolve<WidgetTree>(access, user.Value().Get().Value()->Tree());
        REQUIRE(tree);
        listId = tree.Value().Get().Value()->RootWidget();
    }

    auto listBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, listId);
    REQUIRE(listBorrow);
    ListViewWidget& list = *listBorrow.Value().Get().Value();
    CHECK(list.EntryWidgetAsset() == AssetId{LibraryEntryAsset});
    for (uint32 i = 0; i < LibraryItems; ++i) {
        auto item =
            bench.objects->NewObject<SpacerWidget>(access, GeneratedType<SpacerWidget>::Id());
        REQUIRE(item);
        REQUIRE(list.AddItem(*bench.objects, item.Value().Handle()));
    }

    REQUIRE(list.SetRowHeight(10));
    Application app(bench.allocator);
    auto view = list.TakeElement(*bench.objects);
    REQUIRE(view);
    app.SetRoot(view.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(LibraryArea, {}), 1));
    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(list.DisplayedEntryWidgets(shown));
    REQUIRE(!shown.IsEmpty());
    CHECK(bench.objects->Resolve<ListEntryFixtureWidget>(access, shown[0]));
    {
        auto entry = bench.objects->Resolve<ListEntryFixtureWidget>(access, shown[0]);
        REQUIRE(entry);
        CHECK(entry.Value().Get().Value()->itemSets == 1);
    }

    // 무효화: 다음 요청이 다시 열어 새 template을 만들고 앞 인스턴스는 그대로다.
    library.Invalidate(AssetId{LibraryScreenAsset});
    CHECK(library.CachedCount() == 1);
    auto rebuilt = library.FindOrCompile(AssetId{LibraryScreenAsset});
    REQUIRE(rebuilt);
    CHECK(rebuilt.Value().Get() != made.Value().Get() && bench.memory->opens == 3);
    library.InvalidateAll();
    CHECK(library.CachedCount() == 0);
    shown.Clear();
    REQUIRE(list.DisplayedEntryWidgets(shown));
    CHECK(!shown.IsEmpty());

    list.ReleaseElements();
    app.SetRoot({});
    CHECK(warnings.UiWarnings() == 0);
}

// 사건 결합 엔트리와 파생 화면(53.7.3절 2항): 엔트리 에셋에 사건 결합이 있으면 엔트리 template은
// Compile에 준 카탈로그를 기억하고 목록 행이 그 카탈로그로 Instantiate한다. 목록이 부모 에셋 트리에
// 있는 파생 화면도 엔트리 에셋을 푼다.
TEST(UiWidget_TemplateLibraryEventEntryInDerivedScreen) {
    constexpr Guid LibrarySetEnabled{0x4c4942534554ULL, 0x454e41424c4544ULL};
    constexpr Guid LibraryParentScreen{0x4c49425245, 20};
    constexpr Guid LibraryDerivedScreen{0x4c49425245, 21};
    constexpr uint32 LibraryEventItems = 4;
    constexpr Vec2 LibraryEventArea{100, 50};
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    LibraryBench bench;
    REQUIRE(bench.Build(4));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto catalog = WidgetEventCatalog::CreateStandard(bench.allocator);
    REQUIRE(catalog);
    REQUIRE(catalog.Value().RegisterMethod(LibrarySetEnabled, widgetSignatures::Boolean,
                                           &Widget::SetEnabled));

    // 엔트리 에셋: root CheckBox의 변경이 controller의 SetEnabled로 간다.
    ObjectHandle toggle;
    const ObjectHandle entryAsset =
        bench.MakeAsset(ClassRef<UserWidget>::Of<ListEntryFixtureWidget>(),
                        GeneratedType<CheckBoxWidget>::Id(), &toggle);
    REQUIRE(!entryAsset.IsNull());
    {
        auto asset = bench.objects->ResolveForWrite<WidgetAsset>(access, entryAsset);
        REQUIRE(asset);
        REQUIRE(asset.Value().Get().Value()->AddEventBinding(
            {bench.StableIdOf(toggle), widgetEvents::CheckBoxChanged, LibrarySetEnabled,
             widgetSignatures::Boolean}));
    }

    REQUIRE(bench.memory->Add(AssetId{LibraryEntryAsset}, entryAsset));
    const ObjectHandle parent =
        bench.MakeScreen(AssetId{LibraryParentScreen}, AssetId{LibraryEntryAsset});
    REQUIRE(!parent.IsNull());
    REQUIRE(!bench.MakeDerived(AssetId{LibraryDerivedScreen}, parent).IsNull());

    // 카탈로그 없는 라이브러리는 사건 결합 엔트리를 Compile하지 못한다(RUI1020).
    {
        WidgetTemplateLibrary plain(*bench.memory, bench.allocator);
        WidgetCompileDiagnostic why(bench.allocator);
        auto made = plain.FindOrCompile(AssetId{LibraryDerivedScreen}, &why);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::NotReady);
        CHECK(why.code == WidgetCompileDiagnosticCode::ListEntryInvalid);
    }

    WidgetTemplateLibrary library(*bench.memory, bench.allocator, &catalog.Value());
    auto made = library.FindOrCompile(AssetId{LibraryDerivedScreen});
    REQUIRE(made);
    CHECK(!made.Value()->HasUnresolvedAssets());
    CHECK(made.Value()->CompiledEventCatalog() == &catalog.Value());
    auto entryTemplate = library.FindOrCompile(AssetId{LibraryEntryAsset});
    REQUIRE(entryTemplate);
    CHECK(entryTemplate.Value()->CompiledEventCatalog() == &catalog.Value());

    auto screen = made.Value()->Instantiate(*bench.objects, {}, {}, &catalog.Value());
    REQUIRE(screen);
    ObjectHandle listId;
    {
        auto user = bench.objects->Resolve<UserWidget>(access, screen.Value().Handle());
        REQUIRE(user);
        auto tree = bench.objects->Resolve<WidgetTree>(access, user.Value().Get().Value()->Tree());
        REQUIRE(tree);
        listId = tree.Value().Get().Value()->RootWidget();
    }

    auto listBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, listId);
    REQUIRE(listBorrow);
    ListViewWidget& list = *listBorrow.Value().Get().Value();
    for (uint32 i = 0; i < LibraryEventItems; ++i) {
        auto item =
            bench.objects->NewObject<SpacerWidget>(access, GeneratedType<SpacerWidget>::Id());
        REQUIRE(item);
        REQUIRE(list.AddItem(*bench.objects, item.Value().Handle()));
    }

    REQUIRE(list.SetRowHeight(10));
    Application app(bench.allocator);
    auto view = list.TakeElement(*bench.objects);
    REQUIRE(view);
    app.SetRoot(view.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(LibraryEventArea, {}), 1));
    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(list.DisplayedEntryWidgets(shown));
    REQUIRE(!shown.IsEmpty());
    {
        auto entry = bench.objects->Resolve<ListEntryFixtureWidget>(access, shown[0]);
        REQUIRE(entry);
        CHECK(entry.Value().Get().Value()->itemSets == 1);
    }

    list.ReleaseElements();
    app.SetRoot({});
    CHECK(warnings.UiWarnings() == 0);
}

// 라이브러리를 거치지 않은 Compile(53.7.3절 2항): 엔트리 에셋을 기록만 해서 Instantiate가
// NotReady와 Error 로그다(엔트리 없는 목록을 조용히 만들지 않는다). 엔트리 에셋만 있고 template이
// 없는 코드 목록은 붙을 때 Warning이다.
TEST(UiWidget_TemplateWithUnresolvedEntryIsNotReady) {
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    LibraryBench bench;
    REQUIRE(bench.Build(2));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    REQUIRE(!bench.MakeEntry(AssetId{LibraryEntryAsset}).IsNull());
    ObjectHandle listId;
    const ObjectHandle screenAsset =
        bench.MakeScreen(AssetId{LibraryScreenAsset}, AssetId{LibraryEntryAsset}, &listId);
    REQUIRE(!screenAsset.IsNull());

    auto asset = bench.objects->Resolve<WidgetAsset>(access, screenAsset);
    REQUIRE(asset);
    auto compiled = asset.Value().Get().Value()->Compile(*bench.objects, bench.allocator);
    REQUIRE(compiled);
    CHECK(compiled.Value().HasUnresolvedAssets());
    warnings.Watch("UiWidget.Template", "not resolved");
    auto screen = compiled.Value().Instantiate(*bench.objects);
    REQUIRE(!screen);
    CHECK(screen.Error() == ErrorCode::NotReady);
    CHECK(warnings.Watched() == 1);

    // 에셋 트리의 목록을 코드로 붙이면(template 없음) Warning 하나다.
    auto list = bench.objects->ResolveForWrite<ListViewWidget>(access, listId);
    REQUIRE(list);
    warnings.Watch("UiWidget.List", "no entry template");
    // 엔트리도 원본도 없으니 붙지는 않는다(NotReady) — Warning만 본다. 다시 붙여도 목록마다 한
    // 번이다.
    (void)list.Value().Get().Value()->TakeElement(*bench.objects);
    list.Value().Get().Value()->ReleaseElements();
    (void)list.Value().Get().Value()->TakeElement(*bench.objects);
    CHECK(warnings.Watched() == 1);
    list.Value().Get().Value()->ReleaseElements();

    // setter는 엔트리 클래스와 에셋을 함께 받지 않는다.
    auto fresh =
        bench.objects->NewObject<ListViewWidget>(access, GeneratedType<ListViewWidget>::Id());
    REQUIRE(fresh);
    auto freshList = bench.objects->ResolveForWrite<ListViewWidget>(access, fresh.Value().Handle());
    REQUIRE(freshList);
    REQUIRE(freshList.Value().Get().Value()->SetEntryWidgetAsset(AssetId{LibraryEntryAsset}));
    CHECK(freshList.Value()
              .Get()
              .Value()
              ->SetEntryWidgetClass(ClassRef<UserWidget>::Of<ListEntryFixtureWidget>())
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(freshList.Value().Get().Value()->SetEntryWidgetAsset(AssetId{}));
    REQUIRE(freshList.Value().Get().Value()->SetEntryWidgetClass(
        ClassRef<UserWidget>::Of<ListEntryFixtureWidget>()));
    CHECK(
        freshList.Value().Get().Value()->SetEntryWidgetAsset(AssetId{LibraryEntryAsset}).Error() ==
        ErrorCode::InvalidArgument);
}

// RUI1020 다섯 사례(53.7.3절 3항): 클래스와 에셋을 둘 다 지정(Compile), 엔트리 에셋 없음,
// WidgetAsset이 아님, 엔트리 Compile 실패(엔트리 원인은 Warning), 엔트리 사슬 순환. 대상 칸은 목록
// 노드 stable ID다.
TEST(UiWidget_TemplateLibraryListEntryDiagnostics) {
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    LibraryBench bench;
    REQUIRE(bench.Build(3));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetTemplateLibrary library(*bench.memory, bench.allocator);
    CHECK(library.FindOrCompile(AssetId{}).Error() == ErrorCode::InvalidArgument);
    CHECK(library.FindOrCompile(AssetId{LibraryMissingAsset}).Error() == ErrorCode::NotFound);

    // 클래스와 에셋을 둘 다(리플렉션 편집처럼 setter를 거치지 않고 둔다 — Compile이 잡는다).
    {
        ObjectHandle list;
        const ObjectHandle asset =
            bench.MakeScreen(AssetId{Guid{0x4c49425245, 10}}, AssetId{LibraryEntryAsset}, &list);
        REQUIRE(!asset.IsNull());
        auto view = bench.objects->ResolveForWrite<ListViewWidget>(access, list);
        REQUIRE(view);
        REQUIRE(view.Value().Get().Value()->SetEntryWidgetAsset(AssetId{}));
        REQUIRE(view.Value().Get().Value()->SetEntryWidgetClass(
            ClassRef<UserWidget>::Of<ListEntryFixtureWidget>()));
        // setter가 막으므로 에셋 참조는 직접 쓴다(저장 파일·Inspector 편집과 같은 상태).
        REQUIRE(const_cast<SoftObjectRef<WidgetAsset>&>(
                    view.Value().Get().Value()->EntryWidgetAssetRef())
                    .TryAssign(AssetId{LibraryEntryAsset}, {}));
        WidgetCompileDiagnostic why(bench.allocator);
        auto made = library.FindOrCompile(AssetId{Guid{0x4c49425245, 10}}, &why);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
        CHECK(why.code == WidgetCompileDiagnosticCode::ListEntryInvalid);
        CHECK(why.widget == bench.StableIdOf(list));
    }

    // 엔트리 에셋 없음.
    {
        ObjectHandle list;
        REQUIRE(
            !bench.MakeScreen(AssetId{Guid{0x4c49425245, 11}}, AssetId{LibraryMissingAsset}, &list)
                 .IsNull());
        WidgetCompileDiagnostic why(bench.allocator);
        auto made = library.FindOrCompile(AssetId{Guid{0x4c49425245, 11}}, &why);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::NotFound);
        CHECK(why.code == WidgetCompileDiagnosticCode::ListEntryInvalid);
        CHECK(why.widget == bench.StableIdOf(list));
    }

    // WidgetAsset이 아님(대표 객체가 Spacer).
    {
        auto spacer =
            bench.objects->NewObject<SpacerWidget>(access, GeneratedType<SpacerWidget>::Id());
        REQUIRE(spacer);
        REQUIRE(bench.memory->Add(AssetId{LibraryNotWidgetAsset}, spacer.Value().Handle()));
        ObjectHandle list;
        REQUIRE(
            !bench
                 .MakeScreen(AssetId{Guid{0x4c49425245, 12}}, AssetId{LibraryNotWidgetAsset}, &list)
                 .IsNull());
        WidgetCompileDiagnostic why(bench.allocator);
        auto made = library.FindOrCompile(AssetId{Guid{0x4c49425245, 12}}, &why);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::TypeMismatch);
        CHECK(why.code == WidgetCompileDiagnosticCode::ListEntryInvalid);
        CHECK(why.widget == bench.StableIdOf(list));
    }

    // 엔트리 Compile 실패: 엔트리 root의 navigation 대상이 없다(엔트리 원인 RUI1009는 Warning).
    {
        ObjectHandle entryRoot;
        REQUIRE(!bench.MakeEntry(AssetId{LibraryBrokenEntryAsset}, &entryRoot).IsNull());
        auto widget = bench.objects->ResolveForWrite<Widget>(access, entryRoot);
        REQUIRE(widget);
        REQUIRE(widget.Value().Get().Value()->SetNavigationRule(
            FocusDirection::Down, NavigationRule::Explicit, LibraryMissingNavigationTarget));
        ObjectHandle list;
        REQUIRE(!bench
                     .MakeScreen(AssetId{Guid{0x4c49425245, 13}}, AssetId{LibraryBrokenEntryAsset},
                                 &list)
                     .IsNull());
        warnings.Watch("UiWidget.TemplateLibrary", "NavigationTargetMissing");
        WidgetCompileDiagnostic why(bench.allocator);
        auto made = library.FindOrCompile(AssetId{Guid{0x4c49425245, 13}}, &why);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::NotFound);
        CHECK(why.code == WidgetCompileDiagnosticCode::ListEntryInvalid);
        CHECK(why.widget == bench.StableIdOf(list));
        CHECK(warnings.Watched() == 1);
    }

    // 순환: A의 엔트리가 B, B의 엔트리가 A다. B의 목록에서 순환을 만나고 A의 목록이 실패를 받는다.
    {
        ObjectHandle listA;
        REQUIRE(!bench.MakeScreen(AssetId{LibraryCycleA}, AssetId{LibraryCycleB}, &listA).IsNull());
        REQUIRE(!bench.MakeScreen(AssetId{LibraryCycleB}, AssetId{LibraryCycleA}).IsNull());
        WidgetCompileDiagnostic why(bench.allocator);
        auto made = library.FindOrCompile(AssetId{LibraryCycleA}, &why);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
        CHECK(why.code == WidgetCompileDiagnosticCode::ListEntryInvalid);
        CHECK(why.widget == bench.StableIdOf(listA));
        // 자기 자신을 엔트리로 쓰는 에셋도 순환이다.
        ObjectHandle self;
        REQUIRE(!bench
                     .MakeScreen(AssetId{Guid{0x4c49425245, 14}}, AssetId{Guid{0x4c49425245, 14}},
                                 &self)
                     .IsNull());
        auto selfMade = library.FindOrCompile(AssetId{Guid{0x4c49425245, 14}}, &why);
        REQUIRE(!selfMade);
        CHECK(selfMade.Error() == ErrorCode::InvalidArgument &&
              why.widget == bench.StableIdOf(self));
    }

    // 실패한 에셋은 캐시에 남지 않는다.
    CHECK(library.CachedCount() == 0);
    CHECK(WidgetCompileDiagnosticName(WidgetCompileDiagnosticCode::ListEntryInvalid) ==
          "ListEntryInvalid");
    CHECK(WidgetCompileDiagnosticName(WidgetCompileDiagnosticCode::ListEntryViewModelInvalid) ==
          "ListEntryViewModelInvalid");
}

namespace {

// 목록 인스턴스(에셋 화면의 root 목록)를 찾는다.
ObjectHandle LibraryRootList(ObjectRegistry& objects, ObjectHandle screen) noexcept {
    const auto access = objects.OwnerAccess();
    auto user = objects.Resolve<UserWidget>(access, screen);
    if (!user) {
        return {};
    }

    auto tree = objects.Resolve<WidgetTree>(access, user.Value().Get().Value()->Tree());
    return tree ? tree.Value().Get().Value()->RootWidget() : ObjectHandle{};
}

// entry의 이름 name ViewModel 소스를 out에 읽는다. 엔트리가 살아 있고 정의가 있을 때만 참이다(빈
// 슬롯은 참·빈 handle).
bool LibraryEntryModel(ObjectRegistry& objects, ObjectHandle entry, StringView name,
                       ObjectHandle& out) noexcept {
    auto user = objects.Resolve<UserWidget>(objects.OwnerAccess(), entry);
    if (!user) {
        return false;
    }

    auto model = user.Value().Get().Value()->ViewModel(objects, name);
    if (!model) {
        return false;
    }

    out = model.Value();
    return true;
}

} // namespace

// 엔트리 ViewModel(53.7.3절 4항): 항목을 엔트리에 기록하면 엔트리의 Manual ViewModel 슬롯이 그
// 항목이고, 반납하면 비고, 재사용한 엔트리는 새 항목을 받는다. 정의 클래스가 아닌 항목은 목록마다
// 한 번 Error이고 슬롯은 빈다.
TEST(UiWidget_ListEntryViewModelTakesItem) {
    constexpr uint32 ModelItems = 8;
    constexpr Vec2 ModelArea{100, 50};
    constexpr StringView ModelName = "Item";
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    LibraryBench bench;
    REQUIRE(bench.Build(5));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle entryAsset = bench.MakeEntry(AssetId{LibraryEntryAsset});
    REQUIRE(!entryAsset.IsNull());
    REQUIRE(bench.AddEntryViewModel(entryAsset, ModelName, ViewModelCreation::Manual));
    ObjectHandle assetList;
    REQUIRE(!bench.MakeScreen(AssetId{LibraryScreenAsset}, AssetId{LibraryEntryAsset}, &assetList)
                 .IsNull());
    REQUIRE(bench.SetListViewModel(assetList, ModelName));

    WidgetTemplateLibrary library(*bench.memory, bench.allocator);
    auto made = library.FindOrCompile(AssetId{LibraryScreenAsset});
    REQUIRE(made);
    auto screen = made.Value()->Instantiate(*bench.objects);
    REQUIRE(screen);
    const ObjectHandle listId = LibraryRootList(*bench.objects, screen.Value().Handle());
    auto listBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, listId);
    REQUIRE(listBorrow);
    ListViewWidget& list = *listBorrow.Value().Get().Value();
    CHECK(list.EntryViewModel() == ModelName);
    Array<ObjectHandle> items(bench.allocator);
    for (uint32 i = 0; i < ModelItems; ++i) {
        auto item =
            bench.objects->NewObject<SpacerWidget>(access, GeneratedType<SpacerWidget>::Id());
        REQUIRE(item);
        REQUIRE(items.TryPushBack(item.Value().Handle()));
        REQUIRE(list.AddItem(*bench.objects, item.Value().Handle()));
    }

    // 순서(53.7.3절 4항): 생성 사건 때 슬롯은 이미 항목이고, 해제 사건 때는 아직 항목이다.
    bool checkOrder = true;
    uint32 generated = 0;
    uint32 releasedEvents = 0;
    uint32 orderMisses = 0;
    REQUIRE(list.OnEntryWidgetGenerated().TryAddLambda(
        [&](WeakObjectRef<UserWidget> entryRef) noexcept {
            ++generated;
            ObjectHandle model;
            if (checkOrder &&
                (!LibraryEntryModel(*bench.objects, entryRef.Handle(), ModelName, model) ||
                 model != list.ItemFromEntryWidget(entryRef.Handle()))) {
                ++orderMisses;
            }
        }));
    REQUIRE(
        list.OnEntryWidgetReleased().TryAddLambda([&](WeakObjectRef<UserWidget> entryRef) noexcept {
            ++releasedEvents;
            ObjectHandle model;
            if (checkOrder &&
                (!LibraryEntryModel(*bench.objects, entryRef.Handle(), ModelName, model) ||
                 model.IsNull())) {
                ++orderMisses;
            }
        }));

    REQUIRE(list.SetRowHeight(10));
    Application app(bench.allocator);
    auto view = list.TakeElement(*bench.objects);
    REQUIRE(view);
    app.SetRoot(view.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(ModelArea, {}), 1));
    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(list.DisplayedEntryWidgets(shown));
    REQUIRE(!shown.IsEmpty());
    for (const ObjectHandle entry : shown) {
        ObjectHandle model;
        REQUIRE(LibraryEntryModel(*bench.objects, entry, ModelName, model));
        CHECK(model == list.ItemFromEntryWidget(entry));
    }

    // 앞 항목만 남기면 뒤 항목의 엔트리가 반납되고(반납 보관은 남은 항목 수까지라 엔트리는 살아
    // 있다) 슬롯이 빈다.
    constexpr usize ModelKept = 3;
    REQUIRE(shown.Size() > ModelKept);
    Array<ObjectHandle> released(bench.allocator);
    for (const ObjectHandle entry : shown) {
        const ObjectHandle item = list.ItemFromEntryWidget(entry);
        bool kept = false;
        for (usize i = 0; i < ModelKept; ++i) {
            kept = kept || items[i] == item;
        }

        if (!kept) {
            REQUIRE(released.TryPushBack(entry));
        }
    }

    REQUIRE(list.SetListItems(*bench.objects, items.View().Slice(0, ModelKept)));
    REQUIRE(app.UpdatePaintCache(Geometry::Root(ModelArea, {}), 2));
    for (const ObjectHandle entry : released) {
        ObjectHandle model;
        REQUIRE(LibraryEntryModel(*bench.objects, entry, ModelName, model));
        CHECK(model.IsNull());
    }

    // 다시 넣으면 재사용한 엔트리가 새 항목을 받는다.
    REQUIRE(list.SetListItems(*bench.objects, items.View()));
    REQUIRE(app.UpdatePaintCache(Geometry::Root(ModelArea, {}), 3));
    shown.Clear();
    REQUIRE(list.DisplayedEntryWidgets(shown));
    REQUIRE(!shown.IsEmpty());
    for (const ObjectHandle entry : shown) {
        ObjectHandle model;
        REQUIRE(LibraryEntryModel(*bench.objects, entry, ModelName, model));
        CHECK(model == list.ItemFromEntryWidget(entry));
    }

    CHECK(generated == released.Size() + shown.Size() && releasedEvents == released.Size());
    CHECK(orderMisses == 0);
    CHECK(warnings.UiWarnings() == 0);

    // 정의 클래스(Spacer)가 아닌 항목: Error 한 번, 그 엔트리의 슬롯은 빈다.
    checkOrder = false;
    warnings.Watch("UiWidget.List", "could not be set or cleared");
    for (uint32 i = 0; i < 2; ++i) {
        auto wrong =
            bench.objects->NewObject<CheckBoxWidget>(access, GeneratedType<CheckBoxWidget>::Id());
        REQUIRE(wrong);
        REQUIRE(list.InsertItem(*bench.objects, 0, wrong.Value().Handle()));
    }

    // 스크롤은 보던 맨 위 항목을 붙잡으므로(53.7.2절 8항) 한 번 배치한 뒤 맨 위로 올린다.
    REQUIRE(app.UpdatePaintCache(Geometry::Root(ModelArea, {}), 4));
    REQUIRE(list.SetScrollOffset(0));
    REQUIRE(app.UpdatePaintCache(Geometry::Root(ModelArea, {}), 5));
    CHECK(warnings.Watched() == 1);
    const ObjectHandle wrongEntry = list.EntryWidgetFromItem(list.Items()[0]);
    REQUIRE(!wrongEntry.IsNull());
    ObjectHandle wrongModel;
    REQUIRE(LibraryEntryModel(*bench.objects, wrongEntry, ModelName, wrongModel));
    CHECK(wrongModel.IsNull());

    list.ReleaseElements();
    app.SetRoot({});
}

// RUI1021 두 사례(53.7.3절 3항 — UH3c2): 엔트리 ViewModel 이름이 엔트리 template의 정의에 없음
// (NotFound), 그 정의가 Manual이 아님(InvalidArgument). 대상 칸은 목록 노드 stable ID다. 코드로
// 만든 목록(Compile 검사 없음)은 붙을 때 Error 한 번이다.
TEST(UiWidget_ListEntryViewModelDiagnostics) {
    constexpr uint32 DiagnosticItems = 3;
    constexpr Vec2 DiagnosticArea{100, 50};
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    LibraryBench bench;
    REQUIRE(bench.Build(6));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetTemplateLibrary library(*bench.memory, bench.allocator);

    // 정의에 없는 이름.
    {
        const ObjectHandle entryAsset = bench.MakeEntry(AssetId{LibraryModelEntryAsset});
        REQUIRE(bench.AddEntryViewModel(entryAsset, "Item", ViewModelCreation::Manual));
        ObjectHandle list;
        REQUIRE(!bench
                     .MakeScreen(AssetId{LibraryModelMissingScreen},
                                 AssetId{LibraryModelEntryAsset}, &list)
                     .IsNull());
        REQUIRE(bench.SetListViewModel(list, "Missing"));
        WidgetCompileDiagnostic why(bench.allocator);
        auto made = library.FindOrCompile(AssetId{LibraryModelMissingScreen}, &why);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::NotFound);
        CHECK(why.code == WidgetCompileDiagnosticCode::ListEntryViewModelInvalid);
        CHECK(why.widget == bench.StableIdOf(list));
    }

    // Manual이 아닌 정의.
    {
        const ObjectHandle entryAsset = bench.MakeEntry(AssetId{LibraryCreatedEntryAsset});
        REQUIRE(bench.AddEntryViewModel(entryAsset, "Item", ViewModelCreation::CreateInstance));
        ObjectHandle list;
        REQUIRE(!bench
                     .MakeScreen(AssetId{LibraryCreatedScreen}, AssetId{LibraryCreatedEntryAsset},
                                 &list)
                     .IsNull());
        REQUIRE(bench.SetListViewModel(list, "Item"));
        WidgetCompileDiagnostic why(bench.allocator);
        auto made = library.FindOrCompile(AssetId{LibraryCreatedScreen}, &why);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
        CHECK(why.code == WidgetCompileDiagnosticCode::ListEntryViewModelInvalid);
        CHECK(why.widget == bench.StableIdOf(list));
    }

    // 실패한 화면은 캐시에 없어 다시 물어도 실패다. 유효한 엔트리 template 둘은 캐시에 남는다.
    CHECK(library.CachedCount() == 2);
    CHECK(library.FindOrCompile(AssetId{LibraryModelMissingScreen}).Error() == ErrorCode::NotFound);
    CHECK(library.CachedCount() == 2);

    // 코드 목록: 엔트리 클래스에 ViewModel 확장이 없다 — 붙을 때 Error 한 번, 엔트리는 만든다.
    auto made =
        bench.objects->NewObject<ListViewWidget>(access, GeneratedType<ListViewWidget>::Id());
    REQUIRE(made);
    auto listBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, made.Value().Handle());
    REQUIRE(listBorrow);
    ListViewWidget& list = *listBorrow.Value().Get().Value();
    REQUIRE(list.SetEntryWidgetClass(ClassRef<UserWidget>::Of<ListEntryFixtureWidget>()));
    REQUIRE(list.SetEntryViewModel("Item"));
    for (uint32 i = 0; i < DiagnosticItems; ++i) {
        auto item =
            bench.objects->NewObject<SpacerWidget>(access, GeneratedType<SpacerWidget>::Id());
        REQUIRE(item);
        REQUIRE(list.AddItem(*bench.objects, item.Value().Handle()));
    }

    REQUIRE(list.SetRowHeight(10));
    warnings.Watch("UiWidget.List", "could not be set or cleared");
    Application app(bench.allocator);
    auto view = list.TakeElement(*bench.objects);
    REQUIRE(view);
    app.SetRoot(view.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(DiagnosticArea, {}), 1));
    CHECK(warnings.Watched() == 1);
    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(list.DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == DiagnosticItems);
    // 붙은 뒤에는 이름을 바꾸지 못한다.
    CHECK(list.SetEntryViewModel("Other").Error() == ErrorCode::Busy);

    // 떼면 바꿀 수 있고, 다시 붙이면 새 이름으로 원본을 만든다(빈 이름 — 더 Error가 없다).
    list.ReleaseElements();
    app.SetRoot({});
    REQUIRE(list.SetEntryViewModel({}));
    auto again = list.TakeElement(*bench.objects);
    REQUIRE(again);
    app.SetRoot(again.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(DiagnosticArea, {}), 2));
    shown.Clear();
    REQUIRE(list.DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == DiagnosticItems);
    CHECK(warnings.Watched() == 1);

    list.ReleaseElements();
    app.SetRoot({});
}

// 스타일 시트 에셋(53.9.2절 3항·6항): 화면 둘이 한 시트 자료를 나눠 쓰고 시트는 한 번만 연다.
// Invalidate(시트)는 시트 자료만 버리므로 새 시트를 쓰려면 화면 template도 버린다. 만든 화면은 앞
// 자료를 그대로 쥔다.
TEST(UiWidget_TemplateLibrarySharesStyleSheets) {
    const LinearColor red{1, 0, 0, 1};
    const LinearColor green{0, 1, 0, 1};
    LibraryBench bench;
    REQUIRE(bench.Build(20));
    ObjectAccessScope scope(bench.objects->OwnerAccess());
    REQUIRE(!bench.MakeStyleSheet(AssetId{LibrarySheetAsset}, red).IsNull());
    REQUIRE(
        !bench.MakeRichScreen(AssetId{LibraryRichScreenA}, AssetId{LibrarySheetAsset}).IsNull());
    REQUIRE(
        !bench.MakeRichScreen(AssetId{LibraryRichScreenB}, AssetId{LibrarySheetAsset}).IsNull());

    WidgetTemplateLibrary library(*bench.memory, bench.allocator);
    auto first = library.FindOrCompile(AssetId{LibraryRichScreenA});
    auto second = library.FindOrCompile(AssetId{LibraryRichScreenB});
    REQUIRE(first && second);
    CHECK(!first.Value()->HasUnresolvedAssets());
    // 화면 둘과 시트 하나를 열었다.
    CHECK(bench.memory->opens == 3);
    auto screenA = first.Value()->Instantiate(*bench.objects);
    auto screenB = second.Value()->Instantiate(*bench.objects);
    REQUIRE(screenA && screenB);
    const auto sheetA = bench.SheetOf(screenA.Value().Handle());
    const auto sheetB = bench.SheetOf(screenB.Value().Handle());
    REQUIRE(sheetA && sheetB);
    CHECK(sheetA.Get() == sheetB.Get());
    REQUIRE(sheetA->DefaultStyle() != nullptr);
    CHECK(sheetA->DefaultStyle()->tint == red);

    REQUIRE(!bench.MakeStyleSheet(AssetId{LibrarySheetAsset}, green).IsNull());
    library.Invalidate(AssetId{LibrarySheetAsset});
    auto kept = library.FindOrCompile(AssetId{LibraryRichScreenA});
    REQUIRE(kept);
    CHECK(kept.Value().Get() == first.Value().Get());
    library.Invalidate(AssetId{LibraryRichScreenA});
    auto rebuilt = library.FindOrCompile(AssetId{LibraryRichScreenA});
    REQUIRE(rebuilt);
    auto fresh = rebuilt.Value()->Instantiate(*bench.objects);
    REQUIRE(fresh);
    const auto freshSheet = bench.SheetOf(fresh.Value().Handle());
    REQUIRE(freshSheet && freshSheet->DefaultStyle() != nullptr);
    CHECK(freshSheet->DefaultStyle()->tint == green);
    CHECK(bench.SheetOf(screenA.Value().Handle()).Get() == sheetA.Get());

    // InvalidateAll은 시트 자료도 버린다(화면과 시트를 다시 연다).
    library.InvalidateAll();
    const int32 opens = bench.memory->opens;
    REQUIRE(library.FindOrCompile(AssetId{LibraryRichScreenB}));
    CHECK(bench.memory->opens == opens + 2);
}

// RUI1022(53.9.2절 3항): 없는 시트 NotFound, 시트가 아닌 에셋 TypeMismatch, 잘못된 행은 시트 검사
// 오류다. 대상 칸은 서식 텍스트 노드 stable ID다. Compile만 한 template은 Instantiate가 NotReady다.
TEST(UiWidget_TemplateLibraryStyleSheetDiagnostics) {
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    LibraryBench bench;
    REQUIRE(bench.Build(21));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetTemplateLibrary library(*bench.memory, bench.allocator);
    const auto fails = [&](AssetId screen, AssetId sheet, ErrorCode error) noexcept {
        ObjectHandle rich;
        if (bench.MakeRichScreen(screen, sheet, &rich).IsNull()) {
            return false;
        }

        WidgetCompileDiagnostic why(bench.allocator);
        auto made = library.FindOrCompile(screen, &why);
        return !made && made.Error() == error &&
               why.code == WidgetCompileDiagnosticCode::TextStyleSheetInvalid &&
               why.widget == bench.StableIdOf(rich);
    };
    CHECK(fails(AssetId{LibraryRichScreenA}, AssetId{LibraryMissingAsset}, ErrorCode::NotFound));
    REQUIRE(!bench.MakeEntry(AssetId{LibraryNotWidgetAsset}).IsNull());
    CHECK(fails(AssetId{LibraryRichScreenA}, AssetId{LibraryNotWidgetAsset},
                ErrorCode::TypeMismatch));

    const ObjectHandle sheet = bench.MakeStyleSheet(AssetId{LibrarySheetAsset}, {1, 1, 1, 1});
    REQUIRE(!sheet.IsNull());
    {
        auto broken = bench.objects->ResolveForWrite<RichTextStyleSheet>(access, sheet);
        REQUIRE(broken);
        broken.Value().Get().Value()->styles[0].name.Clear();
    }

    CHECK(
        fails(AssetId{LibraryRichScreenA}, AssetId{LibrarySheetAsset}, ErrorCode::InvalidArgument));

    ObjectHandle rich;
    const ObjectHandle screen =
        bench.MakeRichScreen(AssetId{LibraryRichScreenB}, AssetId{LibrarySheetAsset}, &rich);
    REQUIRE(!screen.IsNull());
    auto asset = bench.objects->Resolve<WidgetAsset>(access, screen);
    REQUIRE(asset);
    auto compiled = asset.Value().Get().Value()->Compile(*bench.objects, bench.allocator);
    REQUIRE(compiled);
    CHECK(compiled.Value().HasUnresolvedAssets());
    warnings.Watch("UiWidget.Template", "not resolved");
    auto made = compiled.Value().Instantiate(*bench.objects);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::NotReady);
    CHECK(warnings.Watched() == 1);

    // 에셋 트리의 위젯을 코드로 붙이면(시트 자료 없음) 위젯마다 Warning 하나다.
    auto widget = bench.objects->ResolveForWrite<RichTextBlockWidget>(access, rich);
    REQUIRE(widget);
    warnings.Watch("UiWidget.RichTextBlock", "no style sheet");
    (void)widget.Value().Get().Value()->TakeElement(*bench.objects);
    widget.Value().Get().Value()->ReleaseElements();
    (void)widget.Value().Get().Value()->TakeElement(*bench.objects);
    CHECK(warnings.Watched() == 1);
    widget.Value().Get().Value()->ReleaseElements();
}

} // namespace rocks::ui
