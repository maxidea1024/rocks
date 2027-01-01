#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/ComponentDuplicate.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <Object/ObjectOrigin.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 기본 이름에서 떼는 타입 이름의 끝이다(UE GenerateValidVariableName).
constexpr StringView ComponentNameSuffix = "Component";
// 기본 도형을 쓰는 필드다(StaticMeshComponent).
constexpr StringView ComponentMeshFieldName = "staticMesh";

CommandResult ComponentRejected(const ComponentEditTarget& target, CommandIssue issue) noexcept {
    CommandResult result;
    result.status = CommandStatus::Rejected;
    result.issue = issue;
    result.revision = target.document != nullptr ? target.document->Revision() : 0;
    return result;
}

CommandResult ComponentFailed(const ComponentEditTarget& target, ErrorCode error) noexcept {
    CommandResult result;
    result.status = CommandStatus::Failed;
    result.error = error;
    result.revision = target.document->Revision();
    return result;
}

CommandHeader ComponentHeader(const ComponentEditTarget& target, uint64 revision,
                              uint64 transactionId = 0) noexcept {
    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = revision;
    header.transactionId = transactionId;
    return header;
}

ObjectHandle ComponentRoot(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

Optional<ComponentMobility> ComponentMobilityOf(World& world, ObjectHandle component) noexcept {
    auto mobility = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.Mobility(); });
    return mobility ? Optional<ComponentMobility>(mobility.Value()) : Optional<ComponentMobility>();
}

// 살아 있는 Actor인지다.
bool IsLiveActor(World& world, ObjectHandle actor) noexcept {
    return !actor.IsNull() && !world.IsPendingDestroy(actor) &&
           world.GetOwningActor(actor) == actor;
}

// 붙일 부모다: 고른 SceneComponent, 아니면 루트(없으면 null).
ObjectHandle AddParent(World& world, const ComponentAddRequest& request) noexcept {
    if (!request.parent.IsNull() && !world.IsPendingDestroy(request.parent) &&
        world.GetOwningActor(request.parent) == request.actor &&
        ComponentMobilityOf(world, request.parent)) {
        return request.parent;
    }

    return ComponentRoot(world, request.actor);
}

// 타입 도구 이름(없으면 이름)에서 끝의 "Component"를 뺀 것이다. 그것뿐인 이름은 그대로다.
StringView ComponentBaseName(const TypeSchema& schema) noexcept {
    const Span<const char> source = schema.toolName.IsEmpty() ? schema.name : schema.toolName;
    const StringView name(source.Data(), source.Size());
    if (name.ByteCount() > ComponentNameSuffix.ByteCount() &&
        name.EndsWith(ComponentNameSuffix, StringComparison::CaseSensitive)) {
        return StringView(name.Data(), name.ByteCount() - ComponentNameSuffix.ByteCount());
    }

    return name;
}

// actor의 컴포넌트 목록이다. 오류: 조회·할당 오류.
Result<void> ListComponents(World& world, ObjectHandle actor, Array<ObjectHandle>& out) noexcept {
    out.Clear();
    auto count = world.GetComponents(actor, {});
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (auto resized = out.TryResize(count.Value()); !resized) {
        return resized;
    }

    if (count = world.GetComponents(actor, out.View()); !count) {
        return Result<void>::Failure(count.Error());
    }

    return Result<void>::Success();
}

// actor의 다른 컴포넌트가 name을 쓰는지다(ignore는 보지 않는다).
Result<bool> IsNameTaken(World& world, Span<const ObjectHandle> components, StringView name,
                         ObjectHandle ignore, String& scratch) noexcept {
    for (const ObjectHandle component : components) {
        if (component == ignore || world.IsPendingDestroy(component)) {
            continue;
        }

        if (auto named = ComponentActions::NameOf(world, component, scratch); !named) {
            return Result<bool>::Failure(named.Error());
        }

        if (EqualsIgnoringAsciiCase(scratch.View(), name)) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// 더한 component를 parent에 붙일 수 있게 이동성을 맞춘다(UE SubobjectDataSubsystem
// AttachSubobject의 1171–1179행): 움직이는 부모면 Movable, Stationary 부모에 Static이면
// Stationary다. 같은 Transaction에서 만든 것이라 따로 기록하지 않는다 — 생성 기록은 undo가
// 컴포넌트를 없애기 직전에 값을 찍는다.
void MatchParentMobility(World& world, ObjectHandle component, ObjectHandle parent) noexcept {
    const Optional<ComponentMobility> above = ComponentMobilityOf(world, parent);
    if (!above || *above == ComponentMobility::Static) {
        return;
    }

    static_cast<void>(
        world.With<SceneComponent>(component, [mobility = *above](SceneComponent& scene) noexcept {
            if (mobility == ComponentMobility::Movable ||
                scene.Mobility() == ComponentMobility::Static) {
                scene.SetMobility(mobility);
            }
        }));
}

// component의 field 필드에 value를 쓴다(열린 범위 안). 필드가 없으면 계약 위반이라 Error 뒤
// Rejected·UnknownField다.
CommandResult WriteComponentField(const ComponentEditTarget& target, const CommandHeader& header,
                                  ObjectHandle component, StringView field,
                                  const FieldValue& value) noexcept {
    PropertyPathBuffer path;
    if (!ParsePropertyPath(target.world->Objects(), target.world->Access(), component, field,
                           path)) {
        Log::Error(LogEditorBackend,
                   "Component #{Slot} has no '{Field}' field; the component edit is cancelled",
                   component.slot, field);
        return ComponentRejected(target, CommandIssue::UnknownField);
    }

    const ObjectHandle targets[] = {component};
    return target.commands->SetProperty(header, targets, path.View(), value);
}

// 선택을 [actor, component]로 바꾼다(component가 null이거나 actor면 Actor만).
CommandResult SelectComponent(const ComponentEditTarget& target, uint64 transactionId,
                              ObjectHandle actor, ObjectHandle component) noexcept {
    const ObjectHandle picked[] = {actor, component};
    const bool only = component.IsNull() || component == actor;
    return target.commands->Select(
        ComponentHeader(target, AnyRevision, transactionId),
        SelectionEdit{.mode = SelectionMode::Replace,
                      .handles = Span<const ObjectHandle>(picked, only ? 1u : 2u)});
}

bool ContainsHandle(Span<const ObjectHandle> handles, ObjectHandle handle) noexcept {
    for (const ObjectHandle other : handles) {
        if (other == handle) {
            return true;
        }
    }

    return false;
}

// deleted를 지운 뒤 고를 것이다(UE DeleteComponents — 마지막으로 정해진 것). 지워질 것은 고르지
// 않고, 모두 지워지면 루트다(루트가 없으면 null).
ObjectHandle NextAfterDelete(World& world, ObjectHandle actor, Span<const ObjectHandle> components,
                             Span<const ObjectHandle> deleted) noexcept {
    const ObjectHandle first = deleted[0];
    ObjectHandle next = ComponentRoot(world, actor);
    if (ComponentMobilityOf(world, first)) {
        // 지워지지 않는 가장 가까운 조상과, 그 자식 가운데 바로 앞 형제다.
        ObjectHandle below = first;
        ObjectHandle parent = first;
        do {
            below = parent;
            auto above = world.With<SceneComponent>(
                below, [](SceneComponent& scene) noexcept { return scene.Parent(); });
            parent = above ? above.Value() : ObjectHandle{};
        } while (!parent.IsNull() && ContainsHandle(deleted, parent));

        if (parent.IsNull() || world.GetOwningActor(parent) != actor) {
            return next;
        }

        next = parent;
        (void)world.With<SceneComponent>(parent, [&](SceneComponent& scene) noexcept {
            for (const ObjectHandle sibling : scene.Children()) {
                if (sibling == below) {
                    break;
                }

                if (!ContainsHandle(deleted, sibling) && !world.IsPendingDestroy(sibling) &&
                    ContainsHandle(components, sibling)) {
                    next = sibling;
                }
            }
        });
        return next;
    }

    // SceneComponent가 아니면 바로 앞의 같은 종류다.
    for (const ObjectHandle component : components) {
        if (component == first) {
            break;
        }

        if (!ContainsHandle(deleted, component) && !world.IsPendingDestroy(component) &&
            !ComponentMobilityOf(world, component)) {
            next = component;
        }
    }

    return next;
}

} // namespace

Result<void> ComponentActions::NameOf(World& world, ObjectHandle component, String& out) noexcept {
    out.Clear();
    Result<void> copied = Result<void>::Success();
    auto read = world.With<Component>(
        component, [&](Component& value) noexcept { copied = out.TryAssign(value.Label()); });
    if (!read) {
        return read;
    }

    auto origin = world.Objects().GetOrigin(world.Access(), component);
    if (!origin) {
        return Result<void>::Failure(origin.Error());
    }

    // 선언 컴포넌트의 객체 이름은 필드 도구 이름이다(label은 쓰지 않는다 — 47.6.1절 2).
    if (origin.Value() == ObjectOrigin::ClassSubobject) {
        return world.Objects().GetName(world.Access(), component, out);
    }

    if (!copied || !out.IsEmpty()) {
        return copied;
    }

    auto lease = world.Objects().AcquireType(world.Access(), component);
    return lease ? out.TryAssign(ComponentBaseName(lease.Value().Schema()))
                 : Result<void>::Failure(lease.Error());
}

Result<void> ComponentActions::MakeUniqueName(World& world, ObjectHandle actor, StringView base,
                                              ObjectHandle ignore, String& out) noexcept {
    out.Clear();
    if (base.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<ObjectHandle> components(out.GetAllocator());
    if (auto listed = ListComponents(world, actor, components); !listed) {
        return listed;
    }

    // 이름이 n개면 base와 1..n 가운데 빈 것이 있다.
    String scratch(out.GetAllocator());
    String candidate(out.GetAllocator());
    auto made = candidate.TryAssign(base);
    for (usize number = 1; made; ++number) {
        if (candidate.ByteCount() > Component::MaxLabelBytes) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto taken = IsNameTaken(world, components.View(), candidate.View(), ignore, scratch);
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            out = Move(candidate);
            return Result<void>::Success();
        }

        auto numbered = TryFormat(out.GetAllocator(), "{}{}", base, number);
        if (!numbered) {
            return Result<void>::Failure(numbered.Error());
        }

        candidate = Move(numbered.Value());
    }

    return made;
}

Result<ComponentLabelIssue> ComponentActions::ValidateLabel(Allocator& allocator, World& world,
                                                            ObjectHandle component,
                                                            StringView text) noexcept {
    const StringView label = text.TrimAscii();
    if (label.IsEmpty()) {
        return Result<ComponentLabelIssue>::Success(ComponentLabelIssue::None);
    }

    if (label.ByteCount() > Component::MaxLabelBytes) {
        return Result<ComponentLabelIssue>::Success(ComponentLabelIssue::TooLong);
    }

    // 이름이 빈 컴포넌트 둘은 같은 기본 이름을 보인다 — 바꾸지 않은 이름은 거부하지 않는다.
    String scratch(allocator);
    if (auto named = NameOf(world, component, scratch); !named) {
        return Result<ComponentLabelIssue>::Failure(named.Error());
    }

    if (scratch.View() == label) {
        return Result<ComponentLabelIssue>::Success(ComponentLabelIssue::None);
    }

    Array<ObjectHandle> components(allocator);
    if (auto listed = ListComponents(world, world.GetOwningActor(component), components); !listed) {
        return Result<ComponentLabelIssue>::Failure(listed.Error());
    }

    auto taken = IsNameTaken(world, components.View(), label, component, scratch);
    if (!taken) {
        return Result<ComponentLabelIssue>::Failure(taken.Error());
    }

    return Result<ComponentLabelIssue>::Success(taken.Value() ? ComponentLabelIssue::Taken
                                                              : ComponentLabelIssue::None);
}

CommandResult ComponentActions::Add(const ComponentEditTarget& target, uint64 revision,
                                    const ComponentAddRequest& request) noexcept {
    if (!target.IsValid()) {
        return ComponentRejected(target, CommandIssue::UnknownDocument);
    }

    // 받을 수 없는 Actor면 범위를 열지 않는다.
    if (!IsLiveActor(*target.world, request.actor)) {
        return ComponentRejected(target, CommandIssue::InvalidTarget);
    }

    const CommandResult begun =
        target.commands->BeginTransaction(ComponentHeader(target, revision), AddTitle);
    if (!begun.IsSuccess()) {
        return begun;
    }

    CommandResult last =
        AddWithin(target, ComponentHeader(target, begun.revision, begun.transactionId), request);
    const ObjectHandle component = last.created;
    if (last.IsSuccess() && target.selects) {
        last = SelectComponent(target, begun.transactionId, request.actor, component);
        last.created = component;
    }

    return FinishCommandScope(*target.commands, target.document->Id(), begun.transactionId, last,
                              "add a component");
}

CommandResult ComponentActions::AddWithin(const ComponentEditTarget& target,
                                          const CommandHeader& header,
                                          const ComponentAddRequest& request) noexcept {
    if (!target.IsValid()) {
        return ComponentRejected(target, CommandIssue::UnknownDocument);
    }

    World& world = *target.world;
    if (!IsLiveActor(world, request.actor)) {
        return ComponentRejected(target, CommandIssue::InvalidTarget);
    }

    const ObjectHandle parent = AddParent(world, request);
    // 이름은 만들기 전에 정한다(새 컴포넌트가 기본 이름을 차지하지 않게).
    FieldValue label(*target.allocator);
    label.kind = ValueKind::Utf8String;
    {
        auto lease = world.Objects().Types().Acquire(request.type);
        if (!lease) {
            return ComponentRejected(target, CommandIssue::InvalidValue);
        }

        const StringView base =
            request.name.IsEmpty() ? ComponentBaseName(lease.Value().Schema()) : request.name;
        if (auto named = MakeUniqueName(world, request.actor, base, {}, label.string); !named) {
            return named.Error() == ErrorCode::InvalidArgument
                       ? ComponentRejected(target, CommandIssue::InvalidValue)
                       : ComponentFailed(target, named.Error());
        }
    }

    CommandHeader step = header;
    CommandResult last = target.structure->AddComponent(step, request.actor, request.type);
    if (!last.IsSuccess()) {
        return last;
    }

    // 부른 쪽이 revision을 보게 했으면 다음 명령은 앞 명령 뒤의 것을 본다.
    const auto advance = [&step](const CommandResult& result) noexcept {
        if (step.expectedRevision != AnyRevision) {
            step.expectedRevision = result.revision;
        }
    };
    advance(last);
    const ObjectHandle component = last.created;
    // SceneComponent만 붙인다. 루트가 없던 Actor면 새 것이 루트라 부모가 없다.
    if (ComponentMobilityOf(world, component) && !parent.IsNull()) {
        MatchParentMobility(world, component, parent);
        last = target.structure->Attach(step, component, parent,
                                        AttachmentRules::KeepRelativeTransform());
        if (!last.IsSuccess()) {
            return last;
        }

        advance(last);
    }

    if (!request.mesh.IsNull()) {
        FieldValue mesh(*target.allocator);
        mesh.kind = ValueKind::SoftObjectReference;
        mesh.guid = request.mesh.value;
        last = WriteComponentField(target, step, component, ComponentMeshFieldName, mesh);
        if (!last.IsSuccess()) {
            return last;
        }

        advance(last);
    }

    last = WriteComponentField(target, step, component, Component::LabelFieldName, label);
    last.created = last.IsSuccess() ? component : ObjectHandle{};
    return last;
}

CommandResult ComponentActions::Rename(const ComponentEditTarget& target, uint64 revision,
                                       ObjectHandle component, StringView text) noexcept {
    if (!target.IsValid()) {
        return ComponentRejected(target, CommandIssue::UnknownDocument);
    }

    World& world = *target.world;
    if (component.IsNull() || world.IsPendingDestroy(component)) {
        return ComponentRejected(target, CommandIssue::StaleTarget);
    }

    auto origin = world.Objects().GetOrigin(world.Access(), component);
    if (!origin) {
        return ComponentRejected(target, CommandIssue::StaleTarget);
    }

    if (origin.Value() == ObjectOrigin::ClassSubobject) {
        return ComponentRejected(target, CommandIssue::InvalidTarget);
    }

    auto issue = ValidateLabel(*target.allocator, world, component, text);
    if (!issue) {
        return ComponentFailed(target, issue.Error());
    }

    if (issue.Value() != ComponentLabelIssue::None) {
        return ComponentRejected(target, CommandIssue::InvalidValue);
    }

    const StringView label = text.TrimAscii();
    auto same = world.With<Component>(
        component, [label](Component& value) noexcept { return value.Label() == label; });
    if (!same) {
        return ComponentRejected(target, CommandIssue::StaleTarget);
    }

    if (same.Value()) {
        CommandResult unchanged;
        unchanged.revision = target.document->Revision();
        return unchanged;
    }

    FieldValue value(*target.allocator);
    value.kind = ValueKind::Utf8String;
    if (auto copied = value.string.TryAssign(label); !copied) {
        return ComponentFailed(target, copied.Error());
    }

    const CommandResult begun =
        target.commands->BeginTransaction(ComponentHeader(target, revision), RenameTitle);
    if (!begun.IsSuccess()) {
        return begun;
    }

    return FinishCommandScope(
        *target.commands, target.document->Id(), begun.transactionId,
        WriteComponentField(target, ComponentHeader(target, begun.revision, begun.transactionId),
                            component, Component::LabelFieldName, value),
        "rename a component");
}

bool ComponentActions::CanDelete(World& world, Span<const ObjectHandle> components) noexcept {
    for (const ObjectHandle component : components) {
        if (IsAddedComponent(world, component)) {
            return true;
        }
    }

    return false;
}

CommandResult ComponentActions::Delete(const ComponentEditTarget& target, uint64 revision,
                                       Span<const ObjectHandle> components) noexcept {
    if (!target.IsValid()) {
        return ComponentRejected(target, CommandIssue::UnknownDocument);
    }

    World& world = *target.world;
    ObjectHandle actor{};
    ObjectHandle kept{};
    Array<ObjectHandle> deleted(*target.allocator);
    for (const ObjectHandle component : components) {
        const ObjectHandle owner =
            component.IsNull() ? ObjectHandle{} : world.GetOwningActor(component);
        if (owner.IsNull() || owner == component || (!actor.IsNull() && owner != actor)) {
            return ComponentRejected(target, CommandIssue::InvalidTarget);
        }

        actor = owner;
        if (!IsAddedComponent(world, component)) {
            // 지울 수 없는 것은 고른 채로 남는다(UE와 같다).
            kept = component;
            continue;
        }

        if (auto pushed = deleted.TryPushBack(component); !pushed) {
            return ComponentFailed(target, pushed.Error());
        }
    }

    if (deleted.IsEmpty()) {
        return ComponentRejected(target, CommandIssue::NoTargets);
    }

    if (kept.IsNull()) {
        Array<ObjectHandle> siblings(*target.allocator);
        if (auto listed = ListComponents(world, actor, siblings); !listed) {
            return ComponentFailed(target, listed.Error());
        }

        kept = NextAfterDelete(world, actor, siblings.View(), deleted.View());
    }

    const CommandResult begun = target.commands->BeginTransaction(
        ComponentHeader(target, revision), deleted.Size() > 1 ? DeleteManyTitle : DeleteTitle);
    if (!begun.IsSuccess()) {
        return begun;
    }

    CommandResult last = target.structure->DestroyObjects(
        ComponentHeader(target, begun.revision, begun.transactionId), deleted.View());
    if (last.IsSuccess() && target.selects) {
        last = SelectComponent(target, begun.transactionId, actor, kept);
    }

    return FinishCommandScope(*target.commands, target.document->Id(), begun.transactionId, last,
                              "delete components");
}

#if ROCKS_WITH_EDITOR_DATA
bool ComponentActions::CanDuplicate(World& world, Span<const ObjectHandle> components) noexcept {
    ObjectHandle actor{};
    for (const ObjectHandle component : components) {
        const ObjectHandle owner =
            component.IsNull() ? ObjectHandle{} : world.GetOwningActor(component);
        // Actor의 주인은 자기다.
        if (owner.IsNull() || owner == component || (!actor.IsNull() && owner != actor)) {
            return false;
        }

        actor = owner;
        auto refusal = CheckComponentDuplicate(world, component);
        if (!refusal || refusal.Value() != ComponentDuplicateRefusal::None) {
            return false;
        }
    }

    return !components.IsEmpty();
}

CommandResult ComponentActions::Duplicate(const ComponentEditTarget& target, uint64 revision,
                                          Span<const ObjectHandle> components,
                                          Array<ObjectHandle>& copies) noexcept {
    copies.Clear();
    if (!target.IsValid()) {
        return ComponentRejected(target, CommandIssue::UnknownDocument);
    }

    return target.structure->DuplicateComponents(ComponentHeader(target, revision), components,
                                                 target.selects, copies);
}
#endif

CommandResult ComponentActions::Drop(const ComponentEditTarget& target, uint64 revision,
                                     Span<const ObjectHandle> dragged, ObjectHandle onto) noexcept {
    if (!target.IsValid()) {
        return ComponentRejected(target, CommandIssue::UnknownDocument);
    }

    World& world = *target.world;
    const ComponentAttachVerdict verdict = CheckAttachComponents(world, dragged, onto);
    if (verdict.action == ComponentAttachAction::PlacedPrefab) {
        target.document->NotifyEditRefused(CommandIssue::PlacedPrefab);
        return ComponentRejected(target, CommandIssue::PlacedPrefab);
    }

    if (!verdict.IsAllowed()) {
        return ComponentRejected(target, CommandIssue::InvalidTarget);
    }

    const bool detach = verdict.action == ComponentAttachAction::Detach;
    const ObjectHandle parent =
        detach ? ComponentRoot(world, world.GetOwningActor(verdict.target)) : verdict.target;
    Array<ObjectHandle> moved(*target.allocator);
    for (const ObjectHandle component : dragged) {
        auto above = world.With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        // 조상이 함께 옮겨지는 것과 이미 그 자리에 있는 것은 그대로 둔다.
        if (!above || above.Value() == parent || HasAttachAncestorIn(world, component, dragged)) {
            continue;
        }

        if (auto pushed = moved.TryPushBack(component); !pushed) {
            return ComponentFailed(target, pushed.Error());
        }
    }

    const bool many = moved.Size() > 1;
    const StringView title =
        detach ? (many ? DetachManyTitle : DetachTitle) : (many ? AttachManyTitle : AttachTitle);
    const CommandResult begun =
        target.commands->BeginTransaction(ComponentHeader(target, revision), title);
    if (!begun.IsSuccess()) {
        return begun;
    }

    CommandResult last = begun;
    for (const ObjectHandle component : moved) {
        last = target.structure->Attach(ComponentHeader(target, last.revision, begun.transactionId),
                                        component, parent);
        if (!last.IsSuccess()) {
            break;
        }
    }

    return FinishCommandScope(*target.commands, target.document->Id(), begun.transactionId, last,
                              "attach components");
}

} // namespace rocks::editor
