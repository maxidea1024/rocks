#include "NetReplicationLog.h"
#include "NetSchemaHash.h"
#include "NetShapeTree.h"

#include <Core/Assert.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetTypeNames.h>
#include <NetReplication/NetTypeSchema.h>
#include <Object/Object.h>

namespace rocks::net {

namespace {

// 경로의 나머지 steps가 node 안의 값에 닿는지다. 컨테이너의 원소는 단계를 늘리지 않는다.
bool HoldsPath(Span<const NetValueNode> nodes, const NetValueNode* node,
               Span<const PathStep> steps) noexcept {
    for (;;) {
        // 원소의 값은 마지막 자식이다. 앞의 것은 키다.
        while (node->form != NetValueForm::Struct && node->childCount != 0) {
            node = &nodes[node->firstChild + node->childCount - 1];
        }

        if (steps.IsEmpty()) {
            return true;
        }

        const NetValueNode* member = nullptr;
        for (uint32 child = 0; child < node->childCount && member == nullptr; ++child) {
            const NetValueNode& each = nodes[node->firstChild + child];
            member = each.id == steps[0].fieldId ? &each : nullptr;
        }

        if (member == nullptr) {
            return false;
        }

        node = member;
        steps = steps.Slice(1, steps.Size() - 1);
    }
}

// RPC 하나의 인자 schema를 만들어 더한다.
Result<void> AddRpc(const TypeLease& type, uint32 number, NetSchemaFailure& failure,
                    Array<NetRpcSchema>& rpcs, Array<TypeLease>& types) noexcept {
    const FunctionSchema& function = type.NetRpcAt(number);
    const StringView name = NetToolName(function.toolName, function.name);
    NetShapeTree tree(NetAllocator());
    auto built = tree.BuildArguments(type, number, failure);
    if (built) {
        auto arguments = NetSchema::TryMake(
            NetSchemaSource{
                .type = function.id, .name = name, .fields = tree.Fields(), .arguments = true},
            &failure);
        if (arguments) {
            Array<TypeLease> opened = tree.TakeTypes();
            for (TypeLease& each : opened) {
                if (auto added = types.TryPushBack(Move(each)); !added) {
                    return added;
                }
            }

            StringBuilder<128> text(NetAllocator());
            AppendNetRpcName(text, type, number);
            String fullName(NetAllocator());
            auto named = text.Status();
            if (named) {
                named = fullName.TryAssign(text.View());
            }

            if (!named) {
                return named;
            }

            return rpcs.TryPushBack(
                NetRpcSchema{&function, Move(arguments.Value()), Move(fullName)});
        }

        built = Result<void>::Failure(arguments.Error());
    }

    failure.member = failure.field;
    failure.field = name;
    return built;
}

} // namespace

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

    Array<NetRpcSchema> rpcs(allocator);
    Array<TypeLease> argumentTypes(allocator);
    for (uint32 number = 0; number < type.NetRpcCount(); ++number) {
        if (auto added = AddRpc(type, number, reported, rpcs, argumentTypes); !added) {
            return Made::Failure(added.Error());
        }
    }

    auto lease = type.Clone();
    if (!lease) {
        return Made::Failure(lease.Error());
    }

    auto made = SharedPtr<NetTypeSchema>::TryMake(
        allocator, Move(lease.Value()), Move(schema.Value()), Move(rpcs), Move(argumentTypes));
    if (!made) {
        return Made::Failure(made.Error());
    }

    return Made::Success(SharedPtr<const NetTypeSchema>(Move(made.Value())));
}

NetTypeSchema::NetTypeSchema(TypeLease type, UniquePtr<NetSchema> schema, Array<NetRpcSchema> rpcs,
                             Array<TypeLease> argumentTypes) noexcept
    : type_(Move(type)), schema_(Move(schema)), rpcs_(Move(rpcs)),
      argumentTypes_(Move(argumentTypes)), hash_(HashNetType(*schema_, rpcs_.View())) {
}

Result<FunctionHandle> NetTypeSchema::AcquireRpc(uint32 number) const noexcept {
    auto lease = type_.Clone();
    if (!lease) {
        return Result<FunctionHandle>::Failure(lease.Error());
    }

    return Result<FunctionHandle>::Success(
        FunctionHandle(Move(lease.Value()), type_.NetRpcAt(number), type_.NetRpcOps(number)));
}

uint32 NetTypeSchema::RpcHash(uint32 number) const noexcept {
    return ShortSchemaHash(HashNetRpc(rpcs_[number]));
}

const void* NetTypeSchema::Value(const Object& object, usize field) const noexcept {
    const usize index = type_.NetFieldAt(schema_->Fields()[field].source);
    // 등록이 복제 필드에 storage를 요구한다.
    return type_.FieldOps(index)->storage(object).Data();
}

void* NetTypeSchema::Value(Object& object, usize field) const noexcept {
    return const_cast<void*>(Value(static_cast<const Object&>(object), field));
}

NetFieldMask NetTypeSchema::SettlePredicted(Object& object,
                                            const NetValueContext& context) const noexcept {
    NetFieldMask changed;
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        if (schema_->RoundedFields().Test(field) &&
            schema_->Settle(field, Value(object, field), context)) {
            changed.Set(field);
        }
    }

    return changed;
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

usize NetTypeSchema::FindField(Span<const PathStep> path) const noexcept {
    const uint32 number = path.IsEmpty() ? NetFieldIndexNone : type_.NetFieldIndex(path[0].fieldId);
    if (number == NetFieldIndexNone) {
        return NoField;
    }

    const Span<const PathStep> inside = path.Slice(1, path.Size() - 1);
    const FieldRange range = SchemaFields(number);
    for (usize index = range.first; index < usize{range.first} + range.count; ++index) {
        const NetSchemaField& field = schema_->Fields()[index];
        const bool split = field.memberAddress != nullptr;
        if (split && (inside.IsEmpty() || inside[0].fieldId != field.id)) {
            continue;
        }

        const Span<const PathStep> rest = split ? inside.Slice(1, inside.Size() - 1) : inside;
        return HoldsPath(schema_->Nodes(), &schema_->Nodes()[field.node], rest) ? index : NoField;
    }

    return NoField;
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
