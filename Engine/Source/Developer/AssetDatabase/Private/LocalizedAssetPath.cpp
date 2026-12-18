#include "AssetDatabaseInternal.h"

#include <AssetDatabase/LocalizedAssetPath.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>

// 언어별 에셋 판의 경로 규칙이다(Docs/Design/Localization 6.5절 "LZ5d1 구현 규칙").
namespace rocks {

namespace {

constexpr char LocalizedPathSeparator = '/';

// 원본 경로 조립 임시 저장소의 인라인 byte 수다(원본은 판보다 짧아 경로 상한 안이다).
constexpr usize LocalizedSourceScratchBytes = MaxLogicalPathBytes;

// from부터 다음 '/'의 위치다. 없으면 text의 byte 수다.
usize LocalizedPathSeparatorAt(StringView text, usize from) noexcept {
    usize index = from;
    while (index < text.ByteCount() && text.Data()[index] != LocalizedPathSeparator) {
        ++index;
    }

    return index;
}

// from부터 끝까지다(from이 끝이면 빈 뷰).
StringView LocalizedPathTail(StringView text, usize from) noexcept {
    if (from >= text.ByteCount()) {
        return StringView();
    }

    return text.SliceBytes(from, text.ByteCount() - from);
}

// text의 첫 구성 요소다.
StringView LocalizedPathHead(StringView text) noexcept {
    return text.SliceBytes(0, LocalizedPathSeparatorAt(text, 0));
}

} // namespace

LocalizedAssetPathParts SplitLocalizedAssetPath(const LogicalPath& path) noexcept {
    LocalizedAssetPathParts parts;
    // 비교 키는 구성 요소마다 접은 것을 '/'로 이었으므로 구성 요소 수와 차례가 Text()와 같다.
    const StringView key = path.Key();
    const usize keyMountEnd = LocalizedPathSeparatorAt(key, 0);
    const StringView keyRest = LocalizedPathTail(key, keyMountEnd + 1);
    if (keyRest.IsEmpty() || LocalizedPathHead(keyRest) != LocalizedAssetFolderKey) {
        return parts;
    }

    const StringView text = path.Relative();
    const usize folderEnd = LocalizedPathSeparatorAt(text, 0);
    const usize cultureEnd = LocalizedPathSeparatorAt(text, folderEnd + 1);
    if (cultureEnd >= text.ByteCount()) {
        parts.kind = LocalizedAssetPathKind::NoCultureFolder;
        return parts;
    }

    const usize keyCultureEnd =
        LocalizedPathSeparatorAt(keyRest, LocalizedPathSeparatorAt(keyRest, 0) + 1);
    if (LocalizedPathHead(LocalizedPathTail(keyRest, keyCultureEnd + 1)) ==
        LocalizedAssetFolderKey) {
        parts.kind = LocalizedAssetPathKind::Nested;
        return parts;
    }

    parts.kind = LocalizedAssetPathKind::Variant;
    parts.culture = text.SliceBytes(folderEnd + 1, cultureEnd - folderEnd - 1);
    parts.relative = LocalizedPathTail(text, cultureEnd + 1);
    return parts;
}

Result<LogicalPath> LocalizedAssetSourcePath(Allocator& allocator,
                                             const LogicalPath& path) noexcept {
    const LocalizedAssetPathParts parts = SplitLocalizedAssetPath(path);
    if (parts.kind != LocalizedAssetPathKind::Variant) {
        return Result<LogicalPath>::Failure(ErrorCode::InvalidArgument);
    }

    StringBuilder<LocalizedSourceScratchBytes> source(allocator);
    const StringView pieces[] = {path.Mount(), StringView(&LocalizedPathSeparator, 1),
                                 parts.relative};
    if (auto appended = asset_database_detail::AppendAll(source, pieces); !appended) {
        return Result<LogicalPath>::Failure(appended.Error());
    }

    return ParseLogicalPath(allocator, source.View(), nullptr);
}

LocalizedCultureFolder CheckLocalizedAssetCulture(StringView folder) noexcept {
    auto tag = CultureTag::Parse(folder);
    if (!tag) {
        return LocalizedCultureFolder::NotCulture;
    }

    // 판정은 정규화한 태그로 먼저 한다 — NotNormalized는 고치면 Valid가 될 폴더에만 낸다(고친 뒤
    // 또 다른 오류가 나지 않게).
    if (IsPseudoCulture(tag.Value())) {
        return LocalizedCultureFolder::Pseudo;
    }

    if (tag.Value().View() == SourceTextCulture) {
        return LocalizedCultureFolder::SourceCulture;
    }

    if (auto match = CultureMatchForm(tag.Value()); !match) {
        // 확장형이 길이 상한을 넘는 긴 태그(CapacityExceeded)는 언어 폴더로 쓸 수 없는 태그다.
        return match.Error() == ErrorCode::Unsupported ? LocalizedCultureFolder::UnknownLanguage
                                                       : LocalizedCultureFolder::NotCulture;
    }

    if (tag.Value().View() != folder) {
        return LocalizedCultureFolder::NotNormalized;
    }

    return LocalizedCultureFolder::Valid;
}

const char* LocalizedCultureFolderName(LocalizedCultureFolder value) noexcept {
    switch (value) {
    case LocalizedCultureFolder::Valid:
        return "Valid";
    case LocalizedCultureFolder::NotNormalized:
        return "NotNormalized";
    case LocalizedCultureFolder::NotCulture:
        return "NotCulture";
    case LocalizedCultureFolder::SourceCulture:
        return "SourceCulture";
    case LocalizedCultureFolder::Pseudo:
        return "Pseudo";
    case LocalizedCultureFolder::UnknownLanguage:
        return "UnknownLanguage";
    }

    return "Unknown";
}

} // namespace rocks
