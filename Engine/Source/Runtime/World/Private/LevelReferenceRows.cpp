#include "LevelReferenceRows.h"

#include <Core/Text/String.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::level_reference_rows {

Result<bool> ReadsBackWeak(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle owner, Span<const PathStep> path, ObjectHandle target,
                           Allocator& allocator) noexcept {
    FieldValue value(allocator);
    if (auto read = PathRead(registry, access, owner, PropertyPath{path}, value); !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(read.Error());
        }

        return Result<bool>::Success(false);
    }

    if (value.kind != ValueKind::WeakObjectReference || value.reference != target) {
        return Result<bool>::Success(false);
    }

    if (auto restorable =
            PathCheckRestoreWeakReference(registry, access, owner, PropertyPath{path}, target);
        !restorable) {
        if (restorable.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(restorable.Error());
        }

        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

Result<bool> DescribeTarget(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle target, Target& out) noexcept {
    ObjectHandle names[World::MaxEntityRefDepth];
    usize depth = 0;
    ObjectHandle current = target;
    for (;;) {
        auto type = registry.AcquireType(access, current);
        if (!type) {
            return Result<bool>::Failure(type.Error());
        }

        if (HasFlag(type.Value().Schema().flags, TypeFlags::EditorOnly)) {
            out.editorOnly = true;
        }

        if (type.Value().IsA(ObjectTypeIdOf<Actor>())) {
            break;
        }

        if (depth == World::MaxEntityRefDepth) {
            return Result<bool>::Success(false);
        }

        names[depth++] = current;
        auto outer = registry.GetOuter(access, current);
        if (!outer) {
            return Result<bool>::Failure(outer.Error());
        }

        if (outer.Value().IsNull()) {
            return Result<bool>::Success(false);
        }

        current = outer.Value();
    }

    out.actor = current;
    {
        auto actor = registry.Resolve<Actor>(access, current);
        if (!actor) {
            return Result<bool>::Failure(actor.Error());
        }

        auto value = actor.Value().Get();
        if (!value) {
            return Result<bool>::Failure(value.Error());
        }

        out.id.entity = value.Value()->GetEntityGuid();
    }

    // GetName은 뒤에 붙인다.
    for (usize index = depth; index > 0; --index) {
        if (index != depth) {
            if (auto dot = out.id.subPath.TryAppend(World::EntityRefPathSeparator); !dot) {
                return Result<bool>::Failure(dot.Error());
            }
        }

        if (auto got = registry.GetName(access, names[index - 1], out.id.subPath); !got) {
            return Result<bool>::Failure(got.Error());
        }
    }

    return Result<bool>::Success(true);
}

Result<void> SavePath(Span<const PathStep> path, Array<LevelExpandedReferenceStep>& out) noexcept {
    if (auto reserved = out.TryReserve(path.Size()); !reserved) {
        return reserved;
    }

    for (const PathStep& step : path) {
        LevelExpandedReferenceStep saved;
        saved.field = step.fieldId;
        saved.index = step.index;
        saved.indexed = step.selector == PathSelector::Index;
        (void)out.TryPushBack(saved);
    }

    return Result<void>::Success();
}

Span<const PathStep> LoadPath(Span<const LevelExpandedReferenceStep> saved,
                              PathStep (&steps)[MaxPropertyPathSteps]) noexcept {
    if (saved.IsEmpty() || saved.Size() > MaxPropertyPathSteps) {
        return Span<const PathStep>();
    }

    for (usize index = 0; index < saved.Size(); ++index) {
        const LevelExpandedReferenceStep& step = saved[index];
        steps[index].fieldId = step.field;
        steps[index].index = step.indexed ? step.index : 0;
        steps[index].selector = step.indexed ? PathSelector::Index : PathSelector::None;
    }

    return Span<const PathStep>(steps, saved.Size());
}

Result<void> ReadCounts(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle owner, Span<const PathStep> path,
                        Array<uint32>& counts) noexcept {
    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < path.Size(); ++index) {
        steps[index] = path[index];
        if (path[index].selector != PathSelector::Index) {
            continue;
        }

        steps[index].selector = PathSelector::None;
        steps[index].index = 0;
        auto count = PathCount(registry, access, PathTarget(owner),
                               PropertyPath{Span<const PathStep>(steps, index + 1)});
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        if (auto pushed = counts.TryPushBack(static_cast<uint32>(count.Value())); !pushed) {
            return pushed;
        }

        steps[index] = path[index];
    }

    return Result<void>::Success();
}

bool IsLoosePath(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle owner,
                 Span<const PathStep> path) noexcept {
    if (owner.IsNull() || path.IsEmpty()) {
        return false;
    }

    PathFieldChain chain;
    return ResolvePathFields(registry, access, PathTarget(owner), PropertyPath{path}, chain) &&
           chain.count != 0 &&
           HasFlag(chain.effectiveFlags[chain.count - 1], FieldFlags::LooseReference);
}

} // namespace rocks::level_reference_rows
