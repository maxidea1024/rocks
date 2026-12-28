#include <Base/Types.h>
#include <ToolElements/Editing/JsonMarker.h>

namespace rocks::ui {

namespace json_marker_file {

namespace {

bool IsJsonSpace(char character) noexcept {
    return character == ' ' || character == '\t' || character == '\r' || character == '\n';
}

StringView SkipSpace(StringView text) noexcept {
    usize at = 0;
    while (at < text.ByteCount() && IsJsonSpace(text.Data()[at])) {
        ++at;
    }

    return text.SliceBytes(at, text.ByteCount() - at);
}

// text가 wanted로 시작하면 뗀 나머지를 text에 남긴다.
bool Take(StringView& text, StringView wanted) noexcept {
    if (text.ByteCount() < wanted.ByteCount() || text.SliceBytes(0, wanted.ByteCount()) != wanted) {
        return false;
    }

    text = text.SliceBytes(wanted.ByteCount(), text.ByteCount() - wanted.ByteCount());
    return true;
}

} // namespace

} // namespace json_marker_file

using namespace json_marker_file;

bool StartsWithJsonKey(StringView text, StringView key) noexcept {
    text = SkipSpace(text);
    if (!Take(text, "{")) {
        return false;
    }

    text = SkipSpace(text);
    return Take(text, "\"") && Take(text, key) && Take(text, "\"");
}

} // namespace rocks::ui
