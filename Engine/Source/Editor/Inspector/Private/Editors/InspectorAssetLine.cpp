#include "InspectorAssetLine.h"

#include "InspectorAssetCombo.h"
#include "InspectorAssetThumbnail.h"
#include "ValueEditorSupport.h"

#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::editor {

namespace {

// 끄는 에셋이 하나면 그 id다(아니면 null id). 폴더는 세지 않는다. 에셋이 여럿이거나 폴더뿐이면 칸은
// 모른 척한다(UE SAssetDropTarget::GetDroppedAssets — 여럿 받기가 꺼져 있으면 하나일 때만
// 알아본다).
AssetId SingleDraggedAsset(const AssetDragOperation& operation) noexcept {
    AssetId single{};
    for (const AssetDragItem& item : operation.Items()) {
        if (item.asset.IsNull()) {
            continue;
        }

        if (!single.IsNull()) {
            return AssetId{};
        }

        single = item.asset;
    }

    return single;
}

// UE 문구다(PropertyCustomizationHelpers.cpp "Use Selected Asset from the Content Browser"·"Browse
// to Asset in Content Browser" — Rocks 패널 이름 Asset Browser).
constexpr TextLiteral UseSelectedAssetToolTip =
    Loc("Inspector.Reference.UseSelectedAsset", "Use Selected Asset from the Asset Browser");
constexpr TextLiteral BrowseToAssetToolTip =
    Loc("Inspector.Reference.BrowseToAsset", "Browse to Asset in the Asset Browser");

// 썸네일의 위·아래 여백과 오른쪽 간격이다(UE SPropertyEditorAsset — 위 3, 그림자 자리 4를 고르게).
constexpr float ThumbnailMargin = 3.0f;
constexpr float ThumbnailGap = 8.0f;

} // namespace

InspectorAssetLine::InspectorAssetLine(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Horizontal) {
}

InspectorAssetLine::~InspectorAssetLine() noexcept = default;

Result<SharedPtr<InspectorAssetLine>>
InspectorAssetLine::Make(Allocator& allocator, const SharedPtr<InspectorAssetMenu>& menu,
                         const SharedPtr<ui::TextShaper>& shaper, float fontSize) noexcept {
    using Out = Result<SharedPtr<InspectorAssetLine>>;
    if (!menu) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto line = SharedPtr<InspectorAssetLine>::TryMake(allocator, allocator);
    if (!line) {
        return Out::Failure(line.Error());
    }

    if (auto built = line.Value()->Build(allocator, menu, shaper, fontSize); !built) {
        return Out::Failure(built.Error());
    }

    return line;
}

Result<void> InspectorAssetLine::Build(Allocator& allocator,
                                       const SharedPtr<InspectorAssetMenu>& menu,
                                       const SharedPtr<ui::TextShaper>& shaper,
                                       float fontSize) noexcept {
    auto combo =
        SharedPtr<InspectorAssetCombo>::TryMake(allocator, allocator, menu, shaper, fontSize);
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    if (auto ready = combo.Value()->Initialize(); !ready) {
        return ready;
    }

    const SharedPtr<InspectorAssetMenu> shared = menu;
    auto use = MakeValueIconButton(
        allocator, shaper, ui::icons::Use, Text(UseSelectedAssetToolTip),
        Delegate<void()>::CreateLambda([shared]() noexcept { shared->UseSelected(); }));
    auto browse = MakeValueIconButton(
        allocator, shaper, ui::icons::BrowseContent, Text(BrowseToAssetToolTip),
        Delegate<void()>::CreateLambda([shared]() noexcept { shared->Browse(); }));
    if (!use || !browse) {
        return Result<void>::Failure(!use ? use.Error() : browse.Error());
    }

    if (menu->Context().thumbnails != nullptr) {
        auto thumbnail = InspectorAssetThumbnail::Make(allocator, menu);
        if (!thumbnail) {
            return Result<void>::Failure(thumbnail.Error());
        }

        thumbnail_ = Move(thumbnail.Value());
    }

    menu_ = menu;
    combo_ = Move(combo.Value());
    use_ = Move(use.Value());
    browse_ = Move(browse.Value());
    SyncEnabled();
    return thumbnail_ ? PlaceBesideThumbnail(allocator) : PlaceInOneLine();
}

Result<void> InspectorAssetLine::PlaceInOneLine() noexcept {
    auto built = TryAddSlot(combo_, ui::StackSlot{.rule = ui::StackSizeRule::Fill});
    const SharedPtr<ui::Button> buttons[] = {use_, browse_};
    for (const SharedPtr<ui::Button>& button : buttons) {
        if (built) {
            built = TryAddChild(button);
        }
    }

    if (built) {
        built = SetSlotBefore(*use_, InspectorValueButtonGap);
    }

    return built;
}

Result<void> InspectorAssetLine::PlaceBesideThumbnail(Allocator& allocator) noexcept {
    auto side = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    auto buttons = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!side || !buttons) {
        return Result<void>::Failure(!side ? side.Error() : buttons.Error());
    }

    auto built = buttons.Value()->TryAddChild(use_);
    if (built) {
        built = buttons.Value()->TryAddChild(browse_);
    }

    if (built) {
        built = buttons.Value()->SetSlotBefore(*browse_, InspectorValueButtonGap);
    }

    if (built) {
        built = side.Value()->TryAddChild(combo_);
    }

    if (built) {
        built = side.Value()->TryAddChild(buttons.Value());
    }

    if (built) {
        built = side.Value()->SetSlotBefore(*buttons.Value(), InspectorValueButtonGap);
    }

    if (built) {
        built = TryAddSlot(thumbnail_, ui::StackSlot{.crossBefore = ThumbnailMargin,
                                                     .crossAfter = ThumbnailMargin,
                                                     .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = TryAddSlot(side.Value(), ui::StackSlot{.rule = ui::StackSizeRule::Fill,
                                                       .before = ThumbnailGap,
                                                       .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        side_ = Move(side.Value());
    }

    return built;
}

Result<void> InspectorAssetLine::AddContent(const SharedPtr<ui::Element>& content,
                                            float gap) noexcept {
    return side_ ? side_->TryAddSlot(content, ui::StackSlot{.before = gap})
                 : Result<void>::Failure(ErrorCode::Unsupported);
}

void InspectorAssetLine::SyncEnabled() noexcept {
    combo_->SetEnabled(!menu_->IsReadOnly());
    use_->SetEnabled(!menu_->IsReadOnly());
    browse_->SetEnabled(menu_->CanBrowse());
}

ui::DragOverReply InspectorAssetLine::OnDragOver(const ui::DragEvent& event) noexcept {
    auto* operation = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    const AssetId asset = operation != nullptr ? SingleDraggedAsset(*operation) : AssetId{};
    if (asset.IsNull() || !menu_) {
        return ui::DragOverReply::Unhandled;
    }

    const ui::DragOverReply verdict =
        menu_->CheckDrop(asset) ? ui::DragOverReply::Accept : ui::DragOverReply::Reject;
    operation->SetVerdict(verdict);
    return hint_.Set(*this, verdict);
}

void InspectorAssetLine::OnDragLeave(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    if (auto* operation = ui::DragOperationCast<AssetDragOperation>(event.operation.Get())) {
        operation->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool InspectorAssetLine::OnDrop(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    const auto* operation = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    const AssetId asset = operation != nullptr ? SingleDraggedAsset(*operation) : AssetId{};
    if (asset.IsNull() || !menu_ || !menu_->CheckDrop(asset)) {
        return false;
    }

    menu_->Pick(asset);
    return true;
}

void InspectorAssetLine::ApplyStyles(const ui::UiHostServices& host) noexcept {
    hint_.ApplyStyles(host);
}

Result<void> InspectorAssetLine::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    return hint_.Paint(list, layer, GetGeometry());
}

Result<void> InspectorAssetLine::Refresh() noexcept {
    if (!combo_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    SyncEnabled();
    if (thumbnail_) {
        thumbnail_->Refresh();
    }

    return combo_->Refresh();
}

} // namespace rocks::editor
