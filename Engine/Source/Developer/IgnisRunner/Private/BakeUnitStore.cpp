#include "BakeUnitStore.h"

#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Worker/BakeDiagnosticFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>

namespace rocks::ignis {

namespace BakeUnitStore_cpp {

// 단위 파일이 이보다 크면 손상된 것이다. 가장 큰 단위(64 × 64 texel, 두 반구)도 압축 전 2 MiB가
// 안 된다. 통째로 읽으므로 상한을 넉넉히 두면 엉뚱한 큰 파일이 메모리 상한을 넘긴다.
constexpr uint64 MaxUnitFileBytes = uint64{4} << 20;

StringView FileNameOf(StringView path) noexcept {
    usize start = path.ByteCount();
    while (start > 0 && path.Data()[start - 1] != '/' && path.Data()[start - 1] != '\\') {
        --start;
    }

    return StringView(path.Data() + start, path.ByteCount() - start);
}

ErrorCode WriteFile(platform::FileSystem& files, StringView directory, StringView name,
                    Span<const uint8> bytes, Allocator& scratch) noexcept {
    // 매체 기록을 확인하지 못한 것(notDurable)은 실패가 아니다. 전원이 끊겨 파일이 상하면 다음
    // 실행이 해시로 알아채고 다시 계산한다.
    auto written = WriteFileAtomically(files, scratch, directory, name, bytes);
    return written ? ErrorCode::None : written.Error();
}

// 읽기 오류를 어긋난 항목으로 바꾼다.
BakeUnitFileField FieldOf(ErrorCode error) noexcept {
    return error == ErrorCode::Unsupported ? BakeUnitFileField::FormatVersion
                                           : BakeUnitFileField::Content;
}

} // namespace BakeUnitStore_cpp

ErrorCode BakeUnitStore::Open(Allocator& scratch) noexcept {
    auto units = TryFormat(scratch, "{}/{}", directory_, BakeUnitFolderName);
    if (!units) {
        return units.Error();
    }

    const StringView path = units.Value().View();
    if (auto made = platform::MakeDirectoryTree(files_, path.Data(), path.ByteCount()); !made) {
        return FileErrorCode(made);
    }

    // 남겨 두면 실패한 굽기를 옛 결과로 성공이라 볼 수 있다.
    if (const ErrorCode error = RemoveNamed(BakeResultFileName, scratch);
        error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = RemoveNamed(BakeDiagnosticFileName, scratch);
        error != ErrorCode::None) {
        return error;
    }

    return RemoveTemporaryOutputs(scratch);
}

ErrorCode BakeUnitStore::RemoveTemporaryOutputs(Allocator& scratch) noexcept {
    Array<String> paths(scratch);
    bool exists = false;
    if (auto listed = ListDirectoryFiles(files_, directory_, AtomicTempSuffix, paths, exists);
        !listed) {
        return listed.Error();
    }

    for (const String& path : paths) {
        if (!IsBakeOutputTemporary(BakeUnitStore_cpp::FileNameOf(path.View()))) {
            continue;
        }

        if (const ErrorCode error = Remove(path.View()); error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

ErrorCode BakeUnitStore::RemoveNamed(StringView name, Allocator& scratch) noexcept {
    auto path = TryFormat(scratch, "{}/{}", directory_, name);
    return path ? Remove(path.Value().View()) : path.Error();
}

ErrorCode BakeUnitStore::Remove(StringView path) noexcept {
    const platform::FileStatus removed = files_.Delete(path.Data(), path.ByteCount());
    return removed || removed.code == platform::FileCode::NotFound ? ErrorCode::None
                                                                   : FileErrorCode(removed);
}

ErrorCode BakeUnitStore::RemoveStale(uint32 unitCount, Allocator& scratch) noexcept {
    using namespace BakeUnitStore_cpp;
    auto directory = TryFormat(scratch, "{}/{}", directory_, BakeUnitFolderName);
    if (!directory) {
        return directory.Error();
    }

    Array<String> paths(scratch);
    bool exists = false;
    if (auto listed = ListDirectoryFiles(files_, directory.Value().View(), "", paths, exists);
        !listed) {
        return listed.Error();
    }

    for (const String& path : paths) {
        const BakeUnitFileMatch match = MatchBakeUnitFileName(FileNameOf(path.View()));
        if (!match.isUnitFile || (!match.isTemporary && match.unit < unitCount)) {
            continue;
        }

        if (const ErrorCode error = Remove(path.View()); error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

ErrorCode BakeUnitStore::Load(const BakeUnitFileHeader& expected, StoredBakeUnit& out,
                              Allocator& scratch) noexcept {
    using namespace BakeUnitStore_cpp;
    auto name = BakeUnitFileName(expected.unit.index, scratch);
    if (!name) {
        return name.Error();
    }

    auto path = TryFormat(scratch, "{}/{}/{}", directory_, BakeUnitFolderName, name.Value().View());
    if (!path) {
        return path.Error();
    }

    Array<uint8> bytes(scratch);
    bool existed = false;
    auto read = ReadWholeFile(files_, path.Value().View(), MaxUnitFileBytes, bytes, existed);
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        return ErrorCode::OutOfMemory;
    }

    if (read && !existed) {
        return ErrorCode::None;
    }

    if (!read) {
        out.mismatch = BakeUnitFileField::Content;
        return ErrorCode::None;
    }

    // 조건이 다르면 본문을 풀지 않는다.
    auto header = ReadBakeUnitFileHeader(bytes.View());
    out.mismatch = header ? header.Value().FindMismatch(expected) : FieldOf(header.Error());
    if (out.mismatch != BakeUnitFileField::None) {
        return ErrorCode::None;
    }

    auto file = ReadBakeUnitFile(bytes.View(), scratch);
    if (!file && file.Error() == ErrorCode::OutOfMemory) {
        return ErrorCode::OutOfMemory;
    }

    if (!file) {
        out.mismatch = FieldOf(file.Error());
        return ErrorCode::None;
    }

    out.isUsable = true;
    out.hash = file.Value().hash;
    out.totals = file.Value().totals;
    return ErrorCode::None;
}

ErrorCode BakeUnitStore::WriteUnit(uint32 unit, Span<const uint8> bytes,
                                   Allocator& scratch) noexcept {
    auto name = BakeUnitFileName(unit, scratch);
    if (!name) {
        return name.Error();
    }

    auto directory = TryFormat(scratch, "{}/{}", directory_, BakeUnitFolderName);
    return directory ? BakeUnitStore_cpp::WriteFile(files_, directory.Value().View(),
                                                    name.Value().View(), bytes, scratch)
                     : directory.Error();
}

ErrorCode BakeUnitStore::WriteResult(Span<const uint8> bytes, Allocator& scratch) noexcept {
    return BakeUnitStore_cpp::WriteFile(files_, directory_, BakeResultFileName, bytes, scratch);
}

ErrorCode BakeUnitStore::WriteDiagnostics(Span<const BakeRunDiagnostic> diagnostics,
                                          Allocator& scratch) noexcept {
    auto text = WriteBakeDiagnosticFile(diagnostics, scratch);
    if (!text) {
        return text.Error();
    }

    const StringView view = text.Value().View();
    return BakeUnitStore_cpp::WriteFile(
        files_, directory_, BakeDiagnosticFileName,
        Span<const uint8>(reinterpret_cast<const uint8*>(view.Data()), view.ByteCount()), scratch);
}

} // namespace rocks::ignis
