#include <NetReplication/NetTypeSchema.h>

namespace rocks::net {
namespace {

const char* FormName(NetValueForm form) noexcept {
    switch (form) {
    case NetValueForm::None:
        return "none";
    case NetValueForm::Bool:
        return "bool";
    case NetValueForm::Integer:
        return "integer";
    case NetValueForm::RangedInteger:
        return "ranged integer";
    case NetValueForm::Enumeration:
        return "enum";
    case NetValueForm::Real:
        return "real";
    case NetValueForm::Vector:
        return "vector";
    case NetValueForm::Rotation:
        return "rotation";
    case NetValueForm::Angles:
        return "angles";
    case NetValueForm::Guid:
        return "guid";
    case NetValueForm::Name:
        return "name";
    case NetValueForm::String:
        return "string";
    case NetValueForm::Text:
        return "text";
    case NetValueForm::Object:
        return "object";
    case NetValueForm::Asset:
        return "asset";
    case NetValueForm::Class:
        return "class";
    case NetValueForm::SoftObject:
        return "soft object";
    case NetValueForm::Struct:
        return "struct";
    case NetValueForm::List:
        return "array";
    case NetValueForm::Set:
        return "set";
    case NetValueForm::Map:
        return "map";
    case NetValueForm::Optional:
        return "optional";
    case NetValueForm::FixedArray:
        return "fixed array";
    case NetValueForm::KeyedMap:
        return "keyed map";
    case NetValueForm::KeyedSet:
        return "keyed set";
    }

    return "none";
}

const char* ConditionName(NetFieldCondition condition) noexcept {
    switch (condition) {
    case NetFieldCondition::None:
        return "";
    case NetFieldCondition::OwnerOnly:
        return ", OwnerOnly";
    case NetFieldCondition::SkipOwner:
        return ", SkipOwner";
    case NetFieldCondition::InitialOnly:
        return ", InitialOnly";
    }

    return "";
}

void AppendEncoding(StringBuilderBase& out, const NetValueNode& node) noexcept {
    const NetEncoding& encoding = node.observed;
    switch (encoding.kind) {
    case NetEncodingKind::Full:
        break;
    case NetEncodingKind::Fixed:
        out.AppendFormat(", {}..{} by {}", encoding.range.minimum, encoding.range.maximum,
                         encoding.range.precision);
        break;
    case NetEncodingKind::Step:
        out.AppendFormat(", by {}", encoding.precision);
        break;
    case NetEncodingKind::Direction:
        out.AppendFormat(", direction with {} bits per component", encoding.bits);
        break;
    case NetEncodingKind::Smallest:
        out.AppendFormat(", {} bits per component", encoding.bits);
        break;
    case NetEncodingKind::Short:
        out.Append(", 16 bits per axis");
        break;
    case NetEncodingKind::Scale:
        out.Append(", scale");
        break;
    }

    if (node.maxCount != 0) {
        out.AppendFormat(", at most {}", node.maxCount);
    }
}

// 줄이지 않는 벡터의 수다(안쪽 값까지).
uint32 CountUnreduced(Span<const NetValueNode> nodes, const NetValueNode& node) noexcept {
    uint32 count = node.unreduced ? 1 : 0;
    for (uint32 child = 0; child < node.childCount; ++child) {
        count += CountUnreduced(nodes, nodes[node.firstChild + child]);
    }

    return count;
}

} // namespace

Result<void> DescribeSchema(const NetSchema& schema, StringBuilderBase& out) noexcept {
    char hash[ContentHash::HexBytes + 1];
    schema.Hash().ToHex(hash);
    const Span<const NetSchemaField> fields = schema.Fields();
    uint64 bits = 0;
    for (usize index = 0; index < fields.Size(); ++index) {
        bits += schema.FieldNode(index).maxBits;
    }

    out.AppendFormat("{}: {} fields, {} state bytes, at most {} bits\nhash {}\n", schema.Name(),
                     fields.Size(), schema.StateSize(), bits, StringView(hash));
    for (usize index = 0; index < fields.Size(); ++index) {
        const NetSchemaField& field = fields[index];
        const NetValueNode& node = schema.FieldNode(index);
        out.AppendFormat("{} {}: {}, at most {} bits", index, field.name,
                         StringView(FormName(node.form)), node.maxBits);
        AppendEncoding(out, node);
        out.Append(ConditionName(field.condition));
        if (field.group != NetSchemaField::NoGroup) {
            out.AppendFormat(", group {}", schema.Groups()[field.group].View());
        }

        if (field.predicted) {
            out.Append(", predicted");
        }

        if (field.memberAddress != nullptr) {
            out.AppendFormat(", split from field {}", field.source);
        }

        const uint32 unreduced = CountUnreduced(schema.Nodes(), node);
        if (node.unreduced) {
            out.Append(", not reduced");
        } else if (unreduced != 0) {
            out.AppendFormat(", vectors not reduced: {}", unreduced);
        }

        out.Append("\n");
    }

    return out.Status();
}

} // namespace rocks::net
