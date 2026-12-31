#include "EditorAssetImportSupport.h"
#include "ImportStateStep.h"

#include <AssetDatabase/AssetReimportObserver.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/AssetImporterSwitch.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/EditorBackendLog.h>
#include <Projects/ProjectPluginSet.h>
#include <ReflectionText/TextDiagnostics.h>

// 열린 채 재임포트의 세션 진입점이다(Docs/Design/MeshEditor 10.11절). 차례: 앞검사 → 쓰기 구간 →
// 열린 목록 → Transaction → 앞 편집 → 서비스(쓰기 직전마다 값 기록) → 뒤 편집 → 임포트 상태 단계 →
// 닫기. 실패하면 되돌리고 이번에 연 패키지를 닫는다.
namespace rocks::editor {

namespace {

// 서비스가 이미 있던 객체를 쓰기 직전에 그 값을 열린 Transaction에 기록한다.
class ReimportRecorder final : public AssetReimportObserver {
public:
    explicit ReimportRecorder(TransactionHistory& history) noexcept : history_(history) {
    }

    Result<void> OnBeforeWrite(AssetId, ObjectHandle object) noexcept override {
        return history_.RecordObject(object);
    }

private:
    TransactionHistory& history_;
};

// 실패한 재임포트를 처음으로 돌린다: 값을 되돌리고 이번에 연·만든 패키지를 닫는다. 되돌리지
// 못했으면 닫지 않는다(고친 내용을 조용히 버리지 않는다). withdrawn은 빠져 있던 새 패키지다. 다시
// 쓰면서 보통의 새 패키지가 됐을 수 있으므로 그때로 돌린다.
void RestoreFailedReimport(TransactionHistory& history, uint64 transaction, EditorPackageSet& set,
                           Span<const AssetId> before, Span<const WithdrawnPackage> withdrawn,
                           StringView title, StringView path) noexcept {
    if (!CancelFailedEdit(history, transaction, title)) {
        Log::Error(LogEditorBackend,
                   "The packages opened by the failed reimport of '{Path}' stay open", path);
        return;
    }

    for (const WithdrawnPackage& each : withdrawn) {
        (void)set.WithdrawUnsaved(each.id, each.edited);
    }

    if (auto closed = set.CloseTemporary(before); !closed) {
        Log::Error(LogEditorBackend,
                   "The packages opened by the failed reimport of '{Path}' could not be closed "
                   "({Error})",
                   path, ErrorCodeName(closed.Error()));
    }
}

} // namespace

Result<void> EditorAssetSession::ReimportOpen(StringView path, StringView newSource,
                                              Span<const reflection_text::TextAssignment> options,
                                              const AssetImporterSwitch& change,
                                              AssetEditing& editing,
                                              AssetOperationReport& report) noexcept {
    report.Clear();
    if (!CanImport() || &editing.Set() != &Packages()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto target = ParseImportPath(layout_, path, report);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (auto idle = editing.CheckIdle(); !idle) {
        report.editInProgress = idle.Error() == ErrorCode::Busy;
        return idle;
    }

    // 문서가 모르는 끌기(InteractiveEdit)가 열려 있으면 기록할 수 없다 — 아무것도 열기 전에
    // 거부한다.
    if (auto entered = editing.History().CheckCommandEntry(); !entered) {
        report.editInProgress = entered.Error() == ErrorCode::Busy;
        return entered;
    }

    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    // 실패하면 여기 없는 패키지를 닫는다.
    EditorPackageSet& set = Packages();
    Array<AssetId> before(*allocator_);
    if (auto listed = set.CollectOpen(before); !listed) {
        return listed;
    }

    Array<WithdrawnPackage> withdrawn(*allocator_);
    for (usize at = 0; at < set.Count(); ++at) {
        const EditorPackageInfo& info = set.At(at);
        if (info.withdrawn) {
            if (auto pushed =
                    withdrawn.TryPushBack(WithdrawnPackage{info.id, info.withdrawnEdited});
                !pushed) {
                return pushed;
            }
        }
    }

    String title(*allocator_);
    Result<void> named = title.TryAssign(change.title.IsEmpty() ? "Reimport " : change.title);
    if (named && change.title.IsEmpty()) {
        named = title.TryAppend(target.Value().Name());
    }

    if (!named) {
        return named;
    }

    auto step = UniquePtr<ImportStateStep>::TryMake(*allocator_, *allocator_, set);
    if (!step) {
        return Result<void>::Failure(step.Error());
    }

    if (auto kept = step.Value()->KeepWithdrawn(withdrawn.View()); !kept) {
        return kept;
    }

    TransactionHistory& history = editing.History();
    auto begun = history.Begin(title.View());
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    // 성공한 뒤 기록이 실패하지 않게 단계 자리를 먼저 잡는다.
    const uint64 transaction = begun.Value();
    const auto restore = [&]() noexcept {
        RestoreFailedReimport(history, transaction, set, before.View(), withdrawn.View(),
                              title.View(), target.Value().Text());
    };
    if (auto reserved = history.ReserveStructural(); !reserved) {
        restore();
        return reserved;
    }

    const AssetImportSourceInput replacement[] = {{StringView(), newSource}};
    const bool replace = !newSource.IsEmpty();
    reflection_text::TextDiagnostics diagnostics(*allocator_);
    AssetReimportOpenResult result(*allocator_);
    ReimportRecorder recorder(history);
    Result<void> done =
        change.edits != nullptr ? change.edits->BeforeImport(history) : Result<void>::Success();
    if (done) {
        done = service_->ReimportOpen(scope.Value().Lock(), target.Value().Text(),
                                      replace ? Span<const AssetImportSourceInput>(replacement)
                                              : Span<const AssetImportSourceInput>(),
                                      options, recorder, diagnostics, result, &report.warnings,
                                      &report.diagnostic, replace, change.importer);
    }

    if (done) {
        step.Value()->Assign(result);
        ImportStateStep& states = *step.Value();
        if (change.edits != nullptr) {
            done = change.edits->AfterImport(history);
        }

        // 고친 패키지가 모두 적힌 뒤의 단계라 통지 한 번에 다 실린다(문서·미리보기가 다시 읽는다).
        UniquePtr<StructuralStep> owned = rocks::Move(step.Value());
        if (done) {
            done = history.RecordStructural(owned);
        }

        if (!done) {
            states.Revert();
        }
    }

    if (!done) {
        history.CancelReservation(1);
        restore();
        if (report.diagnostic.code == AssetDiagnosticCode::UnsupportedSourceFormat) {
            if (auto entry = service_->Index().FindByPath(target.Value()); entry) {
                DescribeRefusedImporter(path, entry.Value()->id, report);
            }
        }

        return done;
    }

    if (auto ended = history.End(transaction); !ended) {
        Log::Error(LogEditorBackend, "The reimport transaction could not be closed ({Error})",
                   ErrorCodeName(ended.Error()));
    }

    if (auto taken = TakeImportResult(result.imported, report, nullptr); !taken) {
        Log::Warning(LogEditorBackend,
                     "The reimport of '{Path}' succeeded but its result could not be reported "
                     "({Error})",
                     target.Value().Text(), ErrorCodeName(taken.Error()));
    }

    return Result<void>::Success();
}

Result<void> EditorAssetSession::ReimportStatus(StringView path, AssetImportStatus& out,
                                                AssetOperationReport& report) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto target = ParseImportPath(layout_, path, report);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    // 저장하지 않은 재임포트가 원본을 바꿨을 수 있다 — 열려 있으면 메모리의 기록을 본다. 연 뒤에
    // 이름이 바뀌었을 수 있으므로 경로는 색인으로 푼다. 같은 경로 둘·없음은 서비스가 진단한다.
    if (auto entry = service_->Index().FindByPath(target.Value()); entry) {
        const AssetId id = entry.Value()->id;
        if (Packages().Find(id) != nullptr) {
            auto shown = service_->OpenImportStatus(id, out, &report.diagnostic,
                                                    AssetImportSourceCheck::Presence);
            if (shown) {
                DescribeMissingImporter(out, report);
            }

            return shown;
        }
    }

    auto shown = service_->ImportStatus(path, out, &report.warnings, &report.diagnostic,
                                        AssetImportSourceCheck::Presence);
    if (shown) {
        DescribeMissingImporter(out, report);
    }

    return shown;
}

void EditorAssetSession::SetPlugins(const ProjectPluginSet& plugins,
                                    const ModuleLoader& modules) noexcept {
    plugins_ = &plugins;
    modules_ = &modules;
    pluginTypesRead_ = false;
}

Optional<PluginTypeOwner> EditorAssetSession::FindPluginType(const TypeId& type) noexcept {
    if (type == TypeId{} || plugins_ == nullptr) {
        return {};
    }

    if (!pluginTypesRead_) {
        pluginTypesRead_ = static_cast<bool>(pluginTypes_.Read(*plugins_, *modules_));
    }

    return pluginTypes_.Find(type);
}

StringView EditorAssetSession::ProjectFile() const noexcept {
    return plugins_ != nullptr ? plugins_->ProjectFile() : StringView();
}

bool EditorAssetSession::CanPickSource(const AssetImportStatus& status) const noexcept {
    const AssetImporter* importer =
        importers_ != nullptr ? importers_->FindById(status.importerId) : nullptr;
    return importer != nullptr && (!importer->Info().extensions.IsEmpty() ||
                                   !importer->Info().readableExtensions.IsEmpty());
}

void EditorAssetSession::DescribeRefusedImporter(StringView path, AssetId id,
                                                 AssetOperationReport& report) noexcept {
    // 까닭을 알리는 재료일 뿐이라 기록을 읽지 못해도 거부는 같다.
    AssetImportStatus status(*allocator_);
    const auto shown =
        Packages().Find(id) != nullptr
            ? service_->OpenImportStatus(id, status, nullptr, AssetImportSourceCheck::Presence)
            : service_->ImportStatus(path, status, nullptr, nullptr,
                                     AssetImportSourceCheck::Presence);
    if (shown) {
        DescribeMissingImporter(status, report);
    }
}

void EditorAssetSession::DescribeMissingImporter(const AssetImportStatus& status,
                                                 AssetOperationReport& report) noexcept {
    MissingImporter& missing = report.missingImporter;
    missing.Clear();
    if (!status.Owned() || status.importer != AssetDiagnosticCode::UnsupportedSourceFormat) {
        return;
    }

    missing.isMissing = true;
    // 이름을 옮기지 못하면 이름 없이 알린다.
    (void)missing.importer.TryAssign(status.importerName.View());
    const Optional<PluginTypeOwner> owner = FindPluginType(status.optionsType);
    if (owner.HasValue() && missing.plugin.TryAssign(owner->pluginTitle)) {
        missing.state = owner->state;
    }
}

} // namespace rocks::editor
