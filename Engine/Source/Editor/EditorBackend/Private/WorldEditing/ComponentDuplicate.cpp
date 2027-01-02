#include <Base/Compiler.h>

#include "PlacedPrefabStructure.h"

#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/WorldEditing/ComponentDuplicate.h>

#include "ComponentDuplicator.h"
#include "DuplicateGraph.h"
#include "ReservedRecord.h"
#include "StructuralEntry.h"

#include <EditorBackend/WorldEditing/ComponentTypes.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <EditorBackend/WorldEditing/WorldSettingsActorCheck.h>

#include <Core/Containers/Array.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 같은 타입 하나를 더 두면 규칙에 걸리는지다(World::CheckComponentRules와 같은 판정).
bool RefusesTwin(const TypeLease& type, const ComponentTypeRules& rules) noexcept {
    if (rules.unique) {
        return true;
    }

    for (const TypeId& forbidden : rules.excluded) {
        if (type.IsA(forbidden)) {
            return true;
        }
    }

    return false;
}

// 한 Actor의 서로 다른, 복제할 수 있는 컴포넌트들인지 보고 그 Actor를 돌려준다.
Result<ObjectHandle> CheckDuplicateSources(World& world,
                                           Span<const ObjectHandle> sources) noexcept {
    using Out = Result<ObjectHandle>;
    ObjectHandle actor{};
    for (usize index = 0; index < sources.Size(); ++index) {
        auto refusal = CheckComponentDuplicate(world, sources[index]);
        if (!refusal) {
            return Out::Failure(refusal.Error());
        }

        if (refusal.Value() != ComponentDuplicateRefusal::None) {
            return Out::Failure(ErrorCode::Unsupported);
        }

        const ObjectHandle owner = world.GetOwningActor(sources[index]);
        if (index != 0 && owner != actor) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        actor = owner;
        for (usize before = 0; before < index; ++before) {
            if (sources[before] == sources[index]) {
                return Out::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Out::Success(actor);
}

} // namespace

Result<ComponentDuplicateRefusal> CheckComponentDuplicate(World& world,
                                                          ObjectHandle component) noexcept {
    using Out = Result<ComponentDuplicateRefusal>;
    auto state = world.GetComponentState(component);
    if (!state) {
        return Out::Failure(state.Error());
    }

    const ObjectHandle owner = world.GetOwningActor(component);
    if (state.Value() == ComponentState::PendingDestroy || owner.IsNull() ||
        world.IsPendingDestroy(owner)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto settings = IsWorldSettingsActor(world, owner);
    if (!settings) {
        return Out::Failure(settings.Error());
    }

    if (settings.Value()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (IsPlacedPrefabObject(world, owner)) {
        // 레벨은 인스턴스에 더한 것의 이벤트 바인딩을 저장하지 못한다.
        auto bound =
            detail::HasSavedEventBindings(world.Objects().ObjectAllocator(), world, component);
        if (!bound) {
            return Out::Failure(bound.Error());
        }

        if (bound.Value() || detail::PlacedEditIssue(world, owner) != CommandIssue::None) {
            return Out::Success(ComponentDuplicateRefusal::PrefabInstance);
        }
    }

    auto lease = world.Objects().AcquireType(world.Access(), component);
    if (!lease) {
        return Out::Failure(lease.Error());
    }

    if (!IsAddableComponentType(lease.Value())) {
        return Out::Success(ComponentDuplicateRefusal::TypeRefuses);
    }

    auto alone = world.With<Component>(component, [&lease](Component& value) noexcept {
        return RefusesTwin(lease.Value(), value.TypeRules());
    });
    if (!alone) {
        return Out::Failure(alone.Error());
    }

    if (alone.Value()) {
        return Out::Success(ComponentDuplicateRefusal::OnlyOne);
    }

    auto unsaveable = IsUnsaveableObject(world.Objects(), world.Access(), component, lease.Value());
    // 저장하지 않는 Actor의 것이면 그래프가 형제를 가리키는 참조를 비운다.
    auto unsaved = detail::IsUnsavedActor(world, owner);
    if (!unsaveable || !unsaved) {
        return Out::Failure(unsaveable ? unsaved.Error() : unsaveable.Error());
    }

    return Out::Success(unsaveable.Value() || unsaved.Value() ? ComponentDuplicateRefusal::Transient
                                                              : ComponentDuplicateRefusal::None);
}

Result<void> DuplicateComponentsRecorded(TransactionHistory& history, World& world,
                                         Span<const ObjectHandle> sources,
                                         Span<ObjectHandle> copies) noexcept {
    for (ObjectHandle& copy : copies) {
        copy = ObjectHandle{};
    }

    if (sources.IsEmpty() || sources.Size() != copies.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto entered = detail::EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    auto actor = CheckDuplicateSources(world, sources);
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    detail::ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return reserved;
        }
    }

    Allocator& allocator = history.GetAllocator();
    detail::ComponentDuplicator duplicator(allocator, world);
    Result<void> done = duplicator.Plan(actor.Value(), sources);
    if (done) {
        done = duplicator.Create();
    }

    if (done) {
        done = duplicator.Place();
    }

    if (done) {
        done = duplicator.Finish();
    }

    Array<ObjectHandle> attached(allocator);
    if (done) {
        done = duplicator.CollectAttached(attached);
    }

    if (done) {
        done = duplicator.NoteCopies(history);
    }

    if (done) {
        // 기록하지 못하면 이 함수가 사본을 모두 지운다.
        done = detail::RecordAddedComponents(history, world, reservation, entered.Value(),
                                             duplicator.Copies(), attached.View());
    } else {
        for (const ObjectHandle copy : duplicator.Copies()) {
            detail::DeleteUnrecordedComponent(history, world, copy);
        }
    }

    if (done) {
        duplicator.WriteCopies(copies);
    }

    // 등록 hook이 부탁한 비우기를 기록을 마친 뒤 한다(DuplicateActorsRecorded와 같다).
    history.ResetIfRequested();
    return done;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
