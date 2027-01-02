#include "NetStateTextParts.h"
#include "NetStateWire.h"

#include <NetBase/NetMemory.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetStateStore.h>
#include <NetReplication/NetTypeNames.h>

namespace rocks::net {

uint64 MostBits(const NetSchema& schema) noexcept {
    uint64 bits = 0;
    for (usize index = 0; index < schema.Fields().Size(); ++index) {
        const uint32 units = schema.Fields()[index].unitCount;
        bits += schema.FieldNode(index).maxBits + (units != 0 ? MostFieldMaskBits(units) : 0);
    }

    return bits;
}

namespace {

constexpr usize SchemaHashCharacters = 8;

// 화면이나 로그의 줄을 바꾸거나, 글의 방향을 뒤집거나, 보이지 않아서 다른 글을 같은 글로 보이게
// 하는 문자다. U+200C와 U+200D는 여러 언어의 글과 이모지가 쓰므로 그대로 둔다.
constexpr bool IsControl(char32_t point) noexcept {
    return point < 0x20 || (point >= 0x7F && point <= 0x9F) || point == 0x061C || point == 0x180E ||
           point == 0x200B || point == 0x200E || point == 0x200F ||
           (point >= 0x2028 && point <= 0x202E) || (point >= 0x2060 && point <= 0x206F) ||
           point == 0xFEFF;
}

} // namespace

void AppendEscaped(StringBuilderBase& out, char32_t point, char32_t quote) noexcept {
    if (point == quote || point == U'\\') {
        out.AppendFormat("\\{}", static_cast<char>(point));
    } else if (point == U'\n') {
        out.Append("\\n");
    } else if (point == U'\r') {
        out.Append("\\r");
    } else if (point == U'\t') {
        out.Append("\\t");
    } else if (IsControl(point)) {
        out.AppendFormat("\\u{{{:x}}}", static_cast<uint32>(point));
    } else {
        (void)out.TryAppendCodePoint(static_cast<uint32>(point));
    }
}

void AppendObjectId(StringBuilderBase& out, NetObjectId id) noexcept {
    if (id.IsNull()) {
        out.Append("null");
    } else {
        out.AppendFormat("#{}.{}", id.Index(), id.Generation());
    }
}

void AppendQuoted(StringBuilderBase& out, StringView text) noexcept {
    out.Append("\"");
    if (const auto points = text.TryCodePoints()) {
        for (const char32_t point : points.Value()) {
            char storage[16];
            FixedStringBuilder unit{Span<char>(storage)};
            AppendEscaped(unit, point, U'"');
            out.Append(unit.View());
        }
    }

    out.Append("\"");
}

void AppendPartName(StringBuilderBase& out, TypeRegistry& types, StringView schema, uint32 serial,
                    TypeId type) noexcept {
    const bool derived = type != TypeId{};
    if (!derived) {
        out.Append(schema);
    } else if (const auto actual = types.Acquire(type)) {
        out.Append(NetTypeName(actual.Value()));
    } else {
        out.AppendFormat("class {:016x}{:016x}, which is not known here", type.high, type.low);
    }

    if (serial != 0) {
        out.AppendFormat(" (added #{})", serial);
    }

    if (derived) {
        out.AppendFormat(" as {}", schema);
    }
}

void AppendStateObject(StringBuilderBase& out, NetObjectId id, StringView schema, bool owned,
                       bool controlling) noexcept {
    AppendObjectId(out, id);
    out.AppendFormat(" {}{}{}\n", schema, owned ? ", owned" : "",
                     controlling ? ", controlling" : "");
}

void AppendStatePart(StringBuilderBase& out, const NetStatePart& part) noexcept {
    out.AppendFormat("  part {} {}", part.number, part.schema->Name());
    if (part.serial != 0) {
        out.AppendFormat(" (added #{})", part.serial);
    }

    if (part.type != TypeId{}) {
        // 이름은 한쪽에 없을 수 있다.
        out.AppendFormat(" class {:016x}{:016x}", part.type.high, part.type.low);
    }

    out.Append("\n");
    const Span<const NetSchemaField> fields = part.schema->Fields();
    for (usize field = 0; field < fields.Size() && !out.HasFailed(); ++field) {
        if (!part.fields.Test(field)) {
            continue;
        }

        out.AppendFormat("    {} {} = ", field, fields[field].name);
        if (part.initial.Test(field)) {
            out.Append("(initial only)");
        } else {
            (void)part.schema->DescribeValue(field, part.state, part.audience, part.references,
                                             {.hashWhole = true}, out);
        }

        out.Append("\n");
    }
}

Result<void> DescribeSchemas(const NetSchemaTable& table, const NetStateStore& store,
                             StringBuilderBase& out) noexcept {
    Array<uint32> order(NetAllocator());
    for (uint32 number = 0; number < table.Count(); ++number) {
        if (auto pushed = order.TryPushBack(number); !pushed) {
            return pushed;
        }
    }

    order.Sort([&table](uint32 left, uint32 right) noexcept {
        const int compared = StringView::CompareBytes(table.At(left)->Schema().Name(),
                                                      table.At(right)->Schema().Name());
        return compared != 0 ? compared < 0 : left < right;
    });

    usize fields = 0;
    usize objects = 0;
    usize bytes = 0;
    for (const uint32 number : order) {
        const NetTypeSchema& type = *table.At(number);
        const NetSchema& schema = type.Schema();
        char hash[ContentHash::HexBytes + 1];
        type.Hash().ToHex(hash);
        const uint64 bits = MostBits(schema);
        const usize count = store.CountOf(type);
        out.AppendFormat("{} {}: {} fields, {} RPCs, {} state bytes, at most {} bits, {} objects\n",
                         StringView(hash, SchemaHashCharacters), schema.Name(),
                         schema.Fields().Size(), type.Rpcs().Size(), schema.StateSize(), bits,
                         count);
        fields += schema.Fields().Size();
        objects += count;
        bytes += count * schema.StateSize();
    }

    out.AppendFormat("{} classes, {} fields, {} objects with {} state bytes\n", table.Count(),
                     fields, objects, bytes);
    return out.Status();
}

} // namespace rocks::net
