#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MakePrefabSelection.h"

#include "DeleteRecorded.h"

#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/LevelScriptActorCheck.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <EditorBackend/WorldEditing/WorldSettingsActorCheck.h>

#include <Core/Containers/HashSet.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

class SelectionCollector {
public:
    SelectionCollector(World& world, MakePrefabSelection& out, MakePrefabFailure& failure) noexcept
        : world_(world), out_(out), failure_(failure), allocator_(out.actors.GetAllocator()),
          seen_(allocator_), nodes_(allocator_), children_(allocator_), parts_(allocator_) {
    }

    SelectionCollector(const SelectionCollector&) = delete;
    SelectionCollector& operator=(const SelectionCollector&) = delete;

    Result<void> Run(Span<const ObjectHandle> selected) noexcept;

private:
    Result<void> Refuse(MakePrefabRefusal refusal, ObjectHandle object) noexcept {
        failure_.refusal = refusal;
        failure_.object = object;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // actor를 본문이나 중첩에 둘 수 있는 종류인지 본다.
    Result<void> CheckKind(ObjectHandle actor) noexcept;
    Result<void> CheckLevel(ObjectHandle actor) noexcept;
    // 보통 Actor에 붙은 Actor를 out_.actors 끝에 더한다.
    Result<void> AddAttached(ObjectHandle actor) noexcept;
    // 자식 Actor에 다른 Actor가 붙어 있으면 거부한다. 자식은 저장하지 않아 그 부착을 담을 수 없다.
    Result<void> CheckChildActors(ObjectHandle actor) noexcept;
    // 인스턴스가 밖에 붙었거나 밖의 Actor가 인스턴스에 붙었으면 거부한다.
    Result<void> CheckInstance(const PlacedPrefabTarget& target) noexcept;

    bool IsChildActor(ObjectHandle actor) const noexcept {
        return !world_.ParentComponentOf(actor).IsNull();
    }

    World& world_;
    MakePrefabSelection& out_;
    MakePrefabFailure& failure_;
    Allocator& allocator_;
    HashSet<ObjectHandle> seen_;
    Array<ObjectHandle> nodes_;
    Array<ObjectHandle> children_;
    Array<ObjectHandle> parts_;
};

Result<void> SelectionCollector::CheckKind(ObjectHandle actor) noexcept {
    auto settings = IsWorldSettingsActor(world_, actor);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    auto script = IsLevelScriptActor(world_, actor);
    if (!script) {
        return Result<void>::Failure(script.Error());
    }

    if (settings.Value() || script.Value() || IsChildActor(actor)) {
        return Refuse(MakePrefabRefusal::Unsaveable, actor);
    }

    auto refusal = CheckActorDuplicate(world_, actor);
    if (!refusal) {
        return Result<void>::Failure(refusal.Error());
    }

    switch (refusal.Value()) {
    case ActorDuplicateRefusal::None:
        break;
    case ActorDuplicateRefusal::ClassRefuses:
        return Refuse(MakePrefabRefusal::PartOfAnother, actor);
    case ActorDuplicateRefusal::PrefabInstance:
        failure_.placed = PlacedPrefabRefusal::NotSaveable;
        return Refuse(MakePrefabRefusal::Instance, actor);
    case ActorDuplicateRefusal::Transient:
        return Refuse(MakePrefabRefusal::Unsaveable, actor);
    }

    if (IsPlacedPrefabObject(world_, actor)) {
        return Result<void>::Success();
    }

    // 일부를 거느린 Actor(지형)는 데이터가 여러 Actor에 나뉘어 있다.
    parts_.Clear();
    auto listed = world_.With<Actor>(
        actor, [this](Actor& value) noexcept { return value.AppendDuplicateParts(parts_); });
    if (!listed) {
        return listed;
    }

    return parts_.IsEmpty() ? Result<void>::Success()
                            : Refuse(MakePrefabRefusal::NativeData, actor);
}

Result<void> SelectionCollector::CheckLevel(ObjectHandle actor) noexcept {
    auto level = world_.With<Actor>(actor, [](Actor& value) noexcept { return value.GetLevel(); });
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    if (out_.level.IsNull()) {
        out_.level = level.Value();
    }

    return out_.level == level.Value() ? Result<void>::Success()
                                       : Refuse(MakePrefabRefusal::SeveralLevels, actor);
}

Result<void> SelectionCollector::CheckChildActors(ObjectHandle actor) noexcept {
    Array<ObjectHandle> childActors(allocator_);
    if (auto listed = world_.CollectChildActors(actor, true, childActors); !listed) {
        return listed;
    }

    for (const ObjectHandle childActor : childActors) {
        nodes_.Clear();
        if (auto listed = world_.CollectSubtree(childActor, nodes_); !listed) {
            return listed;
        }

        for (const ObjectHandle node : nodes_) {
            auto parent = ReadHierarchy(world_, node, children_);
            if (!parent) {
                if (parent.Error() == ErrorCode::TypeMismatch) {
                    continue;
                }

                return Result<void>::Failure(parent.Error());
            }

            for (const ObjectHandle child : children_) {
                const ObjectHandle guest = world_.GetOwningActor(child);
                if (!IsChildActor(guest)) {
                    return Refuse(MakePrefabRefusal::NestedAttachment, guest);
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SelectionCollector::AddAttached(ObjectHandle actor) noexcept {
    if (auto checked = CheckChildActors(actor); !checked) {
        return checked;
    }

    nodes_.Clear();
    if (auto listed = world_.CollectSubtree(actor, nodes_); !listed) {
        return listed;
    }

    for (const ObjectHandle node : nodes_) {
        auto parent = ReadHierarchy(world_, node, children_);
        if (!parent) {
            if (parent.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(parent.Error());
        }

        if (!parent.Value().IsNull() && IsPlacedPrefabObject(world_, parent.Value())) {
            return Refuse(MakePrefabRefusal::NestedAttachment, actor);
        }

        for (const ObjectHandle child : children_) {
            const ObjectHandle attached = world_.GetOwningActor(child);
            if (attached == actor || IsChildActor(attached) || seen_.Contains(attached)) {
                continue;
            }

            if (IsPlacedPrefabObject(world_, attached)) {
                return Refuse(MakePrefabRefusal::NestedAttachment, attached);
            }

            if (auto added = seen_.Add(attached); !added) {
                return Result<void>::Failure(added.Error());
            }

            if (auto pushed = out_.actors.TryPushBack(attached); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SelectionCollector::CheckInstance(const PlacedPrefabTarget& target) noexcept {
    const PlacedPrefabServices services = FindPlacedPrefabServices(world_);
    nodes_.Clear();
    if (auto listed = AppendInstanceNodes(world_, *services.prefabs, target, nodes_); !listed) {
        return listed;
    }

    HashSet<ObjectHandle> inside(allocator_);
    for (const ObjectHandle node : nodes_) {
        if (auto added = inside.Add(node); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (const ObjectHandle node : nodes_) {
        auto parent = ReadHierarchy(world_, node, children_);
        if (!parent) {
            if (parent.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(parent.Error());
        }

        if (!parent.Value().IsNull() && !inside.Contains(parent.Value())) {
            return Refuse(MakePrefabRefusal::NestedAttachment, world_.GetOwningActor(node));
        }

        for (const ObjectHandle child : children_) {
            const ObjectHandle attached = world_.GetOwningActor(child);
            if (!inside.Contains(child) && !IsChildActor(attached)) {
                return Refuse(MakePrefabRefusal::NestedAttachment, attached);
            }
        }
    }

    // CheckChildActors가 nodes_를 다시 쓰므로 Actor만 따로 둔다.
    Array<ObjectHandle> owners(allocator_);
    for (const ObjectHandle node : nodes_) {
        if (world_.GetOwningActor(node) == node) {
            if (auto pushed = owners.TryPushBack(node); !pushed) {
                return pushed;
            }
        }
    }

    for (const ObjectHandle owner : owners) {
        if (auto checked = CheckChildActors(owner); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

Result<void> SelectionCollector::Run(Span<const ObjectHandle> selected) noexcept {
    if (selected.IsEmpty()) {
        failure_.refusal = MakePrefabRefusal::Empty;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<ObjectHandle> picked(allocator_);
    for (const ObjectHandle actor : selected) {
        if (seen_.Contains(actor)) {
            continue;
        }

        if (auto added = seen_.Add(actor); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto checked = CheckKind(actor); !checked) {
            return checked;
        }

        if (auto checked = CheckLevel(actor); !checked) {
            return checked;
        }

        if (auto pushed = picked.TryPushBack(actor); !pushed) {
            return pushed;
        }
    }

    if (auto split = SplitPlacedActors(world_, picked.View(), "made into a prefab", out_.actors,
                                       out_.instances);
        !split) {
        return split;
    }

    // 도는 동안 뒤에 붙은 Actor가 늘어난다.
    const usize chosen = out_.actors.Size();
    for (usize index = 0; index < out_.actors.Size(); ++index) {
        const ObjectHandle actor = out_.actors[index];
        if (index >= chosen) {
            if (auto checked = CheckKind(actor); !checked) {
                return checked;
            }

            if (auto checked = CheckLevel(actor); !checked) {
                return checked;
            }
        }

        if (auto added = AddAttached(actor); !added) {
            return added;
        }
    }

    for (const PlacedPrefabTarget& target : out_.instances) {
        if (auto checked = CheckInstance(target); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CollectMakePrefabSelection(World& world, Span<const ObjectHandle> selected,
                                        MakePrefabSelection& out,
                                        MakePrefabFailure& failure) noexcept {
    out.actors.Clear();
    out.instances.Clear();
    out.level = ObjectHandle{};
    failure = MakePrefabFailure{};
    SelectionCollector collector(world, out, failure);
    return collector.Run(selected);
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
