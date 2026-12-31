#include "AssetImportInspect.h"
#include "AssetImportLog.h"
#include "AssetImportRoles.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>

// 임포트 창이 쓰는 미리 보기다(Docs/Design/AssetSystem 7.1절 29 A2n).
namespace rocks {

namespace {

// 화면에 보이는 원본 이름의 byte 상한이다.
constexpr usize MaxShownSourceBytes = 512;

Result<void> FailPreview(AssetDiagnostic* failure, AssetDiagnosticCode code,
                         ErrorCode error) noexcept {
    if (failure != nullptr) {
        *failure = {};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
    }

    return Result<void>::Failure(error);
}

} // namespace

Result<void> AssetImportOptionPreview::AddRow(StringView path, Text label, usize choiceList,
                                              usize defaultChoice, bool carriesData) noexcept {
    AssetImportOptionRow row(rows.GetAllocator());
    if (auto assigned = row.path.TryAssign(path); !assigned) {
        return assigned;
    }

    row.label = Move(label);
    row.choiceList = choiceList;
    row.defaultChoice = defaultChoice;
    row.selected = defaultChoice;
    row.carriesData = carriesData;
    return rows.TryPushBack(Move(row));
}

Text ImportSourceText(StringView value, const Text& fallback) noexcept {
    if (value.IsEmpty() || !value.IsValidUtf8()) {
        return fallback.Clone();
    }

    usize bytes = value.ByteCount();
    if (bytes > MaxShownSourceBytes) {
        // 글자 중간에서 자르지 않는다(이어지는 byte는 10xxxxxx다).
        for (bytes = MaxShownSourceBytes;
             bytes != 0 && (static_cast<uint8>(value.Data()[bytes]) & 0xC0u) == 0x80u; --bytes) {
        }
    }

    return Text::FromValue(value.SliceBytes(0, bytes));
}

bool AssetImportOptionPreview::CanImport() const noexcept {
    bool choosesData = false;
    for (const AssetImportOptionRow& row : rows) {
        if (!row.carriesData) {
            continue;
        }

        choosesData = true;
        if (!choiceLists[row.choiceList].choices[row.selected].value.IsEmpty()) {
            return true;
        }
    }

    return !choosesData;
}

void AssetImportOptionPreview::Reset() noexcept {
    for (AssetImportOptionRow& row : rows) {
        row.selected = row.defaultChoice;
    }
}

Result<void>
AssetImportOptionPreview::Assignments(Array<reflection_text::TextAssignment>& out) const noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(rows.Size()); !reserved) {
        return reserved;
    }

    for (const AssetImportOptionRow& row : rows) {
        reflection_text::TextAssignment assignment;
        assignment.path = row.path.View();
        assignment.value = choiceLists[row.choiceList].choices[row.selected].value.View();
        assignment.sourceIndex = static_cast<uint32>(out.Size());
        (void)out.TryPushBack(assignment);
    }

    return Result<void>::Success();
}

bool AssetImportOptionPreview::IsValid() const noexcept {
    for (const AssetImportOptionRow& row : rows) {
        if (row.choiceList >= choiceLists.Size()) {
            return false;
        }

        const usize count = choiceLists[row.choiceList].choices.Size();
        if (row.defaultChoice >= count || row.selected >= count) {
            return false;
        }
    }

    for (const AssetImportOptionGroup& group : groups) {
        if (group.firstRow > rows.Size() || group.rowCount > rows.Size() - group.firstRow) {
            return false;
        }
    }

    return table.columns.IsEmpty() ? table.cells.IsEmpty()
                                   : table.cells.Size() % table.columns.Size() == 0;
}

Result<void> AssetService::PreviewImport(StringView sourceFile, AssetImportPreview& out) noexcept {
    out.importer = nullptr;
    out.single = nullptr;
    out.sequence = nullptr;
    out.numberedFiles.Clear();
    out.numberedStem = {};
    auto extension = Path::Extension(sourceFile);
    AssetImporter* found = initialized_ && importers_ != nullptr && extension
                               ? importers_->FindByExtension(extension.Value())
                               : nullptr;
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    out.importer = found;
    if (auto name = Path::FileName(sourceFile); name) {
        out.numberedStem = asset_database_detail::NumberedFileStem(name.Value());
    }

    const AssetImporterInfo& info = found->Info();
    if (!info.inspectsSource) {
        return Result<void>::Success();
    }

    // 새 임포트와 같은 입력이다(7.1절 28 A2m 2항 — 판정한 임포터가 실제로 가져온다).
    Array<uint8> bytes(*allocator_);
    ContentHash digest{};
    if (!info.readsSourcesOnDemand) {
        if (auto read = ReadImportSource(*files_, sourceFile, bytes, digest, info.maxSourceBytes);
            !read) {
            return read.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(read.Error())
                                                          : Result<void>::Success();
        }
    }

    AssetImportInspection inspection(*allocator_);
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    if (auto inspected = asset_database_detail::InspectImportSource(
            *files_, *found, sourceFile, bytes.View(), true, inspection, code);
        !inspected) {
        // 까닭은 실제 임포트가 진단한다.
        return inspected.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(inspected.Error())
                   : Result<void>::Success();
    }

    AssetImporter* chosen =
        inspection.importer.IsEmpty() ? nullptr : importers_->FindByName(inspection.importer);
    out.importer = chosen != nullptr ? chosen : found;
    out.numberedFiles = ::rocks::Move(inspection.numberedFiles);
    AssetImporter* pair =
        info.sequenceImporter.IsEmpty() ? nullptr : importers_->FindByName(info.sequenceImporter);
    // 창은 확인란으로 둘을 오가므로 고를 옵션이 같아야 한다.
    if (pair != nullptr && pair->Info().optionsType == info.optionsType) {
        out.single = found;
        out.sequence = pair;
    }

    return Result<void>::Success();
}

AssetImporter* AssetService::FindImporter(StringView sourceFile) noexcept {
    AssetImportPreview preview(*allocator_);
    // 실패해도 확장자의 임포터는 정해져 있다(맞는 확장자가 없으면 null이다).
    (void)PreviewImport(sourceFile, preview);
    return preview.importer;
}

Result<void> AssetService::PreviewImportOptions(StringView sourceFile, AssetImporter& importer,
                                                Span<const AssetImportNumberedFile> numberedFiles,
                                                AssetImportOptionPreview& out,
                                                AssetDiagnostic* failure) noexcept {
    const AssetImporterInfo& info = importer.Info();
    if (!initialized_ || !info.previewsOptions) {
        return FailPreview(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 고른 파일을 먼저 본다. 시퀀스의 앞부분처럼 고를 것이 없는 파일이면 이어지는 파일을 번호
    // 순으로 본다.
    for (usize index = 0; index <= numberedFiles.Size(); ++index) {
        const bool main = index == 0;
        const StringView path = main ? sourceFile : numberedFiles[index - 1].path.View();
        if (!main && path == sourceFile) {
            continue;
        }

        Array<uint8> bytes(*allocator_);
        ContentHash digest{};
        if (auto read =
                ReadImportSource(*files_, path, bytes, digest, info.maxSourceBytes, failure);
            !read) {
            Log::Error(LogAssetImport,
                       "'{Source}' could not be read to list its import options "
                       "({Error})",
                       path, ErrorCodeName(read.Error()));
            return read;
        }

        AssetImportSource source;
        source.role = asset_database_detail::FixedRoleOf(info);
        source.path = path;
        source.bytes = bytes.View();
        source.number = main ? NoImportSourceNumber : numberedFiles[index - 1].number;
        AssetImportOptionPreview preview(*allocator_);
        if (auto previewed = importer.PreviewOptions(source, preview); !previewed) {
            const ErrorCode error = previewed.Error();
            if (error == ErrorCode::NotFound) {
                continue;
            }

            return FailPreview(failure,
                               error == ErrorCode::Unsupported
                                   ? AssetDiagnosticCode::UnsupportedSourceFormat
                                   : AssetDiagnosticCode::InvalidSource,
                               error);
        }

        if (!preview.IsValid()) {
            Log::Error(LogAssetImport,
                       "The importer {Importer} described import options that do not fit together",
                       info.name);
            return FailPreview(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        out = ::rocks::Move(preview);
        return Result<void>::Success();
    }

    Log::Error(LogAssetImport, "'{Source}' has no data that {Importer} can import", sourceFile,
               info.name);
    return FailPreview(failure, AssetDiagnosticCode::InvalidSource, ErrorCode::NotFound);
}

} // namespace rocks
