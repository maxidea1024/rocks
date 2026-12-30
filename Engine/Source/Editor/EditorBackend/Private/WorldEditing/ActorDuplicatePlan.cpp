#include <EditorBackend/WorldEditing/ActorDuplicatePlan.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashSet.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// owner의 일부를 끝까지 모은다. parts는 owner로 시작하고 seen은 그 집합이다.
Result<void> CollectPartClosure(World& world, ObjectHandle owner, Array<ObjectHandle>& parts,
                                HashSet<ObjectHandle>& seen) noexcept {
    parts.Clear();
    seen.Clear();
    if (auto pushed = parts.TryPushBack(owner); !pushed) {
        return pushed;
    }

    if (auto added = seen.Add(owner); !added) {
        return Result<void>::Failure(added.Error());
    }

    // 도는 동안 뒤에 일부가 늘어난다.
    Array<ObjectHandle> direct(parts.GetAllocator());
    for (usize index = 0; index < parts.Size(); ++index) {
        // 사라진 일부는 따라가지 않는다. 복제 함수가 그 주인을 거부한다.
        if (index > 0 && !world.HasActor(parts[index])) {
            continue;
        }

        direct.Clear();
        auto collected = world.With<Actor>(parts[index], [&](Actor& actor) noexcept {
            return actor.AppendDuplicateParts(direct);
        });
        if (!collected) {
            return collected;
        }

        for (const ObjectHandle part : direct) {
            auto added = seen.Add(part);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (added.Value() != InsertOutcome::Inserted) {
                continue;
            }

            if (auto pushed = parts.TryPushBack(part); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// parts(첫째는 주인)에 함께 복제할 수 없는 것이 있으면 그 까닭이다.
ActorDuplicateRefusal PartRefusal(World& world, Span<const ObjectHandle> parts) noexcept {
    for (usize index = 1; index < parts.Size(); ++index) {
        auto refusal = CheckActorDuplicate(world, parts[index]);
        if (refusal && (refusal.Value() == ActorDuplicateRefusal::PrefabInstance ||
                        refusal.Value() == ActorDuplicateRefusal::Transient)) {
            return refusal.Value();
        }
    }

    return ActorDuplicateRefusal::None;
}

// 같은 것을 뺀 actors와 그 까닭을 judged에 쓰고, 복제할 Actor의 일부를 모두 covered에 넣는다.
Result<void> JudgeActors(World& world, Span<const ObjectHandle> actors,
                         Array<ActorDuplicateRefused>& judged,
                         HashSet<ObjectHandle>& covered) noexcept {
    Allocator& allocator = judged.GetAllocator();
    HashSet<ObjectHandle> chosen(allocator);
    HashSet<ObjectHandle> seen(allocator);
    Array<ObjectHandle> parts(allocator);
    if (auto reserved = judged.TryReserve(actors.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle actor : actors) {
        auto added = chosen.Add(actor);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value() != InsertOutcome::Inserted) {
            continue;
        }

        auto refusal = CheckActorDuplicate(world, actor);
        if (!refusal) {
            return Result<void>::Failure(refusal.Error());
        }

        ActorDuplicateRefusal reason = refusal.Value();
        if (reason == ActorDuplicateRefusal::None) {
            if (auto collected = CollectPartClosure(world, actor, parts, seen); !collected) {
                return collected;
            }

            reason = PartRefusal(world, parts.View());
        }

        if (reason == ActorDuplicateRefusal::None) {
            for (usize index = 1; index < parts.Size(); ++index) {
                if (auto part = covered.Add(parts[index]); !part) {
                    return Result<void>::Failure(part.Error());
                }
            }
        }

        if (auto pushed = judged.TryPushBack({actor, reason}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> SplitActors(World& world, Span<const ObjectHandle> actors,
                         ActorDuplicatePlan& out) noexcept {
    Allocator& allocator = out.actors.GetAllocator();
    Array<ActorDuplicateRefused> judged(allocator);
    HashSet<ObjectHandle> covered(allocator);
    if (auto done = JudgeActors(world, actors, judged, covered); !done) {
        return done;
    }

    // 일부인지는 모두 본 뒤에 안다. 주인이 뒤에 있을 수 있다.
    for (const ActorDuplicateRefused& entry : judged) {
        const bool accepted =
            entry.reason == ActorDuplicateRefusal::None ||
            (entry.reason == ActorDuplicateRefusal::ClassRefuses && covered.Contains(entry.actor));
        Result<void> pushed =
            accepted ? out.actors.TryPushBack(entry.actor) : out.refused.TryPushBack(entry);
        if (!pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PlanActorDuplicate(World& world, Span<const ObjectHandle> actors,
                                ActorDuplicatePlan& out) noexcept {
    out.actors.Clear();
    out.refused.Clear();
    Result<void> split = SplitActors(world, actors, out);
    if (!split) {
        out.actors.Clear();
        out.refused.Clear();
    }

    return split;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
