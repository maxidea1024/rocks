#include <EditorBackend/WorldEditing/EntityReferenceRead.h>

#include "EntityMemberPaths.h"

#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <World/EntityRef.h>
#include <World/World.h>

// 저장되는 객체 참조를 지금의 World에서 풀기(Docs/Design/RocksStrata 29장 ST6d16).
namespace rocks::editor {

namespace {

Result<void> ReadRef(World& world, ObjectHandle object, PropertyPath path,
                     EntityRef& out) noexcept {
    auto paths = EntityMemberPaths::Of(path);
    return paths ? paths.Value().Read(world.Objects(), world.Access(), object, out)
                 : Result<void>::Failure(paths.Error());
}

} // namespace

ObjectHandle LevelOfReferrer(World& world, ObjectHandle object) noexcept {
    ObjectHandle at = object;
    while (!at.IsNull()) {
        if (world.HasLevel(at)) {
            return at;
        }

        if (auto level = world.GetActorLevel(at)) {
            return level.Value();
        }

        auto outer = world.Objects().GetOuter(world.Access(), at);
        at = outer ? outer.Value() : ObjectHandle{};
    }

    return {};
}

Result<EntityReferenceValue> ReadEntityReference(World& world, ObjectHandle object,
                                                 PropertyPath path, Allocator& allocator) noexcept {
    using Read = Result<EntityReferenceValue>;
    EntityRef ref(allocator);
    if (auto read = ReadRef(world, object, path, ref); !read) {
        return Read::Failure(read.Error());
    }

    if (ref.entity == Guid{}) {
        return Read::Success(EntityReferenceValue{});
    }

    const ObjectHandle found = world.Resolve(ref, LevelOfReferrer(world, object));
    return Read::Success(EntityReferenceValue{.object = found, .isMissing = found.IsNull()});
}

Result<ObjectHandle> ReadReferencedActor(World& world, ObjectHandle object, PropertyPath path,
                                         Allocator& allocator) noexcept {
    using Read = Result<ObjectHandle>;
    EntityRef ref(allocator);
    if (auto read = ReadRef(world, object, path, ref); !read) {
        return Read::Failure(read.Error());
    }

    if (ref.entity == Guid{}) {
        return Read::Success(ObjectHandle{});
    }

    ref.subPath.Clear();
    return Read::Success(world.Resolve(ref, LevelOfReferrer(world, object)));
}

} // namespace rocks::editor
