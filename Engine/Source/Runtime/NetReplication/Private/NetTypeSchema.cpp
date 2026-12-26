#include "NetReplicationLog.h"
#include "NetShapeTree.h"

#include <Core/Assert.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetTypeNames.h>
#include <NetReplication/NetTypeSchema.h>
#include <Object/Object.h>

namespace rocks::net {

Result<SharedPtr<const NetTypeSchema>> NetTypeSchema::TryMake(const TypeLease& type,
                                                              NetSchemaFailure* failure,
                                                              bool numberedObjects) noexcept {
    using Made = Result<SharedPtr<const NetTypeSchema>>;
    NetSchemaFailure ignored;
    NetSchemaFailure& reported = failure != nullptr ? *failure : ignored;
    reported = {};
    if (!type.IsValid() || type.Kind() != TypeKind::Class) {
        reported.reason = "only a class can be replicated";
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = NetAllocator();
    NetShapeTree tree(allocator);
    if (auto built = tree.Build(type, reported); !built) {
        return Made::Failure(built.Error());
    }

    auto schema = NetSchema::TryMake(NetSchemaSource{.type = type.Id(),
                                                     .name = NetTypeName(type),
                                                     .fields = tree.Fields(),
                                                     .numberedObjects = numberedObjects},
                                     &reported);
    if (!schema) {
        return Made::Failure(schema.Error());
    }

    auto lease = type.Clone();
    if (!lease) {
        return Made::Failure(lease.Error());
    }

    auto made =
        SharedPtr<NetTypeSchema>::TryMake(allocator, Move(lease.Value()), Move(schema.Value()));
    if (!made) {
        return Made::Failure(made.Error());
    }

    return Made::Success(SharedPtr<const NetTypeSchema>(Move(made.Value())));
}

NetTypeSchema::NetTypeSchema(TypeLease type, UniquePtr<NetSchema> schema) noexcept
    : type_(Move(type)), schema_(Move(schema)) {
}

const void* NetTypeSchema::Value(const Object& object, usize field) const noexcept {
    const usize index = type_.NetFieldAt(schema_->Fields()[field].source);
    // 등록이 복제 필드에 storage를 요구한다.
    return type_.FieldOps(index)->storage(object).Data();
}

void* NetTypeSchema::Value(Object& object, usize field) const noexcept {
    return const_cast<void*>(Value(static_cast<const Object&>(object), field));
}

NetTypeSchema::FieldRange NetTypeSchema::SchemaFields(uint32 number) const noexcept {
    // schema 필드는 복제 번호 순서로 이어져 있다.
    const Span<const NetSchemaField> fields = schema_->Fields();
    uint32 low = 0;
    auto high = static_cast<uint32>(fields.Size());
    while (low < high) {
        const uint32 middle = low + (high - low) / 2;
        if (fields[middle].source < number) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    FieldRange range{.first = low};
    while (low + range.count < fields.Size() && fields[low + range.count].source == number) {
        ++range.count;
    }

    return range;
}

const RuntimeReplicatedHandler* NetTypeSchema::OnReplicated(uint32 number) const noexcept {
    return type_.FieldOps(type_.NetFieldAt(number))->onReplicated;
}

NetSchemaCache::NetSchemaCache() noexcept : entries_(NetAllocator()), numbered_(NetAllocator()) {
}

Result<void> NetSchemaCache::NumberObjectsOf(TypeId type) noexcept {
    ROCKS_ASSERT(!entries_.Contains(type));
    if (numbered_.Contains(type)) {
        return Result<void>::Success();
    }

    return numbered_.Add(type) ? Result<void>::Success()
                               : Result<void>::Failure(ErrorCode::OutOfMemory);
}

Result<SharedPtr<const NetTypeSchema>> NetSchemaCache::Find(const TypeLease& type) noexcept {
    using Found = Result<SharedPtr<const NetTypeSchema>>;
    if (!type.IsValid()) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    Entry* known = entries_.Find(type.Id());
    if (known != nullptr && known->type.Revision() == type.Revision()) {
        return known->error == ErrorCode::None ? Found::Success(known->schema)
                                               : Found::Failure(known->error);
    }

    NetSchemaFailure failure;
    auto made = NetTypeSchema::TryMake(type, &failure, numbered_.Contains(type.Id()));
    if (!made && made.Error() == ErrorCode::OutOfMemory) {
        return made;
    }

    if (!made) {
        Log::Error(LogNetRepl, "{Type} cannot be replicated: {Field}{Separator}{Member}: {Reason}",
                   NetTypeName(type), failure.field, failure.member.IsEmpty() ? "" : ".",
                   failure.member, failure.reason);
    }

    auto lease = type.Clone();
    if (!lease) {
        return Found::Failure(lease.Error());
    }

    Entry entry;
    entry.type = Move(lease.Value());
    entry.error = made ? ErrorCode::None : made.Error();
    if (made) {
        entry.schema = made.Value();
    }

    if (auto stored = entries_.InsertOrAssign(type.Id(), Move(entry)); !stored) {
        return Found::Failure(stored.Error());
    }

    return made;
}

bool NetSchemaCache::IsRejected(TypeId type) const noexcept {
    const Entry* known = entries_.Find(type);
    return known != nullptr && known->error != ErrorCode::None;
}

usize NetSchemaCache::Trim() noexcept {
    const auto erased = entries_.EraseIf(
        [](const TypeId&, const Entry& entry) noexcept { return !entry.type.IsCurrent(); });
    return erased ? erased.Value() : 0;
}

void NetSchemaCache::Clear() noexcept {
    entries_.Clear();
}

} // namespace rocks::net
