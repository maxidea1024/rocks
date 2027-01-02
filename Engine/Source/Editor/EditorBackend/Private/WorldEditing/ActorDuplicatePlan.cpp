#include <EditorBackend/WorldEditing/ActorDuplicatePlan.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "DuplicateInstances.h"
#include "PlacedPrefabLookup.h"

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabPlacement.h>
#include <PrefabEditor/PrefabPlacementSync.h>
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
        // 인스턴스에서 떼어 복제할 수 없다.
        if (IsPlacedPrefabObject(world, parts[index])) {
            return ActorDuplicateRefusal::PrefabInstance;
        }

        auto refusal = CheckActorDuplicate(world, parts[index]);
        if (refusal && refusal.Value() == ActorDuplicateRefusal::Transient) {
            return refusal.Value();
        }
    }

    return ActorDuplicateRefusal::None;
}

// 고른 인스턴스의 지금 상태를 하나씩 떠 본다. 같은 인스턴스는 한 번만 뜬다.
class InstanceJudge {
public:
    InstanceJudge(Allocator& allocator, World& world) noexcept
        : services_(detail::FindPlacedPrefabServices(world)), refusals_(allocator),
          captured_(allocator, world) {
    }

    // actor는 CheckActorDuplicate가 None인 인스턴스의 Actor다. 오류: 할당 실패.
    Result<void> Judge(ObjectHandle actor, ActorDuplicateRefused& out) noexcept {
        const PrefabInstanceRecord* record =
            services_.prefabs->FindInstance(services_.prefabs->InstanceOf(actor));
        PrefabPlacementSync* sync = PrefabPlacementSync::Find(*services_.placements);
        if (record == nullptr || sync == nullptr) {
            out.reason = ActorDuplicateRefusal::PrefabInstance;
            return Result<void>::Success();
        }

        const Guid key = record->key;
        const PlacedPrefabRefusal* known = refusals_.Find(key);
        if (known == nullptr) {
            const detail::PlacedPrefabTarget target{key, record->level, record->instanceGuid};
            PlacedPrefabFailure failure;
            auto captured = captured_.Capture(
                *sync, services_, Span<const detail::PlacedPrefabTarget>(&target, 1), &failure);
            if (!captured && captured.Error() == ErrorCode::OutOfMemory) {
                return captured;
            }

            // 까닭을 주지 않는 실패도 기록하지 못한다는 뜻이다.
            if (!captured && failure.refusal == PlacedPrefabRefusal::None) {
                failure.refusal = PlacedPrefabRefusal::NotSaveable;
            }

            if (auto added = refusals_.Insert(key, failure.refusal); !added) {
                return Result<void>::Failure(added.Error());
            }

            known = refusals_.Find(key);
        }

        if (*known != PlacedPrefabRefusal::None) {
            out.reason = ActorDuplicateRefusal::PrefabInstance;
            out.placed = *known;
        } else if (!captured_.HasCopy(actor)) {
            out.reason = ActorDuplicateRefusal::Transient;
        }

        return Result<void>::Success();
    }

private:
    detail::PlacedPrefabServices services_;
    HashMap<Guid, PlacedPrefabRefusal> refusals_;
    detail::DuplicateInstances captured_;
};

// 같은 것을 뺀 actors와 그 까닭을 judged에 쓰고, 복제할 Actor의 일부를 모두 covered에 넣는다.
Result<void> JudgeActors(World& world, Span<const ObjectHandle> actors,
                         Array<ActorDuplicateRefused>& judged,
                         HashSet<ObjectHandle>& covered) noexcept {
    Allocator& allocator = judged.GetAllocator();
    HashSet<ObjectHandle> chosen(allocator);
    HashSet<ObjectHandle> seen(allocator);
    Array<ObjectHandle> parts(allocator);
    InstanceJudge instances(allocator, world);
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
        if (reason == ActorDuplicateRefusal::None && IsPlacedPrefabObject(world, actor)) {
            ActorDuplicateRefused entry{actor, reason};
            if (auto judgedInstance = instances.Judge(actor, entry); !judgedInstance) {
                return judgedInstance;
            }

            if (auto pushed = judged.TryPushBack(entry); !pushed) {
                return pushed;
            }

            continue;
        }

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

        out.hasInstances =
            out.hasInstances || (accepted && IsPlacedPrefabObject(world, entry.actor));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PlanActorDuplicate(World& world, Span<const ObjectHandle> actors,
                                ActorDuplicatePlan& out) noexcept {
    out.actors.Clear();
    out.refused.Clear();
    out.hasInstances = false;
    Result<void> split = SplitActors(world, actors, out);
    if (!split) {
        out.actors.Clear();
        out.refused.Clear();
        out.hasInstances = false;
    }

    return split;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
