#include "AssetAdvancedCopyReport.h"

#include "../Actions/AssetAdvancedCopyPlan.h"
#include "../AssetBrowserLog.h"
#include "AssetAdvancedCopyTreeRow.h"
#include "AssetAdvancedCopyTreeSource.h"
#include "AssetBrowserClipboard.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Advanced Copy 보고 대화상자 내용이다(Docs/Design/RocksStrata 36장 36.3절 23).
namespace rocks::editor {

namespace {

// UE SAdvancedCopyReportDialog·AssetTools 문구다.
constexpr TextLiteral AdvancedCopyMessageText =
    Loc("AssetBrowser.AdvancedCopy.Message",
        "The following files will be copied to {Folder} and references to copied files will be "
        "fixed up.");
constexpr TextLiteral AdvancedCopyNoSourcesText =
    Loc("AssetBrowser.AdvancedCopy.NoSources",
        "You have not selected any valid sources for advanced copying.");
constexpr TextLiteral AdvancedCopyAssetColumnText =
    Loc("AssetBrowser.AdvancedCopy.AssetColumn", "Asset");
constexpr TextLiteral AdvancedCopySourceColumnText =
    Loc("AssetBrowser.AdvancedCopy.SourceColumn", "Source");
constexpr TextLiteral AdvancedCopyDestinationColumnText =
    Loc("AssetBrowser.AdvancedCopy.DestinationColumn", "Relative Destination");
constexpr TextLiteral AdvancedCopyDependenciesText =
    Loc("AssetBrowser.AdvancedCopy.Dependencies", "Generate Dependencies to Copy");
constexpr TextLiteral AdvancedCopyDependenciesToolTipText =
    Loc("AssetBrowser.AdvancedCopy.DependenciesToolTip",
        "Toggle whether or not to search for dependencies. Toggling this will rebuild the "
        "destination list.");
constexpr TextLiteral AdvancedCopyFindHintText = Loc("AssetBrowser.AdvancedCopy.Find", "Find...");
constexpr TextLiteral AdvancedCopyReplaceHintText =
    Loc("AssetBrowser.AdvancedCopy.Replace", "Replace...");

// 머리 글 아래·트리 아래 간격과 옵션 줄 칸 사이 간격이다.
constexpr float AdvancedCopySectionGap = 8.0f;
constexpr float AdvancedCopyOptionGap = 8.0f;

void WarnAdvancedCopyReport(const Result<void>& result, StringView what) noexcept {
    if (!result) {
        Log::Warning(LogAssetBrowser, "The Advanced Copy report could not {What} ({Error})", what,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

AssetAdvancedCopyReport::AssetAdvancedCopyReport(Allocator& allocator,
                                                 SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

AssetAdvancedCopyReport::~AssetAdvancedCopyReport() noexcept = default;

Result<void>
AssetAdvancedCopyReport::Initialize(const AssetBrowserAdvancedCopyReview& review) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (review.plan == nullptr || review.index == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    review_ = review;
    auto source = SharedPtr<AssetAdvancedCopyTreeSource>::TryMake(allocator_, *this);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!source || !stack) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    stack_ = stack.Value();
    auto built = TryAddChild(stack_);
    if (built) {
        built = BuildMessage();
    }

    if (built) {
        built = BuildHeader();
    }

    if (built) {
        built = BuildTree();
    }

    if (built) {
        built = BuildOptions();
    }

    if (!built) {
        return built;
    }

    initialized_ = true;
    tree_->Refresh();
    return Result<void>::Success();
}

Result<void> AssetAdvancedCopyReport::BuildMessage() noexcept {
    auto message = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!message) {
        return Result<void>::Failure(message.Error());
    }

    message_ = message.Value();
    message_->SetVisibility(ui::Visibility::HitTestInvisible);
    if (auto updated = UpdateMessage(); !updated) {
        return updated;
    }

    return stack_->TryAddSlot(message_, {.after = AdvancedCopySectionGap});
}

Result<void> AssetAdvancedCopyReport::BuildHeader() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    // 세 열은 같은 비율이다(UE FillWidth(2) 셋). 정렬은 하지 않는다(원본 경로 순 고정).
    auto ready = header.Value()->Initialize(ui::NormalFontSize);
    const TextLiteral labels[AssetAdvancedCopyColumnCount] = {AdvancedCopyAssetColumnText,
                                                              AdvancedCopySourceColumnText,
                                                              AdvancedCopyDestinationColumnText};
    const StringView ids[AssetAdvancedCopyColumnCount] = {"Asset", "Source", "RelativeDestination"};
    for (usize at = 0; ready && at < AssetAdvancedCopyColumnCount; ++at) {
        auto added = header.Value()->AddColumn(
            {.id = ids[at], .label = labels[at], .sortable = false, .hideable = false});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        ready = stack_->TryAddSlot(header.Value(), {});
    }

    if (!ready) {
        return ready;
    }

    // 열 폭이 바뀌면 행이 칸을 다시 놓는다(Outliner와 같다).
    AssetAdvancedCopyReport* self = this;
    header.Value()->SetOnColumnsChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        if (!self->tree_) {
            return;
        }

        for (usize i = 0; i < self->tree_->RowCount(); ++i) {
            self->tree_->ChildAt(i)->InvalidateArrangement();
        }
    }));
    header_ = header.Value();
    return Result<void>::Success();
}

Result<void> AssetAdvancedCopyReport::BuildTree() noexcept {
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *source_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    auto ready = tree.Value()->SetRowHeight(AssetAdvancedCopyRowHeight);
    if (ready) {
        ready = stack_->TryAddSlot(
            tree.Value(), {.rule = ui::StackSizeRule::Fill, .after = AdvancedCopySectionGap});
    }

    if (!ready) {
        return ready;
    }

    // 행이 바탕을 스스로 칠한다. 목록은 글자색만 준다.
    tree.Value()->SetRowPainting(ui::ListRowPainting::TextColor);
    // 행 고르기는 하나다(UE ESelectionMode::Single). 처음엔 접혀 있다.
    tree.Value()->SetSelectionMode(ui::ListSelectionMode::Single);
    tree_ = tree.Value();
    tree_->SetHeaderRow(header_);
    return Result<void>::Success();
}

Result<void> AssetAdvancedCopyReport::BuildOptions() noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto checkLabel =
        ui::MakePlainLabel(allocator_, shaper_, AdvancedCopyDependenciesText, ui::NormalFontSize);
    auto find = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_,
                                                        AssetBrowserClipboard(), false);
    auto replace = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_,
                                                           AssetBrowserClipboard(), false);
    if (!row || !check || !checkLabel || !find || !replace) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    checkLabel.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto ready = check.Value()->TryAddChild(checkLabel.Value());
    if (ready) {
        ready = check.Value()->SetState(review_.plan->GeneratesDependencies()
                                            ? ui::CheckState::Checked
                                            : ui::CheckState::Unchecked);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*check.Value(), allocator_, shaper_,
                                   AdvancedCopyDependenciesToolTipText);
    }

    if (ready) {
        ready = find.Value()->Initialize({}, ui::NormalFontSize);
    }

    if (ready) {
        ready = replace.Value()->Initialize({}, ui::NormalFontSize);
    }

    if (ready) {
        ready = find.Value()->Editor().SetHintText(AdvancedCopyFindHintText);
    }

    if (ready) {
        ready = replace.Value()->Editor().SetHintText(AdvancedCopyReplaceHintText);
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(check.Value(), {.after = AdvancedCopyOptionGap,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(
            find.Value(), {.rule = ui::StackSizeRule::Fill, .after = AdvancedCopyOptionGap});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(replace.Value(), ui::Fill(1));
    }

    if (ready) {
        ready = stack_->TryAddSlot(row.Value(), {});
    }

    if (!ready) {
        return ready;
    }

    AssetAdvancedCopyReport* self = this;
    check.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([self](ui::CheckState state) noexcept {
            (void)self->SetGenerateDependencies(state == ui::CheckState::Checked);
        }));
    const auto refresh = [self](StringView) noexcept { self->RefreshDestinations(); };
    find.Value()->Editor().SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(refresh));
    replace.Value()->Editor().SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(refresh));
    dependencies_ = check.Value();
    find_ = find.Value();
    replace_ = replace.Value();
    return Result<void>::Success();
}

Result<void> AssetAdvancedCopyReport::UpdateMessage() noexcept {
    const AssetAdvancedCopyPlan& plan = *review_.plan;
    const Text text = plan.RowCount() == 0
                          ? Text(AdvancedCopyNoSourcesText)
                          : Text::Format(AdvancedCopyMessageText,
                                         {{"Folder", Text::FromValue(review_.targetFolder)}});
    return ui::BindPlainLabel(*message_, shaper_, text, ui::NormalFontSize);
}

void AssetAdvancedCopyReport::SetOnCheckedChanged(Delegate<void(bool)>&& callback) noexcept {
    onCheckedChanged_ = Move(callback);
}

StringView AssetAdvancedCopyReport::FindText() const noexcept {
    return find_ ? find_->Editor().GetText() : StringView{};
}

StringView AssetAdvancedCopyReport::ReplaceText() const noexcept {
    return replace_ ? replace_->Editor().GetText() : StringView{};
}

Result<void> AssetAdvancedCopyReport::DestinationShown(uint32 row, String& out) const noexcept {
    const AssetAdvancedCopyPlan& plan = *review_.plan;
    if (row >= plan.RowCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    String replaced(allocator_);
    if (auto applied = AssetAdvancedCopyPlan::ApplyReplace(plan.Row(row).relative.View(),
                                                           FindText(), ReplaceText(), replaced);
        !applied) {
        return applied;
    }

    return AssetAdvancedCopyPlan::DirectoryShown(replaced.View(), out);
}

void AssetAdvancedCopyReport::ToggleRow(uint32 row, bool checked, uint32 user) noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    SetRowChecked(row, checked, app != nullptr && app->IsShiftDown(user));
}

void AssetAdvancedCopyReport::SetRowChecked(uint32 row, bool checked, bool recursive) noexcept {
    review_.plan->SetChecked(row, checked, recursive);
    // 행 고르기 칸은 계획을 묶어 보인다(다음 속성 갱신에서 따라온다).
    InvalidatePaint();
    NotifyChecked();
}

Result<void> AssetAdvancedCopyReport::SetGenerateDependencies(bool generate) noexcept {
    AssetAdvancedCopyPlan& plan = *review_.plan;
    auto built = plan.Build(*review_.index, review_.paths, review_.targetFolder, generate);
    WarnAdvancedCopyReport(built, "rebuild the destination list");
    if (dependencies_ && dependencies_->GetState() !=
                             (generate ? ui::CheckState::Checked : ui::CheckState::Unchecked)) {
        WarnAdvancedCopyReport(
            dependencies_->SetState(generate ? ui::CheckState::Checked : ui::CheckState::Unchecked),
            "show the dependency choice");
    }

    if (tree_) {
        tree_->Refresh();
    }

    if (message_) {
        WarnAdvancedCopyReport(UpdateMessage(), "show the message");
    }

    NotifyChecked();
    return built;
}

Result<void> AssetAdvancedCopyReport::SetFindReplace(StringView find, StringView replace) noexcept {
    if (!find_ || !replace_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 글이 바뀌면 상자가 OnTextChanged로 열을 다시 푼다.
    auto set = find_->Editor().SetText(find);
    if (set) {
        set = replace_->Editor().SetText(replace);
    }

    RefreshDestinations();
    return set;
}

void AssetAdvancedCopyReport::RefreshDestinations() noexcept {
    if (!tree_) {
        return;
    }

    // 계획을 다시 만든 직후에는 트리가 다음 배치에서 행을 다시 채운다 — 그 전의 행이 새 계획 밖
    // 키를 쥐고 있으면 건너뛴다(다시 채울 때 새 행이 열을 푼다).
    const usize planRows = review_.plan->RowCount();
    for (usize i = 0; i < tree_->RowCount(); ++i) {
        auto& row = ui::StaticElementCast<AssetAdvancedCopyTreeRow>(*tree_->ChildAt(i));
        if (row.Key() != 0 && AssetAdvancedCopyTreeSource::RowOfKey(row.Key()) < planRows) {
            WarnAdvancedCopyReport(row.RefreshDestination(), "show a relative destination");
        }
    }
}

void AssetAdvancedCopyReport::NotifyChecked() noexcept {
    if (onCheckedChanged_.IsBound()) {
        onCheckedChanged_.Execute(review_.plan->HasChecked());
    }
}

ui::HeaderRow* AssetAdvancedCopyReport::Header() const noexcept {
    return header_.Get();
}

ui::TreeView* AssetAdvancedCopyReport::Tree() const noexcept {
    return tree_.Get();
}

ui::CheckBox* AssetAdvancedCopyReport::Dependencies() const noexcept {
    return dependencies_.Get();
}

ui::TextLabel* AssetAdvancedCopyReport::Message() const noexcept {
    return message_.Get();
}

Vec2 AssetAdvancedCopyReport::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> AssetAdvancedCopyReport::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    return stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
