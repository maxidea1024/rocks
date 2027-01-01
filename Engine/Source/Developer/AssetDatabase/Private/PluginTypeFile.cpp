#include "PluginTypeFile.h"

#include <Core/FileRead.h>
#include <Core/Guid.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Object/EditorDisplayText.h>
#include <Platform/File.h>

// 플러그인 모듈의 타입 번호 파일 읽기다.
namespace rocks::asset_database_detail {

namespace {

// 번호 파일 하나의 크기 한도다. 가장 큰 엔진 모듈의 파일도 1 MiB 안팎이다.
constexpr uint64 MaxIdentityFileBytes = 64ull * 1024 * 1024;

// `rocks::terrain::TerrainActor`에서 마지막 이름만 돌려준다.
StringView LastNameSegment(StringView name) noexcept {
    usize start = 0;
    for (usize index = 0; index < name.ByteCount(); ++index) {
        if (name.Data()[index] == ':') {
            start = index + 1;
        }
    }

    return StringView(name.Data() + start, name.ByteCount() - start);
}

StringView StringOf(JsonValue owner, StringView key) noexcept {
    const JsonValue value = owner.Find(key);
    return value.IsString() ? value.GetString() : StringView();
}

Result<void> ReadRows(Allocator& allocator, StringView path, Array<PluginTypeRow>& rows,
                      usize& damaged) noexcept {
    Array<uint8> bytes(allocator);
    bool existed = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), path, MaxIdentityFileBytes, bytes,
                                  existed);
        !read || !existed) {
        return read;
    }

    JsonDocument document(allocator);
    const JsonError parsed =
        document.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    if (parsed.code == JsonErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const JsonValue entries = document.Root().Find("entries");
    if (!parsed.Succeeded() || !entries.IsArray()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        const JsonValue entry = entries.At(index);
        if (StringOf(entry, "kind") != "type") {
            continue;
        }

        // 번호가 틀린 항목은 어느 타입과도 맞지 않는다. 다른 항목은 쓸 수 있으므로 수만 센다.
        const auto id = TryParseGuid(StringOf(entry, "id"));
        if (!id) {
            ++damaged;
            continue;
        }

        const JsonValue retired = entry.Find("retired");
        PluginTypeRow row{.id = id.Value(),
                          .name = String(allocator),
                          .retired = retired.IsBool() && retired.GetBool()};
        if (auto named = DefaultDisplayName(LastNameSegment(StringOf(entry, "name")), row.name);
            !named) {
            return named;
        }

        if (auto pushed = rows.TryPushBack(Move(row)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> MakePluginTypeFilePath(StringView folder, StringView module, String& path) noexcept {
    path.Clear();
    const StringView pieces[] = {folder, "/Source/", module, "/", module, ".rocksids.json"};
    for (const StringView piece : pieces) {
        if (auto appended = path.TryAppend(piece); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadPluginTypeFile(Allocator& allocator, StringView path, Array<PluginTypeRow>& rows,
                                usize* damaged) noexcept {
    rows.Clear();
    usize unreadable = 0;
    Result<void> read = ReadRows(allocator, path, rows, unreadable);
    if (!read) {
        rows.Clear();
        unreadable = 0;
    }

    if (damaged != nullptr) {
        *damaged = unreadable;
    }

    return read;
}

} // namespace rocks::asset_database_detail
