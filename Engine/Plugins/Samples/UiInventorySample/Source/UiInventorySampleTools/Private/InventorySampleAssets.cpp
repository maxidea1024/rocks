#include <UiInventorySampleTools/InventorySampleAssets.h>

#include <Object/ObjectRegistry.h>
#include <UiInventorySample/InventoryEntryWidget.generated.h>
#include <UiInventorySample/InventoryItemViewModel.generated.h>
#include <UiInventorySample/InventorySampleNames.h>
#include <UiInventorySample/InventoryScreen.generated.h>
#include <UiInventorySample/InventoryViewModel.generated.h>
#include <UiSampleContent/WidgetAssetBuilder.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Layout/HorizontalBoxWidget.generated.h>
#include <UiWidget/Layout/VerticalBoxWidget.generated.h>
#include <UiWidget/Layout/WidgetSwitcherWidget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Lists/TileViewWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWidget/ViewModel/ViewModelConversions.generated.h>

namespace rocks::inventory_sample {

namespace {

using commandlet_host::FieldIdOf;
using commandlet_host::FunctionIdOf;
using commandlet_host::MakeAssetText;
using commandlet_host::WidgetAssetBuilder;

// 에셋 문구의 Text id 앞 절반이다(뒤 절반이 번호).
constexpr uint64 InventoryTextIdHigh = 0x494e565454455854ull;
constexpr Guid InventoryUseTextId{InventoryTextIdHigh, 1};
constexpr Guid InventoryViewTextId{InventoryTextIdHigh, 2};
constexpr Guid InventoryTitleTextId{InventoryTextIdHigh, 3};
constexpr StringView InventoryTitle = "Inventory";

// ViewModel 정의와 결합의 id 앞 절반이다(뒤 절반이 번호 — 다시 써도 같다).
constexpr uint64 InventoryBindingIdHigh = 0x494e564d4f44454cull;
constexpr Guid EntryItemDefinition{InventoryBindingIdHigh, 1};
constexpr Guid EntryIconBinding{InventoryBindingIdHigh, 2};
constexpr Guid EntryNameBinding{InventoryBindingIdHigh, 3};
constexpr Guid EntryQuantityBinding{InventoryBindingIdHigh, 4};
constexpr Guid ScreenInventoryDefinition{InventoryBindingIdHigh, 5};
constexpr Guid ScreenTilesBinding{InventoryBindingIdHigh, 6};
constexpr Guid ScreenRowsBinding{InventoryBindingIdHigh, 7};

// 화면 바탕 색과 여백(px), 제목 글자 크기와 제목 아래 사이다.
constexpr LinearColor InventoryBackdropTint{0.02f, 0.02f, 0.025f, 0.96f};
// 아래는 HUD 동작 표시줄(여백 32 + 단추 약 36)보다 넓혀 목록이 가려지지 않게 한다.
constexpr Vec4 InventoryBackdropPadding{64, 48, 64, 96};
constexpr float InventoryTitleFontSize = 28;
constexpr float InventoryTitleGap = 16;
// 항목 줄 높이와 타일 폭(px)이다(엔트리 하나를 두 보기가 함께 쓴다).
constexpr float InventoryRowHeight = 40;
constexpr float InventoryTileWidth = 220;
// 엔트리 안쪽 여백, 색 칸 한 변, 칸 사이(px)다.
constexpr Vec4 InventoryEntryPadding{10, 6, 10, 6};
constexpr float InventoryIconSize = 20;
constexpr float InventoryEntryGap = 10;

// 엔트리의 Widget 넷을 만들고 결합한다.
Result<void> BuildEntryTree(WidgetAssetBuilder& builder) noexcept {
    auto border = builder.Add<ui::BorderWidget>({}, InventoryEntrySelectionName);
    if (!border) {
        return Result<void>::Failure(border.Error());
    }

    if (auto styled = builder.Edit<ui::BorderWidget>(
            border.Value(),
            [](ui::BorderWidget& value) noexcept {
                auto tinted = value.SetTint(InventoryEntryNormalTint);
                return tinted ? value.SetPadding(InventoryEntryPadding) : Move(tinted);
            });
        !styled) {
        return styled;
    }

    auto row = builder.Add<ui::HorizontalBoxWidget>(border.Value(), "Row");
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    const ui::StackSlot iconSlot{.after = InventoryEntryGap,
                                 .alignment = ui::StackAlignment::Center};
    auto icon = builder.Add<ui::ImageWidget>(row.Value(), InventoryEntryIconName, &iconSlot);
    if (!icon) {
        return Result<void>::Failure(icon.Error());
    }

    if (auto sized = builder.Edit<ui::ImageWidget>(icon.Value(),
                                                   [](ui::ImageWidget& value) noexcept {
                                                       return value.SetImageSize(Vec2{
                                                           InventoryIconSize, InventoryIconSize});
                                                   });
        !sized) {
        return sized;
    }

    const ui::StackSlot nameSlot{.rule = ui::StackSizeRule::Fill,
                                 .alignment = ui::StackAlignment::Center};
    auto name = builder.Add<ui::TextLabelWidget>(row.Value(), InventoryEntryNameName, &nameSlot);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (auto clipped = builder.Edit<ui::TextLabelWidget>(
            name.Value(),
            [](ui::TextLabelWidget& value) noexcept { return value.SetEllipsis(true); });
        !clipped) {
        return clipped;
    }

    const ui::StackSlot quantitySlot{.before = InventoryEntryGap,
                                     .alignment = ui::StackAlignment::Center};
    auto quantity =
        builder.Add<ui::TextLabelWidget>(row.Value(), InventoryEntryQuantityName, &quantitySlot);
    if (!quantity) {
        return Result<void>::Failure(quantity.Error());
    }

    if (auto defined = builder.Define(EntryItemDefinition, InventoryItemViewModelName,
                                      GeneratedType<InventoryItemViewModel>::Id());
        !defined) {
        return defined;
    }

    if (auto bound = builder.Bind(EntryIconBinding, EntryItemDefinition,
                                  FieldIdOf<InventoryItemViewModel>("iconColor"), icon.Value(),
                                  FieldIdOf<ui::ImageWidget>("tint"));
        !bound) {
        return bound;
    }

    const Guid text = FieldIdOf<ui::TextLabelWidget>("text");
    if (auto bound = builder.Bind(EntryNameBinding, EntryItemDefinition,
                                  FieldIdOf<InventoryItemViewModel>("name"), name.Value(), text);
        !bound) {
        return bound;
    }

    return builder.Bind(EntryQuantityBinding, EntryItemDefinition,
                        FieldIdOf<InventoryItemViewModel>("quantity"), quantity.Value(), text,
                        FunctionIdOf<ui::ViewModelConversions>("IntToText"));
}

// 목록 하나(T)를 Views에 더하고 엔트리·줄 높이·항목 결합을 준다.
template <class T>
Result<ObjectHandle> AddList(WidgetAssetBuilder& builder, ObjectHandle views, StringView name,
                             Guid binding) noexcept {
    auto list = builder.Add<T>(views, name);
    if (!list) {
        return list;
    }

    auto configured = builder.Edit<ui::ListViewWidget>(
        list.Value(), [](ui::ListViewWidget& value) noexcept -> Result<void> {
            if (auto entry = value.SetEntryWidgetAsset(InventoryEntryAssetId); !entry) {
                return entry;
            }

            if (auto model = value.SetEntryViewModel(InventoryItemViewModelName); !model) {
                return model;
            }

            return value.SetRowHeight(InventoryRowHeight);
        });
    if (!configured) {
        return Result<ObjectHandle>::Failure(configured.Error());
    }

    // `items`는 ListViewWidget이 선언한 필드다(TileViewWidget도 물려받는다).
    auto bound =
        builder.Bind(binding, ScreenInventoryDefinition, FieldIdOf<InventoryViewModel>("items"),
                     list.Value(), FieldIdOf<ui::ListViewWidget>("items"));
    return bound ? Move(list) : Result<ObjectHandle>::Failure(bound.Error());
}

// 화면 바탕·제목·두 보기를 만들고 결합한다.
Result<void> BuildScreenTree(WidgetAssetBuilder& builder) noexcept {
    auto backdrop = builder.Add<ui::BorderWidget>({}, "Backdrop");
    if (!backdrop) {
        return Result<void>::Failure(backdrop.Error());
    }

    if (auto styled = builder.Edit<ui::BorderWidget>(
            backdrop.Value(),
            [](ui::BorderWidget& value) noexcept {
                auto tinted = value.SetTint(InventoryBackdropTint);
                return tinted ? value.SetPadding(InventoryBackdropPadding) : Move(tinted);
            });
        !styled) {
        return styled;
    }

    auto content = builder.Add<ui::VerticalBoxWidget>(backdrop.Value(), "Content");
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    const ui::StackSlot titleSlot{.after = InventoryTitleGap};
    auto title = builder.Add<ui::TextLabelWidget>(content.Value(), "Title", &titleSlot);
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    auto titleText = MakeAssetText(InventoryTitleTextId, InventoryTitle);
    if (!titleText) {
        return Result<void>::Failure(titleText.Error());
    }

    if (auto named = builder.Edit<ui::TextLabelWidget>(
            title.Value(),
            [&](ui::TextLabelWidget& value) noexcept {
                auto sized = value.SetFontSize(InventoryTitleFontSize);
                return sized ? value.SetText(titleText.Value()) : Move(sized);
            });
        !named) {
        return named;
    }

    const ui::StackSlot viewsSlot{.rule = ui::StackSizeRule::Fill};
    auto views =
        builder.Add<ui::WidgetSwitcherWidget>(content.Value(), InventoryViewsName, &viewsSlot);
    if (!views) {
        return Result<void>::Failure(views.Error());
    }

    if (auto defined = builder.Define(ScreenInventoryDefinition, InventoryViewModelName,
                                      GeneratedType<InventoryViewModel>::Id());
        !defined) {
        return defined;
    }

    // 만드는 순서가 보기 번호다(InventoryTilesIndex, InventoryRowsIndex).
    auto tiles =
        AddList<ui::TileViewWidget>(builder, views.Value(), InventoryTilesName, ScreenTilesBinding);
    if (!tiles) {
        return Result<void>::Failure(tiles.Error());
    }

    if (auto sized =
            builder.Edit<ui::TileViewWidget>(tiles.Value(),
                                             [](ui::TileViewWidget& value) noexcept {
                                                 return value.SetTileWidth(InventoryTileWidth);
                                             });
        !sized) {
        return sized;
    }

    auto rows =
        AddList<ui::ListViewWidget>(builder, views.Value(), InventoryRowsName, ScreenRowsBinding);
    if (!rows) {
        return Result<void>::Failure(rows.Error());
    }

    return builder.Edit<ui::WidgetSwitcherWidget>(
        views.Value(), [](ui::WidgetSwitcherWidget& value) noexcept {
            return value.SetActiveIndex(InventoryRowsIndex);
        });
}

} // namespace

Result<void> BuildInventoryUseAction(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    return commandlet_host::BuildButtonAction(objects, asset, InventoryUseTextId,
                                              InventoryUseDisplayName);
}

Result<void> BuildInventoryViewAction(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    return commandlet_host::BuildButtonAction(objects, asset, InventoryViewTextId,
                                              InventoryViewDisplayName);
}

Result<void> BuildInventoryInputContext(ObjectRegistry& objects, ObjectHandle context,
                                        ObjectHandle use, ObjectHandle view) noexcept {
    auto bound = commandlet_host::BindActionKeys(objects, context, use, InventoryUseActionId,
                                                 InventoryUseKeys);
    return bound ? commandlet_host::BindActionKeys(objects, context, view, InventoryViewActionId,
                                                   InventoryViewKeys)
                 : Move(bound);
}

Result<void> BuildInventoryEntry(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    ObjectAccessScope scope(objects.OwnerAccess());
    WidgetAssetBuilder builder(objects);
    auto opened = builder.Open(asset, ClassRef<ui::UserWidget>::Of<InventoryEntryWidget>());
    return opened ? BuildEntryTree(builder) : Move(opened);
}

Result<void> BuildInventoryScreen(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    ObjectAccessScope scope(objects.OwnerAccess());
    WidgetAssetBuilder builder(objects);
    auto opened = builder.Open(asset, ClassRef<ui::UserWidget>::Of<InventoryScreen>());
    return opened ? BuildScreenTree(builder) : Move(opened);
}

} // namespace rocks::inventory_sample
