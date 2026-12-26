// 새 edit layer의 자리를 고르는 창(Docs/Design/Terrain 8.11.4절).
#include "TerrainEditLayerPlaceDialog.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditLayerPlaceList.h"

#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/CustomDialogButton.h>
#include <ToolElements/Dialogs/CustomDialogButtonRole.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr TextLiteral PlaceTitle =
    Loc("TerrainEditor.EditLayers.Place.Title", "Insert New Terrain Edit Layer");
constexpr TextLiteral PlaceHelpText =
    Loc("TerrainEditor.EditLayers.Place.Help",
        "Drag/drop the \"{Layer}\" layer in the list to choose where in the edit layer stack it "
        "should be inserted.");
constexpr TextLiteral PlaceCompleteText =
    Loc("TerrainEditor.EditLayers.Place.Complete", "Complete");

constexpr float PlaceWidth = 350.0f;
constexpr float PlaceListHeight = 125.0f;
constexpr float PlaceLineGap = 14.0f;
constexpr float PlaceListCorner = 4.0f;
constexpr Vec4 PlaceListPadding{2.0f, 2.0f, 2.0f, 2.0f};
constexpr Vec4 PlaceContentPadding{10.0f, 10.0f, 10.0f, 10.0f};

} // namespace

TerrainEditLayerPlaceDialog::TerrainEditLayerPlaceDialog(Allocator& allocator,
                                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), shaper_(Move(shaper)) {
}

TerrainEditLayerPlaceDialog::~TerrainEditLayerPlaceDialog() = default;

Result<void> TerrainEditLayerPlaceDialog::Open(const ui::Element& from,
                                               Span<const TerrainEditLayerEntry> layers,
                                               const Guid& layer,
                                               PlacedCallback&& placed) noexcept {
    if (dialog_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto content = MakeContent(layers, layer);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    ui::CustomDialogButton buttons[] = {{.text = Text(PlaceCompleteText),
                                         .role = ui::CustomDialogButtonRole::Confirm,
                                         .primary = true}};
    // 목록이 스스로 스크롤한다.
    auto made = dialog.Value()->Initialize({.title = Text(PlaceTitle),
                                            .content = content.Value(),
                                            .buttons = buttons,
                                            .contentAreaPadding = PlaceContentPadding,
                                            .useScrollBox = false});
    if (!made) {
        return made;
    }

    dialog_ = dialog.Value();
    placed_ = Move(placed);
    // 닫는 단추와 Esc도 Complete와 같다.
    const auto closed = [self = SharedFromThis()](int32) noexcept { self->Closed(); };
    auto shown = dialog_->Show(from, ui::CustomDialog::ClosedCallback::CreateLambda(closed));
    if (!shown) {
        placed_ = {};
    }

    return shown;
}

Result<SharedPtr<ui::Element>>
TerrainEditLayerPlaceDialog::MakeContent(Span<const TerrainEditLayerEntry> layers,
                                         const Guid& layer) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto lines = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto list = SharedPtr<TerrainEditLayerPlaceList>::TryMake(allocator_, allocator_);
    if (!lines || !list) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    list_ = list.Value();
    if (auto made = list_->Initialize(layers, layer, shaper_, ui::NormalFontSize); !made) {
        return Made::Failure(made.Error());
    }

    auto help = ui::MakePlainLabel(
        allocator_, shaper_, PlaceHelpText.Format({{"Layer", list_->NameAt(list_->PlacedIndex())}}),
        ui::NormalFontSize);
    auto box = help ? MakeListBox() : Made::Failure(help.Error());
    if (!box) {
        return box;
    }

    auto made = help.Value()->SetWrapping(PlaceWidth, text::TextAlignment::Left);
    if (made) {
        made = lines.Value()->SetSpacing(PlaceLineGap);
    }

    if (made) {
        made = lines.Value()->TryAddSlot(help.Value(), ui::Auto);
    }

    if (made) {
        made = lines.Value()->TryAddSlot(box.Value(), {.alignment = ui::StackAlignment::Center});
    }

    return made ? Made::Success(lines.Value()) : Made::Failure(made.Error());
}

Result<SharedPtr<ui::Element>> TerrainEditLayerPlaceDialog::MakeListBox() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto back = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto limit = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto scroll = SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_);
    if (!back || !limit || !scroll) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    auto made = scroll.Value()->TryAddChild(list_);
    if (made) {
        made = limit.Value()->SetSizeRange({}, {NumericLimits<float>::Max(), PlaceListHeight});
    }

    if (made) {
        made = limit.Value()->TryAddChild(scroll.Value());
    }

    if (made) {
        made = back.Value()->SetStyleBrush(
            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Recessed, PlaceListCorner));
    }

    if (made) {
        made = back.Value()->SetPadding(PlaceListPadding);
    }

    if (made) {
        made = back.Value()->TryAddChild(limit.Value());
    }

    return made ? Made::Success(back.Value()) : Made::Failure(made.Error());
}

void TerrainEditLayerPlaceDialog::Closed() noexcept {
    // 부르는 동안 이 객체가 다시 쓰이지 않게 먼저 옮긴다.
    const PlacedCallback placed = Move(placed_);
    placed.ExecuteIfBound(list_->Target());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
