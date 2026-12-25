#include <EditorBackend/WorldEditing/EntityReferenceRead.h>

#include "EntityMemberPaths.h"

#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <World/EntityRef.h>
#include <World/World.h>

// 저장되는 객체 참조를 지금의 World에서 풀기(Docs/Design/RocksStrata 29장 ST6d13).
namespace rocks::editor {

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
    auto paths = EntityMemberPaths::Of(path);
    if (!paths) {
        return Read::Failure(paths.Error());
    }

    EntityRef ref(allocator);
    if (auto read = paths.Value().Read(world.Objects(), world.Access(), object, ref); !read) {
        return Read::Failure(read.Error());
    }

    if (ref.entity == Guid{}) {
        return Read::Success(EntityReferenceValue{});
    }

    const ObjectHandle found = world.Resolve(ref, LevelOfReferrer(world, object));
    return Read::Success(EntityReferenceValue{.object = found, .isMissing = found.IsNull()});
}

} // namespace rocks::editor
