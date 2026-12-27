#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Object/NativeClass.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabArchetype.h>
#include <World/Component.generated.h>

// 원형에서 Actor 하나를 가리키고 만드는 데 쓰는 표다(Docs/Design/GameNetworking 6.59절).
namespace rocks {

namespace prefab_archetype_net {

constexpr LogCategory LogPrefabNet{"Prefab"};

// 선언 subobject 노드의 타입이다. 클래스가 이제 선언하지 않으면 빈 TypeId다.
Result<TypeId> DeclaredType(TypeRegistry& types, TypeId owner, const Guid& subobject) noexcept {
    if (owner == TypeId{}) {
        return Result<TypeId>::Success(TypeId{});
    }

    auto lease = types.Acquire(owner);
    if (!lease) {
        return Result<TypeId>::Failure(lease.Error());
    }

    for (const SubobjectSchema& declared : lease.Value().Schema().subobjects) {
        if (declared.id == subobject) {
            return Result<TypeId>::Success(declared.type);
        }
    }

    return Result<TypeId>::Success(TypeId{});
}

} // namespace prefab_archetype_net

uint32 PrefabArchetype::NodeRoot(uint32 node) const noexcept {
    if (node >= nodeRoots_.Size()) {
        platform::Fatal("PrefabArchetype::NodeRoot node out of range");
    }

    return nodeRoots_[node];
}

Span<const uint32> PrefabArchetype::RootComponents(uint32 root) const noexcept {
    if (root >= roots_.Size()) {
        platform::Fatal("PrefabArchetype::RootComponents root out of range");
    }

    const uint32 first = rootComponentStarts_[root];
    return rootComponents_.View().Slice(first, rootComponentStarts_[root + 1] - first);
}

Result<void> PrefabArchetype::BuildNetTables(Allocator& allocator, TypeRegistry& types,
                                             Span<const GraphNodeTableEntry> table) noexcept {
    const usize count = table.Size();
    Array<TypeId> objectTypes(allocator);
    Array<uint8> isComponent(allocator);
    if (!nodeRoots_.TryReserve(count) || !objectTypes.TryResize(count) ||
        !isComponent.TryResize(count) || !rootComponentStarts_.TryResize(roots_.Size() + 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    uint64 layout = HashCombine(0, count);
    uint32 rootCount = 0;
    for (usize index = 0; index < count; ++index) {
        const GraphNodeTableEntry& entry = table[index];
        if (entry.outer > index) {
            Log::Error(prefab_archetype_net::LogPrefabNet,
                       "Prefab {Prefab} node {Node} comes before its owner node {Owner}",
                       asset_.value, index, entry.outer - 1);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const bool declared = entry.kind == GraphNodeKindDeclaredSubobject;
        layout = HashCombine(layout, entry.outer);
        layout = HashCombine(layout,
                             declared ? Hash<Guid>{}(entry.subobject) : Hash<TypeId>{}(entry.type));
        (void)nodeRoots_.TryPushBack(entry.outer == 0 ? rootCount : nodeRoots_[entry.outer - 1]);
        rootCount += entry.outer == 0 ? 1 : 0;
        objectTypes[index] = entry.type;
        if (declared) {
            auto type = prefab_archetype_net::DeclaredType(
                types, entry.outer != 0 ? objectTypes[entry.outer - 1] : TypeId{}, entry.subobject);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            objectTypes[index] = type.Value();
        }

        // Component의 Outer는 그것을 가진 Actor다. Actor는 Outer가 없다.
        if (entry.outer == 0 || table[entry.outer - 1].outer != 0 ||
            objectTypes[index] == TypeId{}) {
            continue;
        }

        auto lease = types.Acquire(objectTypes[index]);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (lease.Value().IsNativeA(NativeTypeKey<Component>())) {
            isComponent[index] = 1;
            ++rootComponentStarts_[nodeRoots_[index] + 1];
        }
    }

    for (usize root = 0; root < roots_.Size(); ++root) {
        rootComponentStarts_[root + 1] += rootComponentStarts_[root];
    }

    Array<uint32> next(allocator);
    if (!next.TryAppend(rootComponentStarts_.View()) ||
        !rootComponents_.TryResize(rootComponentStarts_[roots_.Size()])) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < count; ++index) {
        if (isComponent[index] != 0) {
            rootComponents_[next[nodeRoots_[index]]++] = static_cast<uint32>(index);
        }
    }

    netLayout_ = static_cast<uint32>(layout ^ layout >> 32);
    return Result<void>::Success();
}

} // namespace rocks
