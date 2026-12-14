#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Platform/Fatal.h>

// Actor 재생성 도우미다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.38절 EI6c3 — hot reload R3,
// UE FActorReplacementHelper·ReplaceActorHelper·ApplyAttachments 대응).
namespace rocks {

namespace {

// 부모 자식 목록 안 child의 자리다(없으면 목록 길이 — RestoreAttachment가 끝으로 둔다).
usize RegenerationChildPosition(Span<const ObjectHandle> children, ObjectHandle child) noexcept {
    for (usize position = 0; position < children.Size(); ++position) {
        if (children[position] == child) {
            return position;
        }
    }

    return children.Size();
}

} // namespace

Result<void> World::CaptureActorRegeneration(ObjectHandle actor,
                                             ActorRegenerationRecord& record) noexcept {
    record.Clear();
    const ActorRecord* entry = FindActorRecord(actor);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (entry->state == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (entry->state == ActorState::Constructed) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto fail = [&record](ErrorCode error) noexcept {
        record.Clear();
        return Result<void>::Failure(error);
    };

    ObjectAccessScope scope(Access());
    auto type = objects_.AcquireType(Access(), actor);
    if (!type) {
        return fail(type.Error());
    }

    record.actor = actor;
    record.type = type.Value().Id();
    record.level = entry->level;
    auto read = With<Actor>(actor, [&record](Actor& value) noexcept {
        record.entityGuid = value.GetEntityGuid();
        record.owner = value.Owner();
        record.instigator = value.Instigator();
        record.enabled = value.IsEnabled();
        record.root = value.RootComponent();
    });
    if (!read) {
        return fail(read.Error());
    }

    if (!record.root.IsNull()) {
        auto rooted = With<SceneComponent>(record.root, [&record](SceneComponent& scene) noexcept {
            record.rootRelative = scene.RelativeTransform();
            record.parent = scene.Parent();
            return record.parentSocket.TryAssign(scene.AttachSocketName());
        });
        if (!rooted) {
            return fail(rooted.Error());
        }

        if (!record.parent.IsNull()) {
            const ObjectHandle root = record.root;
            auto placed =
                With<SceneComponent>(record.parent, [root](SceneComponent& scene) noexcept {
                    return RegenerationChildPosition(scene.Children(), root);
                });
            if (!placed) {
                return fail(placed.Error());
            }

            record.parentIndex = placed.Value();
        }
    }

    // 이 Actor의 component에 붙은 다른 Actor의 component다. 자식 목록을 먼저 옮겨 두고(빌린 부모를
    // 쥔 채 자식을 빌리지 않는다) 소유 Actor를 읽는다.
    Array<ObjectHandle> children(allocator_);
    const usize componentCount = entry->components.Size();
    for (usize index = 0; index < componentCount; ++index) {
        const ActorRecord* current = FindActorRecord(actor);
        const ObjectHandle component = current->components[index];
        children.Clear();
        auto listed = With<SceneComponent>(component, [&children](SceneComponent& scene) noexcept {
            for (const ObjectHandle child : scene.Children()) {
                if (auto pushed = children.TryPushBack(child); !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
        if (!listed) {
            // SceneComponent가 아닌 component는 자식이 없다.
            if (listed.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return fail(listed.Error());
        }

        for (usize position = 0; position < children.Size(); ++position) {
            const ObjectHandle child = children[position];
            auto owner =
                With<Component>(child, [](Component& value) noexcept { return value.GetOwner(); });
            if (!owner) {
                return fail(owner.Error());
            }

            if (owner.Value() == actor) {
                continue;
            }

            auto added = record.children.TryEmplaceBack(record.children.GetAllocator());
            if (!added) {
                return fail(added.Error());
            }

            ActorChildAttachment& attachment = *added.Value();
            attachment.child = child;
            attachment.parent = component;
            attachment.index = position;
            auto copied =
                With<SceneComponent>(child, [&attachment](SceneComponent& scene) noexcept {
                    attachment.relative = scene.RelativeTransform();
                    return attachment.socket.TryAssign(scene.AttachSocketName());
                });
            if (!copied) {
                return fail(copied.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<void> World::EndActorsForRegeneration(Span<const ObjectHandle> actors) noexcept {
    // 스크립트 프레임 끝 단계(그 단계의 hook 깊이 — 안의 hook은 더 깊다)는 Tick 안이어도 된다
    // (프레임의 파괴 정리 뒤 hook 밖 — hot reload 적용 자리, ScriptRuntime 28장 32.40절).
    const bool frameEnd = frameEndHookDepth_ != NoFrameEndStage && hookDepth_ == frameEndHookDepth_;
    if (!frameEnd && (inTick_ || hookDepth_ != 0)) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 먼저 모두 검사한다(하나라도 틀리면 아무것도 바꾸지 않는다).
    for (const ObjectHandle actor : actors) {
        const ActorRecord* entry = FindActorRecord(actor);
        if (entry == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (entry->state == ActorState::PendingDestroy) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }
    }

    // 정리 hook의 활성 전환은 끝에 적용한다(프레임 끝 정리 round와 같다 — 7.4절 ERD104).
    HookScope hooks(*this);
    ChangeWindow window(*this);
    Array<ObjectHandle> children(allocator_);
    for (const ObjectHandle actor : actors) {
        // 목록의 중복이나 앞 Actor의 hook이 이미 끝낸 Actor는 건너뛴다(hook의 파괴 요청은 대기일 뿐
        // 끝내지 않으므로 중복만 해당한다).
        if (FindActorRecord(actor) == nullptr) {
            continue;
        }

        // 다른 Actor의 component가 붙은 자식은 월드 transform을 지키며 뗀다(UE
        // FActorReplacementHelper — DetachFromComponent KeepWorld). 정리의 DetachForDestroy는 상대
        // 값을 월드 값으로 두므로 그 전에 뗀다.
        const usize componentCount = FindActorRecord(actor)->components.Size();
        for (usize index = 0; index < componentCount; ++index) {
            const ActorRecord* current = FindActorRecord(actor);
            if (current == nullptr || index >= current->components.Size()) {
                break;
            }

            const ObjectHandle component = current->components[index];
            children.Clear();
            auto listed =
                With<SceneComponent>(component, [&children](SceneComponent& scene) noexcept {
                    for (const ObjectHandle child : scene.Children()) {
                        if (auto pushed = children.TryPushBack(child); !pushed) {
                            return pushed;
                        }
                    }

                    return Result<void>::Success();
                });
            if (!listed) {
                if (listed.Error() != ErrorCode::TypeMismatch) {
                    LogContextScope context("World", Name());
                    Log::Warning(LogWorld,
                                 "Regeneration could not list the children of component #{Slot}; "
                                 "attached components of other Actors keep their relative "
                                 "transform as world transform ({Error})",
                                 component.slot, ErrorCodeName(listed.Error()));
                }

                continue;
            }

            for (const ObjectHandle child : children) {
                auto owner = With<Component>(
                    child, [](Component& value) noexcept { return value.GetOwner(); });
                if (!owner || owner.Value() == actor) {
                    continue;
                }

                auto detached = With<SceneComponent>(child, [](SceneComponent& scene) noexcept {
                    return scene.Detach(AttachmentRule::KeepWorld);
                });
                if (!detached) {
                    LogContextScope context("World", Name());
                    Log::Warning(LogWorld,
                                 "Regeneration could not detach component #{Child} from #{Parent} "
                                 "keeping its world transform; it keeps its relative transform "
                                 "as world transform ({Error})",
                                 child.slot, component.slot, ErrorCodeName(detached.Error()));
                }
            }
        }

        if (auto requested = DestroyActorFor(actor, EndPlayReason::Destroyed); !requested) {
            // 용량은 Spawn에서 확보했으므로 실패하지 않는다.
            platform::Fatal("World could not request a regeneration destroy");
        }

        DestroyActorNow(actor);
        const usize queued = destroyActors_.Find(actor);
        if (queued != Array<ObjectHandle>::NotFound) {
            if (auto removed = destroyActors_.TryRemoveAt(queued); !removed) {
                platform::Fatal("World could not drop a regeneration destroy request");
            }
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle>
World::SpawnActorForRegeneration(TypeId type, const ActorRegenerationRecord& record) noexcept {
    // transform은 RestoreActorRegeneration이 root에 그대로 되쓴다(Spawn transform은 클래스 root
    // 상대 값과 곱하고 부모가 있으면 월드 값으로 바꿔 계산하므로 쓰지 않는다).
    SpawnParams params;
    params.level = record.level;
    params.entityGuid = record.entityGuid;
    return SpawnActorDeferred(type, params);
}

Result<void> World::RestoreActorRegeneration(ObjectHandle actor,
                                             const ActorRegenerationRecord& record,
                                             ActorRegenerationRemap remap, void* user) noexcept {
    const ActorRecord* entry = FindActorRecord(actor);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (entry->state != ActorState::Constructed || remap == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto map = [remap, user](ObjectHandle old) noexcept {
        return old.IsNull() ? old : remap(user, old);
    };

    const ObjectHandle owner = map(record.owner);
    const ObjectHandle instigator = map(record.instigator);
    auto actorRestored = With<Actor>(actor, [&](Actor& value) noexcept -> Result<ObjectHandle> {
        if (!owner.IsNull()) {
            if (auto set = value.SetOwner(owner); !set) {
                return Result<ObjectHandle>::Failure(set.Error());
            }
        }

        if (!instigator.IsNull()) {
            if (auto set = value.SetInstigator(instigator); !set) {
                return Result<ObjectHandle>::Failure(set.Error());
            }
        }

        if (!record.enabled) {
            if (auto set = value.SetEnabled(false); !set) {
                return Result<ObjectHandle>::Failure(set.Error());
            }
        }

        return Result<ObjectHandle>::Success(value.RootComponent());
    });
    if (!actorRestored) {
        return Result<void>::Failure(actorRestored.Error());
    }

    // 새 root를 옛 root 자리(옮긴 부모·socket·상대 transform·자리)에 둔다. 부모가 없으면 상대 값이
    // 월드 값이다.
    const ObjectHandle root = actorRestored.Value();
    if (!root.IsNull() && !record.root.IsNull()) {
        const ObjectHandle parent = map(record.parent);
        auto placed = With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
            return scene.RestoreAttachment(parent, record.parentSocket.View(), record.rootRelative,
                                           record.parentIndex);
        });
        if (!placed) {
            return placed;
        }
    }

    for (const ActorChildAttachment& attachment : record.children) {
        // 같이 재생성되는 자식은 그 Actor의 기록이 다시 붙인다.
        if (map(attachment.child) != attachment.child) {
            continue;
        }

        ObjectHandle parent = map(attachment.parent);
        if (parent == attachment.parent) {
            // 옛 부모 component가 새 revision에 없다 — 새 root에 붙인다(UE ApplyAttachments).
            parent = root;
        }

        if (parent.IsNull()) {
            LogContextScope context("World", Name());
            Log::Warning(LogWorld,
                         "Regenerated Actor #{Actor} has no root component; component #{Child} "
                         "that was attached to #{Parent} stays detached",
                         actor.slot, attachment.child.slot, attachment.parent.slot);
            continue;
        }

        auto attached = With<SceneComponent>(attachment.child, [&](SceneComponent& scene) noexcept {
            return scene.RestoreAttachment(parent, attachment.socket.View(), attachment.relative,
                                           attachment.index);
        });
        if (!attached) {
            return attached;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
