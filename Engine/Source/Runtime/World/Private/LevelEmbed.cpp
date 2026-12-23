#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelEmbed.h>
#include <World/LevelTransform.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldSettings.generated.h>

#include "LevelStripAccess.h"

namespace rocks {

namespace level_embed {

constexpr LogCategory LogLevelEmbed{"World"};

// 저장이 적은 자리와 본문의 자리를 같게 보는 오차다(위치는 cm). 저장은 월드 값에서 레벨 Transform을
// 빼므로 마지막 자리가 다를 수 있다.
constexpr double PlaceTolerance = 1.0e-3;

bool SamePlaceVector(const Vec3d& left, const Vec3d& right) noexcept {
    const Vec3d difference = left - right;
    return Dot(difference, difference) <= PlaceTolerance * PlaceTolerance;
}

// Level 하나를 바꾸기 전에 읽어 둔 것이다.
struct LevelContents {
    explicit LevelContents(Allocator& allocator) noexcept : actors(allocator), dropped(allocator) {
    }

    ObjectHandle script;
    Array<ObjectHandle> actors;
    // 남기지 않는 Actor와 그 자리(부르는 쪽이 뜻을 정한다)다.
    HashMap<ObjectHandle, uint32> dropped;
};

// 자리를 고칠 Component 하나다.
struct ComponentMove {
    ObjectHandle component;
    Transform relative;
    // 부모에서 뗀다.
    bool detach = false;
};

// 두 단계가 함께 쓰는 읽기와 쓰기다.
class LevelEditor {
public:
    LevelEditor(Allocator& allocator, ObjectRegistry& registry,
                const ObjectAccessContext& access) noexcept
        : registry_(registry), access_(access), moves_(allocator), components_(allocator),
          drop_(allocator) {
    }

    // work(Level&)를 level에서 부른다.
    template <class Work>
    Result<void> WithLevel(ObjectHandle level, Work&& work) noexcept {
        auto borrowed = registry_.Resolve<Level>(access_, level);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        return owner ? work(*owner.Value()) : Result<void>::Failure(owner.Error());
    }

    Result<void> Read(ObjectHandle level, LevelContents& out) noexcept {
        return WithLevel(level, [&](Level& value) noexcept -> Result<void> {
            if (value.IsAdopted()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            out.script = value.LevelScriptActor();
            return out.actors.TryAppend(value.Actors());
        });
    }

    // 남는 Actor의 Component마다 plan(SceneComponent, 부모가 든 dropped 값 또는 null, 부모)을 불러
    // 자리 바꾸기를 모은다.
    template <class Plan>
    Result<void> PlanMoves(const LevelContents& level, Plan&& plan) noexcept {
        for (const ObjectHandle actor : level.actors) {
            if (actor.IsNull() || level.dropped.Contains(actor)) {
                continue;
            }

            if (auto read = ReadComponents(actor); !read) {
                return read;
            }

            for (const ObjectHandle component : components_) {
                if (component.IsNull()) {
                    continue;
                }

                if (auto planned = PlanComponent(level, component, plan); !planned) {
                    return planned;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddMove(const ComponentMove& move) noexcept {
        return moves_.TryPushBack(move);
    }

    Result<void> ApplyMoves() noexcept {
        for (const ComponentMove& move : moves_) {
            auto borrowed = registry_.ResolveForWrite<SceneComponent>(access_, move.component);
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            auto scene = borrowed.Value().Get();
            if (!scene) {
                return Result<void>::Failure(scene.Error());
            }

            detail::LevelStripAccess::Relative(*scene.Value()) = move.relative;
            if (move.detach) {
                detail::LevelStripAccess::Detach(*scene.Value());
            }
        }

        return Result<void>::Success();
    }

    // level의 행 가운데 참조하는 객체가 dropped Actor 아래인 것을 drop_에 적는다.
    Result<void> PlanRows(ObjectHandle level, const LevelContents& contents) noexcept {
        components_.Clear();
        auto read = WithLevel(level, [&](Level& value) noexcept -> Result<void> {
            for (const LevelExpandedReference& row : value.ExpandedReferences()) {
                if (auto pushed = components_.TryPushBack(row.referrer.Handle()); !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
        if (!read) {
            return read;
        }

        for (const ObjectHandle referrer : components_) {
            ObjectHandle owner;
            auto found = FindDropped(contents, referrer, owner);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            if (auto pushed = drop_.TryPushBack(found.Value() != nullptr); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // from의 남는 행을 to의 끝으로 옮긴다. 둘이 같으면 빠진 자리를 당긴다.
    Result<void> MoveRows(ObjectHandle from, ObjectHandle to) noexcept {
        Array<LevelExpandedReference> rows(drop_.GetAllocator());
        auto taken = WithLevel(from, [&](Level& value) noexcept -> Result<void> {
            Array<LevelExpandedReference>& held = detail::LevelStripAccess::References(value);
            if (auto reserved = rows.TryReserve(held.Size()); !reserved) {
                return reserved;
            }

            for (usize index = 0; index < held.Size(); ++index) {
                if (!drop_[index]) {
                    (void)rows.TryPushBack(Move(held[index]));
                }
            }

            held.Clear();
            return Result<void>::Success();
        });
        if (!taken) {
            return taken;
        }

        return WithLevel(to, [&](Level& value) noexcept -> Result<void> {
            Array<LevelExpandedReference>& held = detail::LevelStripAccess::References(value);
            if (auto reserved = held.TryReserve(held.Size() + rows.Size()); !reserved) {
                return reserved;
            }

            for (LevelExpandedReference& row : rows) {
                (void)held.TryPushBack(Move(row));
            }

            return Result<void>::Success();
        });
    }

    // contents의 남는 Actor를 target의 Actor 목록 끝에 더한다.
    Result<void> AddActors(ObjectHandle target, const LevelContents& contents) noexcept {
        return WithLevel(target, [&](Level& value) noexcept -> Result<void> {
            ObjectRefArray<Actor>& held = detail::LevelStripAccess::Actors(value);
            for (const ObjectHandle actor : contents.actors) {
                if (!actor.IsNull() && contents.dropped.Contains(actor)) {
                    continue;
                }

                if (auto added = registry_.AddReference(access_, target, held, actor); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
    }

    Result<void> ClearActors(ObjectHandle level) noexcept {
        return WithLevel(level, [&](Level& value) noexcept {
            return registry_.ClearReferences(access_, level,
                                             detail::LevelStripAccess::Actors(value));
        });
    }

    Result<ObjectHandle> RootOf(ObjectHandle actor) noexcept {
        auto borrowed = registry_.Resolve<Actor>(access_, actor);
        if (!borrowed) {
            return Result<ObjectHandle>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? Result<ObjectHandle>::Success(detail::LevelStripAccess::Root(*value.Value()))
                     : Result<ObjectHandle>::Failure(value.Error());
    }

    // actor root의 자리가 transform인지다. 다른 Component에 붙은 root는 참이다(자리를 모른다).
    Result<bool> IsPlacedAt(ObjectHandle actor, const Transform& transform) noexcept {
        auto root = RootOf(actor);
        if (!root) {
            return Result<bool>::Failure(root.Error());
        }

        Transform held;
        if (!root.Value().IsNull()) {
            auto borrowed = registry_.Resolve<SceneComponent>(access_, root.Value());
            if (!borrowed) {
                return Result<bool>::Failure(borrowed.Error());
            }

            auto scene = borrowed.Value().Get();
            if (!scene) {
                return Result<bool>::Failure(scene.Error());
            }

            if (!detail::LevelStripAccess::AttachParent(*scene.Value()).IsNull()) {
                return Result<bool>::Success(true);
            }

            held = scene.Value()->RelativeTransform();
        }

        return Result<bool>::Success(SamePlaceVector(held.translation, transform.translation) &&
                                     SamePlaceVector(held.scale, transform.scale) &&
                                     held.rotation.Equals(transform.rotation, PlaceTolerance));
    }

private:
    Result<void> ReadComponents(ObjectHandle actor) noexcept {
        components_.Clear();
        auto borrowed = registry_.Resolve<Actor>(access_, actor);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? components_.TryAppend(value.Value()->Components())
                     : Result<void>::Failure(value.Error());
    }

    // object가 든 dropped Actor(owner)의 값이다. 아니거나 죽은 객체면 null이다.
    Result<const uint32*> FindDropped(const LevelContents& level, ObjectHandle object,
                                      ObjectHandle& owner) noexcept {
        for (ObjectHandle current = object; !current.IsNull();) {
            if (const uint32* found = level.dropped.Find(current)) {
                owner = current;
                return Result<const uint32*>::Success(found);
            }

            auto outer = registry_.GetOuter(access_, current);
            if (!outer) {
                const bool dead = outer.Error() == ErrorCode::StaleHandle ||
                                  outer.Error() == ErrorCode::Destroyed;
                return dead ? Result<const uint32*>::Success(nullptr)
                            : Result<const uint32*>::Failure(outer.Error());
            }

            current = outer.Value();
        }

        return Result<const uint32*>::Success(nullptr);
    }

    template <class Plan>
    Result<void> PlanComponent(const LevelContents& level, ObjectHandle component,
                               Plan&& plan) noexcept {
        auto borrowed = registry_.Resolve<SceneComponent>(access_, component);
        if (!borrowed) {
            // Scene Component가 아니면 자리가 없다.
            return borrowed.Error() == ErrorCode::TypeMismatch
                       ? Result<void>::Success()
                       : Result<void>::Failure(borrowed.Error());
        }

        auto scene = borrowed.Value().Get();
        if (!scene) {
            return Result<void>::Failure(scene.Error());
        }

        const ObjectHandle parent = detail::LevelStripAccess::AttachParent(*scene.Value());
        ObjectHandle owner;
        auto dropped = FindDropped(level, parent, owner);
        return dropped ? plan(component, *scene.Value(), parent, owner, dropped.Value())
                       : Result<void>::Failure(dropped.Error());
    }

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    Array<ComponentMove> moves_;
    // 지금 보는 Actor의 Component이거나, 행마다의 참조하는 객체다.
    Array<ObjectHandle> components_;
    // 행마다 빼는지다.
    Array<bool> drop_;
};

// 붙은 곳을 떼어도 레벨 좌표의 자리가 그대로이게 하는 성분이다: absolute 성분은 이미 레벨 값이다.
LevelTransformParts RelativeParts(const SceneComponent& scene) noexcept {
    return LevelTransformParts{!detail::LevelStripAccess::AbsoluteLocation(scene),
                               !detail::LevelStripAccess::AbsoluteRotation(scene),
                               !detail::LevelStripAccess::AbsoluteScale(scene)};
}

} // namespace level_embed

Result<void> RemoveEmbeddedLevelActors(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle level,
                                       Span<const EmbeddedLevelActor> actors) noexcept {
    using namespace level_embed;
    ObjectAccessScope scope(access);
    Allocator& allocator = registry.ObjectAllocator();
    LevelEditor editor(allocator, registry, access);
    LevelContents contents(allocator);
    if (auto read = editor.Read(level, contents); !read) {
        return read;
    }

    HashMap<ObjectHandle, uint32> listed(allocator);
    for (usize index = 0; index < contents.actors.Size(); ++index) {
        if (auto inserted = listed.Insert(contents.actors[index], static_cast<uint32>(index));
            !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    for (usize index = 0; index < actors.Size(); ++index) {
        const EmbeddedLevelActor& placed = actors[index];
        if (placed.actor.IsNull() || placed.actor == contents.script ||
            !listed.Contains(placed.actor) || !IsAcceptableLevelTransform(placed.transform)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto inserted = contents.dropped.Insert(placed.actor, static_cast<uint32>(index));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto matches = editor.IsPlacedAt(placed.actor, placed.transform);
        if (!matches) {
            return Result<void>::Failure(matches.Error());
        }

        if (!matches.Value()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    auto planned = editor.PlanMoves(
        contents,
        [&](ObjectHandle component, const SceneComponent& scene, ObjectHandle parent,
            ObjectHandle owner, const uint32* dropped) noexcept -> Result<void> {
            if (dropped == nullptr) {
                return Result<void>::Success();
            }

            auto root = editor.RootOf(owner);
            if (!root) {
                return Result<void>::Failure(root.Error());
            }

            if (!(root.Value() == parent) || !scene.AttachSocketName().IsEmpty()) {
                Log::Error(LogLevelEmbed,
                           "A component is attached to a socket or to an inner component of a "
                           "level instance that is embedded in its level; attach it to the root "
                           "of the level instance, or make the level instance Standalone");
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            const Transform moved = ApplyLevelTransformTo(actors[*dropped].transform,
                                                          detail::LevelStripAccess::Relative(scene),
                                                          RelativeParts(scene));
            return editor.AddMove(ComponentMove{component, moved, true});
        });
    if (!planned) {
        return planned;
    }

    if (auto rows = editor.PlanRows(level, contents); !rows) {
        return rows;
    }

    // 목록을 비우는 동안에도 임시 Registry는 수집하지 않으므로 Actor가 산다.
    if (auto cleared = editor.ClearActors(level); !cleared) {
        return cleared;
    }

    if (auto added = editor.AddActors(level, contents); !added) {
        return added;
    }

    if (auto moved = editor.ApplyMoves(); !moved) {
        return moved;
    }

    return editor.MoveRows(level, level);
}

Result<void> MergeEmbeddedLevel(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle target, ObjectHandle source,
                                const Transform& levelTransform,
                                Array<ObjectHandle>& left) noexcept {
    using namespace level_embed;
    if (target == source || !IsAcceptableLevelTransform(levelTransform)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectAccessScope scope(access);
    Allocator& allocator = registry.ObjectAllocator();
    LevelEditor editor(allocator, registry, access);
    LevelContents outer(allocator);
    LevelContents inner(allocator);
    if (auto read = editor.Read(target, outer); !read) {
        return read;
    }

    if (auto read = editor.Read(source, inner); !read) {
        return read;
    }

    const usize kept = left.Size();
    for (const ObjectHandle actor : inner.actors) {
        if (actor.IsNull()) {
            continue;
        }

        auto type = registry.AcquireType(access, actor);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!(actor == inner.script) && !type.Value().IsA(ObjectTypeIdOf<WorldSettings>())) {
            continue;
        }

        if (auto inserted = inner.dropped.Insert(actor, 0); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (auto pushed = left.TryPushBack(actor); !pushed) {
            return pushed;
        }
    }

    auto undo = [&](Result<void> failed) noexcept {
        (void)left.TryRemoveAt(kept, left.Size() - kept);
        return failed;
    };
    auto planned = editor.PlanMoves(
        inner,
        [&](ObjectHandle component, const SceneComponent& scene, ObjectHandle parent,
            ObjectHandle owner, const uint32* dropped) noexcept -> Result<void> {
            (void)owner;
            if (dropped != nullptr) {
                Log::Error(LogLevelEmbed,
                           "A component is attached to the world settings or the level script of a "
                           "level that is embedded in another level; those actors are not "
                           "embedded, so detach the component or make the level instance "
                           "Standalone");
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            const LevelTransformParts parts = LevelTransformPartsFor(
                !parent.IsNull(), detail::LevelStripAccess::AbsoluteLocation(scene),
                detail::LevelStripAccess::AbsoluteRotation(scene),
                detail::LevelStripAccess::AbsoluteScale(scene));
            if (!parts.Any()) {
                return Result<void>::Success();
            }

            const Transform moved = ApplyLevelTransformTo(
                levelTransform, detail::LevelStripAccess::Relative(scene), parts);
            return editor.AddMove(ComponentMove{component, moved, false});
        });
    if (!planned) {
        return undo(Move(planned));
    }

    if (auto rows = editor.PlanRows(source, inner); !rows) {
        return undo(Move(rows));
    }

    // 강한 간선이 끊기지 않게 target에 먼저 넣는다.
    if (auto added = editor.AddActors(target, inner); !added) {
        return added;
    }

    if (auto cleared = editor.ClearActors(source); !cleared) {
        return cleared;
    }

    if (auto moved = editor.ApplyMoves(); !moved) {
        return moved;
    }

    Array<InstancedStruct<>> placements(allocator);
    auto taken = editor.WithLevel(source, [&](Level& level) noexcept -> Result<void> {
        placements = Move(detail::LevelStripAccess::Placements(level));
        return Result<void>::Success();
    });
    if (!taken) {
        return taken;
    }

    auto put = editor.WithLevel(target, [&](Level& level) noexcept -> Result<void> {
        Array<InstancedStruct<>>& held = detail::LevelStripAccess::Placements(level);
        if (auto reserved = held.TryReserve(held.Size() + placements.Size()); !reserved) {
            return reserved;
        }

        for (InstancedStruct<>& element : placements) {
            (void)held.TryPushBack(Move(element));
        }

        return Result<void>::Success();
    });
    if (!put) {
        return put;
    }

    return editor.MoveRows(source, target);
}

} // namespace rocks
