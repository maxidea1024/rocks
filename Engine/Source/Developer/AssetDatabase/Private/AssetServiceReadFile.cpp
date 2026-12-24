#include "AssetImportLog.h"

#include <AssetDatabase/AssetImportFile.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/ImportRecord.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>

// 에셋을 만들지 않는 원본 읽기다(Docs/Design/MeshEditor 10.14절 1).
namespace rocks {

namespace {

Result<void> FailRead(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                      uint64 detail = 0) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

} // namespace

Result<void> AssetService::ReadImportFile(StringView path, AssetImportFile& out,
                                          AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    auto extension = Path::Extension(path);
    AssetImporter* importer = initialized_ && importers_ != nullptr && extension
                                  ? importers_->FindByExtension(extension.Value())
                                  : nullptr;
    if (importer == nullptr) {
        return FailRead(failure, AssetDiagnosticCode::UnsupportedSourceFormat,
                        ErrorCode::Unsupported);
    }

    AssetSourceRoots roots(allocator, *layout_);
    if (auto loaded = roots.Load(*files_, failure); !loaded) {
        return loaded;
    }

    AssetImportFile file(allocator);
    if (auto located = roots.Locate(path, file.location); !located) {
        return FailRead(failure, AssetDiagnosticCode::InvalidSource, located.Error());
    }

    uint64 remaining = MaxImportTotalSourceBytes;
    const auto read = [&](StringView role, StringView from) noexcept -> Result<void> {
        AssetImportFile::Source source(allocator);
        Result<void> step = source.role.TryAssign(role);
        if (step) {
            step = source.path.TryAssign(from);
        }

        if (!step) {
            return FailRead(failure, AssetDiagnosticCode::None, step.Error());
        }

        ContentHash digest{};
        const uint64 limit = remaining < MaxImportSourceBytes ? remaining : MaxImportSourceBytes;
        if (auto loaded = ReadImportSource(*files_, from, source.bytes, digest, limit, failure);
            !loaded) {
            if (failure != nullptr) {
                failure->detail = file.storage.Size();
            }

            return loaded;
        }

        remaining -= source.bytes.Size();
        if (auto kept = file.storage.TryPushBack(::rocks::Move(source)); !kept) {
            return FailRead(failure, AssetDiagnosticCode::None, kept.Error());
        }

        return Result<void>::Success();
    };

    const AssetImporterInfo& info = importer->Info();
    const StringView mainRole = info.roles.IsEmpty() ? DefaultImportSourceRole : info.roles[0];
    if (auto loaded = read(mainRole, path); !loaded) {
        return loaded;
    }

    AssetImportInspection inspection(allocator);
    if (info.inspectsSource) {
        const AssetImportFile::Source& main = file.storage[0];
        if (auto inspected =
                importer->Inspect({mainRole, main.path.View(), main.bytes.View()}, inspection);
            !inspected) {
            const ErrorCode error = inspected.Error();
            return FailRead(failure,
                            error == ErrorCode::Unsupported
                                ? AssetDiagnosticCode::UnsupportedSourceFormat
                                : AssetDiagnosticCode::InvalidSource,
                            error);
        }
    }

    // 문서 옆의 꼭 필요한 파일만 읽는다. 없어도 되는 것(그림)은 부르는 쪽이 쓰지 않는다.
    auto folder = Path::Parent(path);
    if (!folder) {
        return FailRead(failure, AssetDiagnosticCode::InvalidSource, folder.Error());
    }

    for (const AssetImportFoundSource& found : inspection.sources) {
        if (!found.required) {
            continue;
        }

        if (file.storage.Size() >= MaxImportSources) {
            return FailRead(failure, AssetDiagnosticCode::InvalidSource,
                            ErrorCode::CapacityExceeded, file.storage.Size());
        }

        auto beside = Path::MakeAbsolute(allocator, folder.Value(), found.path.View());
        if (!beside) {
            // 파일 경로가 아닌 참조(http 주소 등)는 없는 파일이다(임포트와 같다).
            const ErrorCode error = beside.Error() == ErrorCode::OutOfMemory
                                        ? ErrorCode::OutOfMemory
                                        : ErrorCode::NotFound;
            Log::Error(LogAssetImport, "'{Source}' needs '{Path}', which is not a file path", path,
                       found.path.View());
            return FailRead(failure, AssetDiagnosticCode::MissingSource, error,
                            file.storage.Size());
        }

        if (auto loaded = read(found.role.View(), beside.Value().View()); !loaded) {
            Log::Error(LogAssetImport,
                       "'{Source}' needs '{Path}', which could not be read ({Error})", path,
                       beside.Value().View(), ErrorCodeName(loaded.Error()));
            return loaded;
        }
    }

    if (auto reserved = file.sources.TryReserve(file.storage.Size()); !reserved) {
        return FailRead(failure, AssetDiagnosticCode::None, reserved.Error());
    }

    for (const AssetImportFile::Source& source : file.storage) {
        (void)file.sources.TryPushBack(
            AssetImportSource{source.role.View(), source.path.View(), source.bytes.View()});
    }

    out = ::rocks::Move(file);
    return Result<void>::Success();
}

Result<void> AssetService::LocateImportFile(StringView path, AssetSourceLocation& out) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    AssetSourceRoots roots(*allocator_, *layout_);
    if (auto loaded = roots.Load(*files_); !loaded) {
        return loaded;
    }

    return roots.Locate(path, out);
}

Result<void> AssetService::ResolveImportFile(StringView root, StringView relative, String& out,
                                             bool* exists) noexcept {
    out.Clear();
    if (exists != nullptr) {
        *exists = false;
    }

    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    AssetSourceRoots roots(*allocator_, *layout_);
    Result<void> resolved = roots.Load(*files_);
    if (resolved) {
        resolved = roots.Resolve(root, relative, out);
    }

    if (!resolved) {
        out.Clear();
        return resolved;
    }

    if (exists != nullptr) {
        bool found = false;
        const platform::FileStatus status =
            files_->FileExists(out.View().Data(), out.View().ByteCount(), found);
        *exists = static_cast<bool>(status) && found;
    }

    return Result<void>::Success();
}

} // namespace rocks
