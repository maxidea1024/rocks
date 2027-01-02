#include <Core/AtomicFileWrite.h>

#include <Core/AtomicFileReplacement.h>

// 작은 파일의 원자 교체 쓰기다(Docs/Design/AssetSystem 7.1절 16·17·10.2절 A4d).
namespace rocks {

Result<AtomicWriteOutcome> WriteFileAtomically(platform::FileSystem& files, Allocator& allocator,
                                               StringView directory, StringView fileName,
                                               Span<const uint8> bytes) noexcept {
    AtomicFileReplacement replacement(files, allocator);
    if (auto written = replacement.Write(directory, fileName, bytes); !written) {
        return Result<AtomicWriteOutcome>::Failure(written.Error());
    }

    return replacement.Commit();
}

Result<AtomicWriteOutcome> WriteFileAtomically(platform::FileSystem& files, Allocator& allocator,
                                               StringView path, Span<const uint8> bytes) noexcept {
    AtomicFileReplacement replacement(files, allocator);
    if (auto written = replacement.Write(path, bytes); !written) {
        return Result<AtomicWriteOutcome>::Failure(written.Error());
    }

    return replacement.Commit();
}

} // namespace rocks
