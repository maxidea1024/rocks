#include "AssetBrowserActions.h"

#include "../AssetBrowserLog.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <AssetDatabase/AssetImporter.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Import/ImportProgress.h>

// Asset Browser 임포트의 옵션 창 흐름이다(Docs/Design/RocksStrata 23.10절,
// Docs/Design/Font 14.6절).
namespace rocks::editor {

bool AssetBrowserActions::HasLaterImport(const AssetImporter& importer) const noexcept {
    for (usize at = next_ + 1; at < imports_.Size(); ++at) {
        const AssetBrowserImportItem& item = imports_[at];
        if (!item.covered && item.importer != nullptr &&
            item.importer->Info().id == importer.Info().id) {
            return true;
        }
    }

    return false;
}

Optional<AssetBrowserActions::ImportStep>
AssetBrowserActions::AskImportOptions(const ImportProgress& progress) noexcept {
    AssetBrowserImportItem& item = imports_[next_];
    const StringView source = item.source.View();
    importOptions_.Emplace(allocator_);
    const Span<const AssetImportNumberedFile> frames =
        item.IsSequence() ? item.numberedFiles.View() : Span<const AssetImportNumberedFile>();
    if (auto previewed = session_.PreviewImportOptions(source, *item.importer, frames,
                                                       importOptions_.Value(), report_);
        !previewed) {
        AddImportFailure(source, previewed.Error());
        return ImportStep::Advance;
    }

    // 원본을 읽는 동안 취소했으면 묻지 않는다.
    if (progress.IsCancellationRequested()) {
        return ImportStep::Cancel;
    }

    // 앞 파일의 답을 쓰기로 했으면 묻지 않는다. 답하지 않은 칸이 있으면 앞의 답을 고른 채로 묻는다.
    AssetImportOptionPreview& options = importOptions_.Value();
    if (importMemory_.Apply(*item.importer, options) && importMemory_.Contains(*item.importer) &&
        options.CanImport()) {
        item.optionsChosen = true;
        return {};
    }

    // 확인란을 바꾸면 이름이 바뀐다. 두 이름을 모두 보인다.
    const bool canSequence = item.sequence != nullptr;
    String other(allocator_);
    String otherKey(allocator_);
    if (canSequence) {
        if (auto named = NameImport(item, next_, !item.IsSequence(), other, otherKey); !named) {
            AddImportFailure(source, AssetBrowserImportFailureReason::InvalidName, named.Error(),
                             AssetDiagnosticCode::InvalidPath);
            return ImportStep::Advance;
        }
    }

    AssetBrowserImportOptionsQuestion question;
    question.options = &options;
    question.canSequence = canSequence;
    question.sequence = item.IsSequence();
    question.singlePath = question.sequence ? other.View() : item.target.View();
    question.sequencePath = question.sequence ? item.target.View() : other.View();
    question.singleHeading = (canSequence ? item.single : item.importer)->OptionsHeading();
    question.sequenceHeading = canSequence ? item.sequence->OptionsHeading() : Text();
    question.fileCount = item.numberedFiles.Size();
    question.canApplyToAll = !options.applyToAllLabel.IsEmpty() && HasLaterImport(*item.importer);
    question.applyToAll = question.canApplyToAll && importMemory_.Contains(*item.importer);
    prompter_.ChooseImportOptions(
        question, AssetBrowserPrompter::ImportOptionsCallback::CreateWeakLambda(
                      token_, [this](AssetBrowserImportOptionsAnswer answer) noexcept {
                          AnswerImportOptions(answer);
                      }));
    return ImportStep::Wait;
}

void AssetBrowserActions::AnswerImportOptions(AssetBrowserImportOptionsAnswer answer) noexcept {
    // Cancel은 남은 파일도 그만둔다(23.10절 3 — UE bImportWasCancelled).
    if (!answer.proceed) {
        ContinueImport(AssetBrowserImportChoice::Cancel);
        return;
    }

    AssetBrowserImportItem& item = imports_[next_];
    item.optionsChosen = true;
    if (item.sequence != nullptr && answer.sequence != item.IsSequence()) {
        String target(allocator_);
        String key(allocator_);
        if (auto named = NameImport(item, next_, answer.sequence, target, key); !named) {
            AddImportFailure(item.source.View(), AssetBrowserImportFailureReason::InvalidName,
                             named.Error(), AssetDiagnosticCode::InvalidPath);
            AdvanceImports(ImportStep::Advance);
            RunImports();
            return;
        }

        item.target = rocks::Move(target);
        item.key = rocks::Move(key);
        item.importer = answer.sequence ? item.sequence : item.single;
        UpdateCovered(next_);
    }

    if (!answer.applyToAll) {
        importMemory_.Forget(*item.importer);
    } else if (auto kept = importMemory_.Remember(*item.importer, importOptions_.Value()); !kept) {
        Log::Warning(LogAssetBrowser,
                     "The import options could not be kept for the remaining files ({Error}); they "
                     "are asked again",
                     ErrorCodeName(kept.Error()));
    }

    ContinueImport({});
}

Result<EditorImportChoice>
AssetBrowserActions::ChosenImport(Array<reflection_text::TextAssignment>& options) const noexcept {
    using Out = Result<EditorImportChoice>;
    const AssetBrowserImportItem& item = imports_[next_];
    EditorImportChoice choice;
    if (importOptions_) {
        if (auto listed = importOptions_.Value().Assignments(options); !listed) {
            return Out::Failure(listed.Error());
        }

        choice.importer = item.importer->Info().name;
        choice.options = options.View();
    }

    return Out::Success(choice);
}

} // namespace rocks::editor
