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

uint64 MostBits(const NetSchema& schema) noexcept {
    uint64 bits = 0;
    for (usize index = 0; index < schema.Fields().Size(); ++index) {
        bits += schema.FieldNode(index).maxBits;
    }

    return bits;
}

// 줄을 끝내기 전까지의 값의 모양이다.
void AppendValue(StringBuilderBase& out, const NetValueNode& node) noexcept {
    out.AppendFormat("{}, at most {} bits", StringView(FormName(node.form)), node.maxBits);
    AppendEncoding(out, node);
}

void AppendUnreduced(StringBuilderBase& out, const NetSchema& schema,
                     const NetValueNode& node) noexcept {
    const uint32 unreduced = CountUnreduced(schema.Nodes(), node);
    if (node.unreduced) {
        out.Append(", not reduced");
    } else if (unreduced != 0) {
        out.AppendFormat(", vectors not reduced: {}", unreduced);
    }
}

const char* TargetName(RpcTarget target) noexcept {
    switch (target) {
    case RpcTarget::Server:
        return "Server";
    case RpcTarget::OwnerClient:
        return "OwnerClient";
    case RpcTarget::AllClients:
        return "AllClients";
    }

    return "none";
}

void AppendRpc(StringBuilderBase& out, usize number, const NetRpcSchema& rpc) noexcept {
    const FunctionNetMeta& net = rpc.Net();
    out.AppendFormat("rpc {} {}: {}, {}, at most {} bits", number, rpc.Name(),
                     StringView(TargetName(net.target)),
                     StringView(net.reliable ? "reliable" : "unreliable"),
                     MostBits(*rpc.arguments));
    out.Append(net.skipOwner ? StringView(", SkipOwner") : StringView());
    if (net.rateLimit != 0.0) {
        out.AppendFormat(", {} per second", net.rateLimit);
    }

    if (net.burst != 0) {
        out.AppendFormat(", {} at once", net.burst);
    }

    out.Append("\n");
    for (usize index = 0; index < rpc.arguments->Fields().Size(); ++index) {
        const NetValueNode& node = rpc.arguments->FieldNode(index);
        out.AppendFormat("  {}: ", rpc.arguments->Fields()[index].name);
        AppendValue(out, node);
        AppendUnreduced(out, *rpc.arguments, node);
        out.Append("\n");
    }
}

} // namespace

Result<void> DescribeSchema(const NetTypeSchema& type, StringBuilderBase& out) noexcept {
    const NetSchema& schema = type.Schema();
    char hash[ContentHash::HexBytes + 1];
    type.Hash().ToHex(hash);
    const Span<const NetSchemaField> fields = schema.Fields();
    out.AppendFormat("{}: {} fields, {} RPCs, {} state bytes, at most {} bits\nhash {}\n",
                     schema.Name(), fields.Size(), type.Rpcs().Size(), schema.StateSize(),
                     MostBits(schema), StringView(hash));
    for (usize index = 0; index < fields.Size(); ++index) {
        const NetSchemaField& field = fields[index];
        const NetValueNode& node = schema.FieldNode(index);
        out.AppendFormat("{} {}: ", index, field.name);
        AppendValue(out, node);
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

        AppendUnreduced(out, schema, node);
        out.Append("\n");
    }

    for (usize number = 0; number < type.Rpcs().Size(); ++number) {
        AppendRpc(out, number, type.Rpcs()[number]);
    }

    return out.Status();
}

} // namespace rocks::net
