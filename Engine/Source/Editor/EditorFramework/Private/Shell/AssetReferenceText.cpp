#include <EditorFramework/Shell/AssetReferenceText.h>

namespace rocks::editor {

namespace {

// 참조 글의 경로 따옴표다(UE ExportText `'`).
constexpr char AssetReferenceQuote = '\'';
constexpr StringView AssetReferenceQuoteText{&AssetReferenceQuote, 1};

bool IsAssetReferenceSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// 앞뒤 공백을 뺀 글이다.
StringView TrimAssetReference(StringView text) noexcept {
    const char* data = text.Data();
    usize begin = 0;
    usize end = text.ByteCount();
    while (begin < end && IsAssetReferenceSpace(data[begin])) {
        ++begin;
    }

    while (end > begin && IsAssetReferenceSpace(data[end - 1])) {
        --end;
    }

    return text.SliceBytes(begin, end - begin);
}

// 첫 따옴표 자리다(없으면 byteCount).
usize FindAssetReferenceQuote(StringView text) noexcept {
    const char* data = text.Data();
    for (usize at = 0; at < text.ByteCount(); ++at) {
        if (data[at] == AssetReferenceQuote) {
            return at;
        }
    }

    return text.ByteCount();
}

} // namespace

Result<void> FormatAssetReference(StringView toolName, StringView path, String& out) noexcept {
    if (toolName.IsEmpty() || path.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto added = out.TryAppend(toolName);
    if (added) {
        added = out.TryAppend(AssetReferenceQuoteText);
    }

    if (added) {
        added = out.TryAppend(path);
    }

    if (added) {
        added = out.TryAppend(AssetReferenceQuoteText);
    }

    return added;
}

Result<AssetReferenceParts> ParseAssetReference(StringView text) noexcept {
    const StringView trimmed = TrimAssetReference(text);
    if (trimmed.IsEmpty()) {
        return Result<AssetReferenceParts>::Failure(ErrorCode::InvalidArgument);
    }

    // 따옴표가 없으면 경로만 있는 글이다.
    const usize size = trimmed.ByteCount();
    const usize open = FindAssetReferenceQuote(trimmed);
    if (open == size) {
        return Result<AssetReferenceParts>::Success({.toolName = {}, .path = trimmed});
    }

    // `<도구 이름>'<경로>'`: 도구 이름이 있고, 끝 글자가 닫는 따옴표이며 경로가 비지 않았고 경로
    // 안에 따옴표가 없다.
    const usize last = size - 1;
    if (open == 0 || last <= open + 1 || trimmed.Data()[last] != AssetReferenceQuote) {
        return Result<AssetReferenceParts>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView path = trimmed.SliceBytes(open + 1, last - open - 1);
    if (FindAssetReferenceQuote(path) != path.ByteCount()) {
        return Result<AssetReferenceParts>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<AssetReferenceParts>::Success(
        {.toolName = trimmed.SliceBytes(0, open), .path = path});
}

} // namespace rocks::editor
