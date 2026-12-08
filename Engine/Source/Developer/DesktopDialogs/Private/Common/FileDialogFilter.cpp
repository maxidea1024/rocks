#include <DesktopDialogs/FileDialogFilter.h>

// 파일 대화상자 형식 필터 문자열이다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD55).
namespace rocks::desktop_dialogs {

namespace {

// 확장자에 둘 수 없는 글자다(패턴 문법 `*.ext;…`·경로 구분자·OS 필터 구분자 `|`).
constexpr StringView ForbiddenExtensionCharacters = ".;*?/\\| ";
// 첫 제어 문자가 아닌 ASCII다(그 아래는 제어 문자).
constexpr unsigned char FirstPrintableAscii = 0x20;
// ASCII DEL(제어 문자)이다.
constexpr unsigned char AsciiDelete = 0x7F;
// 빈 확장자 목록의 패턴이다(모든 파일).
constexpr StringView AllFilesPattern = "*.*";

bool IsValidExtension(StringView extension) noexcept {
    if (extension.IsEmpty()) {
        return false;
    }

    for (usize at = 0; at < extension.ByteCount(); ++at) {
        const unsigned char character = static_cast<unsigned char>(extension.Data()[at]);
        if (character < FirstPrintableAscii || character == AsciiDelete) {
            return false;
        }

        for (usize forbidden = 0; forbidden < ForbiddenExtensionCharacters.ByteCount();
             ++forbidden) {
            if (extension.Data()[at] == ForbiddenExtensionCharacters.Data()[forbidden]) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

Result<void> AppendFileDialogPattern(Span<const StringView> extensions,
                                     StringBuilderBase& out) noexcept {
    // 모두 검사한 뒤 붙인다(잘못된 인자면 out을 건드리지 않는다).
    for (const StringView& extension : extensions) {
        if (!IsValidExtension(extension)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (extensions.IsEmpty()) {
        return out.TryAppend(AllFilesPattern);
    }

    bool first = true;
    for (usize index = 0; index < extensions.Size(); ++index) {
        bool repeated = false;
        for (usize earlier = 0; earlier < index && !repeated; ++earlier) {
            repeated = EqualsIgnoringAsciiCase(extensions[earlier], extensions[index]);
        }

        if (repeated) {
            continue;
        }

        if (!first) {
            if (auto appended = out.TryAppend(";"); !appended) {
                return appended;
            }
        }

        first = false;
        if (auto appended = out.TryAppend("*."); !appended) {
            return appended;
        }

        if (auto appended = out.TryAppend(extensions[index]); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendFileDialogLabel(const FileDialogFilter& filter,
                                   StringBuilderBase& out) noexcept {
    if (filter.name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const StringView& extension : filter.extensions) {
        if (!IsValidExtension(extension)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto appended = out.TryAppend(filter.name); !appended) {
        return appended;
    }

    if (auto appended = out.TryAppend(" ("); !appended) {
        return appended;
    }

    if (auto appended = AppendFileDialogPattern(filter.extensions, out); !appended) {
        return appended;
    }

    return out.TryAppend(")");
}

} // namespace rocks::desktop_dialogs
