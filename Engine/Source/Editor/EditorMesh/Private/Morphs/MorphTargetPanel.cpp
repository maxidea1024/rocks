#include "MorphTargetPanel.h"

#include "../EditorMeshLog.h"
#include "MorphTargetEdits.h"
#include "MorphTargetImport.h"
#include "MorphTargetList.h"
#include "MorphTargetState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace morph_target_panel_file {

namespace {

constexpr TextLiteral SearchHint = Loc("MorphTargets.SearchHint", "Search...");
constexpr TextLiteral ImportText = Loc("MorphTargets.ImportNew", "Import Morph Target");
constexpr TextLiteral ImportToolTip =
    Loc("MorphTargets.ImportNewToolTip", "Import a new morph target from a file.");
constexpr float PartGap = 4.0f;

} // namespace

} // namespace morph_target_panel_file

using namespace morph_target_panel_file;

MorphTargetPanel::MorphTargetPanel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

Result<void> MorphTargetPanel::Initialize(Args&& args) noexcept {
    if (column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.state || !args.edits || !args.import || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto name = ui::MakePlainLabel(allocator_, args.shaper, ui::BlankIfEmpty(args.meshName),
                                   ui::NormalFontSize);
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, args.shaper, args.platform);
    auto list =
        SharedPtr<MorphTargetList>::TryMake(allocator_, allocator_,
                                            MorphTargetList::Args{.state = Move(args.state),
                                                                  .edits = Move(args.edits),
                                                                  .import = Move(args.import),
                                                                  .commands = args.commands,
                                                                  .shaper = args.shaper,
                                                                  .platform = args.platform});
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto top =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!name || !search || !list || !column || !top) {
        return Result<void>::Failure(!name ? name.Error() : ErrorCode::OutOfMemory);
    }

    name.Value()->SetClipping(ui::ElementClipping::OnDemand);
    auto ready = list.Value()->Initialize();
    if (ready) {
        ready = search.Value()->Initialize(
            {.hint = Text(SearchHint),
             .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                 [target = list.Value().Get()](StringView text) noexcept {
                     if (auto set = target->SetSearchText(text); !set) {
                         Log::Warning(LogEditorMesh,
                                      "The morph target search could not be applied: {Error}",
                                      ErrorCodeName(set.Error()));
                     }
                 })});
    }

    if (ready) {
        ready = top.Value()->TryAddSlot(search.Value(), {.rule = ui::StackSizeRule::Fill,
                                                         .before = PartGap,
                                                         .after = PartGap,
                                                         .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(
            name.Value(),
            {.before = PartGap, .after = PartGap, .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = AddImportButton(*column.Value(), list.Value(), args.shaper);
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(top.Value(), {.after = PartGap});
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(list.Value(), {.rule = ui::StackSizeRule::Fill});
    }

    if (ready) {
        ready = TryAddChild(column.Value());
    }

    if (ready) {
        column_ = Move(column.Value());
        search_ = Move(search.Value());
        list_ = Move(list.Value());
    }

    return ready;
}

Result<void> MorphTargetPanel::AddImportButton(ui::StackPanel& column,
                                               const SharedPtr<MorphTargetList>& list,
                                               const SharedPtr<ui::TextShaper>& shaper) noexcept {
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, shaper, Text(ImportText), ui::NormalFontSize);
    if (!button || !label) {
        return Result<void>::Failure(!button ? button.Error() : label.Error());
    }

    // 목록은 이 패널의 자식이라 단추보다 먼저 사라질 수 있다.
    const WeakPtr<MorphTargetList> target(list);
    auto ready =
        button.Value()->Construct({.content = label.Value(),
                                   .horizontalAlignment = ui::StackAlignment::Center,
                                   .verticalAlignment = ui::StackAlignment::Center,
                                   .onClicked = Delegate<void()>::CreateLambda([target]() noexcept {
                                       if (const SharedPtr<MorphTargetList> shown = target.Lock()) {
                                           shown->ImportNew();
                                       }
                                   })});
    if (ready) {
        ready = button.Value()->BindEnabled(Delegate<bool()>::CreateLambda([target]() noexcept {
            const SharedPtr<MorphTargetList> shown = target.Lock();
            return shown && shown->CanImportNew();
        }));
    }

    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator_, shaper, Text(ImportToolTip));
    }

    if (ready) {
        ready = column.TryAddSlot(
            button.Value(),
            {.after = PartGap, .crossBefore = PartGap, .alignment = ui::StackAlignment::Start});
    }

    if (ready) {
        import_ = Move(button.Value());
    }

    return ready;
}

void MorphTargetPanel::Disconnect() noexcept {
    if (list_) {
        list_->Disconnect();
    }
}

MorphTargetList* MorphTargetPanel::List() const noexcept {
    return list_.Get();
}

ui::Button* MorphTargetPanel::ImportButton() const noexcept {
    return import_.Get();
}

ui::SearchBox* MorphTargetPanel::Search() const noexcept {
    return search_.Get();
}

Vec2 MorphTargetPanel::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> MorphTargetPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return column_ ? column_->ArrangeIfNeeded(
                         geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                   : Result<void>::Success();
}

} // namespace rocks::editor
