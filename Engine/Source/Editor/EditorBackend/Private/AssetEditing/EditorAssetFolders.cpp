#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/EditorBackendLog.h>
#include <Platform/File.h>

// 에디터 에셋 세션의 폴더 만들기·지우기다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.12절 3 —
// Asset Browser New Folder, Docs/Design/RocksStrata 36.3절 11 — 폴더 삭제).
namespace rocks::editor {

Result<void> EditorAssetSession::AddFolder(StringView path) noexcept {
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 쓰기 구간이 쌓인 감시 변경을 먼저 반영한다(디스크에 이미 생긴 폴더를 기록으로 본다).
    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    return Service().Index().AddFolder(*files_, path);
}

Result<void> EditorAssetSession::RemoveFolder(StringView path,
                                              AssetOperationReport& report) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto removed = RemoveFolderStep(path, false, report); !removed) {
        return removed;
    }

    Record(AssetOperationKind::RemoveFolder, report.path.View(), false, report);
    return Result<void>::Success();
}

Result<void> EditorAssetSession::RemoveFolderStep(StringView path, bool replay,
                                                  AssetOperationReport& report) noexcept {
    report.Clear();
    auto folder = layout_.ParsePath(path);
    if (!folder) {
        if (folder.Error() == ErrorCode::InvalidArgument) {
            report.diagnostic.code = AssetDiagnosticCode::InvalidPath;
        }

        return Result<void>::Failure(folder.Error());
    }

    // 묶음 되돌리기(RevertGroupStep)도 여기로 오므로 스스로 쓰기 구간을 연다(겹쳐도 된다).
    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    // 색인에 없는 열린 패키지(저장하지 않은 새 패키지·missing)가 그 아래에 있으면 비지 않았다.
    auto owner = Packages().FindPathOwner(folder.Value(), AssetId{}, true);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    if (!owner.Value().IsNull()) {
        report.id = owner.Value();
        (void)report.path.TryAssign(folder.Value().Text());
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // report.path는 지운 기록의 이름이다(대소문자만 다른 path여도 undo가 원래 이름으로 만든다).
    auto removed = Service().Index().RemoveFolder(*files_, folder.Value().Text(), &report.path);
    if (!removed && report.path.IsEmpty()) {
        (void)report.path.TryAssign(folder.Value().Text());
    }

    // 다시 하기인데 기록이 이미 없으면(밖에서 지워 감시가 뺐다) 목표가 이뤄졌다.
    if (!removed && replay && removed.Error() == ErrorCode::NotFound) {
        Log::Info(LogEditorBackend,
                  "The folder '{Path}' was already gone when its delete was redone",
                  report.path.View());
        return Result<void>::Success();
    }

    return removed;
}

Result<void> EditorAssetSession::RestoreFolderStep(StringView path,
                                                   AssetOperationReport& report) noexcept {
    report.Clear();
    if (auto assigned = report.path.TryAssign(path); !assigned) {
        return assigned;
    }

    auto folder = layout_.ParsePath(path);
    if (!folder) {
        return Result<void>::Failure(folder.Error());
    }

    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    auto added = Service().Index().AddFolder(*files_, folder.Value().Text());
    if (added || added.Error() != ErrorCode::AlreadyExists) {
        return added;
    }

    // 이미 있음은 그 자리가 디렉터리일 때만 목표가 이뤄진 것이다(파일이 그 이름·조상 자리를
    // 차지했으면 폴더가 되살아나지 않았다).
    String full(*allocator_);
    const StringView pieces[] = {layout_.ContentDirectory(layout_.MountOf(folder.Value())), "/",
                                 folder.Value().Relative()};
    for (const StringView piece : pieces) {
        if (auto appended = full.TryAppend(piece); !appended) {
            return appended;
        }
    }

    bool directory = false;
    if (const platform::FileStatus exists =
            files_->DirectoryExists(full.View().Data(), full.View().ByteCount(), directory);
        !exists) {
        return Result<void>::Failure(FileErrorCode(exists));
    }

    if (directory) {
        return Result<void>::Success();
    }

    Log::Warning(LogEditorBackend,
                 "The folder '{Path}' could not be restored; a file takes its place", path);
    return Result<void>::Failure(ErrorCode::AlreadyExists);
}

} // namespace rocks::editor
