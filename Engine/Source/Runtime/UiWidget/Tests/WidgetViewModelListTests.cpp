#include "ViewModelTestSupport.h"
#include "WarningCapture.h"
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWidget/Core/WidgetAssetSource.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidgetTestFixtures/ListEntryFixtureWidget.generated.h>
#include <UiWidgetTestFixtures/UiWidgetTestFixtures.module.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixtureInventory.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixtureItem.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixtureRareItem.generated.h>

// ViewModel 객체 배열 → 목록 items 결합 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.07-Uh3Design.ko.md 53.7.4절 — UH3d1). Inventory 정의의 객체 배열 필드를 목록 items에 잇는다:
// Construct 때 첫 실행, 배열이 바뀌어 통지가 오면 다음 배치 전에 SetListItems(같은 항목의 엔트리는
// 남는다), 파생 원소 배열, 경로 결합, Compile 검사.
namespace rocks::ui {

namespace {

using ui_widget_fixture::ListEntryFixtureWidget;
using ui_widget_fixture::ViewModelFixtureInventory;
using ui_widget_fixture::ViewModelFixtureItem;
using ui_widget_fixture::ViewModelFixtureRareItem;

constexpr Vec2 ViewModelListArea{100, 100};
constexpr float ViewModelListRow = 10.0f;
// 결합·정의 id의 low 시작이다.
constexpr uint64 ViewModelListIdBase = 501;

bool ViewModelListRegister(ViewModelBench& bench) noexcept {
    return RegisterWidgetTypes(bench.modules) &&
           generated::UiWidgetTestFixtures::RegisterModuleTypes(bench.modules);
}

// 형식 type의 이름 field의 필드 id다(없으면 빈 값).
Guid ViewModelListField(ViewModelBench& bench, TypeId type, StringView name) noexcept {
    auto lease = bench.types.Acquire(type);
    if (!lease) {
        return {};
    }

    for (const auto& field : lease.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return {};
}

// fixture 모델 객체를 만든다(keep이 쥔다).
ObjectHandle ViewModelListNew(ViewModelBench& bench, Array<RootRef<Object>>& keep,
                              TypeId type) noexcept {
    auto made = bench.objects.NewObject<Object>(bench.access, type);
    if (!made) {
        return {};
    }

    const ObjectHandle handle = made.Value().Handle();
    return keep.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
}

// inventory의 배열 field(items·rareItems)를 next로 바꾸고 통지한다.
bool ViewModelListAssign(ViewModelBench& bench, ObjectHandle inventory, StringView field,
                         Span<const ObjectHandle> next) noexcept {
    {
        auto owner =
            bench.objects.ResolveForWrite<ViewModelFixtureInventory>(bench.access, inventory);
        if (!owner) {
            return false;
        }

        ViewModelFixtureInventory& model = *owner.Value().Get().Value();
        const bool rare = field == "rareItems";
        auto assigned =
            rare ? bench.objects.AssignReferences(bench.access, inventory, model.rareItems, next)
                 : bench.objects.AssignReferences(bench.access, inventory, model.items, next);
        if (!assigned) {
            return false;
        }
    }

    const Guid id =
        ViewModelListField(bench, GeneratedType<ViewModelFixtureInventory>::Id(), field);
    return static_cast<bool>(bench.objects.Notify(bench.access, inventory, NotifyTarget{id}));
}

// outer.nested를 inner로 바꾼다(경로 쓰기 — 통지가 난다).
bool ViewModelListSetNested(ViewModelBench& bench, ObjectHandle outer,
                            ObjectHandle inner) noexcept {
    FieldValue value(bench.objects.ObjectAllocator());
    value.kind = ValueKind::ObjectReference;
    value.reference = inner;
    const PathStep step{
        ViewModelListField(bench, GeneratedType<ViewModelFixtureInventory>::Id(), "nested")};
    return static_cast<bool>(
        PathWrite(bench.objects, bench.access, outer, PropertyPath{{&step, 1}}, value));
}

// root 목록과 ViewModel 자료를 가진 에셋이다. entry가 없으면 엔트리 클래스 ListEntryFixtureWidget,
// 있으면 그 엔트리 에셋과 엔트리 ViewModel "Item"이다.
struct ViewModelListAsset {
    explicit ViewModelListAsset(ViewModelBench& owner, const AssetId* entry = nullptr) noexcept
        : bench(owner) {
        asset = ViewModelMakeAsset(bench);
        list = ViewModelConstruct(bench, asset, GeneratedType<ListViewWidget>::Id(), "list", true);
        data = ViewModelData(bench, asset);
        auto view = bench.objects.ResolveForWrite<ListViewWidget>(bench.access, list);
        if (asset.IsNull() || list.IsNull() || data.IsNull() || !view) {
            return;
        }

        ListViewWidget& widget = *view.Value().Get().Value();
        const bool entries =
            entry != nullptr
                ? widget.SetEntryWidgetAsset(*entry) && widget.SetEntryViewModel("Item")
                : static_cast<bool>(widget.SetEntryWidgetClass(
                      ClassRef<UserWidget>::Of<ListEntryFixtureWidget>()));
        ready = entries && widget.SetRowHeight(ViewModelListRow);
    }

    // Inventory 정의(Manual)와 결합 field → list.items를 더한다. path가 있으면 Inventory에서 읽는
    // 단계 이름(nested)이다.
    Result<void> Bind(StringView field, ViewModelBindingMode mode,
                      ViewModelExecution execution = ViewModelExecution::Auto,
                      StringView path = {}) noexcept {
        if (auto defined = ViewModelDefine<ViewModelFixtureInventory>(
                bench, data, ViewModelTestId(ViewModelListIdBase), "Inventory",
                ViewModelCreation::Manual);
            !defined) {
            return defined;
        }

        const TypeId inventory = GeneratedType<ViewModelFixtureInventory>::Id();
        ViewModelBinding binding{.id = ViewModelTestId(ViewModelListIdBase + 1),
                                 .source = ViewModelTestId(ViewModelListIdBase),
                                 .sourceField = ViewModelListField(bench, inventory, field),
                                 .widget = ViewModelStableId(bench, list),
                                 .targetField = ViewModelField(bench, list, "items"),
                                 .mode = mode,
                                 .execution = execution};
        if (!path.IsEmpty()) {
            binding.sourcePath[0] = ViewModelListField(bench, inventory, path);
        }

        return ViewModelBind(bench, data, binding);
    }

    ViewModelBench& bench;
    ObjectHandle asset{};
    ObjectHandle list{};
    ObjectHandle data{};
    bool ready = false;
};

// 화면 인스턴스와 그것을 붙인 앱이다.
struct ViewModelListScreen {
    explicit ViewModelListScreen(Allocator& allocator) noexcept : app(allocator) {
    }

    RootRef<UserWidget> owner;
    SharedPtr<Element> element;
    SharedPtr<Overlay> root;
    Application app;
};

// 인스턴스(이름 name — 같은 bench에서 겹치지 않게)를 만들어 Inventory에 model을 두고 요소를 앱
// root에 붙인다.
bool ViewModelListMake(ViewModelBench& bench, Allocator& allocator, const WidgetTemplate& compiled,
                       ObjectHandle model, StringView name, ViewModelListScreen& out) noexcept {
    auto instance = compiled.Instantiate(bench.objects, {}, name);
    if (!instance) {
        return false;
    }

    out.owner = Move(instance.Value());
    auto screen = bench.objects.ResolveForWrite<UserWidget>(bench.access, out.owner.Handle());
    if (!screen || !screen.Value().Get().Value()->SetViewModel(bench.objects, "Inventory", model)) {
        return false;
    }

    auto element = screen.Value().Get().Value()->TakeElement(bench.objects);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    if (!element || !root) {
        return false;
    }

    out.element = Move(element.Value());
    out.root = Move(root.Value());
    out.app.SetRoot(out.root);
    return static_cast<bool>(out.root->TryAddChild(out.element));
}

// 배치·칠하기 한 번이다(지연 결합이 배치 전에 돈다).
bool ViewModelListPaint(ViewModelListScreen& screen, uint64 frame) noexcept {
    return static_cast<bool>(
        screen.app.UpdatePaintCache(Geometry::Root(ViewModelListArea, {}), frame));
}

void ViewModelListRelease(ViewModelBench& bench, ViewModelListScreen& screen) noexcept {
    if (screen.root && screen.element) {
        (void)screen.root->RemoveChild(*screen.element);
    }

    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
    if (owner) {
        owner.Value().Get().Value()->ReleaseElements();
    }
}

// 화면 인스턴스의 root 목록이다.
ObjectHandle ViewModelListOf(ViewModelBench& bench, const ViewModelListScreen& screen) noexcept {
    auto owner = bench.objects.Resolve<UserWidget>(bench.access, screen.owner.Handle());
    return owner ? ViewModelFind(bench, *owner.Value().Get().Value(), "list") : ObjectHandle{};
}

// 목록 항목이 expected와 같은 순서인가.
bool ViewModelListItemsAre(ViewModelBench& bench, const ViewModelListScreen& screen,
                           Span<const ObjectHandle> expected) noexcept {
    auto list = bench.objects.Resolve<ListViewWidget>(bench.access, ViewModelListOf(bench, screen));
    if (!list) {
        return false;
    }

    const Span<const ObjectHandle> items = list.Value().Get().Value()->Items();
    if (items.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < items.Size(); ++index) {
        if (items[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// item을 보이는 엔트리다.
ObjectHandle ViewModelListEntry(ViewModelBench& bench, const ViewModelListScreen& screen,
                                ObjectHandle item) noexcept {
    auto list = bench.objects.Resolve<ListViewWidget>(bench.access, ViewModelListOf(bench, screen));
    return list ? list.Value().Get().Value()->EntryWidgetFromItem(item) : ObjectHandle{};
}

// type 항목 count개를 keep에 만든다.
bool ViewModelListItemsNew(ViewModelBench& bench, Array<RootRef<Object>>& keep, TypeId type,
                           usize count, Array<ObjectHandle>& out) noexcept {
    for (usize index = 0; index < count; ++index) {
        const ObjectHandle item = ViewModelListNew(bench, keep, type);
        if (item.IsNull() || !out.TryPushBack(item)) {
            return false;
        }
    }

    return true;
}

// 같은 Registry의 객체를 에셋 ID로 여는 시험 소스다.
class ViewModelListSource final : public WidgetAssetSource {
public:
    ViewModelListSource(ObjectRegistry& objects, Allocator& allocator) noexcept
        : objects_(objects), assets_(allocator) {
    }

    bool Add(AssetId asset, ObjectHandle object) noexcept {
        return static_cast<bool>(assets_.InsertOrAssign(asset, object));
    }

    Result<void> WithAsset(AssetId asset, TypeId, Visit visit) noexcept override {
        const ObjectHandle* found = assets_.Find(asset);
        return found != nullptr ? visit(objects_, *found)
                                : Result<void>::Failure(ErrorCode::NotFound);
    }

private:
    ObjectRegistry& objects_;
    HashMap<AssetId, ObjectHandle, SeededHash<AssetId>> assets_;
};

// 엔트리 에셋이다: controller ListEntryFixtureWidget, root CheckBox "check", 정의 "Item"(Manual,
// ViewModelFixtureItem)과 결합 Item.owned → check.checked(OneWay).
ObjectHandle ViewModelListEntryAsset(ViewModelBench& bench) noexcept {
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    {
        auto owner = bench.objects.ResolveForWrite<WidgetAsset>(bench.access, asset);
        if (!owner) {
            return {};
        }

        owner.Value().Get().Value()->SetController(
            ClassRef<UserWidget>::Of<ListEntryFixtureWidget>());
    }

    const ObjectHandle check =
        ViewModelConstruct(bench, asset, GeneratedType<CheckBoxWidget>::Id(), "check", true);
    const ObjectHandle data = ViewModelData(bench, asset);
    if (check.IsNull() || data.IsNull() ||
        !ViewModelDefine<ViewModelFixtureItem>(bench, data,
                                               ViewModelTestId(ViewModelListIdBase + 2), "Item",
                                               ViewModelCreation::Manual)) {
        return {};
    }

    const ViewModelBinding binding{.id = ViewModelTestId(ViewModelListIdBase + 3),
                                   .source = ViewModelTestId(ViewModelListIdBase + 2),
                                   .sourceField = ViewModelListField(
                                       bench, GeneratedType<ViewModelFixtureItem>::Id(), "owned"),
                                   .widget = ViewModelStableId(bench, check),
                                   .targetField = ViewModelField(bench, check, "checked"),
                                   .mode = ViewModelBindingMode::OneWay,
                                   .execution = ViewModelExecution::Auto};
    return ViewModelBind(bench, data, binding) ? asset : ObjectHandle{};
}

// 정의 "Item"(Manual, ItemType)만 가진 엔트리 에셋이다(controller ListEntryFixtureWidget, root
// CheckBox — 결합 없음).
template <class ItemType>
ObjectHandle ViewModelListTypedEntryAsset(ViewModelBench& bench) noexcept {
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    {
        auto owner = bench.objects.ResolveForWrite<WidgetAsset>(bench.access, asset);
        if (!owner) {
            return {};
        }

        owner.Value().Get().Value()->SetController(
            ClassRef<UserWidget>::Of<ListEntryFixtureWidget>());
    }

    const ObjectHandle check =
        ViewModelConstruct(bench, asset, GeneratedType<CheckBoxWidget>::Id(), "check", true);
    const ObjectHandle data = ViewModelData(bench, asset);
    if (check.IsNull() || data.IsNull() ||
        !ViewModelDefine<ItemType>(bench, data, ViewModelTestId(ViewModelListIdBase + 2), "Item",
                                   ViewModelCreation::Manual)) {
        return {};
    }

    return asset;
}

// item을 보이는 엔트리의 CheckBox가 켜졌는가(엔트리가 없으면 거짓 — found가 그것을 알린다).
bool ViewModelListEntryChecked(ViewModelBench& bench, const ViewModelListScreen& screen,
                               ObjectHandle item, bool& found) noexcept {
    found = false;
    auto entry =
        bench.objects.Resolve<UserWidget>(bench.access, ViewModelListEntry(bench, screen, item));
    if (!entry) {
        return false;
    }

    auto check = bench.objects.Resolve<CheckBoxWidget>(
        bench.access, ViewModelFind(bench, *entry.Value().Get().Value(), "check"));
    found = static_cast<bool>(check);
    return check && check.Value().Get().Value()->IsChecked();
}

// item.owned를 쓴다(경로 쓰기 — 통지가 난다).
bool ViewModelListSetOwned(ViewModelBench& bench, ObjectHandle item, bool owned) noexcept {
    FieldValue value(bench.objects.ObjectAllocator());
    value.kind = ValueKind::Bool;
    value.boolean = owned;
    const PathStep step{
        ViewModelListField(bench, GeneratedType<ViewModelFixtureItem>::Id(), "owned")};
    return static_cast<bool>(
        PathWrite(bench.objects, bench.access, item, PropertyPath{{&step, 1}}, value));
}

} // namespace

// 객체 배열 결합(53.7.4절 1·3항): Construct 때 배열이 목록 items가 되고, 배열을 바꿔 통지하면 다음
// 배치 전에 반영된다(그 전에는 그대로). 남는 항목의 엔트리는 같은 객체이고(차이 반영), 비우면
// 목록도 빈다. Warning은 없다.
TEST(UiWidget_ViewModelListItemsFollowArray) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelListRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelListAsset made(bench);
    REQUIRE(made.ready);
    REQUIRE(made.Bind("items", ViewModelBindingMode::OneWay));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);

    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle inventory =
        ViewModelListNew(bench, keep, GeneratedType<ViewModelFixtureInventory>::Id());
    REQUIRE(!inventory.IsNull());
    Array<ObjectHandle> items(allocator);
    REQUIRE(
        ViewModelListItemsNew(bench, keep, GeneratedType<ViewModelFixtureItem>::Id(), 4, items));
    const ObjectHandle first[] = {items[0], items[1], items[2]};
    REQUIRE(ViewModelListAssign(bench, inventory, "items", first));

    ViewModelListScreen screen(allocator);
    REQUIRE(ViewModelListMake(bench, allocator, compiled.Value(), inventory, "ListScreen", screen));
    CHECK(ViewModelListItemsAre(bench, screen, first));
    // 배열 필드 구독 하나다(값을 읽지 않는 변경 구독).
    {
        auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
        REQUIRE(owner);
        CHECK(ViewModelActive(bench, *owner.Value().Get().Value()) == 1);
    }

    REQUIRE(ViewModelListPaint(screen, 1));
    const ObjectHandle entryA = ViewModelListEntry(bench, screen, items[0]);
    const ObjectHandle entryC = ViewModelListEntry(bench, screen, items[2]);
    REQUIRE(!entryA.IsNull());
    REQUIRE(!entryC.IsNull());

    // b를 빼고 c를 앞으로, d를 끝에 — 통지 뒤 배치 전에는 그대로다.
    const ObjectHandle second[] = {items[2], items[0], items[3]};
    REQUIRE(ViewModelListAssign(bench, inventory, "items", second));
    CHECK(ViewModelListItemsAre(bench, screen, first));
    REQUIRE(ViewModelListPaint(screen, 2));
    CHECK(ViewModelListItemsAre(bench, screen, second));
    CHECK(ViewModelListEntry(bench, screen, items[0]) == entryA);
    CHECK(ViewModelListEntry(bench, screen, items[2]) == entryC);
    CHECK(ViewModelListEntry(bench, screen, items[1]).IsNull());
    CHECK(!ViewModelListEntry(bench, screen, items[3]).IsNull());

    REQUIRE(ViewModelListAssign(bench, inventory, "items", {}));
    REQUIRE(ViewModelListPaint(screen, 3));
    CHECK(ViewModelListItemsAre(bench, screen, {}));
    CHECK(warnings.UiWarnings() == 0);
    ViewModelListRelease(bench, screen);
}

// 파생 원소 배열(53.7.4절 2항 — rareItems는 ViewModelFixtureRareItem 배열)과 경로 결합(nested →
// items — 끝 배열 통지와 중간 참조 교체 모두 다음 배치에 반영)이다.
TEST(UiWidget_ViewModelListItemsDerivedAndPath) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelListRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    Array<RootRef<Object>> keep(allocator);
    const TypeId inventoryType = GeneratedType<ViewModelFixtureInventory>::Id();

    {
        ViewModelListAsset made(bench);
        REQUIRE(made.ready);
        REQUIRE(made.Bind("rareItems", ViewModelBindingMode::OneWay));
        auto compiled = ViewModelCompile(bench, made.asset, allocator);
        REQUIRE(compiled);
        const ObjectHandle inventory = ViewModelListNew(bench, keep, inventoryType);
        Array<ObjectHandle> rare(allocator);
        REQUIRE(ViewModelListItemsNew(bench, keep, GeneratedType<ViewModelFixtureRareItem>::Id(), 2,
                                      rare));
        REQUIRE(ViewModelListAssign(bench, inventory, "rareItems", rare.View()));
        ViewModelListScreen screen(allocator);
        REQUIRE(
            ViewModelListMake(bench, allocator, compiled.Value(), inventory, "RareScreen", screen));
        CHECK(ViewModelListItemsAre(bench, screen, rare.View()));
        ViewModelListRelease(bench, screen);
    }

    ViewModelListAsset made(bench);
    REQUIRE(made.ready);
    REQUIRE(
        made.Bind("items", ViewModelBindingMode::OneWay, ViewModelExecution::Delayed, "nested"));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    const ObjectHandle outer = ViewModelListNew(bench, keep, inventoryType);
    const ObjectHandle inner = ViewModelListNew(bench, keep, inventoryType);
    const ObjectHandle other = ViewModelListNew(bench, keep, inventoryType);
    REQUIRE(!outer.IsNull());
    REQUIRE(!inner.IsNull());
    REQUIRE(!other.IsNull());
    Array<ObjectHandle> items(allocator);
    REQUIRE(
        ViewModelListItemsNew(bench, keep, GeneratedType<ViewModelFixtureItem>::Id(), 3, items));
    const ObjectHandle one[] = {items[0]};
    const ObjectHandle two[] = {items[0], items[1]};
    const ObjectHandle third[] = {items[2]};
    REQUIRE(ViewModelListAssign(bench, inner, "items", one));
    REQUIRE(ViewModelListAssign(bench, other, "items", third));
    REQUIRE(ViewModelListSetNested(bench, outer, inner));

    ViewModelListScreen screen(allocator);
    REQUIRE(ViewModelListMake(bench, allocator, compiled.Value(), outer, "PathScreen", screen));
    CHECK(ViewModelListItemsAre(bench, screen, one));
    REQUIRE(ViewModelListPaint(screen, 1));
    REQUIRE(ViewModelListAssign(bench, inner, "items", two));
    REQUIRE(ViewModelListPaint(screen, 2));
    CHECK(ViewModelListItemsAre(bench, screen, two));
    REQUIRE(ViewModelListSetNested(bench, outer, other));
    REQUIRE(ViewModelListPaint(screen, 3));
    CHECK(ViewModelListItemsAre(bench, screen, third));
    // 옛 끝 배열의 통지는 결합을 부르지 않는다.
    REQUIRE(ViewModelListAssign(bench, inner, "items", one));
    REQUIRE(ViewModelListPaint(screen, 4));
    CHECK(ViewModelListItemsAre(bench, screen, third));
    CHECK(warnings.UiWarnings() == 0);
    ViewModelListRelease(bench, screen);
}

// OneTime(53.7.4절 6항 b): 통지 없는 배열도 Construct 때 한 번 반영하고 구독은 없다 — 배열을 바꿔도
// 목록은 그대로다.
TEST(UiWidget_ViewModelListItemsOneTime) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelListRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelListAsset made(bench);
    REQUIRE(made.ready);
    REQUIRE(made.Bind("quietItems", ViewModelBindingMode::OneTime));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle inventory =
        ViewModelListNew(bench, keep, GeneratedType<ViewModelFixtureInventory>::Id());
    REQUIRE(!inventory.IsNull());
    Array<ObjectHandle> items(allocator);
    REQUIRE(
        ViewModelListItemsNew(bench, keep, GeneratedType<ViewModelFixtureItem>::Id(), 2, items));
    const auto assignQuiet = [&](Span<const ObjectHandle> next) noexcept {
        auto owner =
            bench.objects.ResolveForWrite<ViewModelFixtureInventory>(bench.access, inventory);
        return owner && bench.objects.AssignReferences(
                            bench.access, inventory, owner.Value().Get().Value()->quietItems, next);
    };
    const ObjectHandle first[] = {items[0]};
    REQUIRE(assignQuiet(first));

    ViewModelListScreen screen(allocator);
    REQUIRE(ViewModelListMake(bench, allocator, compiled.Value(), inventory, "OnceScreen", screen));
    CHECK(ViewModelListItemsAre(bench, screen, first));
    {
        auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
        REQUIRE(owner);
        CHECK(ViewModelActive(bench, *owner.Value().Get().Value()) == 0);
    }

    REQUIRE(assignQuiet(items.View()));
    REQUIRE(ViewModelListPaint(screen, 1));
    CHECK(ViewModelListItemsAre(bench, screen, first));
    CHECK(warnings.UiWarnings() == 0);
    ViewModelListRelease(bench, screen);
}

// 실패와 소스 교체(53.7.4절 6항 c): null 원소가 든 배열은 SetListItems가 거절해 Warning 한 번이고
// 목록은 그대로다. Construct 뒤 SetViewModel로 소스를 바꾸면 그 자리에서 목록을 다시 쓰지 않고 다음
// 배치 전에 새 소스의 배열로 바꾼다.
TEST(UiWidget_ViewModelListItemsFailureAndSourceSwap) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelListRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelListAsset made(bench);
    REQUIRE(made.ready);
    REQUIRE(made.Bind("items", ViewModelBindingMode::OneWay));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    Array<RootRef<Object>> keep(allocator);
    const TypeId inventoryType = GeneratedType<ViewModelFixtureInventory>::Id();
    const ObjectHandle inventory = ViewModelListNew(bench, keep, inventoryType);
    const ObjectHandle other = ViewModelListNew(bench, keep, inventoryType);
    REQUIRE(!inventory.IsNull());
    REQUIRE(!other.IsNull());
    Array<ObjectHandle> items(allocator);
    REQUIRE(
        ViewModelListItemsNew(bench, keep, GeneratedType<ViewModelFixtureItem>::Id(), 3, items));
    const ObjectHandle first[] = {items[0], items[1]};
    const ObjectHandle third[] = {items[2]};
    REQUIRE(ViewModelListAssign(bench, inventory, "items", first));
    REQUIRE(ViewModelListAssign(bench, other, "items", third));

    ViewModelListScreen screen(allocator);
    REQUIRE(ViewModelListMake(bench, allocator, compiled.Value(), inventory, "SwapScreen", screen));
    REQUIRE(ViewModelListPaint(screen, 1));
    CHECK(ViewModelListItemsAre(bench, screen, first));

    warnings.Watch("UiWidget.ViewModel", "could not be executed");
    const ObjectHandle broken[] = {items[0], ObjectHandle{}};
    REQUIRE(ViewModelListAssign(bench, inventory, "items", broken));
    REQUIRE(ViewModelListPaint(screen, 2));
    CHECK(warnings.Watched() == 1);
    CHECK(ViewModelListItemsAre(bench, screen, first));
    REQUIRE(ViewModelListAssign(bench, inventory, "items", first));
    REQUIRE(ViewModelListPaint(screen, 3));
    CHECK(warnings.Watched() == 1);

    {
        auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
        REQUIRE(owner);
        REQUIRE(owner.Value().Get().Value()->SetViewModel(bench.objects, "Inventory", other));
    }

    CHECK(ViewModelListItemsAre(bench, screen, first));
    REQUIRE(ViewModelListPaint(screen, 4));
    CHECK(ViewModelListItemsAre(bench, screen, third));
    // 옛 소스의 통지는 결합을 부르지 않는다.
    REQUIRE(ViewModelListAssign(bench, inventory, "items", {}));
    REQUIRE(ViewModelListPaint(screen, 5));
    CHECK(ViewModelListItemsAre(bench, screen, third));
    CHECK(warnings.UiWarnings() == 1);
    ViewModelListRelease(bench, screen);
}

// Compile 검사(53.7.4절 6항 b): 배열이 아닌 소스 RUI1003, 통지 없는 배열 RUI1015(OneTime은 성공),
// TwoWay·OneWayToSource RUI1016, Immediate RUI1012, Auto·Delayed OneWay는 성공이다.
TEST(UiWidget_ViewModelListItemsCompileChecks) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelListRegister(bench));
    const auto compileWith = [&](StringView field, ViewModelBindingMode mode,
                                 ViewModelExecution execution,
                                 WidgetCompileDiagnosticCode& code) noexcept {
        ViewModelListAsset made(bench);
        if (!made.ready || !made.Bind(field, mode, execution)) {
            return ErrorCode::NotReady;
        }

        WidgetCompileDiagnostic diagnostic(allocator);
        auto compiled = ViewModelCompile(bench, made.asset, allocator, &diagnostic);
        code = diagnostic.code;
        return compiled ? ErrorCode::None : compiled.Error();
    };

    const struct {
        StringView field;
        ViewModelBindingMode mode;
        ViewModelExecution execution;
        ErrorCode error;
        WidgetCompileDiagnosticCode code;
    } cases[] = {
        {"weight", ViewModelBindingMode::OneWay, ViewModelExecution::Auto, ErrorCode::TypeMismatch,
         WidgetCompileDiagnosticCode::BindingTypeMismatch},
        {"quietItems", ViewModelBindingMode::OneWay, ViewModelExecution::Auto,
         ErrorCode::InvalidArgument, WidgetCompileDiagnosticCode::ViewModelNotifyMissing},
        {"quietItems", ViewModelBindingMode::OneTime, ViewModelExecution::Auto, ErrorCode::None,
         WidgetCompileDiagnosticCode::None},
        {"items", ViewModelBindingMode::TwoWay, ViewModelExecution::Auto,
         ErrorCode::InvalidArgument, WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid},
        {"items", ViewModelBindingMode::OneWayToSource, ViewModelExecution::Auto,
         ErrorCode::InvalidArgument, WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid},
        {"items", ViewModelBindingMode::OneWay, ViewModelExecution::Immediate,
         ErrorCode::InvalidArgument, WidgetCompileDiagnosticCode::BindingInvalid},
        {"items", ViewModelBindingMode::OneWay, ViewModelExecution::Auto, ErrorCode::None,
         WidgetCompileDiagnosticCode::None},
        {"items", ViewModelBindingMode::OneWay, ViewModelExecution::Delayed, ErrorCode::None,
         WidgetCompileDiagnosticCode::None},
    };
    for (const auto& item : cases) {
        WidgetCompileDiagnosticCode code = WidgetCompileDiagnosticCode::None;
        CHECK(compileWith(item.field, item.mode, item.execution, code) == item.error);
        CHECK(code == item.code);
    }
}

// 엔트리 ViewModel과 함께(53.7.4절 1항): 화면 Inventory.items가 목록 items가 되고, 엔트리 에셋의
// Item 슬롯이 항목이라 엔트리 CheckBox가 item.owned를 따른다. 항목의 owned를 쓰면 그 엔트리만
// 바뀌고, 배열에 새 항목을 더하면 다음 배치에 새 엔트리가 그 항목의 값을 보인다.
TEST(UiWidget_ViewModelListItemsWithEntryViewModel) {
    constexpr Guid ViewModelListEntryId{0x564d4c495354, 1};
    constexpr Guid ViewModelListScreenId{0x564d4c495354, 2};
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelListRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelListSource source(bench.objects, allocator);
    const ObjectHandle entryAsset = ViewModelListEntryAsset(bench);
    REQUIRE(!entryAsset.IsNull());
    REQUIRE(source.Add(AssetId{ViewModelListEntryId}, entryAsset));
    const AssetId entryId{ViewModelListEntryId};
    ViewModelListAsset made(bench, &entryId);
    REQUIRE(made.ready);
    REQUIRE(made.Bind("items", ViewModelBindingMode::OneWay));
    REQUIRE(source.Add(AssetId{ViewModelListScreenId}, made.asset));
    WidgetTemplateLibrary library(source, allocator);
    auto compiled = library.FindOrCompile(AssetId{ViewModelListScreenId});
    REQUIRE(compiled);

    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle inventory =
        ViewModelListNew(bench, keep, GeneratedType<ViewModelFixtureInventory>::Id());
    REQUIRE(!inventory.IsNull());
    Array<ObjectHandle> items(allocator);
    REQUIRE(
        ViewModelListItemsNew(bench, keep, GeneratedType<ViewModelFixtureItem>::Id(), 3, items));
    REQUIRE(ViewModelListSetOwned(bench, items[1], true));
    const ObjectHandle first[] = {items[0], items[1]};
    REQUIRE(ViewModelListAssign(bench, inventory, "items", first));

    ViewModelListScreen screen(allocator);
    REQUIRE(
        ViewModelListMake(bench, allocator, *compiled.Value(), inventory, "EntryScreen", screen));
    REQUIRE(ViewModelListPaint(screen, 1));
    CHECK(ViewModelListItemsAre(bench, screen, first));
    bool found = false;
    CHECK(!ViewModelListEntryChecked(bench, screen, items[0], found));
    CHECK(found);
    CHECK(ViewModelListEntryChecked(bench, screen, items[1], found));
    CHECK(found);

    REQUIRE(ViewModelListSetOwned(bench, items[0], true));
    REQUIRE(ViewModelListSetOwned(bench, items[1], false));
    REQUIRE(ViewModelListPaint(screen, 2));
    CHECK(ViewModelListEntryChecked(bench, screen, items[0], found));
    CHECK(!ViewModelListEntryChecked(bench, screen, items[1], found));
    CHECK(found);

    REQUIRE(ViewModelListSetOwned(bench, items[2], true));
    const ObjectHandle second[] = {items[0], items[1], items[2]};
    REQUIRE(ViewModelListAssign(bench, inventory, "items", second));
    REQUIRE(ViewModelListPaint(screen, 3));
    CHECK(ViewModelListItemsAre(bench, screen, second));
    CHECK(ViewModelListEntryChecked(bench, screen, items[2], found));
    CHECK(found);
    CHECK(warnings.UiWarnings() == 0);
    ViewModelListRelease(bench, screen);
}

// 엔트리 ViewModel 원소 타입(53.7.4절 6항 d — UH3d2): 목록 items 결합의 원소 클래스가 엔트리 정의
// 클래스와 같거나 파생이면 라이브러리 Compile이 통과하고, 원소가 정의 클래스의 기반이면 RUI1021
// TypeMismatch(목록 노드, 엔트리 사슬 코드 없음)다. 원소가 Object인 배열(빈 사슬)도 맞지 않는다.
// items 결합이 없으면 검사하지 않는다.
TEST(UiWidget_ViewModelListItemsEntryType) {
    constexpr uint64 EntryTypeIdHigh = 0x564d4c495354;
    constexpr uint64 EntryTypeScreenLow = 10;
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelListRegister(bench));
    ViewModelListSource source(bench.objects, allocator);
    const AssetId itemEntry{Guid{EntryTypeIdHigh, 3}};
    const AssetId rareEntry{Guid{EntryTypeIdHigh, 4}};
    const ObjectHandle itemAsset = ViewModelListTypedEntryAsset<ViewModelFixtureItem>(bench);
    const ObjectHandle rareAsset = ViewModelListTypedEntryAsset<ViewModelFixtureRareItem>(bench);
    REQUIRE(!itemAsset.IsNull() && !rareAsset.IsNull());
    REQUIRE(source.Add(itemEntry, itemAsset));
    REQUIRE(source.Add(rareEntry, rareAsset));

    const struct {
        const AssetId* entry;
        StringView field;
        ErrorCode error;
    } cases[] = {
        {&itemEntry, "items", ErrorCode::None},
        {&itemEntry, "rareItems", ErrorCode::None},
        {&rareEntry, "rareItems", ErrorCode::None},
        {&rareEntry, "items", ErrorCode::TypeMismatch},
        {&itemEntry, "anyItems", ErrorCode::TypeMismatch},
        {&rareEntry, {}, ErrorCode::None},
    };
    uint64 screenLow = EntryTypeScreenLow;
    for (const auto& item : cases) {
        ViewModelListAsset made(bench, item.entry);
        REQUIRE(made.ready);
        if (!item.field.IsEmpty()) {
            REQUIRE(made.Bind(item.field, ViewModelBindingMode::OneWay));
        }

        const AssetId screenId{Guid{EntryTypeIdHigh, screenLow++}};
        REQUIRE(source.Add(screenId, made.asset));
        WidgetTemplateLibrary library(source, allocator);
        WidgetCompileDiagnostic diagnostic(allocator);
        auto compiled = library.FindOrCompile(screenId, &diagnostic);
        CHECK((compiled ? ErrorCode::None : compiled.Error()) == item.error);
        if (item.error != ErrorCode::None) {
            CHECK(diagnostic.code == WidgetCompileDiagnosticCode::ListEntryViewModelInvalid);
            CHECK(diagnostic.widget == ViewModelStableId(bench, made.list));
            CHECK(diagnostic.entryCode == WidgetCompileDiagnosticCode::None);
        }
    }
}

} // namespace rocks::ui
