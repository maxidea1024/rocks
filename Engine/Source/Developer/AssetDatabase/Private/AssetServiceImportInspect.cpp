#include "AssetDatabaseInternal.h"
#include "AssetImportFailure.h"
#include "AssetImportInspect.h"
#include "AssetImportLog.h"
#include "AssetImportRoles.h"
#include "AssetImportRun.h"

#include <AssetDatabase/AssetService.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/Path.h>

// 임포터의 원본 미리 보기와 원본 고르기다(Docs/Design/AssetSystem 7.1절 28 A2m).
namespace rocks {

namespace {

using asset_database_detail::FailImport;
using asset_database_detail::ImportRoleOrder;
using asset_database_detail::LoadedSource;
using asset_database_detail::OrderImportRoles;

} // namespace

Result<void> AssetService::InspectSources(ImportRun& run, Span<const AssetImportSourceInput> given,
                                          bool chooseImporter, AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    if (!run.importer->Info().inspectsSource) {
        return Result<void>::Success();
    }

    // 고정 역할이 하나이므로 주 원본은 판정 순서의 처음이다. 경로는 run.resolved나 부르는 쪽 입력을
    // 가리킨다(resolved가 늘어도 문자열 byte는 그대로다).
    const AssetImportSourceInput main = run.ordered[0];
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error, uint64 detail = 0) noexcept {
        return FailImport<void>(failure, code, error, run.mainId, detail);
    };
    // 하나씩 읽는 임포터는 파일이 있는지만 본다(7.1절 28 A2m 3항 — 큰 파일을 두 번 읽지 않는다).
    LoadedSource source(allocator);
    const AssetImporterInfo& inspector = run.importer->Info();
    if (inspector.readsSourcesOnDemand) {
        bool present = false;
        if (auto checked = files_->FileExists(main.path.Data(), main.path.ByteCount(), present);
            !checked) {
            return fail(AssetDiagnosticCode::InvalidSource, FileErrorCode(checked));
        }

        if (!present) {
            return fail(AssetDiagnosticCode::MissingSource, ErrorCode::NotFound);
        }
    } else if (auto loaded = ReadImportSource(*files_, main.path, source.bytes, source.digest,
                                              inspector.maxSourceBytes, failure);
               !loaded) {
        if (failure != nullptr) {
            failure->asset = run.mainId;
        }

        return loaded;
    } else {
        source.wasRead = true;
    }

    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    auto inspected = asset_database_detail::InspectImportSource(*files_, *run.importer, main.path,
                                                                source.bytes.View(), chooseImporter,
                                                                run.inspection, code);
    if (!inspected) {
        return fail(code, inspected.Error());
    }

    const int32 mainNumber = inspected.Value();

    if (chooseImporter && !run.inspection.importer.IsEmpty()) {
        AssetImporter* chosen = importers_->FindByName(run.inspection.importer);
        if (chosen == nullptr) {
            Log::Error(LogAssetImport,
                       "'{Source}' needs the importer {Importer}, which is not registered",
                       main.path, run.inspection.importer);
            return fail(AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported);
        }

        run.importer = chosen;
    }

    // 문서가 가리키는 원본마다 경로를 고른다: 준 것 → 문서 옆 파일 → 기록 → 없음.
    const auto& found = run.inspection.sources;
    Array<AssetImportSourceInput> sources(allocator);
    if (auto reserved = sources.TryReserve(run.ordered.Size() + found.Size()); !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    Array<int32> numbers(allocator);
    if (auto reserved = numbers.TryReserve(run.ordered.Size() + found.Size()); !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    // 역할로 찾는 목록들이다(준 것, 판정까지 고른 것, 옛 기록).
    const auto givenRole = [&](usize at) noexcept { return given[at].role; };
    const auto knownRole = [&](usize at) noexcept { return run.ordered[at].role; };
    const auto recordedRole = [&](usize at) noexcept {
        return run.recorded.sources[at].role.View();
    };
    ImportRoleOrder givenOrder(allocator);
    ImportRoleOrder knownOrder(allocator);
    ImportRoleOrder recordedOrder(allocator);
    Result<void> built = givenOrder.Build(given.Size(), givenRole);
    if (built) {
        built = knownOrder.Build(run.ordered.Size(), knownRole);
    }

    if (built) {
        built = recordedOrder.Build(run.recorded.sources.Size(), recordedRole);
    }

    if (!built) {
        return fail(AssetDiagnosticCode::None, built.Error());
    }

    const auto givenPath = [&](StringView role) noexcept {
        const usize at = givenOrder.FindLast(role, givenRole);
        return at == IndexNone ? StringView() : given[at].path;
    };
    const auto knownPath = [&](StringView role) noexcept {
        const usize at = knownOrder.FindLast(role, knownRole);
        return at == IndexNone ? StringView() : run.ordered[at].path;
    };
    // 확인할 수 없는 파일(꺼진 서버·권한 없음)은 없는 파일로 보되, 꼭 있어야 하는 원본의 실패가
    // 원인을 알리도록 lookupError에 남긴다. 이 플랫폼에서 쓸 수 없는 이름(`http://…` 등)은 그냥
    // 없는 파일이다.
    ErrorCode lookupError = ErrorCode::None;
    auto exists = [&](StringView path) noexcept -> Result<bool> {
        bool present = false;
        const auto checked = files_->FileExists(path.Data(), path.ByteCount(), present);
        if (checked) {
            return Result<bool>::Success(present);
        }

        const ErrorCode error = FileErrorCode(checked);
        if (error == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(error);
        }

        if (checked.code != platform::FileCode::InvalidArgument &&
            checked.code != platform::FileCode::Unsupported) {
            lookupError = error;
        }

        return Result<bool>::Success(false);
    };
    auto warn = [&](AssetDiagnosticCode code, uint64 detail) noexcept {
        EditorWarning warning;
        warning.kind = EditorWarningKind::ImportWarning;
        warning.diagnostic.code = code;
        warning.diagnostic.asset = run.mainId;
        warning.diagnostic.detail = detail;
        return run.pending.TryPushBack(warning);
    };
    (void)sources.TryPushBack(main);
    (void)numbers.TryPushBack(mainNumber);
    auto folder = Path::Parent(main.path);
    if (!folder) {
        return fail(AssetDiagnosticCode::InvalidSource, folder.Error());
    }

    for (usize index = 0; index < found.Size(); ++index) {
        const AssetImportFoundSource& one = found[index];
        const StringView role = one.role.View();
        StringView chosen = givenPath(role);
        lookupError = ErrorCode::None;
        if (chosen.IsEmpty()) {
            // 이 플랫폼의 경로로 읽을 수 없는 문서 경로는 없는 파일과 같다.
            auto beside = Path::MakeAbsolute(allocator, folder.Value(), one.path.View());
            if (!beside && beside.Error() == ErrorCode::OutOfMemory) {
                return fail(AssetDiagnosticCode::None, beside.Error());
            }

            if (beside) {
                auto present = exists(beside.Value().View());
                if (!present) {
                    return fail(AssetDiagnosticCode::None, present.Error());
                }

                if (present.Value()) {
                    if (auto kept = run.resolved.TryPushBack(rocks::Move(beside.Value())); !kept) {
                        return fail(AssetDiagnosticCode::None, kept.Error());
                    }

                    chosen = run.resolved[run.resolved.Size() - 1].View();
                }
            }
        }

        if (chosen.IsEmpty()) {
            const StringView recorded = knownPath(role);
            if (!recorded.IsEmpty()) {
                auto present = exists(recorded);
                if (!present) {
                    return fail(AssetDiagnosticCode::None, present.Error());
                }

                chosen = present.Value() ? recorded : StringView();
            }

            // 문서가 이름이 다른 파일을 가리키는데 그 파일이 없다. 다른 자리의 파일을 준 임포트면
            // 맞는 대체지만, 새 파일을 빠뜨린 것일 수도 있으므로 알린다.
            auto recordedName = Path::FileName(chosen);
            auto documentName = Path::FileName(one.path.View());
            if (!chosen.IsEmpty() &&
                (!recordedName || !documentName ||
                 !EqualsIgnoringAsciiCase(recordedName.Value(), documentName.Value()))) {
                Log::Warning(LogAssetImport,
                             "'{Source}' refers to '{Path}', which does not exist; the file of the "
                             "previous import is used instead: '{Recorded}'",
                             main.path, one.path.View(), chosen);
                if (auto pushed = warn(AssetDiagnosticCode::RecordedSourceUsed, index); !pushed) {
                    return fail(AssetDiagnosticCode::None, pushed.Error());
                }
            }
        }

        if (!chosen.IsEmpty()) {
            (void)sources.TryPushBack(AssetImportSourceInput{role, chosen});
            (void)numbers.TryPushBack(one.number);
            continue;
        }

        if (one.required && lookupError != ErrorCode::None) {
            Log::Error(LogAssetImport,
                       "'{Source}' refers to '{Path}', which cannot be read ({Error})", main.path,
                       one.path.View(), ErrorCodeName(lookupError));
            return fail(AssetDiagnosticCode::InvalidSource, lookupError, index);
        }

        if (one.required) {
            Log::Error(LogAssetImport, "'{Source}' refers to '{Path}', which does not exist",
                       main.path, one.path.View());
            return fail(AssetDiagnosticCode::MissingSource, ErrorCode::NotFound, index);
        }

        Log::Warning(LogAssetImport,
                     "'{Source}' refers to '{Path}', which does not exist; it is imported without "
                     "that file",
                     main.path, one.path.View());
        if (auto pushed = warn(AssetDiagnosticCode::MissingSourceIgnored, index); !pushed) {
            return fail(AssetDiagnosticCode::None, pushed.Error());
        }

        // 기록에 있던 원본이면 기록에 남긴다(파일이 돌아오면 다음 재임포트가 다시 쓴다).
        if (!run.member->reimport || run.member->replaceSources) {
            continue;
        }

        const usize recorded = recordedOrder.FindLast(role, recordedRole);
        if (recorded != IndexNone) {
            if (auto pushed = run.keptSources.TryPushBack(&run.recorded.sources[recorded]);
                !pushed) {
                return fail(AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    // 부르는 쪽이 준 역할을 문서가 가리키지 않으면 거부한다(읽지 않을 파일을 조용히 받지 않는다).
    // 기록에만 있는 역할은 버린다.
    const auto chosenRole = [&](usize at) noexcept { return sources[at].role; };
    ImportRoleOrder chosenOrder(allocator);
    if (auto sorted = chosenOrder.Build(sources.Size(), chosenRole); !sorted) {
        return fail(AssetDiagnosticCode::None, sorted.Error());
    }

    for (usize index = 0; index < given.Size(); ++index) {
        const StringView role = given[index].role;
        if (role != main.role && chosenOrder.FindLast(role, chosenRole) == IndexNone) {
            Log::Error(LogAssetImport, "'{Source}' does not refer to a file for the role '{Role}'",
                       main.path, role);
            return fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument,
                        index);
        }
    }

    const AssetImporterInfo& info = run.importer->Info();
    if (sources.Size() + run.keptSources.Size() > info.maxSources) {
        Log::Error(LogAssetImport,
                   "'{Source}' needs {Count} source files; the importer {Importer} reads at most "
                   "{Limit}",
                   main.path, sources.Size() + run.keptSources.Size(), info.name, info.maxSources);
        return fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded);
    }

    Array<usize> order(allocator);
    usize badRole = 0;
    auto checked = OrderImportRoles(allocator, info, sources.Size(), chosenRole, order, badRole);
    if (!checked) {
        return fail(AssetDiagnosticCode::None, checked.Error());
    }

    if (!checked.Value()) {
        return fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument, badRole);
    }

    run.ordered.Clear();
    if (auto reserved = run.ordered.TryReserve(order.Size()); !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    if (auto reserved = run.numbers.TryReserve(order.Size()); !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    for (usize index : order) {
        (void)run.ordered.TryPushBack(sources[index]);
        (void)run.numbers.TryPushBack(numbers[index]);
    }

    if (source.wasRead) {
        run.inspected.Emplace(rocks::Move(source));
    }

    return Result<void>::Success();
}

} // namespace rocks
