#include "StableIdTypes.h"

#include <Core/Guid.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextMemory.h>

namespace rocks {

namespace {

// 귀속 파일의 꼴이다(MetaCompiler `ids` 도구가 쓴다 — 7.3절 "LZ5a2d2a 구현 규칙").
constexpr int64 StableIdsSchema = 1;
constexpr StringView StableIdsSchemaKey = "schema";
constexpr StringView StableIdsEntriesKey = "entries";
constexpr StringView StableIdsKindKey = "kind";
constexpr StringView StableIdsNameKey = "name";
constexpr StringView StableIdsIdKey = "id";
constexpr StringView StableIdsRetiredKey = "retired";
constexpr StringView StableIdsTypeKind = "type";

constexpr StringView StableIdsFileMessage =
    "the stable id file must be an object with schema 1 and an entries array";
constexpr StringView StableIdsEntryMessage =
    "a stable id entry must be an object with string kind, name and id and a bool retired";

// 오류 하나를 더한다. at은 그 값의 자리다.
Result<void> StableIdsAddError(Array<StableIdFileError>& errors, JsonPosition at,
                               StringView message) noexcept {
    StableIdFileError error;
    error.line = at.line;
    error.column = at.column;
    if (auto assigned = error.message.TryAssign(message); !assigned) {
        return assigned;
    }

    return errors.TryPushBack(Move(error));
}

// 최상위 꼴(객체, schema 1, entries 배열)이 맞는지다. 틀리면 그 값(없으면 최상위)의 자리를 at에.
bool StableIdsFileShapeIsValid(JsonValue root, JsonValue& entries, JsonPosition& at) noexcept {
    at = root.Position();
    if (!root.IsObject()) {
        return false;
    }

    const JsonValue schema = root.Find(StableIdsSchemaKey);
    if (!schema.IsValid()) {
        return false;
    }

    if (!schema.IsNumber()) {
        at = schema.Position();
        return false;
    }

    auto value = schema.TryGetInt64();
    if (!value || value.Value() != StableIdsSchema) {
        at = schema.Position();
        return false;
    }

    entries = root.Find(StableIdsEntriesKey);
    if (!entries.IsValid()) {
        return false;
    }

    if (!entries.IsArray()) {
        at = entries.Position();
        return false;
    }

    return true;
}

// 항목 하나의 꼴(객체, 문자열 kind·name·id, bool retired)이 맞는지다.
bool StableIdsEntryShapeIsValid(JsonValue entry) noexcept {
    return entry.IsObject() && entry.Find(StableIdsKindKey).IsString() &&
           entry.Find(StableIdsNameKey).IsString() && entry.Find(StableIdsIdKey).IsString() &&
           entry.Find(StableIdsRetiredKey).IsBool();
}

} // namespace

StableIdFileError::StableIdFileError() noexcept : message(TextAllocator()) {
}

Result<void> ReadStableIdTypes(StringView bytes, Array<MetadataGatherType>& types,
                               Array<StableIdFileError>& errors) noexcept {
    JsonDocument document(TextAllocator());
    const JsonError parsed = document.Parse(bytes);
    if (parsed.code == JsonErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!parsed.Succeeded()) {
        auto message = TryFormat(TextAllocator(), "cannot parse the stable id file: {}",
                                 StringView(JsonErrorMessage(parsed.code)));
        if (!message) {
            return Result<void>::Failure(message.Error());
        }

        return StableIdsAddError(errors, parsed.position, message.Value().View());
    }

    JsonValue entries;
    JsonPosition at;
    if (!StableIdsFileShapeIsValid(document.Root(), entries, at)) {
        return StableIdsAddError(errors, at, StableIdsFileMessage);
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        const JsonValue entry = entries.At(index);
        if (!StableIdsEntryShapeIsValid(entry)) {
            if (auto added = StableIdsAddError(errors, entry.Position(), StableIdsEntryMessage);
                !added) {
                return added;
            }

            continue;
        }

        if (entry.Find(StableIdsKindKey).GetString() != StableIdsTypeKind ||
            entry.Find(StableIdsRetiredKey).GetBool()) {
            continue;
        }

        const JsonValue id = entry.Find(StableIdsIdKey);
        const StringView name = entry.Find(StableIdsNameKey).GetString();
        auto guid = TryParseGuid(id.GetString());
        if (!guid || guid.Value() == Guid{}) {
            auto message =
                TryFormat(TextAllocator(), "the stable id '{}' of type '{}' is not a valid id",
                          id.GetString(), name);
            if (!message) {
                return Result<void>::Failure(message.Error());
            }

            if (auto added = StableIdsAddError(errors, id.Position(), message.Value().View());
                !added) {
                return added;
            }

            continue;
        }

        MetadataGatherType type;
        type.id = guid.Value();
        if (auto assigned = type.name.TryAssign(name); !assigned) {
            return assigned;
        }

        if (auto pushed = types.TryPushBack(Move(type)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
