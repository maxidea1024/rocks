#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshToolAssetPanel.h"

#include "../SkeletalMeshModeling.h"
#include "MeshToolButton.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorMesh/MeshEditorHost.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral PanelTitle = Loc("MeshTools.Asset.Title", "Asset Editing Settings");
constexpr TextLiteral EditingLodText = Loc("MeshTools.Asset.Lod", "Editing LOD");
constexpr TextLiteral EditingLodToolTip =
    Loc("MeshTools.Asset.Lod.ToolTip", "Select the LOD to be used when editing an existing mesh.");
constexpr TextLiteral LodName = Loc("MeshTools.Asset.LodName", "LOD{Lod}");
constexpr TextLiteral DiscardToolTip =
    Loc("MeshTools.Asset.Discard.ToolTip", "Discard Pending Changes");
constexpr TextLiteral NothingToApplyText =
    Loc("MeshTools.Asset.NothingToApply", "No Pending Changes");
constexpr TextLiteral ApplyText =
    Loc("MeshTools.Asset.Apply", "Apply {Count, plural, one {# Change} other {# Changes}}");
constexpr TextLiteral ApplyToolTip =
    Loc("MeshTools.Asset.Apply.ToolTip", "Apply the pending changes to the skeletal mesh asset");

// UE MakeFooterWidget의 여백과 크기다.
constexpr float BodyTop = 8.0f;
constexpr float BodyBottom = 4.0f;
constexpr float BodySide = 8.0f;
constexpr float ButtonMargin = 10.0f;
constexpr float ButtonHeight = 30.0f;
constexpr float ButtonGap = 10.0f;
constexpr float LabelWeight = 2.0f;
constexpr float LodWeight = 4.0f;
constexpr Vec2 DiscardIconSize{16.0f, 16.0f};

} // namespace

MeshToolAssetPanel::MeshToolAssetPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                       SharedPtr<SkeletalMeshModelingLink> link) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), link_(Move(link)),
      lodNumbers_(allocator) {
}

MeshToolAssetPanel::~MeshToolAssetPanel() noexcept = default;

Result<void> MeshToolAssetPanel::Initialize() noexcept {
    if (area_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto body = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto area = SharedPtr<ui::ExpandableArea>::TryMake(allocator_, allocator_, shaper_);
    if (!body || !area) {
        return Result<void>::Failure(!body ? body.Error() : area.Error());
    }

    auto built = BuildLods(*body.Value());
    if (built) {
        built = BuildButtons(*body.Value());
    }

    if (built) {
        built = area.Value()->Initialize(
            {.title = Text(PanelTitle), .body = SharedPtr<ui::Element>(body.Value())});
    }

    if (built) {
        built = TryAddChild(area.Value());
    }

    if (built) {
        area_ = Move(area.Value());
    }

    return built;
}

Result<void> MeshToolAssetPanel::BuildLods(ui::VerticalStack& body) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, shaper_, Text(EditingLodText), ui::NormalFontSize);
    auto lods = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    if (!row || !label || !lods) {
        return Result<void>::Failure(!row ? row.Error() : !label ? label.Error() : lods.Error());
    }

    lods_ = Move(lods.Value());
    auto built = lods_->Initialize(
        {.onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [this](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 if (cause != ui::SelectionCause::Direct) {
                     ChooseLod(index);
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([this](usize index) noexcept {
             return Text::Format(LodName,
                                 {{"Lod", index < lodNumbers_.Size() ? lodNumbers_[index] : 0u}});
         })});
    if (built) {
        built = ui::SetTextToolTip(*lods_, allocator_, shaper_, Text(EditingLodToolTip));
    }

    if (built) {
        built = row.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                        .weight = LabelWeight,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built =
            row.Value()->TryAddSlot(lods_, {.rule = ui::StackSizeRule::Fill, .weight = LodWeight});
    }

    return built ? body.TryAddSlot(
                       row.Value(),
                       {.before = BodyTop, .crossBefore = BodySide, .crossAfter = BodySide})
                 : Move(built);
}

Result<void> MeshToolAssetPanel::BuildButtons(ui::VerticalStack& body) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto discard = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto image = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto applyText =
        ui::MakePlainLabel(allocator_, shaper_, Text(NothingToApplyText), ui::NormalFontSize);
    auto apply = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!row || !discard || !image || !applyText || !apply) {
        return Result<void>::Failure(!applyText ? applyText.Error() : ErrorCode::OutOfMemory);
    }

    image.Value()->SetDesiredSize(DiscardIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto built = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Delete, DiscardIconSize, ui::ThemeSlot::Foreground));
    if (built) {
        built = discard.Value()->Construct(
            {.content = image.Value(),
             .style = MeshToolButtonStyle(MeshToolButtonLook::Plain),
             .horizontalAlignment = ui::StackAlignment::Center,
             .verticalAlignment = ui::StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda([link = link_]() noexcept {
                 if (link->modeling != nullptr) {
                     link->modeling->DiscardChanges();
                 }
             })});
    }

    if (built) {
        built = discard.Value()->SetAccessibility(Text(DiscardToolTip), {},
                                                  ui::AccessibleBehavior::Custom,
                                                  ui::AccessibleBehavior::Auto, false);
    }

    if (built) {
        built = ui::SetTextToolTip(*discard.Value(), allocator_, shaper_, Text(DiscardToolTip));
    }

    if (built) {
        built = apply.Value()->Construct(
            {.content = applyText.Value(),
             .style = MeshToolButtonStyle(MeshToolButtonLook::Apply),
             .horizontalAlignment = ui::StackAlignment::Center,
             .verticalAlignment = ui::StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda([link = link_]() noexcept {
                 if (link->modeling != nullptr) {
                     link->modeling->ApplyChanges();
                 }
             })});
    }

    if (built) {
        built = ui::SetTextToolTip(*apply.Value(), allocator_, shaper_, Text(ApplyToolTip));
    }

    if (built) {
        built = row.Value()->TryAddSlot(discard.Value(), {.after = ButtonGap});
    }

    if (built) {
        built = row.Value()->TryAddSlot(apply.Value(), {.rule = ui::StackSizeRule::Fill});
    }

    if (built) {
        built = body.TryAddSlot(row.Value(), {.minSize = ButtonHeight,
                                              .before = ButtonMargin,
                                              .after = ButtonMargin + BodyBottom,
                                              .crossBefore = BodySide,
                                              .crossAfter = BodySide});
    }

    if (built) {
        discard_ = Move(discard.Value());
        apply_ = Move(apply.Value());
        applyText_ = Move(applyText.Value());
    }

    return built;
}

void MeshToolAssetPanel::Release() noexcept {
    if (lods_) {
        lods_->SetEnabled(false);
    }
}

void MeshToolAssetPanel::SetExpanded(bool expanded) noexcept {
    area_->SetExpanded(expanded);
}

void MeshToolAssetPanel::ChooseLod(int32 index) noexcept {
    if (link_->modeling != nullptr && index >= 0 &&
        static_cast<usize>(index) < lodNumbers_.Size()) {
        link_->modeling->Host().SetLod(lodNumbers_[static_cast<usize>(index)]);
    }
}

Result<void> MeshToolAssetPanel::Refresh() noexcept {
    if (link_->modeling == nullptr) {
        return Result<void>::Success();
    }

    SkeletalMeshModeling& modeling = *link_->modeling;
    lods_->SetEnabled(!modeling.Editing().Session().IsActive());
    discard_->SetEnabled(modeling.CanApply());
    apply_->SetEnabled(modeling.CanApply());
    const uint32 count = modeling.Editing().UnappliedCount();
    const Text text =
        count == 0 ? Text(NothingToApplyText) : Text::Format(ApplyText, {{"Count", count}});
    if (auto bound = ui::BindPlainLabel(*applyText_, shaper_, text, ui::NormalFontSize); !bound) {
        return bound;
    }

    return RefreshLods();
}

Result<void> MeshToolAssetPanel::RefreshLods() noexcept {
    const MeshEditorHost& host = link_->modeling->Host();
    Array<uint32> numbers(allocator_);
    int32 selected = -1;
    for (uint32 lod = 0; lod < host.LodCount(); ++lod) {
        if (!host.CanEditLod(lod)) {
            continue;
        }

        if (lod == host.Lod()) {
            selected = static_cast<int32>(numbers.Size());
        }

        if (auto added = numbers.TryPushBack(lod); !added) {
            return added;
        }
    }

    bool same = numbers.Size() == lodNumbers_.Size();
    for (usize index = 0; same && index < numbers.Size(); ++index) {
        same = numbers[index] == lodNumbers_[index];
    }

    if (!same) {
        // 보이는 글은 labelFor가 만든다. 여기 글은 칸을 구분하는 번호다.
        Array<String> names(allocator_);
        Array<StringView> options(allocator_);
        for (const uint32 lod : numbers) {
            auto name = TryFormat(allocator_, "{}", lod);
            if (!name || !names.TryPushBack(Move(name.Value()))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (const String& name : names) {
            if (!options.TryPushBack(name.View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        lodNumbers_ = Move(numbers);
        if (auto set = lods_->SetOptions(options.View()); !set) {
            return set;
        }
    }

    return lods_->SelectedIndex() == selected ? Result<void>::Success() : lods_->Select(selected);
}

Vec2 MeshToolAssetPanel::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    return area_ ? area_->SlotDesiredSize() : Vec2{};
}

Result<void> MeshToolAssetPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return area_ ? area_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}))
                 : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
