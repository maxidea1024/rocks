#include "AssetBrowserView.h"

#include "../AssetBrowserLog.h"
#include "AssetBrowserDialogPrompter.h"
#include "AssetImportOptionsView.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/TextComboBox.h>

// Asset Browser 본체의 임포트 창 self-test 검사다(Docs/Design/RocksStrata 23.10절 9).
namespace rocks::editor {

namespace {

// 검사용 창의 내용이다. OpenVDB 임포터의 창과 같은 모양이다: 묶음 둘에 형식 칸 하나와 채널 칸
// 넷씩, grid 표다. 검사가 진짜 원본 없이 창을 본다.
constexpr StringView OptionsCheckFormats[] = {"32bit float", "16bit float", "8bit unorm"};
constexpr StringView OptionsCheckSources[] = {
    "<None>", "0. density", "1. temperature_with_a_very_long_grid_name_that_does_not_fit.x"};
constexpr StringView OptionsCheckGroups[] = {"Attributes A", "Attributes B"};
constexpr StringView OptionsCheckChannels[] = {"R", "G", "B", "A"};
constexpr StringView OptionsCheckColumns[] = {"Index", "Name", "Type", "Dimensions"};
constexpr StringView OptionsCheckCells[] = {
    "0.",
    "density",
    "Tree_float_5_4_3",
    "128 x 256 x 128",
    "1.",
    "temperature_with_a_very_long_grid_name_that_does_not_fit",
    "Tree_vec3s_5_4_3",
    "128 x 256 x 128"};
// 묶음 하나의 칸 수와, 첫 채널 칸(처음에 density를 고른다)의 번호다.
constexpr usize OptionsCheckGroupRows = 1 + 4;
constexpr usize OptionsCheckFirstChannel = 1;
constexpr usize OptionsCheckImportButton = 0;
constexpr usize OptionsCheckCancelButton = 1;
constexpr usize OptionsCheckFileCount = 120;
constexpr StringView OptionsCheckSequencePath = "/Game/SelfTestSmoke";
constexpr StringView OptionsCheckSinglePath = "/Game/SelfTestSmoke_0001";
constexpr StringView OptionsCheckCapture = "AssetImportOptionsDialog.ppm";
// 두 번째 창은 글꼴 임포터의 창과 같은 모양이다: 안내가 있는 칸 둘과 "나머지에도 적용"이다.
constexpr StringView OptionsCheckAnswers[] = {"Yes", "No", "Only if Missing"};
constexpr StringView OptionsCheckFaceColumns[] = {"Index", "Family", "Style"};
constexpr StringView OptionsCheckFaceCells[] = {
    "0", "Roboto", "Regular", "1", "Noto Naskh Arabic", "Regular"};
constexpr StringView OptionsCheckFontPath = "/Game/SelfTestFont";
constexpr StringView OptionsCheckNoteCapture = "AssetImportFontOptionsDialog.ppm";

Text OptionsCheckNote() noexcept {
    return Invariant("A font asset groups font faces so that text can use them. Choose No to "
                     "import only the font face and add it to an existing font asset later.");
}

Result<void> AddCheckChoices(AssetImportOptionPreview& preview,
                             Span<const StringView> labels) noexcept {
    Allocator& allocator = preview.rows.GetAllocator();
    AssetImportChoiceList list(allocator);
    for (usize at = 0; at < labels.Size(); ++at) {
        AssetImportChoice choice(allocator);
        choice.label = Text::FromValue(labels[at]);
        // 첫 후보의 값이 비면 데이터를 고르지 않은 것이다.
        auto added = choice.value.TryAssign(at == 0 ? StringView() : labels[at]);
        if (added) {
            added = list.choices.TryPushBack(Move(choice));
        }

        if (!added) {
            return added;
        }
    }

    return preview.choiceLists.TryPushBack(Move(list));
}

Result<void> FillCheckPreview(AssetImportOptionPreview& preview) noexcept {
    preview.title = Invariant("Import Options");
    auto filled = AddCheckChoices(preview, OptionsCheckFormats);
    if (filled) {
        filled = AddCheckChoices(preview, OptionsCheckSources);
    }

    for (const StringView title : OptionsCheckGroups) {
        AssetImportOptionGroup group;
        group.title = Text::FromValue(title);
        group.firstRow = preview.rows.Size();
        group.rowCount = OptionsCheckGroupRows;
        const bool first = group.firstRow == 0;
        if (filled) {
            filled = preview.AddRow("format", {}, 0, 1, false);
        }

        for (const StringView channel : OptionsCheckChannels) {
            if (filled) {
                const bool density = first && preview.rows.Size() == OptionsCheckFirstChannel;
                filled =
                    preview.AddRow(channel, Text::FromValue(channel), 1, density ? 1 : 0, true);
            }
        }

        if (filled) {
            filled = preview.groups.TryPushBack(Move(group));
        }
    }

    preview.table.title = Invariant("Source File Grid Info");
    for (const StringView column : OptionsCheckColumns) {
        if (filled) {
            filled = preview.table.columns.TryPushBack(Text::FromValue(column));
        }
    }

    for (const StringView cell : OptionsCheckCells) {
        if (filled) {
            filled = preview.table.cells.TryPushBack(Text::FromValue(cell));
        }
    }

    return filled;
}

Result<void> FillNotedCheckPreview(AssetImportOptionPreview& preview) noexcept {
    preview.title = Invariant("Font Import Options");
    preview.applyToAllLabel = Invariant("Apply to All Font Files");
    auto filled = AddCheckChoices(preview, OptionsCheckAnswers);
    for (const StringView label : {"Create Font Asset", "One Entry per Face"}) {
        if (filled) {
            filled = preview.AddRow(label, Text::FromValue(label), 0, 1, false);
        }

        if (filled) {
            preview.rows[preview.rows.Size() - 1].note = OptionsCheckNote();
        }
    }

    AssetImportOptionGroup group;
    group.title = Invariant("Font Asset");
    group.rowCount = preview.rows.Size();
    if (filled) {
        filled = preview.groups.TryPushBack(Move(group));
    }

    preview.table.title = Invariant("Faces in the File");
    for (const StringView column : OptionsCheckFaceColumns) {
        if (filled) {
            filled = preview.table.columns.TryPushBack(Text::FromValue(column));
        }
    }

    for (const StringView cell : OptionsCheckFaceCells) {
        if (filled) {
            filled = preview.table.cells.TryPushBack(Text::FromValue(cell));
        }
    }

    return filled;
}

} // namespace

bool AssetBrowserView::CheckImportOptions(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    AssetImportOptionPreview preview(allocator_);
    AssetImportOptionPreview noted(allocator_);
    if (!expect(FillCheckPreview(preview).IsOk() && preview.IsValid() &&
                    FillNotedCheckPreview(noted).IsOk() && noted.IsValid(),
                "the import options of the check are made")) {
        return false;
    }

    AssetBrowserImportOptionsQuestion question;
    question.options = &preview;
    question.singlePath = OptionsCheckSinglePath;
    question.sequencePath = OptionsCheckSequencePath;
    question.singleHeading = Invariant("Import static volume");
    question.sequenceHeading = Invariant("Import volume animation");
    question.fileCount = OptionsCheckFileCount;
    question.canSequence = true;
    question.sequence = true;
    uint32 answers = 0;
    AssetBrowserImportOptionsAnswer answered;
    const auto open = [&]() noexcept -> AssetImportOptionsView* {
        prompter_->ChooseImportOptions(
            question, AssetBrowserPrompter::ImportOptionsCallback::CreateLambda(
                          [&answers, &answered](AssetBrowserImportOptionsAnswer answer) noexcept {
                              ++answers;
                              answered = answer;
                          }));
        return prompter_->OpenImportOptions();
    };

    // 검사가 실패해 창이 남아도 지역 값을 쥔 채 두지 않는다.
    struct CloseGuard {
        AssetBrowserDialogPrompter& prompter;
        ~CloseGuard() noexcept {
            if (ui::CustomDialog* dialog = prompter.OpenDialog()) {
                (void)dialog->Close();
            }
        }
    } guard{*prompter_};
    AssetImportOptionsView* view = open();
    if (!expect(view != nullptr && answers == 0, "the import options window opens")) {
        return false;
    }

    if (context.captureModal.IsBound()) {
        expect(context.captureModal.Execute(OptionsCheckCapture),
               "the import options window is captured");
    }

    expect(view->PathShown() == OptionsCheckSequencePath && view->IsSequence() &&
               view->SequenceCheck()->GetState() == ui::CheckState::Checked,
           "the import options window starts with the sequence");
    expect(view->Choose(OptionsCheckFirstChannel, 0).IsOk() &&
               prompter_->OpenDialog()->PressButton(OptionsCheckImportButton).Error() ==
                   ErrorCode::NotReady &&
               answers == 0,
           "Import is disabled while no source data is chosen");
    expect(view->ResetToDefault().IsOk() && view->SetSequence(false).IsOk() &&
               view->PathShown() == OptionsCheckSinglePath,
           "clearing Import Sequence shows the asset of the single file");
    expect(prompter_->ApplyToAllCheck() == nullptr &&
               prompter_->OpenDialog()->PressButton(OptionsCheckImportButton).IsOk() &&
               answers == 1 && answered.proceed && !answered.sequence && !answered.applyToAll &&
               prompter_->OpenDialog() == nullptr,
           "Import answers with the chosen options and closes the window");

    question = {};
    question.options = &noted;
    question.singlePath = OptionsCheckFontPath;
    question.singleHeading = Invariant("Import font face");
    question.canApplyToAll = true;
    view = open();
    if (expect(view != nullptr, "the import options window opens with notes")) {
        if (context.captureModal.IsBound()) {
            expect(context.captureModal.Execute(OptionsCheckNoteCapture),
                   "the import options window with notes is captured");
        }

        ui::CheckBox* const applyAll = prompter_->ApplyToAllCheck();
        expect(view->NoteShown(0) == OptionsCheckNote().SourcePattern() && applyAll != nullptr &&
                   applyAll->GetState() == ui::CheckState::Unchecked &&
                   applyAll->SetState(ui::CheckState::Checked).IsOk() &&
                   prompter_->OpenDialog()->PressButton(OptionsCheckImportButton).IsOk() &&
                   answers == 2 && answered.proceed && answered.applyToAll,
               "Import answers for the remaining files when the box is checked");
    }

    question.applyToAll = true;
    view = open();
    if (expect(view != nullptr, "the import options window opens again")) {
        const ui::CheckBox* const applyAll = prompter_->ApplyToAllCheck();
        expect(applyAll != nullptr && applyAll->GetState() == ui::CheckState::Checked,
               "the box starts checked when the earlier answer is asked again");
        expect(prompter_->OpenDialog()->PressButton(OptionsCheckCancelButton).IsOk() &&
                   answers == 3 && !answered.proceed,
               "Cancel answers without importing");
    }

    return passed;
}

} // namespace rocks::editor
