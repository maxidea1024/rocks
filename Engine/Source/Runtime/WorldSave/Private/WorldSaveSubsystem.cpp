#include <WorldSave/WorldSaveSubsystem.h>

#include "SavedFields.h"
#include "SavedWorld.h"
#include "WorldSaveLog.h"

#include <Object/ConstructionContext.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <string.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::WorldSaveSubsystem)

namespace rocks {

namespace {

using namespace world_save;

// 저장 필드가 있는 객체 하나의 기준이다. handle 대신 이름 경로로 다시 찾는다(스크립트를 다시 읽으면
// 객체가 새로 만들어진다).
struct TrackedObject {
    explicit TrackedObject(Allocator& allocator) noexcept : path(allocator), baseline(allocator) {
    }

    String path;
    TypeId type;
    Array<SavedFieldHash> baseline;
};

// 저장 필드가 있는 레벨 Actor 하나다.
struct TrackedActor {
    explicit TrackedActor(Allocator& allocator) noexcept : objects(allocator) {
    }

    ObjectHandle level;
    Array<TrackedObject> objects;
    // 레벨이 준 루트 위치다. 부모가 있거나 움직일 수 없는 루트는 재지 않는다.
    bool hasRoot = false;
    Transform root;
    // 되돌린 위치다. 레벨이 준 위치를 모르므로 늘 다시 담는다.
    bool rootRestored = false;
    // 붙거나 떨어진 루트의 경고를 이미 남겼다.
    bool rootWarned = false;
};

bool SameTransform(const Transform& a, const Transform& b) noexcept {
    return a.translation == b.translation && a.scale == b.scale && a.rotation.x == b.rotation.x &&
           a.rotation.y == b.rotation.y && a.rotation.z == b.rotation.z &&
           a.rotation.w == b.rotation.w;
}

// 부모 없는 Movable 루트의 World 위치다. 그런 루트가 아니면 거짓이다.
bool MeasureRoot(World& world, ObjectHandle actor, Transform& out) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return false;
    }

    const bool anchored = world.GetComponentAnchor(root.Value()).IsOk();
    bool measured = false;
    (void)world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
        if (!scene.Parent().IsNull() || scene.Mobility() != ComponentMobility::Movable) {
            return;
        }

        // 앵커가 없으면 상대 값이 곧 World 값이다. 행렬을 거치지 않아 값이 그대로 남는다.
        auto placed = anchored ? scene.TryWorldTransform()
                               : Result<Transform>::Success(scene.RelativeTransform());
        if (placed) {
            out = placed.Value();
            measured = true;
        }
    });
    return measured;
}

// actor와 그 Component의 handle이다(Actor가 먼저).
Result<void> ListObjects(World& world, ObjectHandle actor, Array<ObjectHandle>& out) noexcept {
    if (auto pushed = out.TryPushBack(actor); !pushed) {
        return pushed;
    }

    return world.With<Actor>(actor, [&](Actor& value) noexcept -> Result<void> {
        for (const ObjectHandle component : value.Components()) {
            if (component.IsNull()) {
                continue;
            }

            if (auto pushed = out.TryPushBack(component); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    });
}

} // namespace

struct WorldSaveSubsystem::State {
    explicit State(Allocator& allocator) noexcept
        : allocator(allocator), saved(allocator), live(allocator), levels(allocator) {
    }

    // 저장 필드가 있는 객체를 기준과 함께 적는다. saved는 되돌린 필드를 가린다(없으면 null).
    Result<void> TrackObject(World& world, ObjectHandle actor, ObjectHandle object,
                             const Guid& entity, const SavedActor* restored,
                             TrackedActor& out) noexcept {
        ObjectRegistry& objects = world.Objects();
        auto type = objects.AcquireType(world.Access(), object);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!HasSavedFields(type.Value())) {
            return Result<void>::Success();
        }

        TrackedObject tracked(allocator);
        tracked.type = type.Value().Schema().id;
        if (object != actor) {
            if (auto path = objects.GetObjectPath(world.Access(), object, tracked.path); !path) {
                return path;
            }

            // 이름 없는 Component는 다시 찾을 수 없다.
            if (tracked.path.IsEmpty()) {
                return Result<void>::Success();
            }
        }

        auto record = EncodeSavedFields(allocator, objects, world.Access(), object,
                                        SavedObjectName{entity, tracked.path.View()});
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        if (auto hashed = HashSavedFields(allocator, record.Value().View(), tracked.baseline);
            !hashed) {
            return hashed;
        }

        const SavedObject* applied =
            restored != nullptr ? restored->Find(tracked.path.View(), tracked.type) : nullptr;
        if (applied != nullptr) {
            Array<SavedFieldHash> fields(allocator);
            if (auto hashed = HashSavedFields(allocator, applied->record.View(), fields); !hashed) {
                return hashed;
            }

            for (SavedFieldHash& field : tracked.baseline) {
                for (const SavedFieldHash& before : fields) {
                    field.restored = field.restored || field.field == before.field;
                }
            }
        }

        return out.objects.TryPushBack(Move(tracked));
    }

    Result<void> Track(World& world, ObjectHandle actor, const Guid& entity,
                       SavedActorArrival& arrival) noexcept {
        Array<ObjectHandle> handles(allocator);
        if (auto listed = ListObjects(world, actor, handles); !listed) {
            return listed;
        }

        const SavedActor* restored = saved.actors.Find(entity);
        TrackedActor tracked(allocator);
        ErrorCode failure = ErrorCode::None;
        for (const ObjectHandle object : handles) {
            // 객체 하나를 담지 못해도 나머지는 담는다.
            if (auto added = TrackObject(world, actor, object, entity, restored, tracked); !added) {
                failure = added.Error();
            }
        }

        if (!tracked.objects.IsEmpty()) {
            auto level =
                world.With<Actor>(actor, [](Actor& value) noexcept { return value.GetLevel(); });
            if (!level) {
                return Result<void>::Failure(level.Error());
            }

            tracked.level = level.Value();
            tracked.hasRoot = MeasureRoot(world, actor, tracked.root);
            if (restored != nullptr && restored->hasRoot) {
                if (tracked.hasRoot) {
                    arrival.placeRoot = true;
                    arrival.rootWorld = restored->rootWorld;
                    tracked.rootRestored = true;
                } else {
                    Log::Warning(
                        LogWorldSave,
                        "Actor {Entity} has a saved position, but its root is now attached "
                        "or not movable. The level's position is kept",
                        entity);
                }
            }

            auto entities = levels.FindOrAddWith(tracked.level, [this]() noexcept {
                return Result<Array<Guid>>::Success(Array<Guid>(allocator));
            });
            if (!entities) {
                return Result<void>::Failure(entities.Error());
            }

            if (auto pushed = entities.Value().value->TryPushBack(entity); !pushed) {
                return pushed;
            }

            if (auto inserted = live.InsertOrAssign(entity, Move(tracked)); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        return failure == ErrorCode::None ? Result<void>::Success()
                                          : Result<void>::Failure(failure);
    }

    // 지금 값을 담는다. 담지 못한 객체는 앞서 담은 값을 그대로 둔다.
    Result<void> CaptureActor(World& world, const Guid& entity, TrackedActor& actor) noexcept {
        const ObjectHandle handle = world.FindActorByEntityId(entity);
        if (handle.IsNull()) {
            return Result<void>::Success();
        }

        SavedActor* before = saved.actors.Find(entity);
        SavedActor next(allocator);
        for (const TrackedObject& object : actor.objects) {
            auto captured = CaptureObject(world, handle, entity, object, next);
            if (!captured) {
                return Result<void>::Failure(captured.Error());
            }

            if (!captured.Value() && before != nullptr) {
                if (auto kept = KeepObject(*before, object.path.View(), object.type, next); !kept) {
                    return kept;
                }
            }
        }

        // 지금 레벨에 없는 객체의 기록이다. 콘텐츠를 잠시 뺀 빌드에서 잃지 않게 그대로 둔다.
        if (before != nullptr) {
            for (const SavedObject& object : before->objects) {
                bool known = false;
                for (const TrackedObject& tracked : actor.objects) {
                    known = known || object.Matches(tracked.path.View(), tracked.type);
                }

                if (known) {
                    continue;
                }

                if (auto kept = KeepObject(*before, object.path.View(), object.type, next); !kept) {
                    return kept;
                }
            }
        }

        CaptureRoot(world, handle, entity, actor, next);
        if (next.IsEmpty()) {
            saved.actors.Erase(entity);
            return Result<void>::Success();
        }

        if (before != nullptr) {
            *before = Move(next);
            return Result<void>::Success();
        }

        auto inserted = saved.actors.InsertOrAssign(entity, Move(next));
        return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
    }

    // 객체 하나의 달라진 값을 out에 넣는다. 읽지 못했으면 거짓이고 실패는 할당뿐이다.
    Result<bool> CaptureObject(World& world, ObjectHandle actor, const Guid& entity,
                               const TrackedObject& tracked, SavedActor& out) noexcept {
        using Out = Result<bool>;
        ObjectRegistry& objects = world.Objects();
        ObjectHandle object = actor;
        if (!tracked.path.IsEmpty()) {
            auto found = objects.FindObject(world.Access(), actor, tracked.path.View());
            if (!found) {
                // 게임이 지운 Component다. 지운 사실은 담지 않는다.
                return found.Error() == ErrorCode::OutOfMemory ? Out::Failure(found.Error())
                                                               : Out::Success(false);
            }

            object = found.Value();
        }

        auto record = EncodeSavedFields(allocator, objects, world.Access(), object,
                                        SavedObjectName{entity, tracked.path.View()});
        if (!record) {
            if (record.Error() == ErrorCode::OutOfMemory) {
                return Out::Failure(record.Error());
            }

            Log::Error(LogWorldSave,
                       "The values of {Object} in actor {Entity} could not be saved: {Error}",
                       tracked.path.View(), entity, ErrorCodeName(record.Error()));
            return Out::Success(false);
        }

        auto changed = KeepChangedFields(allocator, record.Value().View(), tracked.baseline.View());
        if (!changed) {
            return Out::Failure(changed.Error());
        }

        if (changed.Value().IsEmpty()) {
            return Out::Success(true);
        }

        SavedObject entry(allocator);
        entry.type = tracked.type;
        entry.record = Move(changed.Value());
        if (auto named = entry.path.TryAssign(tracked.path.View()); !named) {
            return Out::Failure(named.Error());
        }

        if (auto pushed = out.objects.TryPushBack(Move(entry)); !pushed) {
            return Out::Failure(pushed.Error());
        }

        return Out::Success(true);
    }

    Result<void> KeepObject(const SavedActor& from, StringView path, TypeId type,
                            SavedActor& out) noexcept {
        const SavedObject* object = from.Find(path, type);
        if (object == nullptr) {
            return Result<void>::Success();
        }

        SavedObject copy(allocator);
        copy.type = object->type;
        if (auto named = copy.path.TryAssign(object->path.View()); !named) {
            return named;
        }

        if (auto copied = copy.record.TryAppend(object->record.View()); !copied) {
            return copied;
        }

        return out.objects.TryPushBack(Move(copy));
    }

    void CaptureRoot(World& world, ObjectHandle handle, const Guid& entity, TrackedActor& actor,
                     SavedActor& out) noexcept {
        Transform now;
        const bool measured = MeasureRoot(world, handle, now);
        if (measured != actor.hasRoot) {
            // 부모가 다르면 위치의 뜻이 달라진다. 부착은 담지 않으므로 위치도 담지 않는다.
            if (!actor.rootWarned) {
                actor.rootWarned = true;
                Log::Warning(LogWorldSave,
                             "The root of actor {Entity} was attached, detached or removed during "
                             "play. That is not saved, so its position is not saved either",
                             entity);
            }

            return;
        }

        if (measured && (actor.rootRestored || !SameTransform(now, actor.root))) {
            out.hasRoot = true;
            out.rootWorld = now;
        }
    }

    void CaptureLevel(World& world, ObjectHandle level) noexcept {
        Array<Guid>* entities = levels.Find(level);
        if (entities == nullptr) {
            return;
        }

        const Array<Guid> leaving = Move(*entities);
        levels.Erase(level);
        for (const Guid& entity : leaving) {
            TrackedActor* actor = live.Find(entity);
            if (actor == nullptr || actor->level != level) {
                continue;
            }

            if (auto captured = CaptureActor(world, entity, *actor); !captured) {
                Log::Error(LogWorldSave,
                           "The state of actor {Entity} could not be kept while its level leaves "
                           "the world: {Error}",
                           entity, ErrorCodeName(captured.Error()));
            }

            live.Erase(entity);
        }
    }

    Allocator& allocator;
    SavedWorld saved;
    // 지금 World에 있는 저장 필드가 있는 레벨 Actor다.
    HashMap<Guid, TrackedActor> live;
    // 레벨마다 live에 넣은 Actor다. 먼저 파괴된 Actor도 남아 있을 수 있다.
    HashMap<ObjectHandle, Array<Guid>> levels;
};

WorldSaveSubsystem::WorldSaveSubsystem(Allocator& allocator) noexcept : allocator_(allocator) {
}

WorldSaveSubsystem::~WorldSaveSubsystem() = default;

WorldSubsystemType WorldSaveSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<WorldSaveSubsystem>();
    type.name = "WorldSave";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<WorldSaveSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &WorldSubsystemGameOnly;
    return type;
}

Result<void> WorldSaveSubsystem::Initialize(World& world) noexcept {
    auto state = UniquePtr<State>::TryMake(allocator_, allocator_);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    state_ = Move(state.Value());
    if (auto listening = world.AddLevelListener(&OnLevelChange, this); !listening) {
        return listening;
    }

    if (auto set = world.SetSaveSource(this); !set) {
        (void)world.RemoveLevelListener(&OnLevelChange, this);
        return set;
    }

    return Result<void>::Success();
}

void WorldSaveSubsystem::Deinitialize(World& world) noexcept {
    if (world.GetSaveSource() == this) {
        (void)world.SetSaveSource(nullptr);
    }

    (void)world.RemoveLevelListener(&OnLevelChange, this);
    state_.Reset();
}

bool WorldSaveSubsystem::IsActorRemoved(const Guid& entity) const noexcept {
    return state_ && state_->saved.removed.Contains(entity);
}

usize WorldSaveSubsystem::SavedActorCount() const noexcept {
    return state_ ? state_->saved.actors.Count() : 0;
}

bool WorldSaveSubsystem::HasSavedValues() const noexcept {
    return SavedActorCount() != 0;
}

Result<void> WorldSaveSubsystem::ApplySavedValues(ConstructionContext& transaction,
                                                  Span<const StagedSavedActor> actors) noexcept {
    if (!state_) {
        return Result<void>::Success();
    }

    for (const StagedSavedActor& staged : actors) {
        SavedActor* saved = state_->saved.actors.Find(staged.entity);
        if (saved == nullptr || state_->saved.removed.Contains(staged.entity)) {
            continue;
        }

        for (usize index = 0; index < saved->objects.Size();) {
            const SavedObject& object = saved->objects[index];
            ObjectHandle target = staged.actor;
            if (!object.path.IsEmpty()) {
                auto found = transaction.FindObject(staged.actor, object.path.View());
                if (!found) {
                    if (found.Error() == ErrorCode::OutOfMemory) {
                        return Result<void>::Failure(found.Error());
                    }

                    // 레벨에서 빠진 Component다. 기록은 남긴다.
                    ++index;
                    continue;
                }

                target = found.Value();
            }

            auto type = transaction.AcquireType(target);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            if (type.Value().Schema().id != object.type) {
                Log::Warning(LogWorldSave,
                             "{Object} in actor {Entity} was saved with the class {Saved} but is "
                             "now {Current}. Its saved values are not used",
                             object.path.View(), staged.entity, object.type,
                             type.Value().Schema().id);
                ++index;
                continue;
            }

            auto applied =
                ApplySavedFields(state_->allocator, transaction, target, object.record.View(),
                                 SavedObjectName{staged.entity, object.path.View()});
            if (!applied) {
                return Result<void>::Failure(applied.Error());
            }

            // 쓸 수 없는 값은 버린다. 남겨 두면 도착할 때 되돌린 값으로 잘못 본다.
            if (applied.Value()) {
                ++index;
            } else {
                (void)saved->objects.TryRemoveAt(index);
            }
        }
    }

    return Result<void>::Success();
}

SavedActorArrival WorldSaveSubsystem::OnActorArriving(World& world, ObjectHandle actor,
                                                      const Guid& entity) noexcept {
    SavedActorArrival arrival;
    if (!state_) {
        return arrival;
    }

    if (state_->saved.removed.Contains(entity)) {
        arrival.removed = true;
        return arrival;
    }

    if (auto tracked = state_->Track(world, actor, entity, arrival); !tracked) {
        Log::Error(LogWorldSave,
                   "Some values of actor {Entity} will not be saved with the world: {Error}",
                   entity, ErrorCodeName(tracked.Error()));
    }

    return arrival;
}

void WorldSaveSubsystem::OnActorDestroyed(World&, ObjectHandle, const Guid& entity) noexcept {
    if (!state_) {
        return;
    }

    state_->live.Erase(entity);
    state_->saved.actors.Erase(entity);
    if (auto added = state_->saved.removed.Add(entity); !added) {
        Log::Error(LogWorldSave,
                   "The destruction of actor {Entity} could not be kept, so it comes back with its "
                   "level: {Error}",
                   entity, ErrorCodeName(added.Error()));
    }
}

void WorldSaveSubsystem::OnLevelChange(void* owner, World& world, ObjectHandle level,
                                       LevelChange change) noexcept {
    auto& self = *static_cast<WorldSaveSubsystem*>(owner);
    if (change == LevelChange::Removing && self.state_) {
        self.state_->CaptureLevel(world, level);
    }
}

} // namespace rocks
