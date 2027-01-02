#include "NetSchemaHash.h"

#include <ContentHashing/Blake3Hasher.h>
#include <NetReplication/NetTypeSchema.h>

namespace rocks::net {
namespace {

// 표현을 바꾸면 올린다. 다른 판의 빌드끼리는 해시가 달라져 서로 붙지 않는다.
constexpr uint32 SchemaHashVersion = 5;

// 값을 little-endian byte로 이어 넣는다.
class SchemaHashWriter {
public:
    template <class T>
    void Integer(T value) noexcept {
        uint8 bytes[sizeof(T)];
        uint64 rest = static_cast<uint64>(value);
        for (uint8& byte : bytes) {
            byte = static_cast<uint8>(rest);
            rest >>= NetBitsPerByte;
        }

        hasher_.Update(Span<const uint8>(bytes, sizeof(T)));
    }

    void Real(double value) noexcept {
        // -0은 0과 같은 뜻이다.
        Integer(platform::BitCast<uint64>(value == 0.0 ? 0.0 : value));
    }

    void Id(const Guid& id) noexcept {
        Integer(id.high);
        Integer(id.low);
    }

    void Text(StringView text) noexcept {
        Integer(static_cast<uint32>(text.ByteCount()));
        hasher_.Update(
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    }

    void Hash(const ContentHash& hash) noexcept {
        hasher_.Update(Span<const uint8>(hash.bytes));
    }

    ContentHash Finish() noexcept {
        return hasher_.Finish();
    }

private:
    Blake3Hasher hasher_;
};

void HashEncoding(SchemaHashWriter& writer, const NetEncoding& encoding) noexcept {
    writer.Integer(static_cast<uint8>(encoding.kind));
    writer.Integer(encoding.bits);
    writer.Real(encoding.precision);
    writer.Real(encoding.range.minimum);
    writer.Real(encoding.range.maximum);
    writer.Real(encoding.range.precision);
}

void HashNode(SchemaHashWriter& writer, const NetSchema& schema,
              const NetValueNode& node) noexcept {
    writer.Id(node.id);
    writer.Integer(static_cast<uint8>(node.form));
    writer.Integer(static_cast<uint8>(node.math));
    writer.Integer(static_cast<uint8>(node.kind));
    writer.Id(node.type);
    HashEncoding(writer, node.stored);
    HashEncoding(writer, node.observed);
    writer.Integer(node.minimum);
    writer.Integer(node.span);
    writer.Integer(node.maxCount);
    writer.Integer(static_cast<uint8>(node.numberedObjects));
    // 폭이 같아도 열거자가 다르면 받는 쪽이 거절하거나 다른 뜻으로 읽는다. 순서는 뜻이 없지만 선언
    // 순서를 바꾼 빌드를 섞을 까닭도 없으므로 그대로 넣는다.
    writer.Integer(static_cast<uint32>(node.enumeration != nullptr ? node.enumeration->values.Size()
                                                                   : usize{0}));
    if (node.enumeration != nullptr) {
        writer.Integer(node.enumeration->flags);
        for (const EnumeratorSchema& value : node.enumeration->values) {
            writer.Integer(value.value);
        }
    }

    writer.Integer(node.childCount);
    for (uint32 child = 0; child < node.childCount; ++child) {
        HashNode(writer, schema, schema.Nodes()[node.firstChild + child]);
    }
}

// 자리(source)를 뺀 필드 하나다.
void HashField(SchemaHashWriter& writer, const NetSchema& schema,
               const NetSchemaField& field) noexcept {
    writer.Id(field.id);
    writer.Integer(static_cast<uint8>(field.condition));
    writer.Text(field.group != NetSchemaField::NoGroup ? schema.Groups()[field.group].View()
                                                       : StringView());
    writer.Integer(static_cast<uint8>(field.predicted));
    writer.Integer(static_cast<uint8>(field.memberAddress != nullptr));
    writer.Integer(field.unitCount);
    HashNode(writer, schema, schema.Nodes()[field.node]);
}

} // namespace

ContentHash HashNetSchema(const NetSchema& schema) noexcept {
    SchemaHashWriter writer;
    writer.Integer(SchemaHashVersion);
    writer.Id(schema.Type());
    writer.Integer(static_cast<uint32>(schema.Fields().Size()));
    for (const NetSchemaField& field : schema.Fields()) {
        // 나뉜 필드가 어느 원본에서 왔는지도 배치다.
        writer.Integer(field.source);
        HashField(writer, schema, field);
    }

    return writer.Finish();
}

ContentHash HashNetSchemaField(const NetSchema& schema, usize field) noexcept {
    SchemaHashWriter writer;
    writer.Integer(SchemaHashVersion);
    HashField(writer, schema, schema.Fields()[field]);
    return writer.Finish();
}

ContentHash HashNetRpc(const NetRpcSchema& rpc) noexcept {
    SchemaHashWriter writer;
    writer.Integer(SchemaHashVersion);
    writer.Id(rpc.function->id);
    writer.Integer(static_cast<uint8>(rpc.Net().target));
    writer.Integer(static_cast<uint8>(rpc.Net().reliable));
    // 매개변수에는 안정 ID가 없다. 이름을 넣지 않으면 형식이 같은 둘의 순서를 바꾼 빌드가 그대로
    // 붙어 값이 조용히 뒤바뀐다.
    for (const ParameterSchema& parameter : rpc.function->parameters) {
        writer.Text(StringView(parameter.name.Data(), parameter.name.Size()));
    }

    writer.Hash(rpc.arguments->Hash());
    return writer.Finish();
}

ContentHash HashNetType(const NetSchema& fields, Span<const NetRpcSchema> rpcs) noexcept {
    SchemaHashWriter writer;
    writer.Integer(SchemaHashVersion);
    writer.Hash(fields.Hash());
    writer.Integer(static_cast<uint32>(rpcs.Size()));
    for (const NetRpcSchema& rpc : rpcs) {
        writer.Hash(HashNetRpc(rpc));
    }

    return writer.Finish();
}

ContentHash HashNetInput(const NetSchema& members, const NetFieldMask& edges,
                         Span<const uint8> neutral) noexcept {
    SchemaHashWriter writer;
    writer.Integer(SchemaHashVersion);
    writer.Hash(members.Hash());
    for (const uint64 word : edges.words) {
        writer.Integer(word);
    }

    // 서버가 오지 않은 입력을 중립으로 채운다. 값이 다른 빌드는 그때마다 갈린다.
    writer.Integer(static_cast<uint32>(neutral.Size()));
    for (const uint8 byte : neutral) {
        writer.Integer(byte);
    }

    return writer.Finish();
}

uint32 ShortSchemaHash(const ContentHash& hash) noexcept {
    uint32 value = 0;
    for (usize index = 0; index < sizeof(value); ++index) {
        value |= uint32{hash.bytes[index]} << (index * NetBitsPerByte);
    }

    return value;
}

} // namespace rocks::net
