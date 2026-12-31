#include "AgentLevelEditSummary.h"

#include "AgentChatJson.h"
#include "AgentObjectText.h"
#include "AgentReferences.h"

#include <Core/Text/String.h>
#include <World/Component.generated.h>
#include <World/Component.h>

namespace rocks::editor {

namespace {

constexpr usize MaxLines = 24;
constexpr usize MaxShownValueBytes = 80;
constexpr StringView Arrow = " \xE2\x86\x92 ";
constexpr StringView Minus = "\xE2\x88\x92 ";

struct Summary {
    World& world;
    const AgentObjectIds& ids;
    StringBuilderBase& out;

    void Target(JsonValue id) const noexcept {
        uint32 number = 0;
        if (id.IsString()) {
            number = ParseAgentId(id.GetString());
        } else if (id.IsNumber()) {
            number = ParseAgentId(id.RawNumber());
        }

        const ObjectHandle object = ids.HandleOf(number);
        if (object.IsNull() || !world.Objects().AcquireType(world.Access(), object)) {
            out.Append(id.IsString() ? id.GetString() : id.IsNumber() ? id.RawNumber() : "?");
            return;
        }

        if (const ObjectHandle actor = world.GetOwningActor(object); !actor.IsNull()) {
            Label(actor);
            out.Append(".");
        }

        Label(object);
    }

    // 타입 없이 이름만 쓴다.
    void Label(ObjectHandle object) const noexcept {
        StringBuilder<128> name(out.GetAllocator());
        WriteAgentName(world, object, name);
        const StringView text = name.View();
        usize end = text.ByteCount();
        while (end > 0 && text.Data()[end - 1] != ':') {
            --end;
        }

        out.Append(end == 0 ? text : text.SliceBytes(0, end - 1));
    }

    void Value(StringView path, JsonValue value, bool& any) const noexcept {
        out.Append(any ? StringView(", ") : StringView(": ")).Append(path).Append(Arrow);
        any = true;
        String shown(out.GetAllocator());
        if (AgentChatWriteExact(value, shown)) {
            const StringView text = shown.View().LeftBytesAtCodePoint(MaxShownValueBytes);
            out.Append(text);
            out.Append(text.ByteCount() == shown.ByteCount() ? "" : "\xE2\x80\xA6");
        }
    }

    void Values(JsonValue operation) const noexcept {
        bool any = false;
        constexpr StringView Placement[] = {"at", "rot", "scale"};
        for (const StringView key : Placement) {
            if (const JsonValue value = operation.Find(key); value.IsValid()) {
                Value(key, value, any);
            }
        }

        if (const JsonValue parent = operation.Find("parent"); parent.IsValid()) {
            out.Append(any ? ", parent" : ": parent").Append(Arrow);
            any = true;
            if (parent.IsNull()) {
                out.Append("none");
            } else {
                Target(parent);
            }
        }

        const JsonValue values = operation.Find("values");
        for (usize index = 0; values.IsObject() && index < values.Size(); ++index) {
            Value(values.KeyAt(index), values.ValueAt(index), any);
        }
    }

    void Line(JsonValue operation) const noexcept {
        const StringView kind = AgentChatTextOf(operation.Find("op"));
        const StringView label = AgentChatTextOf(operation.Find("label"));
        if (kind == "delete") {
            const JsonValue all = operation.Find("ids");
            out.Append(Minus);
            for (usize index = 0; all.IsArray() && index < all.Size(); ++index) {
                out.Append(index == 0 ? "" : ", ");
                Target(all.At(index));
            }

            if (const JsonValue one = operation.Find("id"); one.IsValid()) {
                Target(one);
            }
        } else if (kind == "spawn" || kind == "add") {
            out.Append("+ ").Append(AgentChatTextOf(operation.Find("type")));
            if (!label.IsEmpty()) {
                out.Append(" \"").Append(label).Append("\"");
            }

            if (kind == "add") {
                out.Append(Arrow);
                Target(operation.Find("id"));
            }

            Values(operation);
        } else {
            Target(operation.Find("id"));
            Values(operation);
        }

        out.Append("\n");
    }
};

} // namespace

void WriteAgentEditSummary(World& world, const AgentObjectIds& ids, JsonValue arguments,
                           StringBuilderBase& out) noexcept {
    const JsonValue operations = arguments.IsValid() ? arguments.Find("ops") : JsonValue();
    if (!operations.IsArray()) {
        return;
    }

    const Summary summary{world, ids, out};
    const usize shown = operations.Size() < MaxLines ? operations.Size() : MaxLines;
    for (usize index = 0; index < shown; ++index) {
        if (operations.At(index).IsObject()) {
            summary.Line(operations.At(index));
        }
    }

    if (operations.Size() > shown) {
        out.AppendFormat("+{}\xE2\x80\xA6\n", operations.Size() - shown);
    }
}

} // namespace rocks::editor
