#include "FoliagePalettePane.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Mode/FoliageEditorMode.h"
#include "FoliagePaletteBar.h"
#include "FoliagePaletteCommands.h"
#include "FoliagePaletteViews.h"
#include "FoliagePanelLink.h"
#include "FoliageTypeAdder.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/ShellAssetEvents.h>
#include <Foliage/FoliageAllocator.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/CenteredHint.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr TextLiteral EmptyText = Loc("Foliage.Palette.Empty", "+ Drop Foliage Here");
constexpr TextLiteral NoMatchText =
    Loc("Foliage.Palette.NoMatch", "No foliage type matches the search.");
constexpr TextLiteral DropText = Loc("Foliage.Palette.Drop", "+ Foliage Type");
constexpr TextLiteral TotalText =
    Loc("Foliage.Palette.Total", "{Types, plural, one {# foliage type} other {# foliage types}}, "
                                 "{Placed, plural, one {# instance} other {# instances}}");
constexpr TextLiteral UpdateActorsText =
    Loc("Foliage.Palette.UpdateActors", "Update Foliage Actors");
constexpr TextLiteral UpdateActorsToolTip =
    Loc("Foliage.Palette.UpdateActors.ToolTip",
        "Recreate all placed actors that no longer match their foliage type");

constexpr float PaneGap = 4.0f;
constexpr float DropCoverOpacity = 0.85f;
constexpr ui::StackSlot PaneRowSlot{
    .before = PaneGap, .after = PaneGap, .crossBefore = PaneGap, .crossAfter = PaneGap};

} // namespace

FoliagePalettePane::FoliagePalettePane(Allocator& allocator, const FoliagePaletteServices& services,
                                       SharedPtr<FoliagePanelLink> link) noexcept
    : ui::Element(allocator), allocator_(allocator), services_(services), link_(Move(link)) {
}

FoliagePalettePane::~FoliagePalettePane() noexcept {
    if (assetListener_ != 0) {
        services_.assetEvents->Unsubscribe(assetListener_);
    }

    if (adder_) {
        adder_->SetOwner(nullptr);
        adder_->SetOnAdded({});
    }

    if (updateActors_) {
        updateActors_->SetOnClicked({});
    }
}

// --- 만들기

Result<void> FoliagePalettePane::Initialize() noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto built = BuildWorkers();
    built = built ? BuildParts() : Move(built);
    built = built ? BuildFooter() : Move(built);
    built = built ? BuildStack() : Move(built);
    built = built ? BuildHints() : Move(built);
    if (built && services_.assetEvents != nullptr) {
        const auto listener = services_.assetEvents->Subscribe(
            editor::ShellAssetEvents::Listener::CreateLambda([this](uint64) noexcept {
                if (link_->mode != nullptr) {
                    link_->mode->RequestUpdate();
                }
            }));
        built = listener ? Result<void>::Success() : Result<void>::Failure(listener.Error());
        assetListener_ = listener ? listener.Value() : 0;
    }

    return built;
}

Result<void> FoliagePalettePane::BuildWorkers() noexcept {
    auto commands =
        SharedPtr<FoliagePaletteCommands>::TryMake(allocator_, allocator_, services_, link_);
    auto adder = SharedPtr<FoliageTypeAdder>::TryMake(allocator_, services_, link_);
    if (!commands || !adder) {
        return Result<void>::Failure(!commands ? commands.Error() : adder.Error());
    }

    commands_ = Move(commands.Value());
    adder_ = Move(adder.Value());
    adder_->SetOwner(this);
    adder_->SetOnAdded(Delegate<void(Span<const AssetId>)>::CreateLambda(
        [this](Span<const AssetId> types) noexcept { views_->ChooseTypes(types); }));
    return Result<void>::Success();
}

Result<void> FoliagePalettePane::BuildParts() noexcept {
    auto bar = SharedPtr<FoliagePaletteBar>::TryMake(
        allocator_, allocator_,
        FoliagePaletteBar::Args{.link = link_,
                                .adder = adder_,
                                .services = services_,
                                .onSearch = Delegate<void(StringView)>::CreateRaw(
                                    this, &FoliagePalettePane::HandleSearch)});
    auto views = SharedPtr<FoliagePaletteViews>::TryMake(
        allocator_, allocator_,
        FoliagePaletteViews::Args{.link = link_, .commands = commands_, .services = services_});
    if (!bar || !views) {
        return Result<void>::Failure(!bar ? bar.Error() : views.Error());
    }

    bar_ = Move(bar.Value());
    views_ = Move(views.Value());
    auto built = bar_->Initialize();
    return built ? views_->Initialize() : Move(built);
}

Result<void> FoliagePalettePane::BuildFooter() noexcept {
    auto total = ui::MakePlainLabel(allocator_, services_.shaper, ui::BlankIfEmpty(Text()),
                                    ui::NormalFontSize);
    auto update = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, services_.shaper);
    if (!total || !update) {
        return Result<void>::Failure(!total ? total.Error() : update.Error());
    }

    total_ = Move(total.Value());
    updateActors_ = Move(update.Value());
    total_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    auto built =
        updateActors_->Initialize({.text = Text(UpdateActorsText),
                                   .icon = ui::icons::Refresh,
                                   .onClicked = Delegate<void()>::CreateWeak(
                                       commands_, &FoliagePaletteCommands::UpdateStaleActors)});
    if (built) {
        built = ui::SetTextToolTip(*updateActors_, allocator_, services_.shaper,
                                   Text(UpdateActorsToolTip));
    }

    if (built) {
        built = ui::EnableEllipsis(*total_, allocator_, services_.shaper, ui::NormalFontSize);
    }

    return built;
}

Result<void> FoliagePalettePane::BuildStack() noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto footer = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!stack || !footer) {
        return Result<void>::Failure(!stack ? stack.Error() : footer.Error());
    }

    auto built = footer.Value()->TryAddSlot(
        total_, {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    if (built) {
        built = footer.Value()->TryAddSlot(updateActors_, {.before = PaneGap});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(bar_, PaneRowSlot);
    }

    if (built) {
        built = stack.Value()->TryAddSlot(views_, ui::Fill(1.0f));
    }

    if (built) {
        built = stack.Value()->TryAddSlot(footer.Value(), PaneRowSlot);
    }

    built = built ? TryAddChild(stack.Value()) : Move(built);
    if (built) {
        stack_ = Move(stack.Value());
    }

    return built;
}

Result<void> FoliagePalettePane::BuildHints() noexcept {
    const ui::ColorRef subdued{ui::ColorSource::SubduedForeground};
    auto empty = ui::MakeCenteredHint(allocator_, services_.shaper, Text(EmptyText), subdued);
    auto drop = ui::MakeCenteredHint(allocator_, services_.shaper, Text(DropText),
                                     ui::ColorRef::FromTheme(ui::ThemeSlot::White));
    auto cover = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!empty || !drop || !cover) {
        return Result<void>::Failure(!empty ? empty.Error() : !drop ? drop.Error() : cover.Error());
    }

    emptyHint_ = Move(empty.Value());
    dropHint_ = Move(drop.Value());
    dropCover_ = Move(cover.Value());
    ui::StyleBrush shade = ui::StyleBrush::Color(ui::ThemeSlot::Recessed);
    shade.opacity = DropCoverOpacity;
    auto built = dropCover_->SetStyleBrush(shade);
    for (const SharedPtr<ui::Element>& part :
         {SharedPtr<ui::Element>(emptyHint_), SharedPtr<ui::Element>(dropCover_),
          SharedPtr<ui::Element>(dropHint_)}) {
        part->SetVisibility(ui::Visibility::Collapsed);
        built = built ? TryAddChild(part) : Move(built);
    }

    return built;
}

// --- 맞추기

Result<void> FoliagePalettePane::Refresh() noexcept {
    if (!emptyHint_ || link_->mode == nullptr) {
        return Result<void>::Success();
    }

    if (link_->mode->TakeReflectRequest()) {
        ReflectSelection();
    }

    bar_->Refresh();
    auto shown = views_->Refresh();
    return shown ? RefreshFooter() : Move(shown);
}

Result<void> FoliagePalettePane::RefreshFooter() noexcept {
    const FoliagePaletteItems& items = views_->Items();
    auto shown =
        ui::BindPlainLabel(*total_, services_.shaper,
                           TotalText.Format({{"Types", static_cast<int64>(items.TypeCount())},
                                             {"Placed", static_cast<int64>(items.PlacedCount())}}),
                           ui::NormalFontSize);
    updateActors_->SetVisibility(items.StaleTypeCount() > 0 ? ui::Visibility::Visible
                                                            : ui::Visibility::Collapsed);
    updateActors_->SetEnabled(adder_->CanEdit());
    const bool isEmpty = items.Shown().IsEmpty();
    emptyHint_->SetVisibility(isEmpty ? ui::Visibility::HitTestInvisible
                                      : ui::Visibility::Collapsed);
    if (shown && isEmpty) {
        shown = ui::BindPlainLabel(*emptyHint_, services_.shaper,
                                   Text(items.TypeCount() == 0 ? EmptyText : NoMatchText),
                                   ui::NormalFontSize);
    }

    InvalidateLayout();
    return shown;
}

void FoliagePalettePane::HandleSearch(StringView text) noexcept {
    if (auto set = views_->SetSearch(text); !set) {
        Log::Warning(LogFoliageEditor, "The foliage palette could not be searched: {Error}",
                     ErrorCodeName(set.Error()));
        return;
    }

    if (link_->mode != nullptr) {
        link_->mode->RequestUpdate();
    }
}

void FoliagePalettePane::ReflectSelection() noexcept {
    Array<AssetId> types(FoliageAllocator());
    if (auto read = link_->mode->Session().Palette().AppendSelectedTypes(types); !read) {
        Log::Warning(LogFoliageEditor, "The selected foliage could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        return;
    }

    views_->ChooseTypes(static_cast<const Array<AssetId>&>(types).View());
}

// --- 끌어다 놓기

ui::DragOverReply FoliagePalettePane::OnDragOver(const ui::DragEvent& event) noexcept {
    auto* const drag = ui::DragOperationCast<editor::AssetDragOperation>(event.operation.Get());
    if (drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    const ui::DragOverReply verdict =
        adder_->CanAdd(drag->Items()) ? ui::DragOverReply::Accept : ui::DragOverReply::Reject;
    drag->SetVerdict(verdict);
    ShowDropHint(verdict);
    return verdict;
}

void FoliagePalettePane::OnDragLeave(const ui::DragEvent& event) noexcept {
    if (auto* const drag = ui::DragOperationCast<editor::AssetDragOperation>(event.operation.Get());
        drag != nullptr) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }

    ShowDropHint(ui::DragOverReply::Unhandled);
}

bool FoliagePalettePane::OnDrop(const ui::DragEvent& event) noexcept {
    ShowDropHint(ui::DragOverReply::Unhandled);
    auto* const drag = ui::DragOperationCast<editor::AssetDragOperation>(event.operation.Get());
    if (drag == nullptr || !adder_->CanAdd(drag->Items())) {
        return false;
    }

    Array<AssetId> assets(FoliageAllocator());
    for (const editor::AssetDragItem& item : drag->Items()) {
        // 폴더는 에셋 번호가 없다.
        if (item.asset.IsNull()) {
            continue;
        }

        if (auto kept = assets.TryPushBack(item.asset); !kept) {
            Log::Warning(LogFoliageEditor, "The dropped assets could not be added: {Error}",
                         ErrorCodeName(kept.Error()));
            return false;
        }
    }

    adder_->Add(static_cast<const Array<AssetId>&>(assets).View());
    return true;
}

void FoliagePalettePane::ShowDropHint(ui::DragOverReply verdict) noexcept {
    const ui::Visibility shown = verdict == ui::DragOverReply::Accept
                                     ? ui::Visibility::HitTestInvisible
                                     : ui::Visibility::Collapsed;
    if (dropCover_->GetVisibility() != shown) {
        dropCover_->SetVisibility(shown);
        dropHint_->SetVisibility(shown);
        InvalidateLayout();
    }

    (void)dropMark_.Set(*this, verdict);
}

void FoliagePalettePane::ApplyStyles(const ui::UiHostServices& host) noexcept {
    dropMark_.ApplyStyles(host);
}

Result<void> FoliagePalettePane::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    return dropMark_.Paint(list, layer, GetGeometry());
}

// --- 배치

Vec2 FoliagePalettePane::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    return stack_ ? stack_->SlotDesiredSize() : Vec2{};
}

Result<void> FoliagePalettePane::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!emptyHint_) {
        return Result<void>::Success();
    }

    const ui::Geometry area = geometry.MakeChild(geometry.size, {}, {}, {});
    auto placed = stack_->ArrangeInSlot(area);
    if (placed && emptyHint_->GetVisibility() != ui::Visibility::Collapsed) {
        placed = ui::ArrangeCenteredHint(*emptyHint_, area);
    }

    if (placed && dropCover_->GetVisibility() != ui::Visibility::Collapsed) {
        placed = dropCover_->ArrangeIfNeeded(area);
        placed = placed ? ui::ArrangeCenteredHint(*dropHint_, area) : Move(placed);
    }

    return placed;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
