#include <LevelAssets/LevelEntityLookup.h>

#include <Core/Algorithms.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

// 레벨 본문 노드 찾기다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.2절).
namespace rocks {

namespace {

bool LevelEntityLookupLess(const LevelEntityActor& left, const LevelEntityActor& right) noexcept {
    return GuidLess(left.entity, right.entity);
}

} // namespace

Result<void> BuildLevelEntityTable(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle level, Array<LevelEntityActor>& out) noexcept {
    out.Clear();
    Array<ObjectHandle> actors(out.GetAllocator());
    {
        auto borrowed = registry.Resolve<Level>(access, level);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        if (auto copied = actors.TryAppend(owner.Value()->Actors()); !copied) {
            return copied;
        }
    }

    if (auto reserved = out.TryReserve(actors.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle actor : actors) {
        if (actor.IsNull()) {
            continue;
        }

        auto borrowed = registry.Resolve<Actor>(access, actor);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        (void)out.TryPushBack(LevelEntityActor{value.Value()->GetEntityGuid(), actor});
    }

    algo::Sort(out.View(), &LevelEntityLookupLess);
    return Result<void>::Success();
}

ObjectHandle FindLevelEntityNode(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 Span<const LevelEntityActor> table,
                                 const EntityRef& ref) noexcept {
    const usize at =
        algo::LowerBound(table, LevelEntityActor{ref.entity, {}}, &LevelEntityLookupLess);
    if (at >= table.Size() || table[at].entity != ref.entity) {
        return ObjectHandle{};
    }

    ObjectHandle current = table[at].actor;
    const StringView path = ref.subPath.View();
    const char separator = World::EntityRefPathSeparator.Data()[0];
    usize start = 0;
    while (start < path.ByteCount()) {
        usize end = start;
        while (end < path.ByteCount() && path.Data()[end] != separator) {
            ++end;
        }

        auto child = registry.FindChild(access, current, path.SliceBytes(start, end - start));
        if (!child || child.Value().IsNull()) {
            return ObjectHandle{};
        }

        current = child.Value();
        start = end + 1;
    }

    return current;
}

} // namespace rocks
