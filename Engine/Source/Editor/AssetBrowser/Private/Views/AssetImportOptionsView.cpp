#include "AssetImportOptionsView.h"

#include "../AssetBrowserLog.h"
#include "AssetImportSourceRow.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 임포트 창의 내용이다(Docs/Design/RocksStrata 23.10절 4). 문구는 UE SOpenVDBImportWindow다.
namespace rocks::editor {

namespace {

constexpr TextLiteral ImportOptionsResetText =
    Loc("AssetBrowser.ImportOptions.Reset", "Reset to Default");
constexpr TextLiteral ImportOptionsPathText =
    Loc("AssetBrowser.ImportOptions.CurrentAsset", "Current Asset:");
constexpr TextLiteral ImportOptionsSequenceText =
    Loc("AssetBrowser.ImportOptions.Sequence", "Import Sequence");
constexpr TextLiteral ImportOptionsSequenceToolTipText =
    Loc("AssetBrowser.ImportOptions.SequenceToolTip",
        "Import the sequentially numbered files as a single animated asset.");
constexpr TextLiteral ImportOptionsFilesText =
    Loc("AssetBrowser.ImportOptions.Files", "Found {Count} File(s)");

// 묶음 제목 줄에서 첫 콤보의 폭 비율이다(제목 1 : 콤보 0.5 — UE SOpenVDBAttributesConfigurator).
constexpr float ImportOptionsTitleComboWeight = 0.5f;
// 표의 열 id는 순번이다(열 이름은 임포터가 준 현지화 문구라 id로 쓸 수 없다).
constexpr usize ImportOptionsColumnIdBytes = 24;

void WarnImportOptions(const Result<void>& result, StringView what) noexcept {
    if (!result) {
        Log::Warning(LogAssetBrowser, "The import options window could not {What} ({Error})", what,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

AssetImportOptionsView::AssetImportOptionsView(Allocator& allocator,
                                               SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), singlePath_(allocator),
      sequencePath_(allocator), stacks_(allocator), combos_(allocator), notes_(allocator),
      sourceRows_(allocator) {
}

AssetImportOptionsView::~AssetImportOptionsView() noexcept = default;

Result<void>
AssetImportOptionsView::Initialize(const AssetBrowserImportOptionsQuestion& question) noexcept {
    if (initialized_ || column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (question.options == nullptr || !shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    options_ = question.options;
    if (!singlePath_.TryAssign(question.singlePath) ||
        !sequencePath_.TryAssign(question.sequencePath)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    singleHeading_ = question.singleHeading.Clone();
    sequenceHeading_ = question.sequenceHeading.Clone();
    canSequence_ = question.canSequence;
    defaultSequence_ = question.canSequence && question.sequence;
    sequence_ = defaultSequence_;
    auto ellipsis = ui::MakeEllipsisMarker(allocator_, shaper_, ui::NormalFontSize);
    if (!ellipsis) {
        return Result<void>::Failure(ellipsis.Error());
    }

    ellipsis_ = ellipsis.Value();
    auto column = MakeStack(true, ui::SpacingLargeMetric);
    if (!column) {
        return Result<void>::Failure(column.Error());
    }

    column_ = column.Value();
    auto built = TryAddChild(column_);
    if (built) {
        built = BuildHeading();
    }

    if (built) {
        built = BuildPath();
    }

    if (built && canSequence_) {
        built = BuildSequence(question.fileCount);
    }

    if (built) {
        built = ShowTarget();
    }

    if (built) {
        built = BuildGroups();
    }

    if (built) {
        built = BuildTable();
    }

    initialized_ = built.IsOk();
    return built;
}

Result<SharedPtr<ui::StackPanel>>
AssetImportOptionsView::MakeStack(bool vertical, const ui::MetricKey<float>& spacing) noexcept {
    using Out = Result<SharedPtr<ui::StackPanel>>;
    auto stack = SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_,
                                                    vertical ? ui::StackDirection::Vertical
                                                             : ui::StackDirection::Horizontal);
    if (!stack) {
        return Out::Failure(stack.Error());
    }

    auto ready = stack.Value()->SetSpacing(FindMetric(spacing));
    if (ready) {
        ready = stacks_.TryPushBack({stack.Value(), &spacing});
    }

    return ready ? Out::Success(stack.Value()) : Out::Failure(ready.Error());
}

Result<SharedPtr<ui::TextLabel>> AssetImportOptionsView::MakeLabel(const Text& text,
                                                                   const Text& toolTip) noexcept {
    auto label =
        ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(text), ui::NormalFontSize);
    if (!label) {
        return label;
    }

    label.Value()->SetEllipsisMarker(ellipsis_);
    label.Value()->SetOverflow(ui::TextOverflow::End);
    if (toolTip.IsEmpty()) {
        label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
        return label;
    }

    if (auto set = ui::SetTextToolTip(*label.Value(), allocator_, shaper_, toolTip); !set) {
        return Result<SharedPtr<ui::TextLabel>>::Failure(set.Error());
    }

    return label;
}

Result<void> AssetImportOptionsView::BuildHeading() noexcept {
    auto row = MakeStack(false, ui::SpacingMediumMetric);
    auto heading = MakeLabel(singleHeading_, {});
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto label = MakeLabel(ImportOptionsResetText, {});
    if (!row || !heading || !button || !label) {
        return Result<void>::Failure(!row       ? row.Error()
                                     : !heading ? heading.Error()
                                     : !button  ? button.Error()
                                                : label.Error());
    }

    AssetImportOptionsView* self = this;
    auto built = button.Value()->Construct(
        {.content = label.Value(), .onClicked = Delegate<void()>::CreateLambda([self]() noexcept {
                                       WarnImportOptions(self->ResetToDefault(),
                                                         "reset the options");
                                   })});
    if (built) {
        built = row.Value()->TryAddSlot(heading.Value(), {.rule = ui::StackSizeRule::Fill,
                                                          .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = column_->TryAddSlot(row.Value(), {});
    }

    heading_ = heading.Value();
    reset_ = button.Value();
    return built;
}

Result<void> AssetImportOptionsView::BuildPath() noexcept {
    auto row = MakeStack(false, ui::SpacingSmallMetric);
    auto name = MakeLabel(ImportOptionsPathText, {});
    auto path = MakeLabel(Text(), {});
    if (!row || !name || !path) {
        return Result<void>::Failure(!row ? row.Error() : !name ? name.Error() : path.Error());
    }

    // 좁으면 앞을 줄인다: 만들 에셋의 이름은 경로 끝에 있다.
    path.Value()->SetOverflow(ui::TextOverflow::Start);
    path.Value()->SetVisibility(ui::Visibility::Visible);
    auto built = row.Value()->TryAddSlot(name.Value(), {});
    if (built) {
        built = row.Value()->TryAddSlot(path.Value(), ui::Fill(1));
    }

    if (built) {
        built = column_->TryAddSlot(row.Value(), {});
    }

    path_ = path.Value();
    return built;
}

Result<void> AssetImportOptionsView::BuildSequence(usize fileCount) noexcept {
    auto row = MakeStack(false, ui::SpacingMediumMetric);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto checkLabel = MakeLabel(ImportOptionsSequenceText, {});
    auto files = MakeLabel(
        Text::Format(ImportOptionsFilesText, {{"Count", static_cast<int64>(fileCount)}}), {});
    if (!row || !check || !checkLabel || !files) {
        return Result<void>::Failure(!row          ? row.Error()
                                     : !check      ? check.Error()
                                     : !checkLabel ? checkLabel.Error()
                                                   : files.Error());
    }

    auto built = check.Value()->TryAddChild(checkLabel.Value());
    if (built) {
        built = check.Value()->SetState(sequence_ ? ui::CheckState::Checked
                                                  : ui::CheckState::Unchecked);
    }

    if (built) {
        built = ui::SetTextToolTip(*check.Value(), allocator_, shaper_,
                                   ImportOptionsSequenceToolTipText);
    }

    if (built) {
        built = row.Value()->TryAddSlot(check.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(files.Value(), {.rule = ui::StackSizeRule::Fill,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = column_->TryAddSlot(row.Value(), {});
    }

    if (!built) {
        return built;
    }

    AssetImportOptionsView* self = this;
    check.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([self](ui::CheckState state) noexcept {
            WarnImportOptions(self->SetSequence(state == ui::CheckState::Checked),
                              "show the target asset");
        }));
    sequenceCheck_ = check.Value();
    return Result<void>::Success();
}

Result<void> AssetImportOptionsView::BuildGroups() noexcept {
    if (auto sized = combos_.TryResize(options_->rows.Size()); !sized) {
        return sized;
    }

    if (auto sized = notes_.TryResize(options_->rows.Size()); !sized) {
        return sized;
    }

    for (usize at = 0; at < options_->groups.Size(); ++at) {
        if (auto built = BuildGroup(at); !built) {
            return built;
        }
    }

    return Result<void>::Success();
}

Result<void> AssetImportOptionsView::BuildGroup(usize group) noexcept {
    const AssetImportOptionGroup& source = options_->groups[group];
    auto stack = MakeStack(true, ui::SpacingSmallMetric);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    const auto addRow = [&](const Text& name, usize option, float comboWeight,
                            bool hasCombo) noexcept -> Result<void> {
        auto row = MakeStack(false, ui::SpacingMediumMetric);
        auto label = MakeLabel(name, name);
        if (!row || !label) {
            return Result<void>::Failure(!row ? row.Error() : label.Error());
        }

        auto built =
            row.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                    .alignment = ui::StackAlignment::Center});
        if (built && hasCombo) {
            auto combo = MakeCombo(option);
            built = combo ? row.Value()->TryAddSlot(combo.Value(), ui::Fill(comboWeight))
                          : Result<void>::Failure(combo.Error());
        }

        return built ? stack.Value()->TryAddSlot(row.Value(), {}) : Move(built);
    };

    // 첫 칸이 이름 없는 칸이면 제목 줄 오른쪽에 둔다(형식 콤보).
    const bool titled = source.rowCount != 0 && options_->rows[source.firstRow].label.IsEmpty();
    auto built = addRow(source.title, source.firstRow, ImportOptionsTitleComboWeight, titled);
    if (built && titled) {
        built = AddNote(*stack.Value(), source.firstRow);
    }

    for (usize at = titled ? 1 : 0; built && at < source.rowCount; ++at) {
        const usize option = source.firstRow + at;
        built = addRow(options_->rows[option].label, option, 1, true);
        if (built) {
            built = AddNote(*stack.Value(), option);
        }
    }

    return built ? column_->TryAddSlot(stack.Value(), {}) : Move(built);
}

Result<SharedPtr<ui::TextComboBox>> AssetImportOptionsView::MakeCombo(usize row) noexcept {
    using Out = Result<SharedPtr<ui::TextComboBox>>;
    const AssetImportOptionRow& option = options_->rows[row];
    const Array<AssetImportChoice>& choices = options_->choiceLists[option.choiceList].choices;
    Array<StringView> values(allocator_);
    for (const AssetImportChoice& choice : choices) {
        if (auto added = values.TryPushBack(choice.value.View()); !added) {
            return Out::Failure(added.Error());
        }
    }

    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    if (!combo) {
        return Out::Failure(combo.Error());
    }

    AssetImportOptionsView* self = this;
    const auto labelOf = [self, list = option.choiceList](usize index) noexcept {
        return self->ChoiceLabel(list, index);
    };
    auto built = combo.Value()->Initialize(
        {.options = values.View(),
         .selected = static_cast<int32>(option.selected),
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [self, row](int32 index, StringView, ui::SelectionCause) noexcept {
                 if (index >= 0 && self->options_ != nullptr) {
                     self->options_->rows[row].selected = static_cast<usize>(index);
                     self->NotifyChanged();
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(labelOf),
         // 원본에서 온 이름은 길 수 있다(좁은 콤보는 글자를 자른다).
         .toolTipFor = option.carriesData ? ui::TextComboBox::LabelFactory::CreateLambda(labelOf)
                                          : ui::TextComboBox::LabelFactory{}});
    if (!built) {
        return Out::Failure(built.Error());
    }

    combos_[row] = combo.Value();
    return Out::Success(combo.Value());
}

Result<void> AssetImportOptionsView::AddNote(ui::StackPanel& stack, usize row) noexcept {
    const Text& note = options_->rows[row].note;
    if (note.IsEmpty()) {
        return Result<void>::Success();
    }

    auto label = ui::MakePlainLabel(allocator_, shaper_, note, ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto built = label.Value()->SetWrapping(ImportOptionsWidth, text::TextAlignment::Left);
    if (!built) {
        return built;
    }

    label.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    notes_[row] = label.Value();
    return stack.TryAddSlot(label.Value(), {});
}

Text AssetImportOptionsView::ChoiceLabel(usize list, usize choice) const noexcept {
    if (options_ == nullptr || choice >= options_->choiceLists[list].choices.Size()) {
        return Text();
    }

    return options_->choiceLists[list].choices[choice].label.Clone();
}

Result<void> AssetImportOptionsView::BuildTable() noexcept {
    const AssetImportSourceTable& table = options_->table;
    const usize columns = table.columns.Size();
    if (columns == 0) {
        return Result<void>::Success();
    }

    auto section = MakeStack(true, ui::SpacingSmallMetric);
    auto title = MakeLabel(table.title, {});
    // 행은 붙여 놓는다.
    auto rows =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    if (!section || !title || !rows || !header) {
        return Result<void>::Failure(!section ? section.Error()
                                     : !title ? title.Error()
                                     : !rows  ? rows.Error()
                                              : header.Error());
    }

    header_ = header.Value();
    auto built = header_->Initialize(ui::NormalFontSize);
    for (usize at = 0; built && at < columns; ++at) {
        StringBuilder<ImportOptionsColumnIdBytes> id(allocator_);
        built = id.TryAppendFormat("{}", at);
        if (built) {
            auto added = header_->AddColumn({.id = id.View(),
                                             .label = table.columns[at].Clone(),
                                             .sortable = false,
                                             .hideable = false});
            built = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    }

    if (built) {
        built = rows.Value()->TryAddSlot(header_, {});
    }

    for (usize at = 0; built && at < table.RowCount(); ++at) {
        auto row =
            SharedPtr<AssetImportSourceRow>::TryMake(allocator_, allocator_, header_, at % 2 != 0);
        built = row ? row.Value()->Initialize(shaper_, ellipsis_,
                                              table.cells.View().Slice(at * columns, columns))
                    : Result<void>::Failure(row.Error());
        if (built) {
            built = rows.Value()->TryAddSlot(row.Value(), {});
        }

        if (built) {
            built = sourceRows_.TryPushBack(row.Value());
        }
    }

    if (built) {
        built = section.Value()->TryAddSlot(title.Value(), {});
    }

    if (built) {
        built = section.Value()->TryAddSlot(rows.Value(), {});
    }

    if (built) {
        built = column_->TryAddSlot(section.Value(), {});
    }

    // 열 폭이 바뀌면 행이 칸을 다시 놓는다.
    AssetImportOptionsView* self = this;
    header_->SetOnColumnsChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        for (const SharedPtr<AssetImportSourceRow>& row : self->sourceRows_) {
            row->InvalidateArrangement();
        }
    }));
    return built;
}

Result<void> AssetImportOptionsView::ShowTarget() noexcept {
    const Text path = Text::FromValue(sequence_ ? sequencePath_.View() : singlePath_.View());
    auto shown = ui::BindPlainLabel(*heading_, shaper_,
                                    ui::BlankIfEmpty(sequence_ ? sequenceHeading_ : singleHeading_),
                                    ui::NormalFontSize);
    if (shown) {
        shown = ui::BindPlainLabel(*path_, shaper_, path, ui::NormalFontSize);
    }

    if (shown) {
        shown = ui::SetTextToolTip(*path_, allocator_, shaper_, path);
    }

    InvalidateLayout();
    return shown;
}

void AssetImportOptionsView::SetOnChanged(Delegate<void(bool)>&& callback) noexcept {
    onChanged_ = Move(callback);
}

void AssetImportOptionsView::Detach() noexcept {
    options_ = nullptr;
    onChanged_ = {};
    SetEnabled(false);
}

void AssetImportOptionsView::NotifyChanged() noexcept {
    (void)onChanged_.ExecuteIfBound(CanImport());
}

bool AssetImportOptionsView::CanImport() const noexcept {
    return options_ != nullptr && options_->CanImport();
}

Result<void> AssetImportOptionsView::SetSequence(bool sequence) noexcept {
    if (!sequenceCheck_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    sequence_ = sequence;
    const ui::CheckState state = sequence ? ui::CheckState::Checked : ui::CheckState::Unchecked;
    if (sequenceCheck_->GetState() != state) {
        if (auto set = sequenceCheck_->SetState(state); !set) {
            return set;
        }
    }

    return ShowTarget();
}

Result<void> AssetImportOptionsView::Choose(usize row, usize choice) noexcept {
    if (row >= combos_.Size() || !combos_[row] || choice >= combos_[row]->OptionCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return combos_[row]->Select(static_cast<int32>(choice));
}

Result<void> AssetImportOptionsView::ResetToDefault() noexcept {
    if (!initialized_ || options_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    options_->Reset();
    Result<void> reset = Result<void>::Success();
    for (usize row = 0; reset && row < combos_.Size(); ++row) {
        if (combos_[row]) {
            reset = combos_[row]->Select(static_cast<int32>(options_->rows[row].selected));
        }
    }

    if (reset && canSequence_) {
        reset = SetSequence(defaultSequence_);
    }

    NotifyChanged();
    return reset;
}

StringView AssetImportOptionsView::HeadingShown() const noexcept {
    return heading_ ? heading_->GetText() : StringView{};
}

StringView AssetImportOptionsView::PathShown() const noexcept {
    return path_ ? path_->GetText() : StringView{};
}

ui::CheckBox* AssetImportOptionsView::SequenceCheck() const noexcept {
    return sequenceCheck_.Get();
}

ui::Button* AssetImportOptionsView::ResetButton() const noexcept {
    return reset_.Get();
}

ui::TextComboBox* AssetImportOptionsView::ComboAt(usize row) const noexcept {
    return row < combos_.Size() ? combos_[row].Get() : nullptr;
}

StringView AssetImportOptionsView::NoteShown(usize row) const noexcept {
    return row < notes_.Size() && notes_[row] ? notes_[row]->GetText() : StringView{};
}

usize AssetImportOptionsView::SourceRowCount() const noexcept {
    return sourceRows_.Size();
}

AssetImportSourceRow* AssetImportOptionsView::SourceRowAt(usize index) const noexcept {
    return index < sourceRows_.Size() ? sourceRows_[index].Get() : nullptr;
}

void AssetImportOptionsView::ApplyStyles(const ui::UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    for (const SpacedStack& spaced : stacks_) {
        const float spacing = host.Metric(*spaced.spacing);
        if (spaced.stack->GetSpacing() != spacing) {
            WarnImportOptions(spaced.stack->SetSpacing(spacing), "apply the theme spacing");
        }
    }
}

Vec2 AssetImportOptionsView::ComputeDesiredSize(float) const noexcept {
    // 폭은 고정이다(긴 경로와 이름이 창을 넓히지 않는다).
    return {ImportOptionsWidth, column_ ? column_->GetDesiredSize().y : 0.0f};
}

Result<void> AssetImportOptionsView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!column_) {
        return Result<void>::Success();
    }

    return column_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
