#include <IgnisCore/Worker/BakeWorkerFiles.h>

#include <Core/AtomicFileWrite.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::ignis {

namespace BakeWorkerFiles_cpp {

constexpr usize NumberDigits = 8;
constexpr uint32 BitsPerDigit = 4;
constexpr uint32 LetterDigitBase = 10;

// 소문자 16진 숫자의 값이다. 아니면 false다.
bool ReadDigit(char character, uint32& out) noexcept {
    if (character >= '0' && character <= '9') {
        out = static_cast<uint32>(character - '0');
        return true;
    }

    if (character >= 'a' && character <= 'f') {
        out = static_cast<uint32>(character - 'a') + LetterDigitBase;
        return true;
    }

    return false;
}

BakeNumberedFileMatch MatchName(StringView name, StringView extension) noexcept {
    BakeNumberedFileMatch out;
    const usize baseBytes = NumberDigits + extension.ByteCount();
    if (name.ByteCount() < baseBytes ||
        StringView(name.Data() + NumberDigits, extension.ByteCount()) != extension) {
        return out;
    }

    for (usize index = 0; index < NumberDigits; ++index) {
        uint32 digit = 0;
        if (!ReadDigit(name.Data()[index], digit)) {
            return out;
        }

        out.number = (out.number << BitsPerDigit) | digit;
    }

    // 임시 파일은 "<이름>.<Guid>.tmp"다.
    const StringView rest(name.Data() + baseBytes, name.ByteCount() - baseBytes);
    out.isTemporary = !rest.IsEmpty();
    out.isMatch = rest.IsEmpty() || (rest.Data()[0] == '.' && rest.EndsWith(AtomicTempSuffix));
    return out;
}

} // namespace BakeWorkerFiles_cpp

Result<String> BakeUnitFileName(uint32 unit, Allocator& allocator) noexcept {
    return TryFormat(allocator, "{:08x}{}", unit, BakeUnitFileExtension);
}

Result<String> BakeAllocationFileName(uint32 allocation, Allocator& allocator) noexcept {
    return TryFormat(allocator, "{:08x}{}", allocation, BakeAllocationFileExtension);
}

Result<String> BakeTexelMarkFileName(uint32 allocation, Allocator& allocator) noexcept {
    return TryFormat(allocator, "{:08x}{}", allocation, BakeTexelMarkFileExtension);
}

Result<String> BakePreviewTilesFileName(uint32 number, Allocator& allocator) noexcept {
    return TryFormat(allocator, "{:08x}{}", number, BakePreviewTilesFileExtension);
}

Result<String> BakePreviewVolumeFileName(uint32 number, Allocator& allocator) noexcept {
    return TryFormat(allocator, "{:08x}{}", number, BakePreviewVolumeFileExtension);
}

BakeNumberedFileMatch MatchBakeUnitFileName(StringView name) noexcept {
    return BakeWorkerFiles_cpp::MatchName(name, BakeUnitFileExtension);
}

BakeNumberedFileMatch MatchBakeAllocationFileName(StringView name) noexcept {
    return BakeWorkerFiles_cpp::MatchName(name, BakeAllocationFileExtension);
}

BakeNumberedFileMatch MatchBakeTexelMarkFileName(StringView name) noexcept {
    return BakeWorkerFiles_cpp::MatchName(name, BakeTexelMarkFileExtension);
}

BakeNumberedFileMatch MatchBakePreviewTilesFileName(StringView name) noexcept {
    return BakeWorkerFiles_cpp::MatchName(name, BakePreviewTilesFileExtension);
}

BakeNumberedFileMatch MatchBakePreviewVolumeFileName(StringView name) noexcept {
    return BakeWorkerFiles_cpp::MatchName(name, BakePreviewVolumeFileExtension);
}

bool IsBakeOutputTemporary(StringView name) noexcept {
    const StringView outputs[] = {BakeVolumeFileName, BakeResultFileName, BakeDiagnosticFileName};
    for (const StringView output : outputs) {
        // 임시 파일은 "<이름>.<Guid>.tmp"다.
        if (name.StartsWith(output) && name.EndsWith(AtomicTempSuffix) &&
            name.ByteCount() > output.ByteCount() + AtomicTempSuffix.ByteCount() &&
            name.Data()[output.ByteCount()] == '.') {
            return true;
        }
    }

    return false;
}

} // namespace rocks::ignis
