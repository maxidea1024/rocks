#include "LevelScriptRequests.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Uri.h>

namespace rocks::editor {

namespace level_script_requests_file {

using sparks::tools::LevelScriptEditRequest;
using sparks::tools::LevelScriptReference;

namespace {

constexpr StringView AddReferenceUri = "vscode://rocks.sparks/levelScript/addReference?";
constexpr StringView AddEventUri = "vscode://rocks.sparks/levelScript/addEvent?";
constexpr StringView FileUriScheme = "file://";
constexpr usize RequestInlineBytes = 512;

using RequestText = StringBuilder<RequestInlineBytes>;

constexpr bool IsSeparator(char value) noexcept {
    return value == '/' || value == '\\';
}

constexpr bool IsAsciiLetter(char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
}

bool StartsWithDrive(StringView path) noexcept {
    const char* text = path.Data();
    return path.ByteCount() > 2 && IsAsciiLetter(text[0]) && text[1] == ':' && IsSeparator(text[2]);
}

Result<void> AppendEncoded(StringView text, RequestText& out) noexcept {
    auto size = PercentEncodedSize(text);
    if (!size) {
        return Result<void>::Failure(size.Error());
    }

    Array<char> encoded(out.GetAllocator());
    if (auto sized = encoded.TryResize(size.Value()); !sized) {
        return sized;
    }

    auto written = TryPercentEncode(text, encoded.View());
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    return out.TryAppend(StringView(encoded.View().Data(), written.Value()));
}

// 절대 경로를 file URI로 바꾼다. 구간마다 인코딩해 '/'는 남긴다. 네트워크 경로(`//server/share`)의
// 서버 이름은 URI의 host 자리에 온다.
Result<void> AppendFileUri(StringView path, RequestText& out) noexcept {
    const bool drive = StartsWithDrive(path);
    if (!drive && (path.IsEmpty() || !IsSeparator(path.Data()[0]))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 인코딩하면 어떤 바이트든 ASCII가 되어 뒤의 JSON 검사에 걸리지 않는다.
    if (!path.ValidateUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool network = !drive && path.ByteCount() > 1 && IsSeparator(path.Data()[1]);
    auto added = out.TryAppend(FileUriScheme);
    if (added && drive) {
        added = out.TryAppend("/");
    }

    usize first = network ? 2 : 0;
    for (usize index = first; added && index <= path.ByteCount(); ++index) {
        if (index < path.ByteCount() && !IsSeparator(path.Data()[index])) {
            continue;
        }

        added = AppendEncoded(path.SliceBytes(first, index - first), out);
        if (added && index < path.ByteCount()) {
            added = out.TryAppend("/");
        }

        first = index + 1;
    }

    return added;
}

Result<void> WriteText(JsonWriter& writer, StringView key, StringView value) noexcept {
    if (value.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto written = writer.Key(key);
    return written ? writer.String(value) : Move(written);
}

Result<void> WriteReference(JsonWriter& writer, const LevelScriptReference& reference) noexcept {
    auto written = WriteText(writer, "name", reference.name);
    if (written) {
        written = WriteText(writer, "type", reference.type);
    }

    return written && !reference.module.IsEmpty() ? WriteText(writer, "import", reference.module)
                                                  : Move(written);
}

Result<void> WriteFileUri(JsonWriter& writer, StringView key, StringView path,
                          Allocator& allocator) noexcept {
    RequestText uri(allocator);
    auto made = AppendFileUri(path, uri);
    return made ? WriteText(writer, key, uri.View()) : Move(made);
}

// 두 요청이 함께 쓰는 앞부분이다: `{"uri":…,"folder":…,"class":…`.
Result<void> BeginRequest(JsonWriter& writer, const LevelScriptEditFile& file, StringView className,
                          Allocator& allocator) noexcept {
    auto made = writer.BeginObject();
    if (made) {
        made = WriteFileUri(writer, "uri", file.path, allocator);
    }

    if (made && !file.folder.IsEmpty()) {
        made = WriteFileUri(writer, "folder", file.folder, allocator);
    }

    return made ? WriteText(writer, "class", className) : Move(made);
}

// 이벤트 추가의 나머지다: `"field":…,"event":…,"reference":{…}`.
Result<void> WriteEvent(JsonWriter& writer, const LevelScriptEditRequest& request) noexcept {
    auto made = WriteText(writer, "field", request.field);
    if (made) {
        made = WriteText(writer, "event", request.event);
    }

    if (!made || request.reference.name.IsEmpty()) {
        return made;
    }

    made = writer.Key("reference");
    if (made) {
        made = writer.BeginObject();
    }

    if (made) {
        made = WriteReference(writer, request.reference);
    }

    return made ? writer.EndObject() : Move(made);
}

Result<void> FinishRequest(StringView command, const RequestText& json, String& out) noexcept {
    RequestText uri(out.GetAllocator());
    auto made = uri.TryAppend(command);
    if (made) {
        made = AppendEncoded(json.View(), uri);
    }

    return made ? out.TryAssign(uri.View()) : Move(made);
}

JsonWriterOptions CompactJson() noexcept {
    JsonWriterOptions options;
    options.compact = true;
    return options;
}

} // namespace

} // namespace level_script_requests_file

using namespace level_script_requests_file;

Result<void> MakeLevelScriptEditUri(const LevelScriptEditFile& file,
                                    const LevelScriptEditRequest& request, String& out) noexcept {
    const bool handler = !request.event.IsEmpty();
    if (handler && !request.reference.name.IsEmpty() && request.reference.name != request.field) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RequestText json(out.GetAllocator());
    JsonWriter writer(json, CompactJson());
    auto made = BeginRequest(writer, file, request.className, out.GetAllocator());
    if (made) {
        made = handler ? WriteEvent(writer, request) : WriteReference(writer, request.reference);
    }

    if (made) {
        made = writer.EndObject();
    }

    return made ? FinishRequest(handler ? AddEventUri : AddReferenceUri, json, out) : Move(made);
}

} // namespace rocks::editor
