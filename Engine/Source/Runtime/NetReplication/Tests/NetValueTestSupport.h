#pragma once

#include <TestSupport/Test.h>
#include <Core/Text/NamePool.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetSchema.h>
#include <Object/ObjectRefs.h>

// NetReplication 시험이 함께 쓰는 값 모양과 참조 변환이다.
namespace rocks::net::test {

// 두 프로세스가 같은 표를 쓴다고 보고 참조를 그대로 싣는다. 객체의 번호는 핸들에서 바로 만든다.
class PlainReferences final : public NetReferenceCodec {
public:
    explicit PlainReferences(NamePool* names = nullptr) noexcept : names_(names) {
    }

    // 객체가 아직 등록되지 않은 것처럼(FindObject) 또는 만들어지지 않은 것처럼(ObjectOf) 군다.
    bool missingObjects = false;
    // CheckName의 답이다.
    ErrorCode nameError = ErrorCode::None;
    // CheckClass의 답이다.
    ErrorCode classError = ErrorCode::None;
    // high가 이것인 클래스는 이쪽에 없다.
    uint64 unknownClasses = 0;
    // FindObject의 답이다.
    ErrorCode findError = ErrorCode::None;
    // FindObject에 마지막으로 온 것이다.
    bool lastAllowedPlaced = false;
    // ObjectOf의 답이다.
    ErrorCode objectError = ErrorCode::None;
    // TextOf를 부른 횟수다.
    usize textReads = 0;
    // Read…가 이 오류로 실패한다.
    ErrorCode readError = ErrorCode::None;

    Result<NetObjectReference> FindObject(ObjectHandle object, bool allowPlaced) noexcept override {
        registry_ = object.registry;
        lastAllowedPlaced = allowPlaced;
        if (findError != ErrorCode::None) {
            return Result<NetObjectReference>::Failure(findError);
        }

        return Result<NetObjectReference>::Success(
            missingObjects ? NetObjectReference{}
                           : NetObjectReference{.object = NetObjectId(object.slot + 1, 0),
                                                .part = object.generation});
    }

    Result<ObjectHandle> ObjectOf(const NetObjectReference& reference, TypeId) noexcept override {
        if (objectError != ErrorCode::None) {
            return Result<ObjectHandle>::Failure(objectError);
        }

        return Result<ObjectHandle>::Success(
            missingObjects ? ObjectHandle{}
                           : ObjectHandle{.registry = registry_,
                                          .slot = reference.object.Index() - 1,
                                          .generation = reference.part});
    }

    bool HasObject(const NetObjectReference&) noexcept override {
        return !missingObjects;
    }

    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override {
        writer.WriteBits(reference.object.value, 32);
        writer.WriteBits(reference.part, 32);
    }

    Result<NetObjectReference> ReadObject(NetBitReader& reader) noexcept override {
        NetObjectReference reference;
        reference.object.value = static_cast<uint32>(reader.ReadBits(32));
        reference.part = static_cast<uint32>(reader.ReadBits(32));
        return Answer(reference);
    }

    NetPlacedName PlacedNameOf(const NetObjectReference& reference) noexcept override {
        return NetPlacedName{.entity = Guid{7, 9}, .index = reference.part - 1};
    }

    Result<void> CheckName(Name) noexcept override {
        return nameError == ErrorCode::None ? Result<void>::Success()
                                            : Result<void>::Failure(nameError);
    }

    void WriteName(NetBitWriter& writer, Name name) noexcept override {
        writer.WriteBits(name.domain, 64);
        writer.WriteBits(name.id, 64);
        writer.WriteBits(name.displayId, 64);
        writer.WriteBits(name.number, 32);
        writer.WriteBits(static_cast<uint8>(name.kind), 8);
    }

    Result<Name> ReadName(NetBitReader& reader) noexcept override {
        Name name;
        name.domain = reader.ReadBits(64);
        name.id = reader.ReadBits(64);
        name.displayId = reader.ReadBits(64);
        name.number = static_cast<uint32>(reader.ReadBits(32));
        name.kind = static_cast<NameKind>(reader.ReadBits(8));
        return Answer(name);
    }

    void WriteAsset(NetBitWriter& writer, AssetId asset) noexcept override {
        WriteId(writer, asset.value);
    }

    Result<AssetId> ReadAsset(NetBitReader& reader) noexcept override {
        return Answer(AssetId{ReadId(reader)});
    }

    void WriteClass(NetBitWriter& writer, TypeId type) noexcept override {
        WriteId(writer, type);
    }

    Result<TypeId> ReadClass(NetBitReader& reader) noexcept override {
        return Answer(ReadId(reader));
    }

    Result<void> CheckClass(TypeId type, TypeId) noexcept override {
        if (unknownClasses != 0 && type.high == unknownClasses) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return classError == ErrorCode::None ? Result<void>::Success()
                                             : Result<void>::Failure(classError);
    }

    NameLease TextOf(Name name) noexcept override {
        ++textReads;
        auto text = names_->Acquire(name);
        CHECK(text);
        return Move(text.Value());
    }

private:
    template <class T>
    Result<T> Answer(const T& value) const noexcept {
        return readError == ErrorCode::None ? Result<T>::Success(value)
                                            : Result<T>::Failure(readError);
    }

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
    uint64 registry_ = 0;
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
