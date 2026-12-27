#include "PrefabPartialLinks.h"

#include "PrefabBodyNodes.h"

#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabLimits.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>

namespace rocks::prefab_partial_spawn {
namespace partial_links {

// 뒤에 올 루트 Actor인지다. 고른 루트와 지운 루트면 거짓이다.
bool ComesLater(const PartialPlan& plan, const Guid& entity) noexcept {
    for (const PartialPlan::MissingRoot& root : plan.missing) {
        if (root.entity == entity) {
            return !root.removed;
        }
    }

    return false;
}

// 채우지 못하는 자리를 어떻게 세는지다.
enum class Loss : uint8 {
    // 서버가 보낸 값이 그 자리를 채운다.
    None,
    Reference,
    Event,
};

Loss LossOf(World& world, ObjectHandle object, Span<const PathStep> path, bool received) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), object);
    if (!type) {
        return Loss::Reference;
    }

    for (const FieldSchema& field : type.Value().Schema().fields) {
        if (field.id != path[0].fieldId) {
            continue;
        }

        if (IsEventField(field)) {
            return Loss::Event;
        }

        if (field.net == nullptr) {
            return Loss::Reference;
        }

        // component는 표시를 켠 것만 보내고, 받은 Actor가 아니면 아예 보내지 않는다. 그 안의 객체는
        // 저장된 것이면 보내지 않는다.
        if (world.With<Actor>(object, [](Actor&) noexcept {})) {
            return Loss::None;
        }

        const auto component = world.With<Component>(
            object, [](Component& value) noexcept { return value.IsReplicated(); });
        return received && component && component.Value() ? Loss::None : Loss::Reference;
    }

    return Loss::Reference;
}

// 뒤에 채울 수 있는 자리인지다.
Result<bool> CanRestore(World& world, ObjectHandle object, Span<const PathStep> path) noexcept {
    auto checked = PathCheckRestoreWeakReference(world.Objects(), world.Access(), object,
                                                 PropertyPath{path}, ObjectHandle{});
    return checked || checked.Error() != ErrorCode::OutOfMemory
               ? Result<bool>::Success(static_cast<bool>(checked))
               : Result<bool>::Failure(checked.Error());
}

} // namespace partial_links

Result<void> PartialLinks::Build(World& world, const Instance& instance) noexcept {
    const PrefabArchetype& archetype = instance.archetype;
    const Span<const PrefabDroppedReferences::Row> dropped = instance.dropped.Rows();
    for (usize source = 0; source < dropped.Size(); ++source) {
        const PrefabDroppedReferences::Row& row = dropped[source];
        const ObjectHandle referrer = instance.nodes[row.node];
        const Span<const PathStep> path = instance.dropped.PathOf(row);
        const uint32 root = archetype.Roots()[archetype.NodeRoot(row.target)];
        const Guid entity = archetype.NodeEntity(root);
        if (referrer.IsNull() || IsAttachParentPath(path) ||
            !partial_links::ComesLater(instance.plan, entity)) {
            continue;
        }

        LinkRow link{.source = source, .firstByte = names_.ByteCount()};
        bool linked = false;
        if (row.weak) {
            auto restorable = partial_links::CanRestore(world, referrer, path);
            if (!restorable) {
                return Result<void>::Failure(restorable.Error());
            }

            linked = restorable.Value();
        }

        if (linked && row.target != root) {
            auto named = AppendNames(world, archetype, row.target);
            if (!named) {
                return Result<void>::Failure(named.Error());
            }

            linked = named.Value();
        }

        if (!linked) {
            const auto loss = partial_links::LossOf(world, referrer, path, instance.received);
            unlinked_ += loss == partial_links::Loss::Reference ? 1 : 0;
            unboundEvents_ += loss == partial_links::Loss::Event ? 1 : 0;
            continue;
        }

        auto issued = instance.issue(instance.user, entity);
        if (!issued) {
            return Result<void>::Failure(issued.Error());
        }

        link.entity = issued.Value();
        link.byteCount = names_.ByteCount() - link.firstByte;
        if (auto added = rows_.TryPushBack(link); !added) {
            return added;
        }
    }

    if (auto reserved = links_.TryReserve(rows_.Size()); !reserved) {
        return reserved;
    }

    // 이름을 다 모은 뒤라 names_가 더 움직이지 않는다.
    for (const LinkRow& link : rows_) {
        const PrefabDroppedReferences::Row& row = dropped[link.source];
        (void)links_.TryPushBack(
            ActorAdoptLink{.referrer = instance.nodes[row.node],
                           .path = instance.dropped.PathOf(row),
                           .entity = link.entity,
                           .subPath = names_.View().SliceBytes(link.firstByte, link.byteCount)});
    }

    return Result<void>::Success();
}

Result<bool> PartialLinks::AppendNames(World& world, const PrefabArchetype& archetype,
                                       uint32 node) noexcept {
    using Appended = Result<bool>;
    if (auto loaded = LoadTable(archetype, node); !loaded) {
        return Appended::Failure(loaded.Error());
    }

    // 표의 outer는 1부터 세는 같은 그래프의 번호다.
    uint32 chain[World::MaxEntityRefDepth];
    usize depth = 0;
    uint32 at = node - loaded_->firstNode;
    for (; table_[at].outer != 0; at = table_[at].outer - 1) {
        if (depth == World::MaxEntityRefDepth) {
            return Appended::Success(false);
        }

        chain[depth++] = at;
    }

    // 선언한 subobject의 타입과 이름은 소유 타입이 안다. 루트에서 내려가며 정한다.
    const usize start = names_.ByteCount();
    TypeId owner = table_[at].type;
    while (depth-- > 0) {
        const GraphNodeTableEntry& entry = table_[chain[depth]];
        StringView name = entry.name;
        TypeId type = entry.type;
        TypeLease lease;
        if (entry.kind == GraphNodeKindDeclaredSubobject) {
            auto acquired = world.Objects().Types().Acquire(owner);
            if (!acquired) {
                return Appended::Failure(acquired.Error());
            }

            lease = Move(acquired.Value());
            for (const SubobjectSchema& declared : lease.Schema().subobjects) {
                type = declared.id == entry.subobject ? declared.type : type;
            }

            for (const FieldSchema& field : lease.Schema().fields) {
                if (field.id == entry.subobject) {
                    const Span<const char> own = EffectiveToolName(field);
                    name = StringView(own.Data(), own.Size());
                }
            }
        }

        // 클래스가 이제 선언하지 않는 것이다.
        if (name.IsEmpty() || type == TypeId{}) {
            return Appended::Success(false);
        }

        if (names_.ByteCount() != start) {
            if (auto dot = names_.TryAppend(World::EntityRefPathSeparator); !dot) {
                return Appended::Failure(dot.Error());
            }
        }

        if (auto appended = names_.TryAppend(name); !appended) {
            return Appended::Failure(appended.Error());
        }

        owner = type;
    }

    return Appended::Success(true);
}

Result<void> PartialLinks::LoadTable(const PrefabArchetype& archetype, uint32 node) noexcept {
    for (const PrefabArchetypeGraph& graph : archetype.Graphs()) {
        if (node < graph.firstNode || node - graph.firstNode >= graph.nodeCount) {
            continue;
        }

        if (loaded_ == &graph) {
            return Result<void>::Success();
        }

        loaded_ = nullptr;
        table_.Clear();
        auto read = ReadGraphNodeTable(table_.GetAllocator(), graph.body.View(),
                                       MakePrefabGraphLimits(), table_);
        loaded_ = read ? &graph : nullptr;
        return read;
    }

    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace rocks::prefab_partial_spawn
