#include "AssetBrowserActions.h"

#include "../AssetBrowserLog.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <AssetDatabase/DuplicateNameSequence.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Import/ImportProgress.h>
#include <EditorFramework/Import/ImportReport.h>

// Asset Browser 임포트·재임포트 흐름이다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23.4절 세부
// 2–7).
namespace rocks::editor {

namespace {

// 정리한 이름을 담을 builder의 inline 크기다(이름 상한 64 byte에 접두·정리 여유).
constexpr usize ImportNameInlineBytes = 128;
// UTF-8 이어지는 byte(10xxxxxx)를 가리는 표지다.
constexpr uint8 Utf8ContinuationMask = 0xC0u;
constexpr uint8 Utf8ContinuationBits = 0x80u;

// OS 경로의 마지막 구성 요소다('/'·'\' 뒤).
StringView FileNameOf(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/' && path.Data()[at - 1] != '\\') {
        --at;
    }

    return path.SliceBytes(at, path.ByteCount() - at);
}

// 마지막 '.' 확장자를 뗀 줄기다(점이 없으면 그대로, ".png"는 빈 줄기).
StringView StemOf(StringView name) noexcept {
    usize at = name.ByteCount();
    while (at > 0 && name.Data()[at - 1] != '.') {
        --at;
    }

    return at == 0 ? name : name.SliceBytes(0, at - 1);
}

// text를 limit byte 안에서 code point 경계로 자른 길이다.
usize CodePointPrefix(StringView text, usize limit) noexcept {
    if (text.ByteCount() <= limit) {
        return text.ByteCount();
    }

    usize at = limit;
    while (at > 0 &&
           (static_cast<uint8>(text.Data()[at]) & Utf8ContinuationMask) == Utf8ContinuationBits) {
        --at;
    }

    return at;
}

// 이름 끝에서 뗄 글자인지다: '_'와 이름에 쓸 수 없는 ASCII 글자(UE GetVDBSequenceBaseFileName —
// '-'는 이름에 쓸 수 있어 남는다).
bool IsTrimmedNameEnd(char c) noexcept {
    const bool kept = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                      c == '-' || static_cast<uint8>(c) >= 0x80u;
    return !kept;
}

StringView TrimNameEnd(StringView name) noexcept {
    usize bytes = name.ByteCount();
    while (bytes != 0 && IsTrimmedNameEnd(name.Data()[bytes - 1])) {
        --bytes;
    }

    return name.SliceBytes(0, bytes);
}

// 같은 폴더를 '/'와 '\\'로 다르게 적은 경로도 같다고 본다(끌어 놓은 경로와 폴더에서 찾은 경로).
// 한 시퀀스의 이름들은 끝의 번호만 다르므로 뒤에서부터 견준다.
bool SameSourceFile(StringView left, StringView right) noexcept {
    if (left.ByteCount() != right.ByteCount()) {
        return false;
    }

    const auto unified = [](char c) noexcept { return c == '\\' ? '/' : c; };
    for (usize at = left.ByteCount(); at != 0; --at) {
        if (unified(left.Data()[at - 1]) != unified(right.Data()[at - 1])) {
            return false;
        }
    }

    return true;
}

StringView ReasonName(AssetBrowserImportFailureReason reason) noexcept {
    switch (reason) {
    case AssetBrowserImportFailureReason::NoImporter:
        return "no importer";
    case AssetBrowserImportFailureReason::InvalidName:
        return "invalid name";
    case AssetBrowserImportFailureReason::UnsavedEdits:
        return "unsaved edits";
    case AssetBrowserImportFailureReason::Locked:
        return "project locked";
    case AssetBrowserImportFailureReason::Failed:
        return "failed";
    case AssetBrowserImportFailureReason::LeftInTrash:
        return "left in trash";
    }

    return "failed";
}

} // namespace

Result<void> AssetBrowserActions::Import(Span<const StringView> files, StringView targetFolder,
                                         DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::Import, rocks::Move(onDone)); !begun) {
        return begun;
    }

    // 쓸 수 있는 콘텐츠 아래만 받는다(23장 STD52 — 엔진 콘텐츠는 명령 도구로).
    // 대상은 마운트 뿌리("/Game")이거나 그 아래 논리 폴더다(뿌리는 논리 경로가 아니다).
    const ProjectLayout& layout = session_.Layout();
    auto root = layout.ParseMount(targetFolder);
    if (!root) {
        Fail(root.Error(), targetFolder);
        return Result<void>::Success();
    }

    const bool isRoot = root.Value() != AssetMount::None;
    auto folder = isRoot ? Result<LogicalPath>::Failure(ErrorCode::InvalidArgument)
                         : layout.ParsePath(targetFolder);
    const AssetMount mount = folder ? layout.MountOf(folder.Value()) : root.Value();
    if (!session_.CanImport() || !IsEditableContentMount(layout, mount)) {
        Fail(ErrorCode::InvalidArgument, targetFolder);
        return Result<void>::Success();
    }

    const StringView folderText = isRoot ? layout.MountName(mount) : folder.Value().Text();
    if (auto assigned = importFolder_.TryAssign(folderText); !assigned) {
        Fail(assigned.Error(), targetFolder);
        return Result<void>::Success();
    }

    if (auto reserved = imports_.TryReserve(files.Size()); !reserved) {
        Fail(reserved.Error(), targetFolder);
        return Result<void>::Success();
    }

    for (const StringView file : files) {
        if (auto planned = PlanImport(file); !planned) {
            Fail(planned.Error(), file);
            return Result<void>::Success();
        }
    }

    auto group = session_.BeginGroup();
    if (!group) {
        Fail(group.Error(), targetFolder);
        return Result<void>::Success();
    }

    group_ = rocks::Move(group.Value());
    RunImports();
    return Result<void>::Success();
}

usize AssetBrowserActions::CountImportableFiles(const AssetImporterTable& importers,
                                                Span<const String> paths) noexcept {
    usize count = 0;
    for (const String& path : paths) {
        auto extension = Path::Extension(path.View());
        if (extension && !extension.Value().IsEmpty() &&
            importers.FindByExtension(extension.Value()) != nullptr) {
            ++count;
        }
    }

    return count;
}

Result<void> AssetBrowserActions::PlanImport(StringView file) noexcept {
    AssetBrowserImportItem item(allocator_);
    if (auto assigned = item.source.TryAssign(file); !assigned) {
        return assigned;
    }

    // 끌어 놓은 시퀀스의 나머지 파일은 폴더를 다시 읽지 않는다.
    item.covered = IsCovered(file, imports_.Size());
    if (item.covered) {
        return imports_.TryPushBack(rocks::Move(item));
    }

    if (auto inspected = InspectImport(item); !inspected) {
        if (inspected.Error() == ErrorCode::OutOfMemory) {
            return inspected;
        }

        AddImportFailure(file, AssetBrowserImportFailureReason::NoImporter, ErrorCode::Unsupported,
                         AssetDiagnosticCode::UnsupportedSourceFormat);
        return Result<void>::Success();
    }

    if (auto named = NameImport(item, imports_.Size(), item.IsSequence(), item.target, item.key);
        !named) {
        if (named.Error() != ErrorCode::InvalidArgument) {
            return named;
        }

        AddImportFailure(file, AssetBrowserImportFailureReason::InvalidName,
                         ErrorCode::InvalidArgument, AssetDiagnosticCode::InvalidPath);
        return Result<void>::Success();
    }

    return imports_.TryPushBack(rocks::Move(item));
}

Result<void> AssetBrowserActions::InspectImport(AssetBrowserImportItem& item) noexcept {
    AssetImportPreview preview(allocator_);
    if (auto previewed = session_.PreviewImport(item.source.View(), preview); !previewed) {
        return previewed;
    }

    item.importer = preview.importer;
    item.single = preview.single;
    item.sequence = preview.sequence;
    item.numberedFiles = rocks::Move(preview.numberedFiles);
    item.numberedStemBytes = preview.numberedStem.ByteCount();
    return Result<void>::Success();
}

Result<void> AssetBrowserActions::NameImport(const AssetBrowserImportItem& item, usize index,
                                             bool sequence, String& target, String& key) noexcept {
    const StringView file = FileNameOf(item.source.View());
    StringView stem = StemOf(file);
    if (sequence) {
        // 숫자뿐인 이름이면 뗄 것을 떼고 남는 것이 없으므로 번호를 둔다(23.10절 2).
        const StringView base = TrimNameEnd(file.SliceBytes(0, item.numberedStemBytes));
        stem = base.IsEmpty() ? stem : base;
    }

    StringBuilder<ImportNameInlineBytes> cleaned(allocator_);
    if (auto clean = AppendCleanNameComponent(stem, AssetBrowserImportNamePrefix, cleaned);
        !clean) {
        return Result<void>::Failure(clean.Error());
    }

    StringView tidy = cleaned.View();
    if (sequence) {
        // 정리가 끝의 구두점을 '_'로 바꾼다(ASCII가 아닌 구두점 — 앞에서 떼지 않은 것).
        usize bytes = tidy.ByteCount();
        while (bytes != 0 && tidy.Data()[bytes - 1] == '_') {
            --bytes;
        }

        tidy = bytes != 0 ? tidy.SliceBytes(0, bytes) : tidy;
    }

    // 64 byte를 넘으면 code point 경계에서 자른다(23장 STD52 — 해시 접미는 교환 경로만).
    const StringView name = tidy.SliceBytes(0, CodePointPrefix(tidy, MaxNameComponentBytes));
    DuplicateNameSequence names(name);
    String candidate(allocator_);
    String text(allocator_);
    for (uint32 attempt = 0; attempt < MaxDuplicateNameAttempts; ++attempt) {
        // 처음은 파일 이름 그대로다. 복제 규칙은 숫자뿐인 이름을 `_2`부터 준다(UE도 임포트는 파일
        // 이름을 그대로 쓴다).
        auto next = attempt == 0 ? candidate.TryAssign(name) : names.Next(candidate);
        if (!next) {
            return next;
        }

        if (!text.TryAssign(importFolder_.View()) || !text.TryAppend("/") ||
            !text.TryAppend(candidate.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto parsed = ParseLogicalPath(allocator_, text.View());
        if (!parsed) {
            return Result<void>::Failure(parsed.Error());
        }

        // 같은 일괄에서 이미 고른 이름(비교 키)이면 다음 후보다(UE MakeUniqueObjectName).
        bool taken = false;
        for (usize at = 0; at < imports_.Size(); ++at) {
            taken = taken || (at != index && imports_[at].key.View() == parsed.Value().Key());
        }

        if (taken) {
            continue;
        }

        if (!target.TryAssign(parsed.Value().Text()) || !key.TryAssign(parsed.Value().Key())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool AssetBrowserActions::IsCovered(StringView source, usize before) const noexcept {
    for (usize at = 0; at < before; ++at) {
        const AssetBrowserImportItem& item = imports_[at];
        if (item.covered || !item.IsSequence()) {
            continue;
        }

        for (const AssetImportNumberedFile& file : item.numberedFiles) {
            if (SameSourceFile(file.path.View(), source)) {
                return true;
            }
        }
    }

    return false;
}

void AssetBrowserActions::UpdateCovered(usize from) noexcept {
    for (usize at = from + 1; at < imports_.Size(); ++at) {
        imports_[at].covered = IsCovered(imports_[at].source.View(), at);
    }
}

void AssetBrowserActions::RunImports() noexcept {
    // 물음 콜백이 그 자리에서 답했으면(대화상자를 못 연 prompter) 도는 바퀴가 이어 돈다(23.9절 1 —
    // 다시 들어가 두 번째 작업을 열거나 작업 안에서 결과 대화상자를 열지 않게).
    if (importRunning_) {
        importResumePending_ = true;
        return;
    }

    importRunning_ = true;
    {
        // 기다림 없이 도는 이 바퀴의 진행 창이다(23.9절 1 — 물음 대화상자와 겹치지 않게 바퀴마다).
        // 물음 직전에 취소됐으면 남은 파일을 건너뛰므로 작업을 열지 않는다.
        // 앞 항목의 시퀀스에 든 파일은 세지 않는다(끌어 놓은 파일 수만큼 시퀀스의 몫이 줄지 않게).
        const usize count = imports_.Size();
        usize total = 0;
        usize passed = 0;
        bool cancellable = false;
        for (usize at = 0; at < count; ++at) {
            const AssetBrowserImportItem& item = imports_[at];
            total += item.covered ? 0 : 1;
            passed += item.covered || at >= next_ ? 0 : 1;
            cancellable = cancellable || (at >= next_ && item.importer != nullptr &&
                                          item.importer->Info().reportsProgress);
        }

        const bool skipping = importCancelRequested_ && !importAnswered_;
        ImportProgress progress(ImportProgressKind::Import, total, skipping ? total : passed,
                                importProgressWarned_, cancellable);
        usize entered = count;
        while (next_ < count) {
            // 물음에 답한 항목은 취소 요청보다 먼저 마친다(23.9절 3).
            if (!importAnswered_ &&
                (importCancelRequested_ || progress.IsCancellationRequested())) {
                importCancelRequested_ = false;
                progress.MarkCancelled();
                AdvanceImports(ImportStep::Cancel);
                break;
            }

            if (entered != next_ && !imports_[next_].covered) {
                entered = next_;
                progress.EnterItem(StemOf(FileNameOf(imports_[next_].source.View())));
            }

            const ImportStep step = StartImport(progress);
            if (step == ImportStep::Wait) {
                // 콜백이 그 자리에서 답했다.
                if (importResumePending_) {
                    importResumePending_ = false;
                    continue;
                }

                // 물음이 열리기 직전 Cancel은 답한 파일 뒤에 건너뛴다(23.9절 3).
                if (progress.IsCancellationRequested()) {
                    importCancelRequested_ = true;
                    progress.MarkCancelled();
                }

                importRunning_ = false;
                return;
            }

            if (step == ImportStep::Cancel) {
                progress.MarkCancelled();
            }

            AdvanceImports(step);
        }
    }

    importRunning_ = false;
    // 결과 대화상자는 진행 작업을 끝낸 뒤 연다(23.9절 1).
    FinishImports();
}

void AssetBrowserActions::AdvanceImports(ImportStep step) noexcept {
    importOptions_.Reset();
    if (step != ImportStep::Cancel) {
        ++next_;
        return;
    }

    // 지금 파일과 그 뒤를 건너뛴다(이미 한 것은 남는다 — 23장 STD53).
    Log::Info(LogAssetBrowser, "The import was canceled; {Count} remaining file(s) were skipped",
              ImportsFrom(next_));
    next_ = imports_.Size();
}

usize AssetBrowserActions::ImportsFrom(usize from) const noexcept {
    usize count = 0;
    for (usize at = from; at < imports_.Size(); ++at) {
        count += imports_[at].covered ? 0 : 1;
    }

    return count;
}

void AssetBrowserActions::ContinueImport(Optional<AssetBrowserImportChoice> choice) noexcept {
    importAnswered_ = true;
    importChoice_ = choice;
    RunImports();
}

AssetBrowserActions::ImportStep
AssetBrowserActions::StartImport(const ImportProgress& progress) noexcept {
    importAnswered_ = false;
    const Optional<AssetBrowserImportChoice> answered = importChoice_;
    importChoice_.Reset();
    AssetBrowserImportItem& item = imports_[next_];
    if (item.covered) {
        Log::Debug(LogAssetBrowser, "'{Source}' is a frame of a sequence of this import",
                   item.source.View());
        return ImportStep::Advance;
    }

    if (answered) {
        return ApplyImport(answered.Value());
    }

    // 앞 항목의 시퀀스에 들었다가 그 항목이 파일 하나로 바뀌어 따로 가져오게 된 파일이다. 같은
    // 선택을 이어받아 하나로 가져온다(23.10절 1).
    if (item.target.IsEmpty()) {
        Result<void> planned = InspectImport(item);
        if (planned) {
            item.importer = item.single != nullptr ? item.single : item.importer;
            planned = NameImport(item, next_, item.IsSequence(), item.target, item.key);
        }

        if (!planned) {
            const bool nameless = planned.Error() == ErrorCode::InvalidArgument;
            AddImportFailure(item.source.View(),
                             nameless ? AssetBrowserImportFailureReason::InvalidName
                                      : AssetBrowserImportFailureReason::Failed,
                             planned.Error(),
                             nameless ? AssetDiagnosticCode::InvalidPath
                                      : AssetDiagnosticCode::None);
            return ImportStep::Advance;
        }
    }

    // 창이 이름을 바꿀 수 있으므로 충돌보다 먼저 묻는다(23.10절 3).
    if (item.importer->Info().previewsOptions && !item.optionsChosen) {
        return AskImportOptions(progress);
    }

    auto target = ParseLogicalPath(allocator_, item.target.View());
    if (!target) {
        AddImportFailure(item.source.View(), AssetBrowserImportFailureReason::InvalidName,
                         target.Error(), AssetDiagnosticCode::InvalidPath);
        return ImportStep::Advance;
    }

    // 색인 에셋이 아니면 Keep Both 길이다(비었으면 그 경로 그대로, 별칭·디스크·새 패키지 점유면
    // 고유 이름 — 23장 STD53).
    auto entry = session_.Service().Index().FindByPath(target.Value());
    if (!entry) {
        if (entry.Error() == ErrorCode::NotFound) {
            return ApplyImport(AssetBrowserImportChoice::KeepBoth);
        }

        AddImportFailure(item.source.View(), AssetBrowserImportFailureReason::Failed, entry.Error(),
                         entry.Error() == ErrorCode::AlreadyExists
                             ? AssetDiagnosticCode::DuplicatePath
                             : AssetDiagnosticCode::None);
        return ImportStep::Advance;
    }

    // 같은 임포터의 소유 기록이면 Overwrite 갈래다(색인 요약 — 디스크를 읽지 않는다).
    const AssetIndexEntry& found = *entry.Value();
    const bool overwrite = found.importRecord.present && found.importRecord.owner == found.id &&
                           found.importRecord.importerId == item.importer->Info().id;
    const bool remembered =
        allSet_ && (allChoice_ == AssetBrowserImportChoice::KeepBoth ||
                    allChoice_ == AssetBrowserImportChoice::Skip || allOverwrite_ == overwrite);
    if (remembered) {
        return ApplyImport(allChoice_);
    }

    prompter_.ResolveImportConflict(
        {.path = item.target.View(),
         .source = item.source.View(),
         .overwrite = overwrite,
         .more = ImportsFrom(next_ + 1) != 0},
        AssetBrowserPrompter::ImportConflictCallback::CreateWeakLambda(
            token_, [this, overwrite](AssetBrowserImportAnswer answer) noexcept {
                // 첫 단추는 갈래가 정한다(Overwrite·Replace를 바꿔 답해도 보인 단추대로).
                AssetBrowserImportChoice choice = answer.choice;
                if (choice == AssetBrowserImportChoice::Overwrite ||
                    choice == AssetBrowserImportChoice::Replace) {
                    choice = overwrite ? AssetBrowserImportChoice::Overwrite
                                       : AssetBrowserImportChoice::Replace;
                }

                if (answer.applyToAll && choice != AssetBrowserImportChoice::Cancel) {
                    allSet_ = true;
                    allChoice_ = choice;
                    allOverwrite_ = overwrite;
                }

                ContinueImport(choice);
            }));
    return ImportStep::Wait;
}

AssetBrowserActions::ImportStep
AssetBrowserActions::AskImportOptions(const ImportProgress& progress) noexcept {
    const AssetBrowserImportItem& item = imports_[next_];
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
    question.options = &importOptions_.Value();
    question.canSequence = canSequence;
    question.sequence = item.IsSequence();
    question.singlePath = question.sequence ? other.View() : item.target.View();
    question.sequencePath = question.sequence ? item.target.View() : other.View();
    question.singleHeading = (canSequence ? item.single : item.importer)->OptionsHeading();
    question.sequenceHeading = canSequence ? item.sequence->OptionsHeading() : Text();
    question.fileCount = item.numberedFiles.Size();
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

Result<void> AssetBrowserActions::CollectPlannedKeys(Array<StringView>& out) const noexcept {
    if (auto sized = out.TryReserve(imports_.Size()); !sized) {
        return sized;
    }

    // 앞의 것은 이미 임포트했거나(색인이 안다) 실패했고, 시퀀스에 든 파일은 따로 만들지 않는다.
    for (usize at = next_ + 1; at < imports_.Size(); ++at) {
        if (!imports_[at].covered && !imports_[at].key.IsEmpty()) {
            (void)out.TryPushBack(imports_[at].key.View());
        }
    }

    return Result<void>::Success();
}

AssetBrowserActions::ImportStep
AssetBrowserActions::ApplyImport(AssetBrowserImportChoice choice) noexcept {
    const AssetBrowserImportItem& item = imports_[next_];
    const StringView source = item.source.View();
    switch (choice) {
    case AssetBrowserImportChoice::Skip:
        Log::Info(LogAssetBrowser, "Skipped importing '{Source}'; '{Path}' already exists", source,
                  item.target.View());
        return ImportStep::Advance;
    case AssetBrowserImportChoice::Cancel:
        return ImportStep::Cancel;
    case AssetBrowserImportChoice::Overwrite: {
        // 새 원본으로 제자리 재임포트다(id·참조 유지, 기록 없음 — 23장 STD51).
        Array<reflection_text::TextAssignment> options(allocator_);
        auto chosen = ChosenImport(options);
        if (!chosen) {
            AddImportFailure(source, AssetBrowserImportFailureReason::Failed, chosen.Error(),
                             AssetDiagnosticCode::None);
            return ImportStep::Advance;
        }

        auto reimported = session_.Reimport(item.target.View(), source, chosen.Value().options,
                                            DiscardsChanges(mode_), report_);
        if (!reimported) {
            return HandleImportRefusal(reimported.Error(), source, choice);
        }

        result_.changed = true;
        LogImportWarnings(source);
        Log::Info(LogAssetBrowser, "Reimported '{Path}' from '{Source}'", report_.path.View(),
                  source);
        if (!AddSelect(report_.path.View())) {
            Log::Warning(LogAssetBrowser, "The reimported asset '{Path}' could not be selected",
                         report_.path.View());
        }

        return ImportStep::Advance;
    }
    case AssetBrowserImportChoice::Replace:
        break;
    case AssetBrowserImportChoice::KeepBoth: {
        // 이 일괄의 다른 계획 경로는 비워 둔다(곧 쓸 이름 — 23.4절 세부 3).
        Array<StringView> reserved(allocator_);
        if (auto collected = CollectPlannedKeys(reserved); !collected) {
            AddImportFailure(source, AssetBrowserImportFailureReason::Failed, collected.Error(),
                             AssetDiagnosticCode::None);
            return ImportStep::Advance;
        }

        // 비었으면 그 경로 그대로다. FindFreePath는 숫자뿐인 이름을 비었어도 `_2`부터 준다.
        const StringView target = item.target.View();
        auto available = session_.IsPathAvailable(target, report_);
        if (!available) {
            AddImportFailure(source, available.Error());
            return ImportStep::Advance;
        }

        String free(allocator_);
        if (auto found = available.Value()
                             ? free.TryAssign(target)
                             : session_.FindFreePath(target, reserved.View(), free, report_);
            !found) {
            AddImportFailure(source, found.Error());
            return ImportStep::Advance;
        }

        if (free.View() != item.target.View()) {
            Log::Info(LogAssetBrowser, "'{Path}' is taken; importing '{Source}' as '{New}'",
                      item.target.View(), source, free.View());
        }

        if (auto imported = ImportAt(free.View()); !imported) {
            if (imported.Error() == ErrorCode::Cancelled) {
                return ImportStep::Cancel;
            }

            AddImportFailure(source, imported.Error());
        }

        return ImportStep::Advance;
    }
    }

    // Replace: 옛 에셋을 휴지통으로 보내고(같은 묶음 — 되돌리기 하나) 같은 경로에 새로 임포트한다.
    // 참조자 등으로 삭제가 거부되면 새 임포트를 하지 않는다(23장 STD53).
    const AssetDeleteMode mode =
        DiscardsChanges(mode_) ? AssetDeleteMode::DiscardChanges : AssetDeleteMode::Normal;
    auto deleted = session_.Delete(item.target.View(), mode, report_);
    if (!deleted) {
        return HandleImportRefusal(deleted.Error(), source, choice);
    }

    result_.changed = true;
    const bool recorded = report_.recorded;
    String trash(allocator_);
    if (!trash.TryAssign(report_.trashFile.View())) {
        Log::Warning(LogAssetBrowser, "The trash path of the replaced asset '{Path}' is not kept",
                     item.target.View());
    }

    auto imported = ImportAt(item.target.View());
    if (imported) {
        return ImportStep::Advance;
    }

    // 진행 창에서 취소한 임포트는 실패 줄을 남기지 않는다(옛 에셋은 되살린다).
    const bool cancelled = imported.Error() == ErrorCode::Cancelled;
    const ImportStep next = cancelled ? ImportStep::Cancel : ImportStep::Advance;
    // 새 임포트가 실패하면 옛 에셋을 되살리고 그 삭제 단계를 대기 기록에서 뺀다(옛 에셋만 사라지지
    // 않게). 실패 줄은 새 임포트의 사유다.
    const bool locked = imported.Error() == ErrorCode::Busy && !report_.unsavedEdits &&
                        report_.diagnostic.code == AssetDiagnosticCode::None;
    const AssetBrowserImportFailureReason reason =
        locked ? AssetBrowserImportFailureReason::Locked : AssetBrowserImportFailureReason::Failed;
    const AssetDiagnosticCode diagnostic = report_.diagnostic.code;
    if (!recorded) {
        // 휴지통 파일이 있는데 단계가 기록되지 않았으면(기록 할당 실패) 되살릴 길이 없으니 휴지통
        // 경로를 알린다. 휴지통 파일도 없으면 되살릴 것이 없다.
        if (!trash.IsEmpty()) {
            Log::Error(LogAssetBrowser,
                       "The import of '{Source}' failed and the replaced asset '{Path}' was not "
                       "recorded for undo; it stays in the trash at '{Trash}'",
                       source, item.target.View(), trash.View());
            AddImportFailure(source, AssetBrowserImportFailureReason::LeftInTrash, imported.Error(),
                             diagnostic, trash.View());
            return next;
        }

        Log::Warning(LogAssetBrowser,
                     "The import of '{Source}' failed and the replaced asset '{Path}' left nothing "
                     "to restore",
                     source, item.target.View());
        if (!cancelled) {
            AddImportFailure(source, reason, imported.Error(), diagnostic);
        }

        return next;
    }

    if (auto reverted = session_.RevertGroupStep(report_); !reverted) {
        Log::Error(LogAssetBrowser,
                   "The import of '{Source}' failed and the replaced asset '{Path}' could not be "
                   "restored ({Error}); it stays in the trash at '{Trash}'",
                   source, item.target.View(), ErrorCodeName(reverted.Error()), trash.View());
        AddImportFailure(source, AssetBrowserImportFailureReason::LeftInTrash, imported.Error(),
                         diagnostic, trash.View());
        return next;
    }

    Log::Info(
        LogAssetBrowser,
        "The import of '{Source}' ended with {Error}; the replaced asset '{Path}' was restored",
        source, ErrorCodeName(imported.Error()), item.target.View());
    if (!cancelled) {
        AddImportFailure(source, reason, imported.Error(), diagnostic);
    }

    return next;
}

Result<void> AssetBrowserActions::ImportAt(StringView target) noexcept {
    const StringView source = imports_[next_].source.View();
    Array<reflection_text::TextAssignment> options(allocator_);
    auto chosen = ChosenImport(options);
    if (!chosen) {
        return Result<void>::Failure(chosen.Error());
    }

    Array<StringView> planned(allocator_);
    if (auto collected = CollectPlannedKeys(planned); !collected) {
        return collected;
    }

    chosen.Value().reservedKeys = planned.View();
    if (auto imported = session_.Import(source, target, chosen.Value(), report_); !imported) {
        return imported;
    }

    result_.changed = true;
    LogImportWarnings(source);
    Log::Info(LogAssetBrowser, "Imported '{Source}' to '{Path}'", source, report_.path.View());
    if (!AddSelect(report_.path.View())) {
        Log::Warning(LogAssetBrowser, "The imported asset '{Path}' could not be selected",
                     report_.path.View());
    }

    // 함께 만든 독립 에셋도 고른다(Docs/Design/Font 14.3절 5항).
    for (usize at = report_.imported.Size() - report_.companionCount; at < report_.imported.Size();
         ++at) {
        const StringView path = report_.imported[at].View();
        Log::Info(LogAssetBrowser, "Created '{Path}' with '{Source}'", path, source);
        if (!AddSelect(path)) {
            Log::Warning(LogAssetBrowser, "The created asset '{Path}' could not be selected", path);
        }
    }

    return Result<void>::Success();
}

AssetBrowserActions::ImportStep
AssetBrowserActions::HandleImportRefusal(ErrorCode error, StringView source,
                                         AssetBrowserImportChoice choice) noexcept {
    // 세션은 거부 전에 아무것도 닫지 않는다 — 버리기를 한 번 묻고 예면 다시 한다(23.4절 세부 5).
    if (report_.unsavedEdits && !DiscardsChanges(mode_) && !discardAsked_) {
        discardAsked_ = true;
        prompter_.ConfirmDiscard(
            1, AssetBrowserPrompter::ConfirmCallback::CreateWeakLambda(
                   token_, [this, choice](bool discard) noexcept {
                       if (discard) {
                           mode_ = AssetDeleteMode::DiscardChanges;
                       }

                       // paths_의 에셋을 고치는 동작이다(Import는 imports_의 파일이다).
                       const bool reimport = action_ != AssetBrowserActionKind::Import;
                       if (!discard) {
                           const StringView declined =
                               reimport ? paths_[next_].View() : imports_[next_].source.View();
                           AddImportFailure(declined, AssetBrowserImportFailureReason::UnsavedEdits,
                                            ErrorCode::Busy, AssetDiagnosticCode::None);
                       }

                       // 예면 바퀴가 그 항목을 다시 한다(진행 창 안에서 — 23.9절 1).
                       if (reimport) {
                           importAnswered_ = discard;
                           next_ += discard ? 0 : 1;
                           RunReimports();
                           return;
                       }

                       if (discard) {
                           ContinueImport(choice);
                           return;
                       }

                       AdvanceImports(ImportStep::Advance);
                       RunImports();
                   }));
        return ImportStep::Wait;
    }

    // 진행 창에서 취소했다(실패가 아니다).
    if (error == ErrorCode::Cancelled) {
        return ImportStep::Cancel;
    }

    if (report_.unsavedEdits) {
        AddImportFailure(source, AssetBrowserImportFailureReason::UnsavedEdits, error,
                         AssetDiagnosticCode::None);
        return ImportStep::Advance;
    }

    AddImportFailure(source, error);
    return ImportStep::Advance;
}

void AssetBrowserActions::AddImportFailure(StringView source, ErrorCode error) noexcept {
    // 쓰기 잠금(BeginWrite)의 Busy는 진단도 편집 표지도 없다(Classify와 같다).
    const bool locked = error == ErrorCode::Busy && !report_.unsavedEdits &&
                        report_.diagnostic.code == AssetDiagnosticCode::None;
    AddImportFailure(source,
                     locked ? AssetBrowserImportFailureReason::Locked
                            : AssetBrowserImportFailureReason::Failed,
                     error, report_.diagnostic.code);
}

void AssetBrowserActions::AddImportFailure(StringView source,
                                           AssetBrowserImportFailureReason reason, ErrorCode error,
                                           AssetDiagnosticCode diagnostic,
                                           StringView detail) noexcept {
    Log::Warning(
        LogAssetBrowser,
        "The Asset Browser could not {Action} '{Source}' ({Reason}: {Error}, {Diagnostic})",
        action_ == AssetBrowserActionKind::Reimport ? StringView("reimport") : StringView("import"),
        source, ReasonName(reason), ErrorCodeName(error),
        StringView(AssetDiagnosticName(diagnostic)));
    AssetBrowserImportFailure failure(allocator_);
    failure.reason = reason;
    failure.error = error;
    failure.diagnostic = diagnostic;
    if (!failure.source.TryAssign(source) || !failure.detail.TryAssign(detail) ||
        !importFailures_.TryPushBack(rocks::Move(failure))) {
        Log::Warning(LogAssetBrowser, "The failure of '{Source}' could not be listed", source);
    }
}

void AssetBrowserActions::LogImportWarnings(StringView source) noexcept {
    (void)editor::LogImportWarnings(source, report_.warnings.View());
}

void AssetBrowserActions::FinishImports() noexcept {
    // 물음 답 Cancel로 끝났으면 바퀴가 기억한 취소 요청이 남을 수 있다.
    importCancelRequested_ = false;
    importAnswered_ = false;
    importChoice_.Reset();
    if (!importFailures_.IsEmpty()) {
        const usize count = importFailures_.Size();
        const usize shown =
            count < AssetBrowserReferencerListLimit ? count : AssetBrowserReferencerListLimit;
        prompter_.ShowImportFailures(
            {.action = action_,
             .failures = Span<const AssetBrowserImportFailure>(importFailures_.Data(), shown),
             .hidden = count - shown});
    }

    Finish();
}

Result<void> AssetBrowserActions::Reimport(Span<const StringView> paths,
                                           DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::Reimport, rocks::Move(onDone)); !begun) {
        return begun;
    }

    if (auto copied = CopyPaths(paths); !copied) {
        Fail(copied.Error(), paths.IsEmpty() ? StringView() : paths[0]);
        return Result<void>::Success();
    }

    RunReimports();
    return Result<void>::Success();
}

Result<void> AssetBrowserActions::ReimportWithFile(StringView path, StringView file,
                                                   DoneCallback&& onDone) noexcept {
    return ReadFileInto(AssetBrowserActionKind::Reimport, path, file, rocks::Move(onDone));
}

Result<void> AssetBrowserActions::ImportInto(StringView path, StringView file,
                                             DoneCallback&& onDone) noexcept {
    return ReadFileInto(AssetBrowserActionKind::ImportInto, path, file, rocks::Move(onDone));
}

Result<void> AssetBrowserActions::ReadFileInto(AssetBrowserActionKind action, StringView path,
                                               StringView file, DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(action, rocks::Move(onDone)); !begun) {
        return begun;
    }

    const StringView one[] = {path};
    auto copied = CopyPaths(one);
    if (!copied || !reimportFile_.TryAssign(file)) {
        Fail(copied ? ErrorCode::OutOfMemory : copied.Error(), path);
        return Result<void>::Success();
    }

    RunReimports();
    return Result<void>::Success();
}

void AssetBrowserActions::RunReimports() noexcept {
    // 재임포트는 기록하지 않으므로 묶음을 열지 않는다(23.4절 세부 7). 진행 창은 임포트와 같다
    // (23.9절 — 바퀴마다, 파일 사이 취소, 그 자리 답은 도는 바퀴가 이어 돈다).
    if (importRunning_) {
        importResumePending_ = true;
        return;
    }

    importRunning_ = true;
    {
        const usize count = paths_.Size();
        bool cancellable = false;
        for (usize at = next_; at < count && !cancellable; ++at) {
            cancellable = session_.ReimportReportsProgress(paths_[at].View());
        }

        const bool skipping = importCancelRequested_ && !importAnswered_;
        ImportProgress progress(
            action_ == AssetBrowserActionKind::ImportInto ? ImportProgressKind::Import
                                                          : ImportProgressKind::Reimport,
            count, skipping ? count : next_, importProgressWarned_, cancellable);
        const auto skipRest = [this, count, &progress]() noexcept {
            progress.MarkCancelled();
            Log::Info(LogAssetBrowser,
                      "The {Operation} was canceled; {Count} remaining asset(s) were skipped",
                      action_ == AssetBrowserActionKind::ImportInto ? StringView("import")
                                                                    : StringView("reimport"),
                      count - next_);
            next_ = count;
        };
        usize entered = count;
        while (next_ < count) {
            if (!importAnswered_ &&
                (importCancelRequested_ || progress.IsCancellationRequested())) {
                importCancelRequested_ = false;
                skipRest();
                break;
            }

            importAnswered_ = false;
            if (entered != next_) {
                entered = next_;
                progress.EnterItem(FileNameOf(paths_[next_].View()));
            }

            const ImportStep step = ReimportCurrent();
            if (step == ImportStep::Wait) {
                // 콜백이 그 자리에서 답했다.
                if (importResumePending_) {
                    importResumePending_ = false;
                    continue;
                }

                if (progress.IsCancellationRequested()) {
                    importCancelRequested_ = true;
                    progress.MarkCancelled();
                }

                importRunning_ = false;
                return;
            }

            if (step == ImportStep::Cancel) {
                skipRest();
                break;
            }

            ++next_;
        }
    }

    importRunning_ = false;
    FinishImports();
}

AssetBrowserActions::ImportStep AssetBrowserActions::ReimportCurrent() noexcept {
    const StringView path = paths_[next_].View();
    auto reimported =
        session_.Reimport(path, reimportFile_.View(), DiscardsChanges(mode_), report_);
    if (reimported) {
        result_.changed = true;
        LogImportWarnings(reimportFile_.IsEmpty() ? path : reimportFile_.View());
        if (reimportFile_.IsEmpty()) {
            Log::Info(LogAssetBrowser, "Reimported '{Path}'", report_.path.View());
        } else if (action_ == AssetBrowserActionKind::ImportInto) {
            Log::Info(LogAssetBrowser, "Imported '{Source}' into '{Path}'", reimportFile_.View(),
                      report_.path.View());
        } else {
            Log::Info(LogAssetBrowser, "Reimported '{Path}' from '{Source}'", report_.path.View(),
                      reimportFile_.View());
        }

        if (!AddSelect(report_.path.View())) {
            Log::Warning(LogAssetBrowser, "The reimported asset '{Path}' could not be selected",
                         report_.path.View());
        }

        return ImportStep::Advance;
    }

    return HandleImportRefusal(reimported.Error(), path, AssetBrowserImportChoice::Overwrite);
}

} // namespace rocks::editor
