#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EventReferenceFind.h"

#include <Core/Containers/Array.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectRegistry.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

struct EventSearch {
    Span<const RootNode> doomed{};
    bool found = false;
};

Result<void> SeeBinding(void* user, ObjectHandle target, Guid, bool) noexcept {
    auto& search = *static_cast<EventSearch*>(user);
    search.found = search.found || RootOf(search.doomed, target) != OutsideRoots;
    return Result<void>::Success();
}

} // namespace

Result<ObjectHandle> FindEventInto(World& world, Span<const RootNode> doomed,
                                   Allocator& allocator) noexcept {
    using Out = Result<ObjectHandle>;
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext& access = world.Access();
    Array<ObjectHandle> objects(allocator);
    if (auto listed = registry.CollectObjects(access, objects); !listed) {
        return Out::Failure(listed.Error());
    }

    EventSearch search;
    search.doomed = doomed;
    for (const ObjectHandle object : objects) {
        if (RootOf(doomed, object) != OutsideRoots) {
            continue;
        }

        auto type = registry.AcquireType(access, object);
        if (!type) {
            return Out::Failure(type.Error());
        }

        const Span<const FieldSchema> fields = type.Value().Schema().fields;
        for (usize index = 0; index < fields.Size(); ++index) {
            if (HasFlag(fields[index].flags, FieldFlags::Transient)) {
                continue;
            }

            const RuntimeEventOps* ops = type.Value().EventOps(index);
            if (ops == nullptr) {
                continue;
            }

            auto seen = ops->bindings(*ops, registry, access, object, &SeeBinding, &search);
            if (!seen) {
                return Out::Failure(seen.Error());
            }

            if (search.found) {
                return Out::Success(object);
            }
        }
    }

    return Out::Success(ObjectHandle{});
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
