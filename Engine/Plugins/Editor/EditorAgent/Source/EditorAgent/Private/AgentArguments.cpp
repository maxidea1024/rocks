#include "AgentArguments.h"

#include "EditorAgentLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Json.h>

namespace rocks::editor {

namespace {

bool IsOfType(JsonValue value, StringView type) noexcept {
    return type == "string"    ? value.IsString()
           : type == "integer" ? value.IsNumber() && value.TryGetInt64()
           : type == "number"  ? value.IsNumber()
           : type == "boolean" ? value.IsBool()
           : type == "array"   ? value.IsArray()
           : type == "object"  ? value.IsObject()
                               : value.IsNull();
}

StringView TypeInWords(StringView type) noexcept {
    return type == "string"    ? "a string"
           : type == "integer" ? "an integer"
           : type == "number"  ? "a number"
           : type == "boolean" ? "true or false"
           : type == "array"   ? "a list"
           : type == "object"  ? "an object"
                               : "null";
}

// type은 이름 하나나 이름의 목록이다.
bool CheckType(JsonValue type, JsonValue value, StringView path, StringBuilderBase& out) noexcept {
    if (!type.IsValid()) {
        return true;
    }

    const usize count = type.IsArray() ? type.Size() : 1;
    const auto nameAt = [&](usize index) noexcept {
        return type.IsArray() ? type.At(index).GetString() : type.GetString();
    };
    for (usize index = 0; index < count; ++index) {
        if (IsOfType(value, nameAt(index))) {
            return true;
        }
    }

    // 정수와 글을 함께 받는 자리는 객체의 번호다.
    if (count > 1) {
        out.AppendFormat("{} must be an object ID (a number such as 12); find gives the IDs", path);
    } else {
        out.AppendFormat("{} must be {}", path, TypeInWords(nameAt(0)));
    }

    return false;
}

bool CheckChoice(JsonValue choices, JsonValue value, StringView path,
                 StringBuilderBase& out) noexcept {
    if (!choices.IsValid()) {
        return true;
    }

    for (usize index = 0; index < choices.Size(); ++index) {
        if (value.IsString() && value.GetString() == choices.At(index).GetString()) {
            return true;
        }
    }

    out.AppendFormat("{} must be one of ", path);
    for (usize index = 0; index < choices.Size(); ++index) {
        out.AppendFormat("{}{}", index > 0 ? ", " : "", choices.At(index).GetString());
    }

    return false;
}

bool CheckValue(Allocator& allocator, JsonValue schema, JsonValue value, StringView path,
                StringBuilderBase& out) noexcept {
    if (value.IsNull()) {
        return true;
    }

    if (!CheckType(schema.Find("type"), value, path, out) ||
        !CheckChoice(schema.Find("enum"), value, path, out)) {
        return false;
    }

    const JsonValue items = schema.Find("items");
    if (items.IsValid() && value.IsArray()) {
        for (usize index = 0; index < value.Size(); ++index) {
            StringBuilder<64> item(allocator);
            item.AppendFormat("{}[{}]", path, index);
            if (!CheckValue(allocator, items, value.At(index), item.View(), out)) {
                return false;
            }
        }
    }

    // 인자가 없는 도구에 온 것은 무엇이든 뜻이 없으므로 넘긴다.
    const JsonValue known = schema.Find("properties");
    if (!known.IsValid() || known.Size() == 0 || !value.IsObject()) {
        return true;
    }

    for (usize index = 0; index < value.Size(); ++index) {
        const StringView key = value.KeyAt(index);
        const JsonValue expected = known.Find(key);
        if (!expected.IsValid()) {
            if (!path.IsEmpty()) {
                out.AppendFormat("{}: ", path);
            }

            out.AppendFormat("no argument \"{}\"; use ", key);
            for (usize name = 0; name < known.Size(); ++name) {
                out.AppendFormat("{}{}", name > 0 ? ", " : "", known.KeyAt(name));
            }

            return false;
        }

        StringBuilder<64> member(allocator);
        member.AppendFormat("{}{}{}", path, path.IsEmpty() ? "" : ".", key);
        if (!CheckValue(allocator, expected, value.ValueAt(index), member.View(), out)) {
            return false;
        }
    }

    return true;
}

} // namespace

bool CheckAgentArguments(Allocator& allocator, StringView schema, JsonValue arguments,
                         StringBuilderBase& out) noexcept {
    if (!arguments.IsValid()) {
        return true;
    }

    JsonDocument document(allocator);
    if (const JsonError error = document.Parse(schema); !error.Succeeded()) {
        // schema는 코드 안의 글이고 시험이 읽힌다는 것을 지킨다. 남은 까닭은 메모리뿐이다.
        Log::Warning(LogEditorAgent, "The arguments of a tool could not be checked ({Error})",
                     JsonErrorMessage(error.code));
        return true;
    }

    if (!arguments.IsNull() && !arguments.IsObject()) {
        static_cast<void>(out.TryAppend("the arguments must be an object"));
        return false;
    }

    return CheckValue(allocator, document.Root(), arguments, {}, out);
}

} // namespace rocks::editor
