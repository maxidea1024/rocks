#include <LevelAssets/LevelEntityLookup.h>

#include <Core/Algorithms.h>
#include <Core/Move.h>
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

// node가 Actor면 그 entityGuid를 out에 두고 참이다. Actor가 아니면 거짓이다. 오류: 접근 오류.
Result<bool> ReadLevelEntityActor(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle node, Guid& out) noexcept {
    auto borrowed = registry.Resolve<Actor>(access, node);
    auto actor = borrowed ? borrowed.Value().Get() : Result<Actor*>::Failure(borrowed.Error());
    if (actor) {
        out = actor.Value()->GetEntityGuid();
        return Result<bool>::Success(true);
    }

    return actor.Error() == ErrorCode::TypeMismatch ? Result<bool>::Success(false)
                                                    : Result<bool>::Failure(actor.Error());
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

Result<EntityRef> MakeLevelEntityRef(Allocator& allocator, ObjectRegistry& registry,
                                     const ObjectAccessContext& access,
                                     ObjectHandle node) noexcept {
    using RefResult = Result<EntityRef>;
    EntityRef ref(allocator);
    ObjectHandle names[World::MaxEntityRefDepth];
    usize depth = 0;
    ObjectHandle current = node;
    for (;;) {
        auto found = ReadLevelEntityActor(registry, access, current, ref.entity);
        if (!found) {
            return RefResult::Failure(found.Error());
        }

        if (found.Value()) {
            break;
        }

        if (depth == World::MaxEntityRefDepth) {
            return RefResult::Failure(ErrorCode::InvalidArgument);
        }

        names[depth++] = current;
        auto outer = registry.GetOuter(access, current);
        if (!outer) {
            return RefResult::Failure(outer.Error());
        }

        if (outer.Value().IsNull()) {
            return RefResult::Failure(ErrorCode::InvalidArgument);
        }

        current = outer.Value();
    }

    for (usize index = depth; index > 0; --index) {
        if (index != depth) {
            if (auto dot = ref.subPath.TryAppend(World::EntityRefPathSeparator); !dot) {
                return RefResult::Failure(dot.Error());
            }
        }

        // GetName은 out 뒤에 붙인다.
        if (auto named = registry.GetName(access, names[index - 1], ref.subPath); !named) {
            return RefResult::Failure(named.Error());
        }
    }

    return RefResult::Success(Move(ref));
}

} // namespace rocks
