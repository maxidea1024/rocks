#include "MobilityEdit.h"

#include "../Commands/CommandValidation.h"
#include "ActorFolderWrite.h"
#include "PlacedPrefabStructure.h"

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::editor::detail {

namespace {

constexpr StringView SimulatePhysicsPath = "bodySettings.simulatePhysics";

// mobility 필드의 안정 ID다.
Guid MobilityFieldId() noexcept {
    static const Guid field = []() noexcept {
        for (const FieldSchema& entry : GeneratedType<SceneComponent>::Schema().fields) {
            const Span<const char> name = entry.toolName.IsEmpty() ? entry.name : entry.toolName;
            if (StringView(name.Data(), name.Size()) == SceneComponent::MobilityFieldName) {
                return entry.id;
            }
        }

        return Guid{};
    }();
    return field;
}

// a가 b보다 더 움직일 수 있는지다(열거자 순서가 Static, Stationary, Movable이다).
bool MovesMore(ComponentMobility a, ComponentMobility b) noexcept {
    return static_cast<uint8>(a) > static_cast<uint8>(b);
}

// 대상마다 다른 값을 쓰는 EditObjects 문맥이다.
struct MobilityWrite {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    PropertyPath path;
    Span<const ComponentMobility> values;
    FieldValue value;
};

EditWrite WriteMobility(void* user, ObjectHandle object, uint32 index) noexcept {
    auto& write = *static_cast<MobilityWrite*>(user);
    write.value.signedInteger = static_cast<int64>(write.values[index]);
    return WrittenOf(PathWrite(write.registry, write.access, object, write.path, write.value));
}

// 편집 결과의 실패를 명령 결과에 옮긴다. 성공이면 참이다.
bool TakeOutcome(const Result<EditOutcome>& edited, CommandResult& result) noexcept {
    if (!edited) {
        Fail(result, edited.Error());
        return false;
    }

    if (edited.Value().failed + edited.Value().partial > 0) {
        Fail(result, edited.Value().firstError);
        return false;
    }

    return true;
}

} // namespace

MobilityEdit::MobilityEdit(Allocator& allocator, EditDocument& document, EditOrigin origin) noexcept
    : allocator_(allocator), document_(document), origin_(origin), components_(allocator),
      values_(allocator), simulating_(allocator), detaching_(allocator) {
}

Result<MobilityEdit::Facts> MobilityEdit::Read(ObjectHandle component) const noexcept {
    auto read = world_->With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
        return Facts{.parent = scene.Parent(),
                     .mobility = scene.Mobility(),
                     .staticMesh = false,
                     .canBeStatic = scene.CanHaveStaticMobility()};
    });
    if (!read) {
        return read;
    }

    Facts facts = read.Value();
    facts.staticMesh = world_->Resolve<StaticMeshComponent>(component).IsOk();
    for (usize index = 0; index < components_.Size(); ++index) {
        if (components_[index] == component) {
            facts.mobility = values_[index];
            break;
        }
    }

    return Result<Facts>::Success(facts);
}

Result<void> MobilityEdit::Plan(ObjectHandle component, ComponentMobility mobility) noexcept {
    for (usize index = 0; index < components_.Size(); ++index) {
        if (components_[index] == component) {
            values_[index] = mobility;
            return Result<void>::Success();
        }
    }

    if (auto reserved = values_.TryReserve(values_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto pushed = components_.TryPushBack(component); !pushed) {
        return pushed;
    }

    // 예약했으므로 실패하지 않는다.
    return values_.TryPushBack(mobility);
}

Result<void> MobilityEdit::StopSimulation(ObjectHandle component) noexcept {
    return world_->Resolve<PrimitiveComponent>(component) ? simulating_.TryPushBack(component)
                                                          : Result<void>::Success();
}

Result<void> MobilityEdit::MatchAncestors(ObjectHandle target,
                                          ComponentMobility mobility) noexcept {
    auto start = Read(target);
    if (!start) {
        return Result<void>::Failure(start.Error());
    }

    ObjectHandle below = target;
    ComponentMobility limit = mobility;
    for (ObjectHandle at = start.Value().parent; !at.IsNull();) {
        auto facts = Read(at);
        if (!facts) {
            return Result<void>::Failure(facts.Error());
        }

        if (limit == ComponentMobility::Static && !facts.Value().canBeStatic) {
            return detaching_.TryPushBack(DetachEntry{.child = below, .parent = at});
        }

        // 그 위는 이미 규칙을 지킨다.
        if (!MovesMore(facts.Value().mobility, limit)) {
            return Result<void>::Success();
        }

        if (facts.Value().staticMesh) {
            limit = ComponentMobility::Static;
        }

        if (auto planned = Plan(at, limit); !planned) {
            return planned;
        }

        if (limit == ComponentMobility::Static) {
            if (auto stopped = StopSimulation(at); !stopped) {
                return stopped;
            }
        }

        below = at;
        at = facts.Value().parent;
    }

    return Result<void>::Success();
}

Result<void> MobilityEdit::MatchDescendants(ObjectHandle target,
                                            ComponentMobility mobility) noexcept {
    struct Visit {
        ObjectHandle component{};
        // 이 컴포넌트의 부모 값이다(자식은 이보다 덜 움직일 수 없다).
        ComponentMobility floor = ComponentMobility::Static;
    };

    Array<Visit> open(allocator_);
    Array<ObjectHandle> children(allocator_);
    const auto open_children = [&](ObjectHandle parent, ComponentMobility floor) noexcept {
        children.Clear();
        auto listed = world_->With<SceneComponent>(parent, [&](SceneComponent& scene) noexcept {
            return children.TryAppend(scene.Children());
        });
        for (usize index = 0; listed && index < children.Size(); ++index) {
            listed = open.TryPushBack(Visit{.component = children[index], .floor = floor});
        }

        return listed;
    };

    if (auto opened = open_children(target, mobility); !opened) {
        return opened;
    }

    for (usize index = 0; index < open.Size(); ++index) {
        const Visit visit = open[index];
        auto facts = Read(visit.component);
        if (!facts) {
            return Result<void>::Failure(facts.Error());
        }

        ComponentMobility value = facts.Value().mobility;
        if (MovesMore(visit.floor, value)) {
            value = facts.Value().staticMesh ? ComponentMobility::Movable : visit.floor;
            if (auto planned = Plan(visit.component, value); !planned) {
                return planned;
            }
        }

        if (auto opened = open_children(visit.component, value); !opened) {
            return opened;
        }
    }

    return Result<void>::Success();
}

Result<void> MobilityEdit::Collect(Span<const ObjectHandle> targets,
                                   ComponentMobility mobility) noexcept {
    for (const ObjectHandle target : targets) {
        auto facts = Read(target);
        if (!facts) {
            return Result<void>::Failure(facts.Error());
        }

        if (facts.Value().mobility != mobility) {
            if (auto planned = Plan(target, mobility); !planned) {
                return planned;
            }
        }
    }

    // 조상을 모두 낮춘 다음 자손을 올린다. 거꾸로 하면 사이에 낀 스태틱 메시가 두 번 바뀐다.
    targetCount_ = components_.Size();
    if (mobility != ComponentMobility::Movable) {
        for (usize index = 0; index < targetCount_; ++index) {
            if (auto matched = MatchAncestors(components_[index], mobility); !matched) {
                return matched;
            }
        }
    }

    if (mobility != ComponentMobility::Static) {
        for (usize index = 0; index < targetCount_; ++index) {
            if (auto matched = MatchDescendants(components_[index], mobility); !matched) {
                return matched;
            }
        }
    }

    return Result<void>::Success();
}

bool MobilityEdit::Prepare(Span<const ObjectHandle> targets, PropertyPath path,
                           const FieldValue& value, CommandResult& result) noexcept {
    worldDocument_ = document_.AsWorldDocument();
    if (worldDocument_ == nullptr || path.steps.Size() != 1 ||
        path.steps[0].fieldId != MobilityFieldId() || value.kind != ValueKind::Enum) {
        return true;
    }

    world_ = &worldDocument_->GetWorld();
    if (auto collected = Collect(targets, static_cast<ComponentMobility>(value.signedInteger));
        !collected) {
        Fail(result, collected.Error());
        return false;
    }

    // 함께 바꿀 것도 고칠 수 있어야 한다. 대상의 색인이 아니므로 색인은 싣지 않는다.
    TransactionHistory& history = document_.History();
    const Span<const ObjectHandle> others(components_.Data() + targetCount_,
                                          components_.Size() - targetCount_);
    if (!others.IsEmpty() && !CheckValueTargets(document_, history.Registry(), history.Access(),
                                                others, path, origin_, result)) {
        result.targetIndex = NoTargetIndex;
        return false;
    }

    for (const DetachEntry& entry : detaching_) {
        if (const CommandIssue issue = PlacedAttachIssue(*world_, entry.child, {});
            issue != CommandIssue::None) {
            Reject(result, issue);
            worldDocument_->NotifyEditRefused(issue);
            return false;
        }
    }

    if (!detaching_.IsEmpty()) {
        if (auto entry = document_.CheckSelectionEntry(); !entry) {
            Reject(result, EntryIssue(entry.Error()), NoTargetIndex, entry.Error());
            return false;
        }
    }

    return true;
}

Result<void> MobilityEdit::Detach(const DetachEntry& entry) noexcept {
    TransactionHistory& history = document_.History();
#if ROCKS_WITH_EDITOR_DATA
    const ObjectHandle former = AttachParentActor(*world_, world_->GetOwningActor(entry.child));
#endif
    if (auto detached = DetachRecorded(history, *world_, entry.child); !detached) {
        return detached;
    }

#if ROCKS_WITH_EDITOR_DATA
    if (!former.IsNull()) {
        return SyncAttachedActorFolder(allocator_, history, *world_, entry.child, former, origin_);
    }
#endif

    return Result<void>::Success();
}

void MobilityEdit::Apply(PropertyPath path, const FieldValue& value,
                         CommandResult& result) noexcept {
    TransactionHistory& history = document_.History();
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    if (components_.IsEmpty()) {
        return;
    }

    if (!simulating_.IsEmpty()) {
        PropertyPathBuffer simulate;
        if (auto parsed =
                ParsePropertyPath(registry, access, simulating_[0], SimulatePhysicsPath, simulate);
            !parsed) {
            Fail(result, parsed.Error());
            return;
        }

        FieldValue off(allocator_);
        off.kind = ValueKind::Bool;
        if (!TakeOutcome(EditField(registry, access, simulating_.View(), simulate.View(), off,
                                   EditChangeKind::Committed, origin_),
                         result)) {
            return;
        }
    }

    MobilityWrite write{.registry = registry,
                        .access = access,
                        .path = path,
                        .values = values_.View(),
                        .value = FieldValue(allocator_)};
    write.value.kind = ValueKind::Enum;
    write.value.type = value.type;
    const EditItem item{.path = path, .kind = EditChangeKind::Committed};
    const EditRequest request{
        .objects = components_.View(), .items = Span<const EditItem>(&item, 1), .origin = origin_};
    auto edited = EditObjects(registry, access, request, WriteMobility, &write);
    if (edited) {
        result.outcome = edited.Value();
    }

    if (!TakeOutcome(edited, result)) {
        return;
    }

    for (const DetachEntry& entry : detaching_) {
        if (auto detached = Detach(entry); !detached) {
            Fail(result, detached.Error());
            return;
        }
    }

    result.sideEffects.mobilityChanges = static_cast<uint32>(components_.Size() - targetCount_);
    result.sideEffects.detachedCount = static_cast<uint32>(detaching_.Size());
    if (!detaching_.IsEmpty()) {
        result.sideEffects.detached = detaching_[0].child;
        result.sideEffects.detachedFrom = detaching_[0].parent;
    }
}

} // namespace rocks::editor::detail
