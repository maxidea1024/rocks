#include <NetReplication/NetInputSchema.h>

#include "NetExactReals.h"
#include <NetReplication/NetPartialReferences.h>
#include "NetSchemaHash.h"
#include "NetShapeTree.h"

#include <NetBase/NetMemory.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/RuntimeTypeOps.h>

namespace rocks::net {
namespace {

// 기본 생성한 약한 참조는 언제나 null이다.
class NullReferences final : public NetPartialReferences {
public:
    NullReferences() noexcept : NetPartialReferences(nullptr) {
    }

    Result<NetObjectReference> FindObject(ObjectHandle, bool) noexcept override {
        return Result<NetObjectReference>::Success(NetObjectReference{});
    }

    void WriteObject(NetBitWriter& writer, const NetObjectReference&) noexcept override {
        writer.WriteBool(false);
    }
};

// 크기가 정해져 있고 상태 밖에 아무것도 두지 않는 것만 담는다.
bool IsInputValue(const NetValueNode& node) noexcept {
    switch (node.form) {
    case NetValueForm::Bool:
    case NetValueForm::Integer:
    case NetValueForm::RangedInteger:
    case NetValueForm::Enumeration:
    case NetValueForm::Real:
    case NetValueForm::Vector:
    case NetValueForm::Rotation:
    case NetValueForm::Angles:
    case NetValueForm::Guid:
    case NetValueForm::Struct:
        return true;
    case NetValueForm::Object:
        return node.kind == ValueKind::WeakObjectReference;
    default:
        return false;
    }
}

const NetValueNode* FindRefused(const NetSchema& schema, const NetValueNode& node) noexcept {
    const NetValueNode* refused = IsInputValue(node) ? nullptr : &node;
    for (uint32 child = 0; child < node.childCount && refused == nullptr; ++child) {
        refused = FindRefused(schema, schema.Nodes()[node.firstChild + child]);
    }

    return refused;
}

// 입력 struct의 기본값 하나다.
class DefaultInput {
public:
    explicit DefaultInput(const RuntimeStructOps& ops) noexcept : ops_(ops) {
    }

    ~DefaultInput() {
        if (value_ != nullptr) {
            ops_.destroy(value_);
        }

        if (memory_ != nullptr) {
            (void)NetAllocator().Deallocate(memory_);
        }
    }

    DefaultInput(const DefaultInput&) = delete;
    DefaultInput& operator=(const DefaultInput&) = delete;

    Result<const void*> TryMake() noexcept {
        auto memory = NetAllocator().Allocate(ops_.size, ops_.alignment);
        if (!memory) {
            return Result<const void*>::Failure(memory.Error());
        }

        memory_ = memory.Value();
        if (auto made = rocks::detail::ConstructValue(ops_, memory_, NetAllocator()); !made) {
            return Result<const void*>::Failure(made.Error());
        }

        value_ = memory_;
        return Result<const void*>::Success(value_);
    }

private:
    const RuntimeStructOps& ops_;
    void* memory_ = nullptr;
    void* value_ = nullptr;
};

} // namespace

Result<SharedPtr<const NetInputSchema>>
NetInputSchema::TryMake(const TypeLease& type, NetSchemaFailure* failure) noexcept {
    using Made = Result<SharedPtr<const NetInputSchema>>;
    NetSchemaFailure ignored;
    NetSchemaFailure& reported = failure != nullptr ? *failure : ignored;
    reported = {};
    if (!type.IsValid() || type.Kind() != TypeKind::Struct ||
        !HasFlag(type.Struct().Schema().flags, TypeFlags::NetInput)) {
        reported.reason = "only a ROCKS_STRUCT(NetInput) can be an input";
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = NetAllocator();
    NetShapeTree tree(allocator);
    if (auto built = tree.BuildInput(type, reported); !built) {
        return Made::Failure(built.Error());
    }

    // 상대의 객체는 번호로만 안다. 레벨에 저장된 이름은 길이가 정해져 있지 않다.
    auto schema = NetSchema::TryMake(NetSchemaSource{.type = type.Id(),
                                                     .name = NetTypeName(type),
                                                     .fields = tree.Fields(),
                                                     .numberedObjects = true},
                                     &reported);
    if (!schema) {
        return Made::Failure(schema.Error());
    }

    auto lease = type.Clone();
    if (!lease) {
        return Made::Failure(lease.Error());
    }

    auto made =
        SharedPtr<NetInputSchema>::TryMake(allocator, Move(lease.Value()), Move(schema.Value()));
    if (!made) {
        return Made::Failure(made.Error());
    }

    NetInputSchema& input = *made.Value();
    auto done = input.TryMeasure(reported);
    if (done) {
        done = input.TryReadNeutral(reported);
    }

    return done ? Made::Success(SharedPtr<const NetInputSchema>(Move(made.Value())))
                : Made::Failure(done.Error());
}

NetInputSchema::NetInputSchema(TypeLease type, UniquePtr<NetSchema> schema) noexcept
    : type_(Move(type)), schema_(Move(schema)), neutral_(NetAllocator()) {
}

Result<void> NetInputSchema::TryMeasure(NetSchemaFailure& failure) noexcept {
    const StructView structure = type_.Struct();
    uint64 bits = 0;
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        const NetSchemaField& schemaField = schema_->Fields()[field];
        // schema_의 이름은 실패하면 사라진다.
        const usize index = structure.FieldIndex(schemaField.id);
        failure.field = NetTypeName(type_);
        failure.member = NetFieldName(structure.Schema().fields[index]);
        if (const NetValueNode* refused = FindRefused(*schema_, schema_->FieldNode(field));
            refused != nullptr) {
            failure.reason = "an input holds bool, numbers, enums, Guid, WeakObjectRef and structs "
                             "of them";
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        bits += schema_->FieldNode(field).maxBits;
        const FieldNetMeta* net = structure.Schema().fields[index].net;
        if (net != nullptr && net->edge) {
            edges_.Set(field);
        }
    }

    failure.member = StringView();
    if (bits > NetMaxInputBits) {
        failure.reason = "an input can take 1023 bits; reduce its members or send some of them in "
                         "an RPC";
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    maxBits_ = static_cast<uint32>(bits);
    failure = {};
    return Result<void>::Success();
}

Result<void> NetInputSchema::TryReadNeutral(NetSchemaFailure& failure) noexcept {
    DefaultInput value(type_.Struct().StructOps());
    auto input = value.TryMake();
    if (!input) {
        return Result<void>::Failure(input.Error());
    }

    if (auto sized = neutral_.TryResize(StateSize() / sizeof(uint64)); !sized) {
        return sized;
    }

    const Span<uint8> state(reinterpret_cast<uint8*>(neutral_.Data()), StateSize());
    schema_->InitializeState(state);
    NullReferences references;
    const NetValueContext context{.references = &references};
    if (auto captured = Capture(input.Value(), state, context); !captured) {
        failure.field = NetTypeName(type_);
        failure.reason = "the default value could not be reduced";
        return captured;
    }

    uint8 bytes[NetMaxInputBits / NetBitsPerByte + 1]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    Write(state, writer, context);
    WithExactReals([&]() noexcept { hash_ = HashNetInput(*schema_, edges_, writer.View()); });
    return Result<void>::Success();
}

uint32 NetInputSchema::FieldHash(usize field) const noexcept {
    constexpr uint32 EdgeMark = 0x9E3779B9;
    return schema_->FieldHash(field) ^ (edges_.Test(field) ? EdgeMark : 0);
}

Span<const uint8> NetInputSchema::Neutral() const noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(neutral_.Data()), StateSize());
}

void NetInputSchema::SetNeutral(Span<uint8> state) const noexcept {
    ROCKS_ASSERT(state.Size() >= StateSize());
    platform::MemoryCopy(state.Data(), neutral_.Data(), StateSize());
}

Result<void> NetInputSchema::Capture(const void* input, Span<uint8> state,
                                     const NetValueContext& context) const noexcept {
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        if (auto done = schema_->Quantize(field, input, state, context); !done) {
            return Result<void>::Failure(done.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> NetInputSchema::Store(Span<const uint8> state, void* input,
                                   const NetValueContext& context) const noexcept {
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        if (auto done = schema_->Dequantize(field, state, input, context); !done) {
            return done;
        }
    }

    return Result<void>::Success();
}

void NetInputSchema::Write(Span<const uint8> state, NetBitWriter& writer,
                           const NetValueContext& context) const noexcept {
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        schema_->Write(field, state, writer, NetAudience::Observer, context);
    }
}

Result<void> NetInputSchema::Read(NetBitReader& reader, Span<uint8> state,
                                  const NetValueContext& context) const noexcept {
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        if (auto done = schema_->Read(field, reader, state, NetAudience::Observer, context);
            !done) {
            return Result<void>::Failure(done.Error());
        }
    }

    return Result<void>::Success();
}

bool NetInputSchema::IsSame(Span<const uint8> left, Span<const uint8> right) const noexcept {
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        if (!schema_->IsSame(field, left, right)) {
            return false;
        }
    }

    return true;
}

bool NetInputSchema::HasEdge(Span<const uint8> state) const noexcept {
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        if (edges_.Test(field) && !schema_->IsSame(field, state, Neutral())) {
            return true;
        }
    }

    return false;
}

void NetInputSchema::ClearEdges(Span<uint8> state) const noexcept {
    CopyEdges(Neutral(), state);
}

void NetInputSchema::CopyEdges(Span<const uint8> from, Span<uint8> to) const noexcept {
    ROCKS_ASSERT(from.Size() >= StateSize() && to.Size() >= StateSize());
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        if (edges_.Test(field)) {
            const NetValueNode& node = schema_->FieldNode(field);
            platform::MemoryCopy(to.Data() + node.stateOffset, from.Data() + node.stateOffset,
                                 node.stateSize);
        }
    }
}

} // namespace rocks::net
