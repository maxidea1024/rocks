// 지형 패널의 새 지형 칸(Docs/Design/Terrain 7.9.6절): 만들기와 가져오기 전환, 파일, 크기, 단추,
// 알림.
#include "TerrainPanelLayout.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainNewSizing.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/ErrorHint.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SegmentOption.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

// 칸 안에서 붙어 있는 것 사이와, 단추 줄의 단추 사이의 간격이다.
constexpr float NewCellGap = 4;

constexpr int32 NewSectionSizes[] = {7, 15, 31, 63, 127, 255};
constexpr int32 NewSectionCounts[] = {1, 2};

constexpr TextLiteral NewCreateSourceText = Loc("TerrainEditor.Panel.Source.Create", "Create New");
constexpr TextLiteral NewCreateSourceTip =
    Loc("TerrainEditor.Panel.Source.Create.ToolTip", "Create a new flat terrain.");
constexpr TextLiteral NewImportSourceText =
    Loc("TerrainEditor.Panel.Source.Import", "Import from File");
constexpr TextLiteral NewImportSourceTip =
    Loc("TerrainEditor.Panel.Source.Import.ToolTip", "Create a new terrain from a heightmap file.");
constexpr TextLiteral NewFileHint =
    Loc("TerrainEditor.Panel.File.Hint", "(Please specify a heightmap)");
constexpr TextLiteral NewBrowseText = Invariant("...");
constexpr TextLiteral NewBrowseTip =
    Loc("TerrainEditor.Panel.File.Browse", "Choose a heightmap file.");
constexpr TextLiteral NewFileSizeFormat =
    Loc("TerrainEditor.Panel.FileSize.Option", "{Width}\u00D7{Height}");
constexpr TextLiteral NewFileSizeInvalid = Loc("TerrainEditor.Panel.FileSize.Invalid", "(invalid)");
constexpr TextLiteral NewSectionSizeFormat =
    Loc("TerrainEditor.Panel.SectionSize.Option", "{Quads}\u00D7{Quads} Quads");
constexpr TextLiteral NewOneSectionText =
    Loc("TerrainEditor.Panel.SectionCount.One", "1\u00D71 Section");
constexpr TextLiteral NewFourSectionsText =
    Loc("TerrainEditor.Panel.SectionCount.Four", "2\u00D72 Sections");
constexpr TextLiteral NewTimesText = Invariant("\u00D7");
constexpr TextLiteral NewFillText = Loc("TerrainEditor.Panel.FillWorld", "Fill World");
constexpr TextLiteral NewFillTip =
    Loc("TerrainEditor.Panel.FillWorld.ToolTip",
        "Automatically set the component count such that the terrain fills the entire world (up to "
        "the maximum supported terrain resolution).");
constexpr TextLiteral NewCreateText = Loc("TerrainEditor.Panel.Create", "Create");
constexpr TextLiteral NewCreateTip =
    Loc("TerrainEditor.Panel.Create.ToolTip", "Create a new terrain in the open level.");
constexpr TextLiteral NewFitText = Loc("TerrainEditor.Panel.Fit", "Fit To Data");
constexpr TextLiteral NewFitTip =
    Loc("TerrainEditor.Panel.Fit.ToolTip",
        "Try to find a section size and number of sections that exactly matches the dimensions of "
        "the import data.");
constexpr TextLiteral NewImportText = Loc("TerrainEditor.Panel.Import", "Import");
constexpr TextLiteral NewImportTip =
    Loc("TerrainEditor.Panel.Import.ToolTip",
        "Create a new terrain in the open level from the heightmap file.");

constexpr StringView NewResetScaleTitle("Reset Terrain Scale");
constexpr StringView NewSectionSizeTitle("Change Section Size");
constexpr StringView NewSectionCountTitle("Change Sections Per Component");
constexpr StringView NewCountTitles[] = {"Change Number of Components X",
                                         "Change Number of Components Y"};
constexpr StringView NewResolutionTitles[] = {"Change Terrain Resolution X",
                                              "Change Terrain Resolution Y"};

// 값이 다를 때만 넣는다. 같은 값을 넣으면 고치는 중인 글이 지워진다.
Result<void> ShowNewNumber(ui::NumericEntryBox& box, double value) noexcept {
    const Optional<double> shown = box.Value();
    return shown && *shown == value ? Result<void>::Success() : box.SetValue(value);
}

Text SectionSizeOption(int32 quads) noexcept {
    return NewSectionSizeFormat.Format({{"Quads", quads}});
}

Text SectionCountOption(int32 count) noexcept {
    return Text(count == 1 ? NewOneSectionText : NewFourSectionsText);
}

} // namespace

// --- 만들기와 가져오기 전환

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeSourceSwitch(Allocator& allocator) noexcept {
    auto control = SharedPtr<ui::SegmentedControl>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!control) {
        return ElementResult::Failure(control.Error());
    }

    const ui::SegmentOption options[] = {
        {.value = 0, .text = Text(NewCreateSourceText), .toolTip = Text(NewCreateSourceTip)},
        {.value = 1, .text = Text(NewImportSourceText), .toolTip = Text(NewImportSourceTip)}};
    const uint64 initial[] = {mode_->IsImporting() ? 1u : 0u};
    ui::SegmentedControl& segments = *control.Value();
    if (auto made = segments.Initialize({.options = Span<const ui::SegmentOption>(options),
                                         .initial = Span<const uint64>(initial),
                                         .fontSize = rowUi_.fontSize});
        !made) {
        return ElementResult::Failure(made.Error());
    }

    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    segments.SetOnValueChanged(
        ui::SegmentedControl::ValueHandler::CreateLambda([weak](uint64 value) noexcept {
            if (const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                self && self->mode_ != nullptr) {
                self->mode_->SetImporting(value != 0);
            }
        }));
    return Keep(control.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, target = control.Value().Get()](const TerrainToolSettings&) noexcept {
                        const uint64 value = mode_->IsImporting() ? 1u : 0u;
                        if (!target->HasValue(value)) {
                            LogSync(target->SetValues(Span<const uint64>(&value, 1)));
                        }
                    }));
}

// --- 파일

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakeFileCell(Allocator& allocator) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto hint = SharedPtr<ui::ErrorHint>::TryMake(allocator, allocator, rowUi_.shaper);
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform, false);
    auto browse = MakeButton(allocator, Text(NewBrowseText), Text(NewBrowseTip), false,
                             &TerrainPanelLayout::PressBrowse);
    if (!row || !hint || !box || !browse) {
        return ElementResult::Failure(!row    ? row.Error()
                                      : !hint ? hint.Error()
                                      : !box  ? box.Error()
                                              : browse.Error());
    }

    // 읽는 동안 다시 지은 칸도 지금 설정의 경로로 시작한다.
    shownPath_.Clear();
    auto made = Result<void>::Success();
    Read([&](const TerrainToolSettings& settings) noexcept {
        made = shownPath_.TryAssign(settings.heightmapFile.View());
    });
    if (made) {
        made = hint.Value()->Initialize();
    }

    if (made) {
        made = box.Value()->Initialize(shownPath_.View(), rowUi_.fontSize);
    }

    if (made) {
        made = box.Value()->Editor().SetHintText(Text(NewFileHint));
    }

    if (made) {
        made = box.Value()->SetErrorReporter(hint.Value());
    }

    if (made) {
        made = SetFileToolTip(*box.Value(), allocator);
    }

    if (made) {
        made = row.Value()->TryAddSlot(hint.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = row.Value()->TryAddSlot(box.Value(), {.rule = ui::StackSizeRule::Fill,
                                                     .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = row.Value()->TryAddSlot(
            browse.Value(), {.before = NewCellGap, .alignment = ui::StackAlignment::Center});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    box.Value()->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [weak](StringView text, ui::TextCommitReason reason) noexcept {
                const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                if (self && self->mode_ != nullptr && reason != ui::TextCommitReason::Cleared) {
                    self->ApplyFile(text, reason == ui::TextCommitReason::Enter);
                }
            }));
    return Keep(row.Value(), Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                                 [this, target = box.Value().Get()](
                                     const TerrainToolSettings& settings) noexcept {
                                     SyncFile(settings, *target);
                                 }));
}

Result<void> TerrainPanelLayout::SetFileToolTip(ui::EditableTextBox& box,
                                                Allocator& allocator) noexcept {
    // 좁은 칸에서도 경로 전체를 볼 수 있다.
    return ui::SetTextToolTip(box, allocator, rowUi_.shaper,
                              shownPath_.IsEmpty() ? Text(NewFileHint)
                                                   : Text::FromValue(shownPath_.View()));
}

void TerrainPanelLayout::SyncFile(const TerrainToolSettings& settings,
                                  ui::EditableTextBox& box) noexcept {
    if (mode_->IsReadingImport()) {
        // 고른 경로는 읽기가 끝나야 설정에 들어간다. 그때까지 친 글과 앞 결과를 그대로 둔다.
        return;
    }

    if (settings.heightmapFile.View() != shownPath_.View()) {
        auto shown = shownPath_.TryAssign(settings.heightmapFile.View());
        if (shown) {
            shown = box.Editor().SetText(shownPath_.View());
        }

        if (shown) {
            shown = SetFileToolTip(box, allocator_);
        }

        LogSync(shown);
    }

    const TerrainHeightReading* reading = mode_->ImportReading();
    LogSync(box.SetError(reading != nullptr && reading->report.IsError()
                             ? reading->report.message.Clone()
                             : Text()));
}

void TerrainPanelLayout::ApplyFile(StringView path, bool isForced) noexcept {
    bool isSame = false;
    bool flipY = false;
    Read([&](const TerrainToolSettings& settings) noexcept {
        flipY = settings.flipYAxis;
        // 읽는 중이면 설정에는 아직 앞 파일이 들어 있다.
        isSame = mode_->IsReadingImport() ? mode_->IsImportFor(path, flipY)
                                          : settings.heightmapFile.View() == path;
    });
    if (isForced || !isSame) {
        mode_->ChooseImportFile(path, flipY);
    }
}

void TerrainPanelLayout::PressBrowse() noexcept {
    browse_.ExecuteIfBound();
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeFileSizeCell(Allocator& allocator) noexcept {
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!combo) {
        return ElementResult::Failure(combo.Error());
    }

    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    ui::TextComboBox& box = *combo.Value();
    auto made = box.Initialize(
        {.fontSize = rowUi_.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [weak](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                 if (self && self->mode_ != nullptr && index >= 0 &&
                     cause != ui::SelectionCause::Direct) {
                     self->ApplyFileSize(static_cast<usize>(index));
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([weak](usize index) noexcept {
             const SharedPtr<TerrainPanelLayout> self = weak.Lock();
             const TerrainHeightReading* reading =
                 self && self->mode_ != nullptr ? self->mode_->ImportReading() : nullptr;
             const Span<const TerrainFileSize> sizes =
                 reading != nullptr ? reading->file.Sizes() : Span<const TerrainFileSize>();
             return index < sizes.Size()
                        ? NewFileSizeFormat.Format(
                              {{"Width", sizes[index].width}, {"Height", sizes[index].height}})
                        : Text(NewFileSizeInvalid);
         })});
    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    return Keep(combo.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, target = combo.Value().Get()](const TerrainToolSettings&) noexcept {
                        SyncFileSizes(*target);
                    }));
}

void TerrainPanelLayout::SyncFileSizes(ui::TextComboBox& combo) noexcept {
    if (mode_->IsReadingImport()) {
        return;
    }

    // 항목의 글은 구분용이고 화면 글은 labelFor가 준다. 읽지 못한 파일은 "(invalid)" 하나다.
    const TerrainHeightReading* reading = mode_->ImportReading();
    const Span<const TerrainFileSize> sizes =
        reading != nullptr ? reading->file.Sizes() : Span<const TerrainFileSize>();
    Array<String> texts(allocator_);
    Array<StringView> options(allocator_);
    int32 selected = 0;
    auto made = Result<void>::Success();
    for (usize index = 0; made && index < sizes.Size(); ++index) {
        auto key = TryFormat(allocator_, "{}x{}", sizes[index].width, sizes[index].height);
        made = key ? texts.TryPushBack(Move(key.Value())) : Result<void>::Failure(key.Error());
        if (sizes[index] == reading->size) {
            selected = static_cast<int32>(index);
        }
    }

    bool isSame = combo.OptionCount() == (texts.IsEmpty() ? 1 : texts.Size());
    for (usize index = 0; made && index < texts.Size(); ++index) {
        isSame = isSame && combo.OptionAt(index) == texts[index].View();
        made = options.TryPushBack(texts[index].View());
    }

    if (made && texts.IsEmpty()) {
        isSame = isSame && combo.OptionAt(0) == StringView("invalid");
        made = options.TryPushBack(StringView("invalid"));
    }

    if (made && !isSame) {
        made = combo.SetOptions(options.View());
    }

    if (made && combo.SelectedIndex() != selected) {
        made = combo.Select(selected);
    }

    LogSync(made);
}

void TerrainPanelLayout::ApplyFileSize(usize index) noexcept {
    const TerrainHeightReading* reading = mode_->ImportReading();
    if (reading == nullptr || index >= reading->file.Sizes().Size()) {
        return;
    }

    // 읽기를 시작하면 reading이 사라진다.
    const TerrainFileSize size = reading->file.Sizes()[index];
    if (size != reading->size) {
        mode_->ChooseImportSize(size);
    }
}

// --- 크기

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakeScaleCell(Allocator& allocator) noexcept {
    auto box = SharedPtr<ui::VectorInputBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                      rowUi_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    if (auto made = box.Value()->Initialize(rowUi_.fontSize, {.colorAxisLabels = true}); !made) {
        return ElementResult::Failure(made.Error());
    }

    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    box.Value()->SetOnComponentCommitted(
        Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
            [weak](uint32 axis, double value, ui::SpinCommitReason) noexcept {
                if (const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                    self && self->mode_ != nullptr) {
                    self->ApplyScale(static_cast<int32>(axis), value);
                }
            }));
    return Keep(box.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [target = box.Value().Get()](const TerrainToolSettings& settings) noexcept {
                        const double values[] = {settings.scale.x, settings.scale.y,
                                                 settings.scale.z};
                        for (uint32 axis = 0; axis < 3; ++axis) {
                            const Optional<double> shown = target->Component(axis);
                            if (!shown || *shown != values[axis]) {
                                LogSync(target->SetComponent(axis, values[axis]));
                            }
                        }
                    }));
}

void TerrainPanelLayout::ApplyScale(int32 axis, double value) noexcept {
    // 실패는 문서가 로그로 남긴다. 0은 다른 값이 되므로 바뀐 것이 없어도 칸을 맞춘다.
    (void)mode_->Settings().SetScaleAxis(axis, value);
    SyncCells();
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeSizingCombo(Allocator& allocator, const SizingChoice& choice) noexcept {
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!combo) {
        return ElementResult::Failure(combo.Error());
    }

    // 항목의 글은 구분용이고 화면 글은 labelFor가 준다.
    constexpr StringView Keys[] = {"0", "1", "2", "3", "4", "5"};
    ROCKS_ASSERT(choice.values.Size() <= sizeof(Keys) / sizeof(Keys[0]));
    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    auto made = combo.Value()->Initialize(
        {.options = Span<const StringView>(Keys).Left(choice.values.Size()),
         .fontSize = rowUi_.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [weak, &choice](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                 if (!self || self->mode_ == nullptr || index < 0 ||
                     cause == ui::SelectionCause::Direct) {
                     return;
                 }

                 TerrainSizing sizing = self->Sizing();
                 sizing.*choice.field = choice.values[static_cast<usize>(index)];
                 // 실패는 문서가 로그로 남긴다.
                 (void)self->mode_->Settings().SetSizing(sizing, choice.title);
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
             [&choice](usize index) noexcept { return choice.label(choice.values[index]); })});
    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    return Keep(
        combo.Value(),
        Delegate<void(const TerrainToolSettings&)>::CreateLambda(
            [&choice, target = combo.Value().Get()](const TerrainToolSettings& settings) noexcept {
                const int32 current = settings.Sizing().*choice.field;
                int32 selected = -1;
                for (usize index = 0; index < choice.values.Size(); ++index) {
                    if (choice.values[index] == current) {
                        selected = static_cast<int32>(index);
                    }
                }

                if (target->SelectedIndex() != selected) {
                    LogSync(target->Select(selected));
                }
            }));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeSectionSizeCell(Allocator& allocator) noexcept {
    static constexpr SizingChoice Choice{.values = Span<const int32>(NewSectionSizes),
                                         .label = &SectionSizeOption,
                                         .field = &TerrainSizing::subsectionSizeQuads,
                                         .title = NewSectionSizeTitle};
    return MakeSizingCombo(allocator, Choice);
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeSectionCountCell(Allocator& allocator) noexcept {
    static constexpr SizingChoice Choice{.values = Span<const int32>(NewSectionCounts),
                                         .label = &SectionCountOption,
                                         .field = &TerrainSizing::numSubsections,
                                         .title = NewSectionCountTitle};
    return MakeSizingCombo(allocator, Choice);
}

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakeCountCell(Allocator& allocator) noexcept {
    return MakePairCell(allocator, Pair::Count);
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeResolutionCell(Allocator& allocator) noexcept {
    return MakePairCell(allocator, Pair::Resolution);
}

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakePairCell(Allocator& allocator,
                                                                   Pair pair) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto x = MakePairEntry(allocator, pair, 0);
    auto y = MakePairEntry(allocator, pair, 1);
    auto times = ui::MakePlainLabel(allocator, rowUi_.shaper, Text(NewTimesText), rowUi_.fontSize);
    if (!row || !x || !y || !times) {
        return ElementResult::Failure(!row ? row.Error()
                                      : !x ? x.Error()
                                      : !y ? y.Error()
                                           : times.Error());
    }

    auto made = row.Value()->TryAddSlot(x.Value(), ui::Fill(1));
    if (made) {
        made = row.Value()->TryAddSlot(
            times.Value(),
            {.before = NewCellGap, .after = NewCellGap, .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = row.Value()->TryAddSlot(y.Value(), ui::Fill(1));
    }

    return made ? ElementResult::Success(row.Value()) : ElementResult::Failure(made.Error());
}

Result<SharedPtr<ui::NumericEntryBox>>
TerrainPanelLayout::MakePairEntry(Allocator& allocator, Pair pair, int32 axis) noexcept {
    using Made = Result<SharedPtr<ui::NumericEntryBox>>;
    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform);
    if (!box) {
        return box;
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(rowUi_.fontSize, true);
    if (made) {
        made = entry.SetNumericKind(ui::NumericKind::Int32);
    }

    if (made && pair == Pair::Resolution) {
        made = entry.SetValueRange(static_cast<double>(TerrainNewSizing::MinResolution),
                                   static_cast<double>(TerrainNewSizing::MaxResolution));
        if (made) {
            // 끌기의 범위는 따로 정한다. 정하지 않으면 0부터 100이다.
            made = entry.SetSliderRange(static_cast<double>(TerrainNewSizing::MinResolution),
                                        static_cast<double>(TerrainNewSizing::MaxResolution));
        }
    }

    if (!made) {
        return Made::Failure(made.Error());
    }

    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    const WeakPtr<ui::NumericEntryBox> cell = box.Value();
    const StringView title = pair == Pair::Count ? NewCountTitles[axis] : NewResolutionTitles[axis];
    entry.SetOnDragBegin(Delegate<void()>::CreateLambda([weak, cell, title]() noexcept {
        if (const SharedPtr<TerrainPanelLayout> self = weak.Lock()) {
            self->BeginDrag(cell.Lock(), title);
        }
    }));
    entry.SetOnValueChanged(Delegate<void(double)>::CreateLambda([weak, pair,
                                                                  axis](double value) noexcept {
        // 끌지 않을 때의 값은 확정 알림으로 온다.
        if (const SharedPtr<TerrainPanelLayout> self = weak.Lock(); self && self->IsDragging()) {
            self->ApplyPair(pair, axis, value);
        }
    }));
    entry.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [weak, pair, axis](double value, ui::SpinCommitReason) noexcept {
            if (const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                self && self->mode_ != nullptr) {
                self->ApplyPair(pair, axis, value);
                self->SyncCells();
            }
        }));
    entry.SetOnDragEnd(Delegate<void(double)>::CreateLambda([weak](double) noexcept {
        if (const SharedPtr<TerrainPanelLayout> self = weak.Lock()) {
            self->EndDrag();
        }
    }));
    auto kept = Keep(box.Value(), Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                                      [pair, axis, target = box.Value().Get()](
                                          const TerrainToolSettings& settings) noexcept {
                                          SyncPairEntry(pair, axis, settings.Sizing(), *target);
                                      }));
    return kept ? Move(box) : Made::Failure(kept.Error());
}

void TerrainPanelLayout::SyncPairEntry(Pair pair, int32 axis, const TerrainSizing& sizing,
                                       ui::NumericEntryBox& box) noexcept {
    if (pair == Pair::Resolution) {
        LogSync(ShowNewNumber(box, axis == 0 ? sizing.VertexCountX() : sizing.VertexCountY()));
        return;
    }

    // component 수의 상한은 section 크기에 달렸다.
    const int32 highest = TerrainSizing::MaxComponentCount(sizing.ComponentSizeQuads());
    auto shown = box.SetValueRange(1.0, static_cast<double>(highest));
    if (shown) {
        shown = box.SetSliderRange(1.0, static_cast<double>(highest));
    }

    if (shown) {
        shown = ShowNewNumber(box, axis == 0 ? sizing.componentCountX : sizing.componentCountY);
    }

    LogSync(shown);
}

void TerrainPanelLayout::ApplyPair(Pair pair, int32 axis, double value) noexcept {
    TerrainSizing sizing = Sizing();
    const int32 number = static_cast<int32>(value);
    const int32 count = pair == Pair::Count
                            ? number
                            : TerrainNewSizing::ComponentsFor(number, sizing.ComponentSizeQuads());
    (axis == 0 ? sizing.componentCountX : sizing.componentCountY) = count;
    const StringView title = pair == Pair::Count ? NewCountTitles[axis] : NewResolutionTitles[axis];
    // 실패는 문서가 로그로 남긴다.
    (void)mode_->Settings().SetSizing(sizing, title);
}

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakeTotalCell(Allocator& allocator) noexcept {
    return MakeTextCell(
        allocator, [](const TerrainPanelLayout&, const TerrainToolSettings& settings) noexcept {
            return Text::Integer(static_cast<int64>(settings.componentCount.x) *
                                 settings.componentCount.y);
        });
}

void TerrainPanelLayout::ResetScale() noexcept {
    // X가 Y를 함께 바꾼다. 둘을 undo 하나로 묶는다.
    editor::TransactionScope reset(mode_->Settings().History(), NewResetScaleTitle);
    (void)mode_->Settings().SetScaleAxis(0, TerrainToolSettings::DefaultScale);
    (void)mode_->Settings().SetScaleAxis(2, TerrainToolSettings::DefaultScale);
}

void TerrainPanelLayout::ResetSectionSize() noexcept {
    TerrainSizing sizing = Sizing();
    sizing.subsectionSizeQuads = TerrainSizing::DefaultSubsectionSizeQuads;
    (void)mode_->Settings().SetSizing(sizing, NewSectionSizeTitle);
}

void TerrainPanelLayout::ResetSectionCount() noexcept {
    TerrainSizing sizing = Sizing();
    sizing.numSubsections = TerrainSizing::DefaultNumSubsections;
    (void)mode_->Settings().SetSizing(sizing, NewSectionCountTitle);
}

void TerrainPanelLayout::ResetCount() noexcept {
    TerrainSizing sizing = Sizing();
    sizing.componentCountX = TerrainSizing::DefaultComponentCount;
    sizing.componentCountY = TerrainSizing::DefaultComponentCount;
    (void)mode_->Settings().SetSizing(sizing, "Change Number of Components");
}

// --- 단추

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeNewButtons(Allocator& allocator) noexcept {
    const bool isImporting = shape_.isImporting;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto spacer = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    auto notice = MakeNotice(allocator);
    auto size = isImporting ? MakeButton(allocator, Text(NewFitText), Text(NewFitTip), false,
                                         &TerrainPanelLayout::PressFit)
                            : MakeButton(allocator, Text(NewFillText), Text(NewFillTip), false,
                                         &TerrainPanelLayout::PressFillWorld);
    auto create = MakeButton(allocator, Text(isImporting ? NewImportText : NewCreateText),
                             Text(isImporting ? NewImportTip : NewCreateTip), true,
                             &TerrainPanelLayout::PressCreate);
    if (!stack || !row || !spacer || !notice || !size || !create) {
        return ElementResult::Failure(!stack    ? stack.Error()
                                      : !row    ? row.Error()
                                      : !notice ? notice.Error()
                                      : !spacer ? spacer.Error()
                                      : !size   ? size.Error()
                                                : create.Error());
    }

    auto made = row.Value()->TryAddSlot(spacer.Value(), ui::Fill(1));
    if (made) {
        made = row.Value()->TryAddSlot(size.Value(), {});
    }

    if (made) {
        made = row.Value()->TryAddSlot(create.Value(), {.before = NewCellGap});
    }

    if (made) {
        made = stack.Value()->TryAddSlot(row.Value(), {});
    }

    if (made) {
        made = stack.Value()->TryAddSlot(notice.Value(), {.before = NewCellGap});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    return Keep(stack.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, isImporting, sizeButton = size.Value().Get(),
                     createButton = create.Value().Get()](const TerrainToolSettings&) noexcept {
                        const TerrainHeightReading* reading = mode_->ImportReading();
                        sizeButton->SetEnabled(!isImporting ||
                                               (reading != nullptr && !reading->report.IsError()));
                        createButton->SetEnabled(mode_->CanCreateNewTerrain());
                    }));
}

void TerrainPanelLayout::PressFillWorld() noexcept {
    // 실패는 문서가 로그로 남긴다.
    (void)mode_->Settings().FillWorld();
}

void TerrainPanelLayout::PressFit() noexcept {
    mode_->FitToImport();
}

void TerrainPanelLayout::PressCreate() noexcept {
    mode_->CreateNewTerrain();
}

// --- 알림

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakeNotice(Allocator& allocator) noexcept {
    auto box = SharedPtr<ui::NoticeBox>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    if (auto made = box.Value()->Initialize(
            {.kind = ui::NoticeKind::Warning, .message = {}, .fontSize = rowUi_.fontSize});
        !made) {
        return ElementResult::Failure(made.Error());
    }

    return Keep(box.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, target = box.Value().Get()](const TerrainToolSettings&) noexcept {
                        const Optional<Notice> now = CurrentNotice();
                        target->SetVisibility(now ? ui::Visibility::Visible
                                                  : ui::Visibility::Collapsed);
                        if (!now) {
                            return;
                        }

                        auto shown = target->SetKind(now->kind);
                        if (shown) {
                            shown = target->SetMessage(now->message);
                        }

                        LogSync(shown);
                    }));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
