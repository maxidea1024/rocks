#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "DuplicateInstances.h"

#include "ActorLabelSet.h"

#include <EditorBackend/EditorBackendLog.h>

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabPlacement.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

StringView InstanceRefusalText(PlacedPrefabRefusal refusal) noexcept {
    switch (refusal) {
    case PlacedPrefabRefusal::Attachment:
        return "it is attached to an object outside the instance";
    case PlacedPrefabRefusal::OutsideReference:
        return "it references an object outside the instance";
    case PlacedPrefabRefusal::NotSaveable:
        return "it holds a change that a prefab placement cannot store";
    default:
        return "its state cannot be stored";
    }
}

} // namespace

DuplicateInstances::DuplicateInstances(Allocator& allocator, World& world) noexcept
    : allocator_(allocator), world_(world), copies_(allocator), targets_(allocator),
      objects_(allocator), pairs_(allocator), made_(allocator) {
}

Result<bool>
DuplicateInstances::IsAttachedOutside(const PlacedPrefabServices& services,
                                      const PrefabInstanceRecord& record) const noexcept {
    for (const ObjectHandle actor : record.actors) {
        if (!world_.HasActor(actor) || world_.IsPendingDestroy(actor)) {
            continue;
        }

        auto root =
            world_.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root) {
            return Result<bool>::Failure(root.Error());
        }

        if (root.Value().IsNull()) {
            continue;
        }

        auto parent = world_.With<SceneComponent>(
            root.Value(), [](SceneComponent& value) noexcept { return value.Parent(); });
        if (!parent) {
            return Result<bool>::Failure(parent.Error());
        }

        if (!parent.Value().IsNull() &&
            !(services.prefabs->InstanceOf(world_.GetOwningActor(parent.Value())) ==
              services.prefabs->InstanceOf(actor))) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> DuplicateInstances::CaptureOne(PrefabPlacementSync& sync,
                                            const PlacedPrefabServices& services,
                                            const PlacedPrefabTarget& source,
                                            PlacedPrefabRefusal& refusal) noexcept {
    const PrefabInstanceId id = services.prefabs->FindInstanceByGuid(source.key);
    const PrefabInstanceRecord* record = services.prefabs->FindInstance(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    auto attached = IsAttachedOutside(services, *record);
    if (!attached) {
        return Result<void>::Failure(attached.Error());
    }

    if (attached.Value()) {
        refusal = PlacedPrefabRefusal::Attachment;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto fresh = TryNewGuid();
    if (!fresh) {
        return Result<void>::Failure(fresh.Error());
    }

    auto made = UniquePtr<PrefabPlacementCopy>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    PrefabPlacementCopy& copy = *made.Value();
    Array<PrefabOverrideIssue> issues(allocator_);
    AssetDiagnostic diagnostic;
    if (auto captured =
            CapturePrefabPlacementCopy(sync, id, fresh.Value(), copy, &issues, &diagnostic);
        !captured) {
        if (diagnostic.code != AssetDiagnosticCode::PrefabExternalReference) {
            return captured;
        }

        refusal = PlacedPrefabRefusal::OutsideReference;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (const PrefabOverrideIssue& issue : issues) {
        // 저장은 이 값을 버리고 알린다. 복제는 원본과 다른 사본을 조용히 만들지 않는다.
        if (issue.code == AssetDiagnosticCode::PrefabOverridePathInvalid) {
            refusal = PlacedPrefabRefusal::NotSaveable;
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    auto owner = world_.GetLevelInstanceGuid(copy.level);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    Array<ObjectHandle> nodes(allocator_);
    if (auto listed = AppendInstanceNodes(world_, *services.prefabs, source, nodes); !listed) {
        return listed;
    }

    const auto index = static_cast<uint32>(copies_.Size());
    const PlacedPrefabTarget target{PrefabInstanceKey(owner.Value(), fresh.Value()), copy.level,
                                    fresh.Value()};
    if (auto pushed = copies_.TryPushBack(Move(made.Value())); !pushed) {
        return pushed;
    }

    if (auto pushed = targets_.TryPushBack(target); !pushed) {
        return pushed;
    }

    for (const ObjectHandle node : nodes) {
        if (auto added = objects_.FindOrAdd(node, index); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> DuplicateInstances::Capture(PrefabPlacementSync& sync,
                                         const PlacedPrefabServices& services,
                                         Span<const PlacedPrefabTarget> sources,
                                         PlacedPrefabFailure* failure, StringView action) noexcept {
    for (usize index = 0; index < sources.Size(); ++index) {
        PlacedPrefabRefusal refusal = PlacedPrefabRefusal::None;
        auto captured = CaptureOne(sync, services, sources[index], refusal);
        if (captured) {
            continue;
        }

        if (failure != nullptr) {
            *failure = PlacedPrefabFailure{index, refusal};
        }

        if (refusal != PlacedPrefabRefusal::None) {
            Log::Warning(LogEditorBackend,
                         "Prefab instance {Instance} cannot be {Action}: {Reason}",
                         sources[index].instanceGuid, action, InstanceRefusalText(refusal));
        }

        return captured;
    }

    return Result<void>::Success();
}

Result<usize> DuplicateInstances::FindReferenceTo(const DuplicateEntityIds& ids) const noexcept {
    Array<EntityRemap> table(allocator_);
    Array<Guid> held(allocator_);
    for (usize index = 0; index < copies_.Size(); ++index) {
        held.Clear();
        if (auto made = ids.MakeTable(copies_[index]->level, table); !made) {
            return Result<usize>::Failure(made.Error());
        }

        if (auto listed = CollectPrefabCopyEntities(allocator_, *copies_[index], held); !listed) {
            return Result<usize>::Failure(listed.Error());
        }

        for (const Guid& id : held) {
            if (FindEntityRemap(table.View(), id) != nullptr) {
                return Result<usize>::Success(index);
            }
        }
    }

    return Result<usize>::Success(IndexNone);
}

Result<void> DuplicateInstances::MakeLabel(usize index, ActorLabelSet& labels) noexcept {
    String& label = copies_[index]->placement.label;
    if (label.IsEmpty()) {
        return Result<void>::Success();
    }

    String made(allocator_);
    if (auto named = labels.MakeUnique(label.View(), made); !named) {
        return named;
    }

    label = Move(made);
    return Result<void>::Success();
}

Result<void> DuplicateInstances::AddEntityIds(DuplicateEntityIds& ids) const noexcept {
    for (const auto& copy : copies_) {
        auto owner = world_.GetLevelInstanceGuid(copy->level);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        for (const PrefabCopyEntity& entity : copy->entities) {
            if (auto added = ids.Add(copy->level, owner.Value(), entity.ids.from, entity.ids.to,
                                     world_.GetEntityId(entity.actor));
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> DuplicateInstances::RemapEntities(const DuplicateEntityIds& ids) noexcept {
    Array<EntityRemap> table(allocator_);
    ObjectHandle level{};
    for (const auto& copy : copies_) {
        // 이어진 인스턴스는 대개 같은 Level이라 표를 다시 만들지 않는다.
        if (level.IsNull() || !(level == copy->level)) {
            if (auto made = ids.MakeTable(copy->level, table); !made) {
                return made;
            }

            level = copy->level;
        }

        if (auto remapped = RemapPrefabCopyEntities(allocator_, *copy, table.View()); !remapped) {
            return remapped;
        }
    }

    return Result<void>::Success();
}

Result<void> DuplicateInstances::Spawn(const PlacedPrefabServices& services,
                                       const Vec3d& offset) noexcept {
    for (const auto& copy : copies_) {
        Transform at = copy->transform;
        at.translation = at.translation + offset;
        auto made = SpawnPrefabPlacementCopy(*services.placements, *copy, at);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto paired = AppendPrefabCopyPairs(*services.prefabs, made.Value(), *copy, pairs_);
            !paired) {
            return paired;
        }
    }

    // 표의 순회 차례에 기대지 않게 한다.
    algo::Sort(pairs_.View(),
               [](const ObjectReplacement& left, const ObjectReplacement& right) noexcept {
                   return ObjectHandleLess(left.from, right.from);
               });
    if (!made_.Reserve(pairs_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ObjectReplacement& pair : pairs_) {
        if (auto added = made_.FindOrAdd(pair.from, pair.to); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

usize DuplicateInstances::IndexOf(ObjectHandle object) const noexcept {
    const uint32* index = objects_.Find(object);
    return index != nullptr ? *index : IndexNone;
}

bool DuplicateInstances::HasCopy(ObjectHandle object) const noexcept {
    const uint32* index = objects_.Find(object);
    return index != nullptr && copies_[*index]->numbers.Contains(object);
}

ObjectHandle DuplicateInstances::FindCopy(ObjectHandle object) const noexcept {
    const ObjectHandle* made = made_.Find(object);
    return made != nullptr ? *made : ObjectHandle{};
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
