#include "FoliageTypesArea.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Details/FoliageTypeEditing.h"
#include "../Mode/FoliageEditorMode.h"
#include "../Tools/FoliagePaletteLook.h"
#include "FoliageDetailsPane.h"
#include "FoliagePaletteCommands.h"
#include "FoliagePaletteItems.h"
#include "FoliagePalettePane.h"
#include "FoliagePaletteText.h"
#include "FoliagePaletteViews.h"
#include "FoliagePanelLink.h"

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr usize PaletteSlot = 0;
constexpr usize DetailsSlot = 1;
constexpr float PaletteMinSize = 160.0f;
constexpr float DetailsMinSize = 100.0f;

constexpr TextLiteral DetailsTitleText = Loc("Foliage.Details.Title", "Details");
constexpr TextLiteral DetailsOneText = Loc("Foliage.Details.TitleOne", "Details: {Name}");
constexpr TextLiteral DetailsManyText =
    Loc("Foliage.Details.TitleMany", "Details: {Count} foliage types selected");

} // namespace

FoliageTypesArea::FoliageTypesArea(Allocator& allocator, const FoliagePaletteServices& services,
                                   const FoliageDetailsServices& details,
                                   SharedPtr<FoliagePanelLink> link) noexcept
    : ui::Element(allocator), allocator_(allocator), services_(services), detailsServices_(details),
      link_(Move(link)) {
}

FoliageTypesArea::~FoliageTypesArea() noexcept = default;

// --- 만들기

Result<void> FoliageTypesArea::Initialize() noexcept {
    if (palette_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto palette = SharedPtr<FoliagePalettePane>::TryMake(allocator_, allocator_, services_, link_);
    if (!palette) {
        return Result<void>::Failure(palette.Error());
    }

    palette_ = Move(palette.Value());
    auto built = palette_->Initialize();
    if (built && detailsServices_.editors != nullptr) {
        built = BuildDetails(detailsServices_);
    }

    return built ? BuildSplit() : Move(built);
}

Result<void> FoliageTypesArea::BuildDetails(const FoliageDetailsServices& details) noexcept {
    auto pane = SharedPtr<FoliageDetailsPane>::TryMake(allocator_, allocator_, services_, details);
    if (!pane) {
        return Result<void>::Failure(pane.Error());
    }

    details_ = Move(pane.Value());
    auto built = details_->Initialize();
    if (!built) {
        return built;
    }

    // 고른 것이 바뀌면 세부 정보가 다음 프레임에 따른다.
    palette_->Views().SetOnChosenChanged(Delegate<void()>::CreateLambda([this]() noexcept {
        if (link_->mode != nullptr) {
            link_->mode->RequestUpdate();
        }
    }));
    return BuildHeader();
}

Result<void> FoliageTypesArea::BuildHeader() noexcept {
    auto title =
        ui::MakePlainLabel(allocator_, services_.shaper, Text(DetailsTitleText), ui::SmallFontSize);
    auto header = SharedPtr<ui::ExpandableArea>::TryMake(allocator_, allocator_, services_.shaper);
    if (!title || !header) {
        return Result<void>::Failure(!title ? title.Error() : header.Error());
    }

    title_ = Move(title.Value());
    header_ = Move(header.Value());
    auto built = ui::EnableEllipsis(*title_, allocator_, services_.shaper, ui::SmallFontSize);
    // 본문은 나눈 칸의 아래쪽에 있다. 여기에는 머리만 둔다.
    ui::ExpandableAreaStyle style = header_->GetStyle();
    style.bodyPadding = {};
    style.rolloutSeconds = 0.0;
    built = built ? header_->SetStyle(style) : Move(built);
    built = built ? header_->Initialize({.header = title_, .animate = false}) : Move(built);
    header_->SetOnExpansionChanged(
        ui::ExpandableArea::ExpansionHandler::CreateRaw(this, &FoliageTypesArea::HandleExpansion));
    return built;
}

Result<void> FoliageTypesArea::BuildSplit() noexcept {
    auto split = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto upper = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!split || !upper) {
        return Result<void>::Failure(!split ? split.Error() : upper.Error());
    }

    split.Value()->SetOrientation(ui::StackDirection::Vertical);
    auto built = upper.Value()->TryAddSlot(palette_, ui::Fill(1.0f));
    if (built && header_) {
        built = upper.Value()->TryAddSlot(header_, {});
    }

    if (built) {
        built = split.Value()->AddSlot(upper.Value(), {.minSize = PaletteMinSize});
    }

    if (built && details_) {
        built = split.Value()->AddSlot(details_, {.minSize = DetailsMinSize});
        split.Value()->SetOnFinishedResizing(
            Delegate<void()>::CreateRaw(this, &FoliageTypesArea::HandleResized));
    }

    built = built ? TryAddChild(split.Value()) : Move(built);
    if (built) {
        split_ = Move(split.Value());
    }

    return built;
}

void FoliageTypesArea::Release() noexcept {
    if (details_) {
        details_->Release();
    }
}

// --- 맞추기

Result<void> FoliageTypesArea::Refresh() noexcept {
    if (!split_ || link_->mode == nullptr) {
        return Result<void>::Success();
    }

    auto shown = palette_->Refresh();
    if (!shown || !details_) {
        return shown;
    }

    shown = details_->Refresh(palette_->Commands().Chosen(),
                              link_->mode->Session().Tool() == FoliageToolKind::Reapply);
    shown = shown ? RefreshTitle() : Move(shown);
    return shown ? RefreshSplit() : Move(shown);
}

Result<void> FoliageTypesArea::RefreshTitle() noexcept {
    // 열지 못한 타입은 세부 정보에 없으므로 세지 않는다.
    const FoliageTypeEditing& editing = details_->Editing();
    const Span<const FoliageTypeEditing::Entry> shown =
        editing.IsStarted() ? editing.Entries() : Span<const FoliageTypeEditing::Entry>();
    const FoliagePaletteItem* const only =
        shown.Size() == 1 ? palette_->Views().Items().Find(shown[0].type) : nullptr;
    const Text title = only != nullptr ? DetailsOneText.Format({{"Name", FoliageItemName(*only)}})
                       : shown.Size() > 1
                           ? DetailsManyText.Format({{"Count", static_cast<int64>(shown.Size())}})
                           : Text(DetailsTitleText);
    return ui::BindPlainLabel(*title_, services_.shaper, title, ui::SmallFontSize);
}

Result<void> FoliageTypesArea::RefreshSplit() noexcept {
    const FoliagePaletteLook& look = link_->mode->PaletteLook();
    details_->SetVisibility(look.showsDetails ? ui::Visibility::Visible
                                              : ui::Visibility::Collapsed);
    header_->SetExpanded(look.showsDetails, false);
    if (split_->IsResizing() || shownShare_ == look.detailsShare) {
        return Result<void>::Success();
    }

    shownShare_ = look.detailsShare;
    auto set = split_->SetSlotValue(PaletteSlot, 1.0f - look.detailsShare);
    return set ? split_->SetSlotValue(DetailsSlot, look.detailsShare) : Move(set);
}

void FoliageTypesArea::HandleExpansion(bool isExpanded) noexcept {
    if (link_->mode != nullptr) {
        FoliagePaletteLook look = link_->mode->PaletteLook();
        look.showsDetails = isExpanded;
        link_->mode->SetPaletteLook(look);
    }
}

void FoliageTypesArea::HandleResized() noexcept {
    // 길이는 다음 배치에서야 바뀐다. 끈 값은 이미 칸에 있다.
    const float whole = split_->SlotValue(PaletteSlot) + split_->SlotValue(DetailsSlot);
    if (link_->mode == nullptr || whole <= 0.0f) {
        return;
    }

    FoliagePaletteLook look = link_->mode->PaletteLook();
    look.detailsShare = split_->SlotValue(DetailsSlot) / whole;
    link_->mode->SetPaletteLook(look);
}

// --- 배치

Vec2 FoliageTypesArea::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    return split_ ? split_->SlotDesiredSize() : Vec2{};
}

Result<void> FoliageTypesArea::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return split_ ? split_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
