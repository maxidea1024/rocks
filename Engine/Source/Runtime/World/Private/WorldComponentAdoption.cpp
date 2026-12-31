#include "WorldInternal.h"

#include <Core/Text/NameComponent.h>
#include <Core/Text/String.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 바깥에서 만들어 공개한 Component를 있는 Actor에 넣는다(Docs/Design/RocksStrata/
// 62-ComponentDuplicate.ko.md 62.3절). 넣은 뒤의 등록은 AddComponentDeferred와 같은 길이다.
namespace rocks {

Result<void> World::MakeComponentName(ObjectHandle actor, TypeId type, Span<const String> used,
                                      String& out) noexcept {
    out.Clear();
    if (FindActorRecord(actor) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    ObjectAccessScope scope(Access());
    char name[MaxNameComponentBytes];
    auto length = ComposeComponentName(actor, type, Span<char>(name, MaxNameComponentBytes), used);
    return length ? out.TryAssign(StringView(name, length.Value()))
                  : Result<void>::Failure(length.Error());
}

Result<void> World::AdoptComponents(ObjectHandle actor, Span<RootRef<Object>> components) noexcept {
    // 이미 World에 든 것을 받았으면 그것은 놓기만 한다(DiscardUnadopted).
    auto discard = [&](ErrorCode error) noexcept {
        DiscardUnadopted(components);
        return Result<void>::Failure(error);
    };

    if (!CanMutate()) {
        return discard(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                     : ErrorCode::ShuttingDown);
    }

    if (Kind() != WorldKind::Editor) {
        return discard(ErrorCode::Unsupported);
    }

    if (auto allowed = CheckEditorButtonChange("Adding components"); !allowed) {
        return discard(allowed.Error());
    }

    if (hookDepth_ != 0) {
        return discard(ErrorCode::Busy);
    }

    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return discard(ErrorCode::StaleHandle);
    }

    if (record->state == ActorState::PendingDestroy) {
        return discard(ErrorCode::Destroyed);
    }

    if (components.IsEmpty()) {
        return discard(ErrorCode::InvalidArgument);
    }

    ObjectAccessScope scope(Access());
    for (usize index = 0; index < components.Size(); ++index) {
        const ObjectHandle component = components[index].Handle();
        for (usize before = 0; before < index; ++before) {
            if (components[before].Handle() == component) {
                // 같은 것을 두 번 없애지 않는다.
                components[index].Reset();
                return discard(ErrorCode::InvalidArgument);
            }
        }

        if (auto checked = CheckAdoptedComponent(actor, component); !checked) {
            return discard(checked.Error());
        }
    }

    const usize added = components.Size();
    if (!destroyComponents_.TryEnsureCapacity(componentCount_ + added) ||
        !pendingComponentStart_.TryEnsureCapacity(componentCount_ + added) ||
        !record->components.TryEnsureCapacity(record->components.Size() + added) ||
        !ReserveDeferredChanges(added)) {
        return discard(ErrorCode::OutOfMemory);
    }

    usize recorded = 0;
    usize owned = 0;
    auto rollback = [&](ErrorCode error) noexcept {
        auto removed = With<Actor>(actor, [&](Actor& owner) noexcept -> Result<void> {
            for (; owned > 0; --owned) {
                if (auto erased = objects_.RemoveReferenceAt(Access(), actor, owner.components_,
                                                             owner.components_.Size() - 1);
                    !erased) {
                    return erased;
                }
            }

            return Result<void>::Success();
        });
        if (!removed) {
            platform::Fatal("World could not undo adopted components");
        }

        for (; recorded > 0; --recorded) {
            ForgetRecordedComponent(actor, components[recorded - 1].Handle());
        }

        return discard(error);
    };

    for (const RootRef<Object>& root : components) {
        const ObjectHandle component = root.Handle();
        (void)With<Component>(component,
                              [](Component& value) noexcept { value.externalDecoded_ = true; });
        // SceneComponent가 아니면 비울 것이 없다.
        (void)With<SceneComponent>(component, [](SceneComponent& value) noexcept {
            value.attachParent_ = WeakObjectRef<SceneComponent>();
            value.attachSocket_.Clear();
        });
        if (auto inserted = RecordComponent(actor, component); !inserted) {
            return rollback(inserted.Error());
        }

        ++recorded;
    }

    // 함께 넣는 것끼리 서로를 필요로 할 수 있어 모두 넣은 뒤 본다.
    for (const RootRef<Object>& root : components) {
        if (auto allowed = CheckComponentRules(actor, root.Handle()); !allowed) {
            return rollback(allowed.Error());
        }
    }

    auto linked = With<Actor>(actor, [&](Actor& owner) noexcept -> Result<void> {
        for (const RootRef<Object>& root : components) {
            if (auto pushed =
                    objects_.AddReference(Access(), actor, owner.components_, root.Handle());
                !pushed) {
                return pushed;
            }

            ++owned;
        }

        return Result<void>::Success();
    });
    if (!linked) {
        return rollback(linked.Error());
    }

    // Actor의 강한 간선이 소유를 넘겨받았다.
    for (RootRef<Object>& root : components) {
        (void)With<SceneComponent>(root.Handle(),
                                   [](SceneComponent& value) noexcept { value.MarkDirty(); });
        root.Reset();
    }

    return Result<void>::Success();
}

Result<void> World::CheckAdoptedComponent(ObjectHandle actor, ObjectHandle component) noexcept {
    if (component.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TypeId type{};
    auto unowned = With<Component>(component, [&type](Component& value) noexcept {
        type = value.GetType().Id();
        return value.world_ == nullptr;
    });
    if (!unowned) {
        return Result<void>::Failure(unowned.Error());
    }

    auto outer = objects_.GetOuter(Access(), component);
    if (!outer) {
        return Result<void>::Failure(outer.Error());
    }

    if (!unowned.Value() || outer.Value() != actor) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return CheckLevelScriptComponentType(actor, type);
}

Result<void> World::PrepareComponentCluster(ConstructionContext& transaction, ObjectHandle actor,
                                            Span<const ObjectHandle> components) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!record->clustered) {
        return Result<void>::Success();
    }

    for (const ObjectHandle component : components) {
        if (component.IsNull()) {
            continue;
        }

        if (auto joined = transaction.JoinCluster(component, record->level); !joined) {
            return joined;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
