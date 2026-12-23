#pragma once

#include <TestSupport/Test.h>
#include <Core/Text/NamePool.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetSchema.h>
#include <Object/ObjectRefs.h>

// NetReplication 시험이 함께 쓰는 값 모양과 참조 변환이다.
namespace rocks::net::test {

// 두 프로세스가 같은 표를 쓴다고 보고 참조를 그대로 싣는다. missingAssets면 받는 쪽에 에셋이 없는
// 것처럼 읽는다.
class PlainReferences final : public NetReferenceCodec {
public:
    explicit PlainReferences(NamePool* names = nullptr) noexcept : names_(names) {
    }

    bool missingAssets = false;
    uint32 storedObjects = 0;

    void WriteObject(NetBitWriter& writer, ObjectHandle object) noexcept override {
        writer.WriteBits(object.registry, 64);
        writer.WriteBits(object.slot, 32);
        writer.WriteBits(object.generation, 32);
    }

    ObjectHandle ReadObject(NetBitReader& reader) noexcept override {
        ObjectHandle object;
        object.registry = reader.ReadBits(64);
        object.slot = static_cast<uint32>(reader.ReadBits(32));
        object.generation = static_cast<uint32>(reader.ReadBits(32));
        return object;
    }

    void WriteName(NetBitWriter& writer, Name name) noexcept override {
        writer.WriteBits(name.domain, 64);
        writer.WriteBits(name.id, 64);
        writer.WriteBits(name.displayId, 64);
        writer.WriteBits(name.number, 32);
        writer.WriteBits(static_cast<uint8>(name.kind), 8);
    }

    Name ReadName(NetBitReader& reader) noexcept override {
        Name name;
        name.domain = reader.ReadBits(64);
        name.id = reader.ReadBits(64);
        name.displayId = reader.ReadBits(64);
        name.number = static_cast<uint32>(reader.ReadBits(32));
        name.kind = static_cast<NameKind>(reader.ReadBits(8));
        return name;
    }

    void WriteAsset(NetBitWriter& writer, AssetId asset) noexcept override {
        WriteId(writer, asset.value);
    }

    AssetId ReadAsset(NetBitReader& reader) noexcept override {
        const AssetId asset{ReadId(reader)};
        return missingAssets ? AssetId{} : asset;
    }

    void WriteClass(NetBitWriter& writer, TypeId type) noexcept override {
        WriteId(writer, type);
    }

    TypeId ReadClass(NetBitReader& reader) noexcept override {
        return ReadId(reader);
    }

    int CompareNames(Name left, Name right) noexcept override {
        if (left == right) {
            return 0;
        }

        auto leftText = names_->Acquire(left);
        auto rightText = names_->Acquire(right);
        return CompareIgnoringAsciiCase(leftText.Value().View(), rightText.Value().View());
    }

    Result<void> StoreObject(void* member, ValueKind kind, ObjectHandle object) noexcept override {
        ++storedObjects;
        if (kind != ValueKind::WeakObjectReference) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        *static_cast<WeakObjectRef<Object>*>(member) = WeakObjectRef<Object>(object);
        return Result<void>::Success();
    }

private:
    static void WriteId(NetBitWriter& writer, const Guid& id) noexcept {
        writer.WriteBits(id.high, 64);
        writer.WriteBits(id.low, 64);
    }

    static Guid ReadId(NetBitReader& reader) noexcept {
        Guid id;
        id.high = reader.ReadBits(64);
        id.low = reader.ReadBits(64);
        return id;
    }

    NamePool* names_;
};

// 멤버 주소 함수다. 사용 예: .address = MemberAddress<&Item::count>
template <class T>
struct MemberOwner;

template <class S, class M>
struct MemberOwner<M S::*> {
    using Type = S;
};

template <auto Member>
void* MemberAddress(void* value) noexcept {
    using Owner = typename MemberOwner<decltype(Member)>::Type;
    return &(static_cast<Owner*>(value)->*Member);
}

// 필드 하나짜리 schema와 양쪽 상태다. 파괴할 때 상태를 돌려준다.
class FieldRig {
public:
    explicit FieldRig(const NetValueShape& shape) noexcept {
        const NetSchemaSource source{
            .type = Guid{1, 1}, .name = "Rig", .fields = Span<const NetValueShape>(&shape, 1)};
        auto made = NetSchema::TryMake(source, &failure);
        error = made ? ErrorCode::None : made.Error();
        if (made) {
            schema = Move(made.Value());
            schema->InitializeState(Server());
            schema->InitializeState(Client());
        }
    }

    ~FieldRig() {
        if (schema) {
            schema->ReleaseState(Server());
            schema->ReleaseState(Client());
        }
    }

    FieldRig(const FieldRig&) = delete;
    FieldRig& operator=(const FieldRig&) = delete;

    Span<uint8> Server() noexcept {
        return Span<uint8>(server_, sizeof(server_));
    }

    Span<uint8> Client() noexcept {
        return Span<uint8>(client_, sizeof(client_));
    }

    // value를 서버 상태 → bit → 클라이언트 상태 → received로 옮긴다. bits에 쓴 bit 수를 둔다.
    bool Send(const void* value, void* received,
              NetAudience audience = NetAudience::Observer) noexcept {
        if (!schema->Quantize(0, value, Server(), context)) {
            return false;
        }

        NetBitWriter writer(Span<uint8>(wire, sizeof(wire)));
        schema->Write(0, Server(), writer, audience, context);
        bits = writer.BitPosition();
        if (writer.HasOverflowed() || bits > schema->FieldNode(0).maxBits + slackBits) {
            return false;
        }

        NetBitReader reader(writer.View());
        if (!schema->Read(0, reader, Client(), audience, context) || reader.BitPosition() != bits) {
            return false;
        }

        return static_cast<bool>(schema->Dequantize(0, Client(), received, context));
    }

    NetSchemaFailure failure;
    ErrorCode error = ErrorCode::None;
    UniquePtr<NetSchema> schema;
    PlainReferences references;
    NetValueContext context{.references = &references};
    usize bits = 0;
    // 시험용 참조 변환은 번호보다 많은 bit를 쓴다.
    usize slackBits = 0;
    uint8 wire[16 * 1024] = {};

private:
    alignas(NetStateAlignment) uint8 server_[1024] = {};
    alignas(NetStateAlignment) uint8 client_[1024] = {};
};

} // namespace rocks::net::test
