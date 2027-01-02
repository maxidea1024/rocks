#include "NetReplicatedTypes.h"

#include "NetGameLog.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetComponentState.generated.h>
#include <NetGame/NetTransform.generated.h>
#include <NetReplication/NetSchemaNames.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <World/Component.generated.h>
#include <World/World.h>

namespace rocks::net {

Result<TypeLease> AcquireNetType(TypeRegistry& types, TypeId type) noexcept {
    auto acquired = types.Acquire(type);
    return !acquired && acquired.Error() == ErrorCode::TypeMismatch
               ? types.AcquireValueType(type, TypeKind::Struct)
               : Move(acquired);
}

Result<void> NetReplicatedTypes::TryBuild(TypeRegistry& types) noexcept {
    // 붙은 곳은 복제하는 객체여야 한다. 레벨에 저장된 자리가 두 쪽에서 같다는 보장이 없다.
    for (const TypeId placement :
         {ObjectTypeIdOf<NetTransform>(), ObjectTypeIdOf<NetComponentState>()}) {
        if (auto numbered = schemas_.NumberObjectsOf(placement); !numbered) {
            return numbered;
        }
    }

    Array<TypeVersionEntry> listed(NetAllocator());
    if (auto done = types.ListTypeVersions(listed); !done) {
        return done;
    }

    auto component = types.Acquire(ObjectTypeIdOf<Component>());
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    // 모든 component가 물려받는 필드와 RPC다. 이것뿐인 클래스를 하나씩 넣으면 한쪽에만 있는 것
    // 때문에 두 쪽의 표가 달라진다. Component 하나로 대신한다.
    const uint32 sharedFields = component.Value().NetFieldCount();
    const uint32 sharedRpcs = component.Value().NetRpcCount();
    Array<SharedPtr<const NetTypeSchema>> found(NetAllocator());
    Array<SharedPtr<const NetInputSchema>> inputs(NetAllocator());
    ErrorCode rejected = ErrorCode::None;
    for (const TypeVersionEntry& entry : listed) {
        if (entry.kind != TypeKind::Class && entry.kind != TypeKind::Struct) {
            continue;
        }

        auto type = AcquireNetType(types, entry.type);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        // 게임 World에 붙지 않고 배포 빌드에는 모듈째 없을 수 있다. 넣으면 번호가 어긋난다.
        if (HasFlag(type.Value().Schema().flags, TypeFlags::EditorOnly)) {
            continue;
        }

        if (entry.kind == TypeKind::Struct) {
            if (!HasFlag(type.Value().Schema().flags, TypeFlags::NetInput)) {
                continue;
            }

            NetSchemaFailure failure;
            auto input = NetInputSchema::TryMake(type.Value(), &failure);
            if (input) {
                if (auto added = inputs.TryPushBack(input.Value()); !added) {
                    return added;
                }
            } else if (input.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(input.Error());
            } else {
                Log::Error(LogNetGame, "{Type} cannot be an input: {Member}{Separator}{Reason}",
                           NetTypeName(type.Value()), failure.member,
                           failure.member.IsEmpty() ? "" : ": ", failure.reason);
                rejected = input.Error();
            }

            continue;
        }

        const bool isComponent = type.Value().IsA(component.Value().Id());
        const bool hasOwn = type.Value().NetFieldCount() > (isComponent ? sharedFields : 0) ||
                            type.Value().NetRpcCount() > (isComponent ? sharedRpcs : 0);
        const bool isReplicated = hasOwn && type.Value().Ops().construct != nullptr;
        if (!isReplicated && type.Value().Id() != component.Value().Id()) {
            continue;
        }

        auto schema = schemas_.Find(type.Value());
        if (!schema) {
            if (!schemas_.IsRejected(type.Value().Id())) {
                return Result<void>::Failure(schema.Error());
            }

            // 까닭은 이미 로그에 있다. 고칠 것을 한 번에 보게 나머지도 살핀 뒤에 실패한다.
            rejected = schema.Error();
            continue;
        }

        if (auto added = found.TryPushBack(schema.Value()); !added) {
            return added;
        }
    }

    // 빼고 열면 두 쪽이 똑같이 빼므로 접속은 되고, 그 클래스의 복제만 조용히 사라진다.
    if (rejected != ErrorCode::None) {
        return Result<void>::Failure(rejected);
    }

    auto table = NetSchemaTable::TryMake(found.View(), inputs.View());
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    table_ = Move(table.Value());
    if (!Contains(ObjectTypeIdOf<NetTransform>()) ||
        !Contains(ObjectTypeIdOf<NetComponentState>())) {
        Log::Error(LogNetGame, "The types of the NetGame module are not registered");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return Result<void>::Success();
}

const SharedPtr<const NetCaptureNames>& NetReplicatedTypes::CaptureNames() noexcept {
    if (captureNames_) {
        return captureNames_;
    }

    if (auto made = TryMakeNetCaptureNames(table_); made) {
        captureNames_ = Move(made.Value());
    } else if (!isShortageTold_) {
        isShortageTold_ = true;
        Log::Warning(LogNetGame,
                     "There was no memory for the names of the replicated types: {Error}. Captures "
                     "have no notes until there is",
                     ErrorCodeName(made.Error()));
    }

    return captureNames_;
}

bool NetReplicatedTypes::Contains(TypeId type) const noexcept {
    return type != ObjectTypeIdOf<Component>() && table_.Find(type) != NetSchemaTable::NotFound;
}

Result<void> NetReplicatedTypes::ReadBaseParts(World& world, ObjectHandle actor,
                                               Array<NetBasePart>& parts) const noexcept {
    parts.Clear();
    if (auto added = parts.TryPushBack(NetBasePart{.type = ObjectTypeIdOf<NetTransform>()});
        !added) {
        return added;
    }

    ObjectRegistry& objects = world.Objects();
    auto type = objects.AcquireType(world.Access(), actor);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    DeclaredSubobjectValue declared[MaxClassSubobjects];
    auto count = objects.ReadDeclaredSubobjects(world.Access(), actor, declared);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    const Span<const SubobjectSchema> schemas = type.Value().Schema().subobjects;
    for (usize index = 0; index < count.Value(); ++index) {
        const TypeId expected = schemas[index].type;
        if (!Contains(expected) ||
            !table_.At(table_.Find(expected))->Type().IsA(ObjectTypeIdOf<Component>())) {
            continue;
        }

        NetBasePart part;
        part.type = expected;
        const ObjectHandle object = declared[index].object;
        auto state = world.GetComponentState(object);
        if (state && state.Value() != ComponentState::PendingDestroy &&
            world.GetOwningActor(object) == actor) {
            auto actual = objects.AcquireType(world.Access(), object);
            bool used = !actual || actual.Value().Id() != expected;
            // 두 필드가 한 객체를 가리킬 수 있다.
            for (const NetBasePart& earlier : parts) {
                used = used || earlier.object == object;
            }

            if (!used) {
                part.object = object;
            }
        }

        if (auto added = parts.TryPushBack(part); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::net
