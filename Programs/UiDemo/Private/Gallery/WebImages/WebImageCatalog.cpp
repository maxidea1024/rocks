#include "WebImageCatalog.h"

#include "../../DemoFiles.h"
#include "../../DemoLog.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::ui::gallery {

namespace {

// 엔진 폴더 기준 견본 목록 파일이다.
constexpr StringView WebImageCatalogPath = "../Programs/UiDemo/Content/WebImages.json5";

bool IsNonEmptyString(const JsonValue& value) noexcept {
    return value.IsString() && !value.GetString().IsEmpty();
}

} // namespace

WebImageCatalog::WebImageCatalog(Allocator& allocator) noexcept
    : bytes_(allocator), document_(allocator), samples_(allocator) {
}

Result<void> WebImageCatalog::Fail(ErrorCode code) noexcept {
    samples_.Clear();
    return Result<void>::Failure(code);
}

Result<void> WebImageCatalog::Load() noexcept {
    samples_.Clear();
    if (auto read = ReadEngineFile(WebImageCatalogPath, bytes_); !read) {
        Log::Error(LogUiDemo, "The web image catalog '{Path}' could not be read ({Error})",
                   WebImageCatalogPath, ErrorCodeName(read.Error()));
        return Fail(read.Error());
    }

    JsonReadOptions options;
    options.syntax = JsonSyntax::Json5;
    const StringView text(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size());
    if (const JsonError error = document_.Parse(text, options); !error.Succeeded()) {
        Log::Error(LogUiDemo,
                   "The web image catalog has a syntax error at {Line}:{Column} ({Reason})",
                   error.position.line, error.position.column,
                   JsonErrorMessage(error.code, JsonSyntax::Json5));
        return Fail(error.code == JsonErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                             : ErrorCode::CorruptData);
    }

    const JsonValue root = document_.Root();
    const JsonValue version = root.Find("version");
    const auto versionNumber = version.IsNumber() ? version.TryGetInt64()
                                                  : Result<int64>::Failure(ErrorCode::TypeMismatch);
    if (!versionNumber || versionNumber.Value() != FormatVersion) {
        Log::Error(LogUiDemo, "The web image catalog must have version {Version}", FormatVersion);
        return Fail(ErrorCode::CorruptData);
    }

    const JsonValue images = root.Find("images");
    if (!images.IsArray()) {
        Log::Error(LogUiDemo, "The web image catalog has no 'images' array");
        return Fail(ErrorCode::CorruptData);
    }

    if (auto reserved = samples_.TryReserve(images.Size()); !reserved) {
        return Fail(reserved.Error());
    }

    HashSet<StringView> urls(samples_.GetAllocator());
    for (usize i = 0; i < images.Size(); ++i) {
        const JsonValue image = images.At(i);
        const JsonValue title = image.Find("title");
        const JsonValue url = image.Find("url");
        const JsonValue credit = image.Find("credit");
        if (!image.IsObject() || !IsNonEmptyString(title) || !IsNonEmptyString(url) ||
            (credit.IsValid() && !credit.IsString())) {
            Log::Error(LogUiDemo,
                       "Web image catalog entry {Index} needs a non-empty title and url and a "
                       "string credit",
                       i);
            return Fail(ErrorCode::CorruptData);
        }

        auto added = urls.Add(url.GetString());
        if (!added) {
            return Fail(added.Error());
        }

        if (added.Value() == InsertOutcome::AlreadyPresent) {
            Log::Error(LogUiDemo, "Web image catalog entry {Index} repeats the url '{Url}'", i,
                       url.GetString());
            return Fail(ErrorCode::CorruptData);
        }

        if (auto pushed =
                samples_.TryPushBack({title.GetString(), url.GetString(),
                                      credit.IsValid() ? credit.GetString() : StringView{}});
            !pushed) {
            return Fail(pushed.Error());
        }
    }

    return Result<void>::Success();
}

Span<const WebImageSample> WebImageCatalog::Samples() const noexcept {
    return samples_.View();
}

} // namespace rocks::ui::gallery
