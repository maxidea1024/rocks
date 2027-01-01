#include "BakeUnitStore.h"

#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <IgnisCore/Backend/BakeDepthMapUnitFile.h>
#include <IgnisCore/Backend/BakeShadowUnitFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Backend/BakeVolumeUnitFile.h>
#include <IgnisCore/Lightmap/BakedAllocationFile.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Worker/BakeDiagnosticFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>

namespace rocks::ignis {

namespace BakeUnitStore_cpp {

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

// 본문을 풀어 해시와 값을 검사하고 out에 해시와 표본 수를 적는다.
ErrorCode ReadContent(const BakeUnitFileHeader& expected, uint32 lightCount,
                      Span<const uint8> bytes, StoredBakeUnit& out, Allocator& scratch) noexcept {
    if (expected.unit.kind == BakeWorkUnitKind::StaticShadow) {
        auto file = ReadBakeShadowUnitFile(bytes, lightCount, scratch);
        if (file) {
            out.hash = file.Value().hash;
        }

        return file ? ErrorCode::None : file.Error();
    }

    if (expected.unit.kind == BakeWorkUnitKind::ShadowDepthMap) {
        auto file = ReadBakeDepthMapUnitFile(bytes, scratch);
        if (file) {
            out.hash = file.Value().hash;
        }

        return file ? ErrorCode::None : file.Error();
    }

    if (expected.unit.kind == BakeWorkUnitKind::VolumeBricks) {
        auto file = ReadBakeVolumeUnitFile(bytes, scratch);
        if (file) {
            out.hash = file.Value().hash;
            out.totals = file.Value().totals;
        }

        return file ? ErrorCode::None : file.Error();
    }

    auto file = ReadBakeUnitFile(bytes, scratch);
    if (file) {
        out.hash = file.Value().hash;
        out.totals = file.Value().totals;
    }

    return file ? ErrorCode::None : file.Error();
}

} // namespace BakeUnitStore_cpp

ErrorCode BakeUnitStore::Open(Allocator& scratch) noexcept {
    const StringView folders[] = {BakeUnitFolderName, BakeAllocationFolderName};
    for (const StringView folder : folders) {
        if (const ErrorCode error = MakeFolder(folder, scratch); error != ErrorCode::None) {
            return error;
        }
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

    if (const ErrorCode error = RemoveTemporaryOutputs(directory_, scratch);
        error != ErrorCode::None) {
        return error;
    }

    auto folder = TryFormat(scratch, "{}/{}", directory_, BakeAllocationFolderName);
    return folder ? RemoveTemporaryOutputs(folder.Value().View(), scratch) : folder.Error();
}

ErrorCode BakeUnitStore::MakeFolder(StringView folder, Allocator& scratch) noexcept {
    auto name = TryFormat(scratch, "{}/{}", directory_, folder);
    if (!name) {
        return name.Error();
    }

    const StringView path = name.Value().View();
    const platform::FileStatus made =
        platform::MakeDirectoryTree(files_, path.Data(), path.ByteCount());
    return made ? ErrorCode::None : FileErrorCode(made);
}

ErrorCode BakeUnitStore::RemoveTemporaryOutputs(StringView directory, Allocator& scratch) noexcept {
    Array<String> paths(scratch);
    bool exists = false;
    if (auto listed = ListDirectoryFiles(files_, directory, AtomicTempSuffix, paths, exists);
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

ErrorCode BakeUnitStore::RemoveStale(uint32 unitCount, uint32 allocationCount,
                                     Allocator& scratch) noexcept {
    if (const ErrorCode error =
            RemoveStaleIn(BakeUnitFolderName, &MatchBakeUnitFileName, unitCount, scratch);
        error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = RemoveStaleIn(
            BakeAllocationFolderName, &MatchBakeAllocationFileName, allocationCount, scratch);
        error != ErrorCode::None) {
        return error;
    }

    return RemoveStaleIn(BakeAllocationFolderName, &MatchBakeTexelMarkFileName, allocationCount,
                         scratch);
}

ErrorCode BakeUnitStore::RemoveStaleIn(StringView folder,
                                       BakeNumberedFileMatch (*match)(StringView) noexcept,
                                       uint32 count, Allocator& scratch) noexcept {
    using namespace BakeUnitStore_cpp;
    auto directory = TryFormat(scratch, "{}/{}", directory_, folder);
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
        const BakeNumberedFileMatch found = match(FileNameOf(path.View()));
        if (!found.isMatch || (!found.isTemporary && found.number < count)) {
            continue;
        }

        if (const ErrorCode error = Remove(path.View()); error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

BakeUnitFileField BakeUnitStore::MismatchOfLarge(StringView path,
                                                 const BakeUnitFileHeader& expected) noexcept {
    platform::File file;
    uint8 head[BakeUnitFileMinBytes];
    if (!file.Open(files_, path.Data(), path.ByteCount(), platform::FileOpenMode::ReadExisting) ||
        !file.ReadExact(head, BakeUnitFileMinBytes).status) {
        return BakeUnitFileField::Content;
    }

    auto header = ReadBakeUnitFileHeader({head, BakeUnitFileMinBytes});
    if (!header) {
        return BakeUnitStore_cpp::FieldOf(header.Error());
    }

    // 조건이 모두 맞는데 크면 내용이 상한 것이다.
    const BakeUnitFileField field = header.Value().FindMismatch(expected);
    return field == BakeUnitFileField::None ? BakeUnitFileField::Content : field;
}

ErrorCode BakeUnitStore::Load(const BakeUnitFileHeader& expected, uint32 lightCount,
                              StoredBakeUnit& out, Allocator& scratch) noexcept {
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
    // 통째로 읽으므로 그 단위에서 나올 수 있는 크기까지만 읽는다. 엉뚱한 큰 파일이 메모리 상한을
    // 넘기지 않게 한다.
    auto read = ReadWholeFile(files_, path.Value().View(),
                              MaxBakeUnitFileBytes(expected, lightCount), bytes, existed);
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        return ErrorCode::OutOfMemory;
    }

    if (read && !existed) {
        return ErrorCode::None;
    }

    if (!read) {
        out.mismatch = read.Error() == ErrorCode::CapacityExceeded
                           ? MismatchOfLarge(path.Value().View(), expected)
                           : BakeUnitFileField::Content;
        return ErrorCode::None;
    }

    // 조건이 다르면 본문을 풀지 않는다.
    auto header = ReadBakeUnitFileHeader(bytes.View());
    out.mismatch = header ? header.Value().FindMismatch(expected) : FieldOf(header.Error());
    if (out.mismatch != BakeUnitFileField::None) {
        return ErrorCode::None;
    }

    const ErrorCode error = ReadContent(expected, lightCount, bytes.View(), out, scratch);
    if (error == ErrorCode::OutOfMemory) {
        return ErrorCode::OutOfMemory;
    }

    out.isUsable = error == ErrorCode::None;
    out.mismatch = out.isUsable ? BakeUnitFileField::None : FieldOf(error);
    return ErrorCode::None;
}

ErrorCode BakeUnitStore::ReadUnit(uint32 unit, uint64 maxBytes, Array<uint8>& bytes,
                                  Allocator& scratch) noexcept {
    auto name = BakeUnitFileName(unit, scratch);
    if (!name) {
        return name.Error();
    }

    auto path = TryFormat(scratch, "{}/{}/{}", directory_, BakeUnitFolderName, name.Value().View());
    if (!path) {
        return path.Error();
    }

    bool existed = false;
    auto read = ReadWholeFile(files_, path.Value().View(), maxBytes, bytes, existed);
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        return ErrorCode::OutOfMemory;
    }

    return read && existed ? ErrorCode::None : ErrorCode::CorruptData;
}

ErrorCode BakeUnitStore::LoadAllocation(const BakedAllocationKey& key, uint32 lightCount,
                                        FinishedAllocation& out, bool& isReusable,
                                        Allocator& scratch) noexcept {
    isReusable = false;
    auto name = BakeAllocationFileName(key.allocation, scratch);
    if (!name) {
        return name.Error();
    }

    auto path =
        TryFormat(scratch, "{}/{}/{}", directory_, BakeAllocationFolderName, name.Value().View());
    if (!path) {
        return path.Error();
    }

    Array<uint8> bytes(scratch);
    bool existed = false;
    auto read = ReadWholeFile(files_, path.Value().View(),
                              MaxBakedAllocationFileBytes(key.width, key.height, lightCount), bytes,
                              existed);
    if (!read) {
        return read.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory : ErrorCode::None;
    }

    // 조건이 다르면 본문을 풀지 않는다. 읽을 수 없는 파일은 없는 것과 같고 다시 만든다.
    auto stored = ReadBakedAllocationKey(bytes.View());
    if (!existed || !stored || stored.Value() != key) {
        return ErrorCode::None;
    }

    auto file = ReadBakedAllocationFile(bytes.View(), lightCount, scratch);
    if (!file) {
        return file.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory : ErrorCode::None;
    }

    out.hash = file.Value().hash;
    out.coveredTexels = file.Value().baked.coveredTexels;
    out.invalidTexels = file.Value().baked.invalidTexels;
    out.layers = file.Value().baked.layers;
    isReusable = true;
    return ErrorCode::None;
}

ErrorCode BakeUnitStore::WriteAllocation(uint32 allocation, Span<const uint8> bytes,
                                         Allocator& scratch) noexcept {
    auto name = BakeAllocationFileName(allocation, scratch);
    if (!name) {
        return name.Error();
    }

    auto directory = TryFormat(scratch, "{}/{}", directory_, BakeAllocationFolderName);
    return directory ? BakeUnitStore_cpp::WriteFile(files_, directory.Value().View(),
                                                    name.Value().View(), bytes, scratch)
                     : directory.Error();
}

ErrorCode BakeUnitStore::WriteTexelMarks(uint32 allocation, Span<const uint8> bytes,
                                         Allocator& scratch) noexcept {
    auto name = BakeTexelMarkFileName(allocation, scratch);
    if (!name) {
        return name.Error();
    }

    auto directory = TryFormat(scratch, "{}/{}", directory_, BakeAllocationFolderName);
    return directory ? BakeUnitStore_cpp::WriteFile(files_, directory.Value().View(),
                                                    name.Value().View(), bytes, scratch)
                     : directory.Error();
}

Result<String> BakeUnitStore::VolumePath(Allocator& scratch) const noexcept {
    return TryFormat(scratch, "{}/{}/{}", directory_, BakeAllocationFolderName, BakeVolumeFileName);
}

ErrorCode BakeUnitStore::LoadVolume(const BakedVolumeKey& key, uint32 maxBricks,
                                    Optional<ContentHash>& out, Allocator& scratch) noexcept {
    out.Reset();
    auto path = VolumePath(scratch);
    if (!path) {
        return path.Error();
    }

    Array<uint8> bytes(scratch);
    bool existed = false;
    auto read = ReadWholeFile(files_, path.Value().View(), MaxBakedVolumeFileBytes(maxBricks),
                              bytes, existed);
    if (!read) {
        return read.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory : ErrorCode::None;
    }

    // 조건이 다르면 본문을 풀지 않는다. 읽을 수 없는 파일은 없는 것과 같고 다시 만든다.
    auto stored = ReadBakedVolumeKey(bytes.View());
    if (!existed || !stored || stored.Value() != key) {
        return ErrorCode::None;
    }

    auto file = ReadBakedVolumeFile(bytes.View(), maxBricks, scratch);
    if (!file) {
        return file.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory : ErrorCode::None;
    }

    out = file.Value().hash;
    return ErrorCode::None;
}

ErrorCode BakeUnitStore::WriteVolume(Span<const uint8> bytes, Allocator& scratch) noexcept {
    auto directory = TryFormat(scratch, "{}/{}", directory_, BakeAllocationFolderName);
    return directory ? BakeUnitStore_cpp::WriteFile(files_, directory.Value().View(),
                                                    BakeVolumeFileName, bytes, scratch)
                     : directory.Error();
}

ErrorCode BakeUnitStore::ReadVolume(uint32 maxBricks, Array<uint8>& bytes,
                                    Allocator& scratch) noexcept {
    auto path = VolumePath(scratch);
    if (!path) {
        return path.Error();
    }

    bool existed = false;
    auto read = ReadWholeFile(files_, path.Value().View(), MaxBakedVolumeFileBytes(maxBricks),
                              bytes, existed);
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        return ErrorCode::OutOfMemory;
    }

    return read && existed ? ErrorCode::None : ErrorCode::CorruptData;
}

ErrorCode BakeUnitStore::RemoveVolume(Allocator& scratch) noexcept {
    auto path = VolumePath(scratch);
    return path ? Remove(path.Value().View()) : path.Error();
}

ErrorCode BakeUnitStore::ClearPreviews(Allocator& scratch) noexcept {
    const ErrorCode error =
        RemoveStaleIn(BakePreviewFolderName, &MatchBakePreviewTilesFileName, 0, scratch);
    return error == ErrorCode::None
               ? RemoveStaleIn(BakePreviewFolderName, &MatchBakePreviewVolumeFileName, 0, scratch)
               : error;
}

ErrorCode BakeUnitStore::WritePreview(StringView name, Span<const uint8> bytes,
                                      Allocator& scratch) noexcept {
    auto directory = TryFormat(scratch, "{}/{}", directory_, BakePreviewFolderName);
    return directory ? BakeUnitStore_cpp::WriteFile(files_, directory.Value().View(), name, bytes,
                                                    scratch)
                     : directory.Error();
}

bool BakeUnitStore::HasPreview(StringView name, Allocator& scratch) noexcept {
    auto path = TryFormat(scratch, "{}/{}/{}", directory_, BakePreviewFolderName, name);
    bool exists = true;
    return !path ||
           !files_.FileExists(path.Value().View().Data(), path.Value().View().ByteCount(),
                              exists) ||
           exists;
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
