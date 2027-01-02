#include "SnapshotImports.h"
#include "RemapHandles.h"

#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

// 스크립트 클래스는 native 부모와 같은 native 키를 쓴다. 그 키를 처음 쓴 형식이 native 형식이다.
TypeId NearestNativeType(TypeRegistry& types, TypeId type) noexcept {
    auto lease = types.Acquire(type);
    while (lease && lease.Value().Schema().baseType != TypeId{}) {
        auto base = types.Acquire(lease.Value().Schema().baseType);
        if (!base || base.Value().Ops().nativeType != lease.Value().Ops().nativeType) {
            break;
        }

        type = base.Value().Id();
        lease = Move(base);
    }

    return type;
}

} // namespace

Result<void> SnapshotImports::Assign(World& world, Span<const GraphExternal> externals) noexcept {
    imports_.Clear();
    if (auto reserved = imports_.TryReserve(externals.Size()); !reserved) {
        return reserved;
    }

    for (const GraphExternal& external : externals) {
        const TypeId native = NearestNativeType(world.Objects().Types(), external.type);
        (void)imports_.TryPushBack(
            Import{external.target, external.type, native, !external.weakOnly});
    }

    return Result<void>::Success();
}

Result<usize> SnapshotImports::Resolve(World& world, DeadImportMode mode,
                                       Array<ObjectHandle>& targets,
                                       Array<TypeId>& types) const noexcept {
    targets.Clear();
    types.Clear();
    if (!targets.TryReserve(imports_.Size()) || !types.TryReserve(imports_.Size())) {
        return Result<usize>::Failure(ErrorCode::OutOfMemory);
    }

    usize lost = 0;
    for (const Import& import : imports_) {
        ObjectHandle target = import.target;
        TypeId type = import.type;
        if (!target.IsNull()) {
            auto lease = world.Objects().AcquireType(world.Access(), target);
            if (lease) {
                type = lease.Value().Id();
            } else if (lease.Error() != ErrorCode::StaleHandle &&
                       lease.Error() != ErrorCode::Destroyed) {
                return Result<usize>::Failure(lease.Error());
            } else if (import.strong && mode == DeadImportMode::Clear) {
                target = {};
                ++lost;
            } else {
                // weak는 handle을 그대로 둔다. 그 객체가 나중에 되살아나면 다시 풀린다.
                type = {};
            }
        }

        // 빈 참조에도 강한 참조는 필드와 맞는 형식이 있어야 한다.
        if (target.IsNull()) {
            if (!import.strong) {
                type = {};
            } else if (!world.Objects().Types().Acquire(type)) {
                type = import.nativeType;
            }
        }

        (void)targets.TryPushBack(target); // 예약했다
        (void)types.TryPushBack(type);
    }

    return Result<usize>::Success(lost);
}

bool SnapshotImports::Remap(const ObjectRemapTable& table) noexcept {
    bool changed = false;
    for (Import& import : imports_) {
        changed = MapHandle(import.target, table) || changed;
    }

    return changed;
}

} // namespace rocks::editor::detail
