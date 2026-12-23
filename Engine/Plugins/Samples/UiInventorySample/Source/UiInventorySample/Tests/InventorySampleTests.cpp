#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiInventorySample/InventoryEntryWidget.generated.h>
#include <UiInventorySample/InventoryItemViewModel.generated.h>
#include <UiInventorySample/InventorySampleNames.h>
#include <UiInventorySample/InventoryViewModel.generated.h>
#include <UiInventorySample/UiInventorySample.module.generated.h>
#include <UiWidget/Core/Widget.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>

// inventory 견본 플러그인 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.5절 6항 b — UH3e2): Populate의 이름·수량·색과 `items` 통지, 사용 규칙(하나 줄임·0이면
// 그대로), 음수 수량 거절, 엔트리 선택 테두리. 에셋 명령이 이 플러그인 모듈을 시작하는 길은
// AssetPluginModules_StartsEnabledPlugin(AssetCommandlets 시험), 화면 동작(사용·보기 전환)은 견본
// 에셋을 쓰는 UiInventorySampleTools 시험이 본다.
using namespace rocks;
namespace inventory_sample_tests_file {

using namespace rocks::inventory_sample;

namespace {

// 시험 Registry의 이름 공간 id다.
constexpr uint32 InventoryTestNamespace = 0x494E5654;
// Populate 시험의 항목 수다(색 다섯 종류와 수량 아홉 주기를 모두 지난다).
constexpr uint32 InventoryTestCount = 12;

struct InventoryBench {
    explicit InventoryBench(Allocator& allocator) noexcept
        : types(allocator), modules(types, allocator),
          objects(allocator, types, {InventoryTestNamespace, 1}), keep(allocator),
          access(objects.OwnerAccess()), scope(access) {
    }

    bool Register() noexcept {
        return static_cast<bool>(generated::UiInventorySample::RegisterModuleTypes(modules));
    }

    // type의 새 객체다(keep이 쥔다).
    ObjectHandle Make(TypeId type) noexcept {
        auto made = objects.NewObject<Object>(access, type);
        if (!made) {
            return {};
        }

        const ObjectHandle handle = made.Value().Handle();
        return keep.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
    }

    // type의 도구 이름 name 필드 id다(없으면 빈 값).
    Guid Field(TypeId type, StringView name) noexcept {
        auto lease = types.Acquire(type);
        if (!lease) {
            return {};
        }

        for (const auto& field : lease.Value().Schema().fields) {
            const Span<const char> tool = EffectiveToolName(field);
            if (StringView(tool.Data(), tool.Size()) == name) {
                return field.id;
            }
        }

        return {};
    }

    TypeRegistry types;
    ModuleRegistration modules;
    ObjectRegistry objects;
    Array<RootRef<Object>> keep;
    ObjectAccessContext access;
    ObjectAccessScope scope;
};

// 항목 index의 수량이다(읽지 못하면 -1).
int32 InventoryQuantityAt(InventoryBench& bench, ObjectHandle inventory, usize index) noexcept {
    auto model = bench.objects.Resolve<InventoryViewModel>(bench.access, inventory);
    if (!model || index >= model.Value().Get().Value()->Items().Size()) {
        return -1;
    }

    const ObjectHandle item = model.Value().Get().Value()->Items()[index];
    auto value = bench.objects.Resolve<InventoryItemViewModel>(bench.access, item);
    return value ? value.Value().Get().Value()->Quantity() : -1;
}

// 엔트리 위젯을 만들고 Initialize한 뒤, withBorder면 트리 root에 선택 테두리를 세운다.
ObjectHandle InventoryMakeEntry(InventoryBench& bench, bool withBorder) noexcept {
    const ObjectHandle entry = bench.Make(GeneratedType<InventoryEntryWidget>::Id());
    auto widget = bench.objects.ResolveForWrite<InventoryEntryWidget>(bench.access, entry);
    if (!widget || !widget.Value().Get().Value()->Initialize(bench.objects)) {
        return {};
    }

    if (!withBorder) {
        return entry;
    }

    auto tree = bench.objects.ResolveForWrite<ui::WidgetTree>(bench.access,
                                                              widget.Value().Get().Value()->Tree());
    if (!tree) {
        return {};
    }

    auto made = tree.Value().Get().Value()->ConstructWidget(
        bench.objects, GeneratedType<ui::BorderWidget>::Id(), InventoryEntrySelectionName);
    if (!made || !tree.Value().Get().Value()->SetRoot(bench.objects, made.Value().Handle())) {
        return {};
    }

    return entry;
}

// 엔트리의 선택 테두리 tint다(없으면 기본 값).
LinearColor InventoryEntryTint(InventoryBench& bench, ObjectHandle entry) noexcept {
    auto widget = bench.objects.Resolve<InventoryEntryWidget>(bench.access, entry);
    if (!widget) {
        return {};
    }

    auto tree =
        bench.objects.Resolve<ui::WidgetTree>(bench.access, widget.Value().Get().Value()->Tree());
    if (!tree) {
        return {};
    }

    auto found = tree.Value().Get().Value()->FindWidget(bench.objects, InventoryEntrySelectionName);
    if (!found) {
        return {};
    }

    auto border = bench.objects.Resolve<ui::BorderWidget>(bench.access, found.Value());
    return border ? border.Value().Get().Value()->Tint() : LinearColor{};
}

} // namespace

TEST(UiInventorySample_PopulateFillsItems) {
    SystemAllocator allocator;
    InventoryBench bench(allocator);
    REQUIRE(bench.Register());
    const ObjectHandle inventory = bench.Make(GeneratedType<InventoryViewModel>::Id());
    REQUIRE(inventory != ObjectHandle{});

    // `items` 통지를 센다(목록 결합이 다시 도는 신호).
    int32 notified = 0;
    const Guid itemsField = bench.Field(GeneratedType<InventoryViewModel>::Id(), "items");
    REQUIRE(itemsField != Guid{});
    auto subscribed = bench.objects.TrySubscribe(
        bench.access, inventory, NotifyTarget{itemsField},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept { ++notified; }));
    REQUIRE(subscribed);

    REQUIRE(
        InventoryViewModel::Populate(bench.objects, bench.access, inventory, InventoryTestCount));
    CHECK(notified == 1);

    auto model = bench.objects.Resolve<InventoryViewModel>(bench.access, inventory);
    REQUIRE(model);
    REQUIRE(model.Value().Get().Value()->Items().Size() == InventoryTestCount);
    for (uint32 index = 0; index < InventoryTestCount; ++index) {
        const ObjectHandle handle = model.Value().Get().Value()->Items()[index];
        auto item = bench.objects.Resolve<InventoryItemViewModel>(bench.access, handle);
        REQUIRE(item);
        const InventoryItemViewModel& value = *item.Value().Get().Value();
        char expected[32] = {};
        FixedStringBuilder name{Span<char>(expected)};
        REQUIRE(name.TryAppendFormat("Item {}", index));
        CHECK(value.Name().IsIdentical(Text::FromValue(name.View())));
        CHECK(value.Quantity() ==
              static_cast<int32>(index % InventoryViewModel::QuantityCycle) + 1);
        CHECK(value.IconColor() == InventoryViewModel::IconColor(index));
    }

    // 색은 다섯 종류를 돌린다(이웃은 다르고 다섯 칸 뒤는 같다).
    CHECK(InventoryViewModel::IconColor(0) != InventoryViewModel::IconColor(1));
    CHECK(InventoryViewModel::IconColor(0) ==
          InventoryViewModel::IconColor(InventoryViewModel::IconColorCount));

    // 다시 채우면 배열이 통째로 바뀌고 한 번 더 알린다.
    REQUIRE(InventoryViewModel::Populate(bench.objects, bench.access, inventory, 3));
    CHECK(notified == 2);
    auto refilled = bench.objects.Resolve<InventoryViewModel>(bench.access, inventory);
    REQUIRE(refilled);
    CHECK(refilled.Value().Get().Value()->Items().Size() == 3);

    // 다른 타입의 객체는 채우지 않는다.
    const ObjectHandle stranger = bench.Make(GeneratedType<InventoryItemViewModel>::Id());
    CHECK(!InventoryViewModel::Populate(bench.objects, bench.access, stranger, 1));
}

TEST(UiInventorySample_UseRules) {
    SystemAllocator allocator;
    InventoryBench bench(allocator);
    REQUIRE(bench.Register());
    const ObjectHandle inventory = bench.Make(GeneratedType<InventoryViewModel>::Id());
    REQUIRE(InventoryViewModel::Populate(bench.objects, bench.access, inventory, 6));
    // 항목 5는 수량 6이다(Sandbox self-test가 기대하는 값 — UH3e4).
    CHECK(InventoryQuantityAt(bench, inventory, 5) == 6);

    ObjectHandle item{};
    {
        auto model = bench.objects.Resolve<InventoryViewModel>(bench.access, inventory);
        REQUIRE(model);
        item = model.Value().Get().Value()->Items()[5];
    }

    int32 notified = 0;
    const Guid quantityField = bench.Field(GeneratedType<InventoryItemViewModel>::Id(), "quantity");
    REQUIRE(quantityField != Guid{});
    auto subscribed = bench.objects.TrySubscribe(
        bench.access, item, NotifyTarget{quantityField},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept { ++notified; }));
    REQUIRE(subscribed);

    auto value = bench.objects.ResolveForWrite<InventoryItemViewModel>(bench.access, item);
    REQUIRE(value);
    InventoryItemViewModel& model = *value.Value().Get().Value();
    auto used = model.Use();
    REQUIRE(used);
    CHECK(used.Value());
    CHECK(model.Quantity() == 5);
    CHECK(notified == 1);

    // 0까지 쓰고 나면 그대로 두고 거짓이다(통지 없음).
    REQUIRE(model.SetQuantity(1));
    CHECK(notified == 2);
    REQUIRE(model.Use());
    CHECK(model.Quantity() == 0);
    CHECK(notified == 3);
    auto empty = model.Use();
    REQUIRE(empty);
    CHECK(!empty.Value());
    CHECK(model.Quantity() == 0);
    CHECK(notified == 3);

    // 음수 수량은 거절하고 값은 그대로다. 같은 값은 바뀌지 않음(false·통지 없음)이다.
    auto negative = model.SetQuantity(-1);
    REQUIRE(!negative);
    CHECK(negative.Error() == ErrorCode::InvalidArgument);
    CHECK(model.Quantity() == 0);
    auto same = model.SetQuantity(0);
    REQUIRE(same);
    CHECK(!same.Value());
    CHECK(notified == 3);
}

TEST(UiInventorySample_EntryShowsSelection) {
    SystemAllocator allocator;
    InventoryBench bench(allocator);
    REQUIRE(static_cast<bool>(ui::RegisterWidgetTypes(bench.modules)));
    REQUIRE(bench.Register());
    const ObjectHandle entry = InventoryMakeEntry(bench, true);
    REQUIRE(entry != ObjectHandle{});
    const ObjectHandle item = bench.Make(GeneratedType<InventoryItemViewModel>::Id());

    {
        auto widget = bench.objects.ResolveForWrite<InventoryEntryWidget>(bench.access, entry);
        REQUIRE(widget);
        InventoryEntryWidget& value = *widget.Value().Get().Value();
        value.OnListItemObjectSet(item);
        CHECK(value.Item() == item);
        CHECK(!value.ShowsSelection());
    }

    // 항목을 받기만 해도 고르지 않은 모양이다(에셋에 저장된 tint가 무엇이든).
    CHECK(InventoryEntryTint(bench, entry) == InventoryEntryNormalTint);

    {
        auto widget = bench.objects.ResolveForWrite<InventoryEntryWidget>(bench.access, entry);
        REQUIRE(widget);
        InventoryEntryWidget& value = *widget.Value().Get().Value();
        value.OnItemSelectionChanged(true);
        CHECK(value.ShowsSelection());
    }

    CHECK(InventoryEntryTint(bench, entry) == InventoryEntrySelectedTint);

    {
        auto widget = bench.objects.ResolveForWrite<InventoryEntryWidget>(bench.access, entry);
        REQUIRE(widget);
        widget.Value().Get().Value()->OnItemSelectionChanged(false);
    }

    CHECK(InventoryEntryTint(bench, entry) == InventoryEntryNormalTint);

    // 반납하면 항목을 놓고 고르지 않은 모양으로 돌아간다.
    {
        auto widget = bench.objects.ResolveForWrite<InventoryEntryWidget>(bench.access, entry);
        REQUIRE(widget);
        InventoryEntryWidget& value = *widget.Value().Get().Value();
        value.OnItemSelectionChanged(true);
        value.OnEntryReleased();
        CHECK(value.Item() == ObjectHandle{});
        CHECK(!value.ShowsSelection());
    }

    CHECK(InventoryEntryTint(bench, entry) == InventoryEntryNormalTint);

    // 테두리가 없는 엔트리는 선택 기록만 바꾼다(Error 로그 — 엔트리마다 한 번).
    const ObjectHandle bare = InventoryMakeEntry(bench, false);
    REQUIRE(bare != ObjectHandle{});
    auto widget = bench.objects.ResolveForWrite<InventoryEntryWidget>(bench.access, bare);
    REQUIRE(widget);
    widget.Value().Get().Value()->OnItemSelectionChanged(true);
    widget.Value().Get().Value()->OnItemSelectionChanged(false);
    CHECK(!widget.Value().Get().Value()->ShowsSelection());
}

} // namespace inventory_sample_tests_file
