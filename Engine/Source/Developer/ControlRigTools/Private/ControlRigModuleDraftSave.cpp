#include "ControlRigModuleDraft.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigModuleEntry.generated.h>
#include <Core/Move.h>
#include <Object/ObjectBatchPublish.h>
#include <Object/PreparedStructElements.h>
#include <Object/PropertyPath.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {
namespace control_rig_module_draft_save {

// 아직 에셋에 넣지 않은 원소에 entry를 옮긴다. 오류: OutOfMemory.
Result<void> Fill(const ControlRigModuleEditContext& context, const PathTarget& element,
                  ControlRigModuleDraftEntry& entry) noexcept {
    auto& target = *static_cast<ControlRigModuleEntry*>(element.Storage());
    target.name = entry.name;
    target.parent = entry.parent;
    target.values = Move(entry.values);
    target.bindings = Move(entry.bindings);
    target.connections = Move(entry.connections);
    if (entry.rig.IsNull()) {
        return Result<void>::Success();
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(context.registry, context.access, element, "rig", path);
        !parsed) {
        return parsed;
    }

    FieldValue rig(target.values.GetAllocator());
    rig.kind = ValueKind::ObjectReference;
    rig.reference = entry.rig;
    return PathWrite(context.registry, context.access, element, path.View(), rig);
}

} // namespace control_rig_module_draft_save

Result<void> ControlRigModuleDraft::Save() noexcept {
    ObjectRegistry& registry = context_.registry;
    const ObjectAccessContext& access = context_.access;
    const ObjectHandle owner = rig_.Handle();
    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(registry, access, owner, "modules", path); !parsed) {
        return parsed;
    }

    auto stamp = registry.MutationStamp(access, owner);
    if (!stamp) {
        return Result<void>::Failure(stamp.Error());
    }

    // 있던 원소를 모두 빼고 새로 만든 것을 넣는다.
    PreparedStructElements elements(GetAllocator());
    if (auto bound = PathPrepareStructElements(registry, access, owner, path.View(), elements);
        !bound) {
        return bound;
    }

    if (auto cleared = elements.Clear(); !cleared) {
        return cleared;
    }

    for (Entry& entry : entries_) {
        auto added = elements.Append();
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        auto element = elements.AddedTarget(added.Value());
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        if (auto filled = control_rig_module_draft_save::Fill(context_, element.Value(), entry);
            !filled) {
            return filled;
        }
    }

    // 다시 묶으면 빠지고 들어오는 참조를 모은다.
    if (auto bound = PathPrepareStructElements(registry, access, owner, path.View(), elements);
        !bound) {
        return bound;
    }

    if (auto prepared = elements.PreparePublish(); !prepared) {
        return prepared;
    }

    Array<BatchTargetCheck> targets(GetAllocator());
    Array<BatchEdgeChange> edges(GetAllocator());
    for (const ObjectHandle removed : elements.RemovedReferences()) {
        if (auto pushed = edges.TryPushBack({removed, ObjectHandle{}}); !pushed) {
            return pushed;
        }
    }

    for (const ObjectHandle added : elements.AddedReferences()) {
        if (auto pushed = targets.TryPushBack(ExpectBatchTarget<ControlRig>(added)); !pushed) {
            return pushed;
        }

        if (auto pushed = edges.TryPushBack({ObjectHandle{}, added}); !pushed) {
            return pushed;
        }
    }

    auto batch =
        registry.BeginBatchPublish(access, owner, stamp.Value(), targets.View(), edges.View());
    if (!batch) {
        return Result<void>::Failure(batch.Error());
    }

    elements.Publish(batch.Value());
    batch.Value().End();
    elements.ReleaseRemoved();
    // 에셋은 이미 바뀌었으므로 알리지 못해도 실패가 아니다.
    (void)registry.NotifyIfTarget(access, owner, path.steps[0].fieldId);
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
