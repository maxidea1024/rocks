#include "PrefabEditService.h"
#include "PlacedPrefabLookup.h"
#include "PlacedPrefabStructure.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <PrefabEditor/PrefabInheritedText.h>
#include <PrefabEditor/PrefabNodeDefaults.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

Result<Guid> FindInheritedText(void* context, const World& world, ObjectHandle target,
                               PropertyPath path) noexcept {
    (void)world;
    return FindPrefabInheritedTextId(*static_cast<PrefabWorld*>(context), target, path);
}

// 되돌리기 하나의 대상들이다.
struct PrefabRevertEdit {
    explicit PrefabRevertEdit(Allocator& allocator) noexcept
        : defaults(allocator), differs(allocator), failed(allocator) {
    }

    Array<UniquePtr<PrefabNodeDefaults>> defaults;
    Array<bool> differs;
    Array<bool> failed;
};

bool PrefabRevertDiffers(void* user, ObjectHandle object, uint32 index) noexcept {
    (void)object;
    return static_cast<const PrefabRevertEdit*>(user)->differs[index];
}

EditWrite WritePrefabRevert(void* user, ObjectHandle object, uint32 index) noexcept {
    (void)object;
    auto& edit = *static_cast<PrefabRevertEdit*>(user);
    usize applied = 0;
    if (auto written = edit.defaults[index]->Write(applied); !written) {
        // 한 필드 안의 몇 단위만 썼을 수 있으므로 일부 쓴 것으로 알린다. 그래야 undo가 기록된다.
        edit.failed[index] = true;
        return EditWrite{EditWriteState::Partial, true, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

} // namespace

Result<UniquePtr<PrefabEditService>>
PrefabEditService::Create(Allocator& allocator, PrefabSubsystem& subsystem, WorldDocument& document,
                          const EditorPackageSet& packages) noexcept {
    using Out = UniquePtr<PrefabEditService>;
    if (subsystem.Prefabs() == nullptr || subsystem.Placements() == nullptr) {
        return Result<Out>::Failure(ErrorCode::NotReady);
    }

    auto made = Out::TryMake(allocator, allocator, *subsystem.Prefabs(), document.History());
    if (!made) {
        return Result<Out>::Failure(made.Error());
    }

    auto sync = PrefabPlacementSync::Create(allocator, *subsystem.Placements(),
                                            PrefabPlacementInputs{&PrefabEditService::FillInput,
                                                                  made.Value().Get(),
                                                                  &PrefabEditService::NoteIssues});
    if (!sync) {
        return Result<Out>::Failure(sync.Error());
    }

    made.Value()->sync_ = Move(sync.Value());
    auto rebase = UniquePtr<detail::PlacedPrefabRebase>::TryMake(
        allocator, allocator, *subsystem.Placements(), *made.Value()->sync_, document, packages);
    if (!rebase) {
        return Result<Out>::Failure(rebase.Error());
    }

    made.Value()->rebase_ = Move(rebase.Value());
    // 마지막에 건다. 문서가 먼저 사라지므로 떼지 않는다.
    if (auto started = made.Value()->recorder_.Start(document.Editing().Observers()); !started) {
        return Result<Out>::Failure(started.Error());
    }

    document.SetInheritedTextHook({&FindInheritedText, subsystem.Prefabs()});
    document.SetPlacedPrefabValues(made.Value().Get());
    return made;
}

PrefabEditService::PrefabEditService(Allocator& allocator, PrefabWorld& prefabs,
                                     TransactionHistory& history) noexcept
    : allocator_(allocator), prefabs_(prefabs), rules_(prefabs), marks_(allocator, prefabs),
      recorder_(allocator, prefabs, marks_, history), issues_(allocator) {
}

bool PrefabEditService::CanEdit(ObjectHandle object) const noexcept {
    return detail::PlacedEditIssue(prefabs_.GetWorld(), object) == CommandIssue::None;
}

CommandIssue PrefabEditService::FieldIssue(ObjectHandle object,
                                           const EditQuery& query) const noexcept {
    return rules_.FieldIssue(object, query);
}

CommandIssue PrefabEditService::ValueIssue(ObjectHandle object,
                                           const FieldValue& value) const noexcept {
    const bool refers =
        value.kind == ValueKind::ObjectReference || value.kind == ValueKind::WeakObjectReference;
    return refers && rules_.IsOutside(object, value.reference) ? CommandIssue::PlacedPrefabReference
                                                               : CommandIssue::None;
}

bool PrefabEditService::ChecksResult(ObjectHandle object,
                                     Span<const EditItem> items) const noexcept {
    return rules_.MayHoldReference(object, items);
}

bool PrefabEditService::AcceptsResult(ObjectHandle object,
                                      Span<const EditItem> items) const noexcept {
    return !rules_.HoldsOutsideReference(object, items);
}

const PrefabInstanceRecord*
PrefabEditService::FindNodeInstance(ObjectHandle object) const noexcept {
    World& world = prefabs_.GetWorld();
    ObjectHandle actor{};
    for (ObjectHandle at = object; !at.IsNull() && actor.IsNull();) {
        actor = world.GetOwningActor(at);
        auto outer = world.Objects().GetOuter(world.Access(), at);
        at = outer ? outer.Value() : ObjectHandle{};
    }

    const PrefabInstanceRecord* record =
        actor.IsNull() ? nullptr : prefabs_.FindInstance(prefabs_.InstanceOf(actor));
    return record != nullptr && record->nodes.Find(object) != Array<ObjectHandle>::NotFound
               ? record
               : nullptr;
}

bool PrefabEditService::HasPrefabDefaults(ObjectHandle object) const noexcept {
    return FindNodeInstance(object) != nullptr;
}

Result<bool> PrefabEditService::FindDifferences(ObjectHandle object, Span<const PropertyPath> paths,
                                                Span<bool> differs) noexcept {
    const PrefabInstanceRecord* record = FindNodeInstance(object);
    if (record == nullptr) {
        return Result<bool>::Success(false);
    }

    auto marks = marks_.Acquire(*record);
    if (!marks) {
        return Result<bool>::Failure(marks.Error());
    }

    auto defaults = PrefabNodeDefaults::Create(allocator_, prefabs_, *record, object);
    if (!defaults) {
        return Result<bool>::Failure(defaults.Error());
    }

    for (usize index = 0; index < paths.Size(); ++index) {
        auto answer = defaults.Value()->Differs(paths[index], marks.Value());
        if (!answer) {
            return answer;
        }

        differs[index] = answer.Value();
    }

    return Result<bool>::Success(true);
}

Result<EditOutcome> PrefabEditService::Revert(Span<const ObjectHandle> objects, PropertyPath path,
                                              EditOrigin origin) noexcept {
    using Out = Result<EditOutcome>;
    PrefabRevertEdit edit(allocator_);
    for (const ObjectHandle object : objects) {
        const PrefabInstanceRecord* record = FindNodeInstance(object);
        if (record == nullptr) {
            return Out::Failure(ErrorCode::NotFound);
        }

        auto defaults = PrefabNodeDefaults::Create(allocator_, prefabs_, *record, object);
        if (!defaults) {
            return Out::Failure(defaults.Error());
        }

        auto differs = defaults.Value()->Differs(path, nullptr);
        if (!differs) {
            return Out::Failure(differs.Error());
        }

        if (auto planned = defaults.Value()->Plan(path); !planned) {
            return Out::Failure(planned.Error());
        }

        if (!edit.defaults.TryPushBack(Move(defaults.Value())) ||
            !edit.differs.TryPushBack(differs.Value()) || !edit.failed.TryPushBack(false)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    World& world = prefabs_.GetWorld();
    const EditItem items[] = {{path, EditChangeKind::Committed | EditChangeKind::ResetToDefault}};
    auto edited = EditObjects(world.Objects(), world.Access(), {objects, items, origin},
                              &WritePrefabRevert, &edit, &PrefabRevertDiffers);
    if (!edited) {
        return edited;
    }

    for (usize index = 0; index < objects.Size(); ++index) {
        if (edit.failed[index]) {
            continue;
        }

        if (auto forgotten = recorder_.Forget(objects[index], path); !forgotten) {
            return Out::Failure(forgotten.Error());
        }
    }

    return edited;
}

Result<void> PrefabEditService::FillInput(PrefabInstanceId instance,
                                          const PrefabInstanceRecord& record,
                                          PrefabPlacementCaptureInput& input, void* user) noexcept {
    (void)instance;
    auto marks = static_cast<PrefabEditService*>(user)->Marks(record);
    if (!marks) {
        return Result<void>::Failure(marks.Error());
    }

    input.explicitOverrides = marks.Value();
    return Result<void>::Success();
}

void PrefabEditService::NoteIssues(Span<const PrefabPlacementIssue> issues, void* user) noexcept {
    PrefabEditService& self = *static_cast<PrefabEditService*>(user);
    self.issues_.Clear();
    for (const PrefabPlacementIssue& issue : issues) {
        const PrefabInstanceRecord* record = self.prefabs_.FindInstance(issue.instance);
        if (record == nullptr) {
            continue;
        }

        const bool blocks = issue.error != ErrorCode::None;
        if (blocks && self.NoteOutsideHolders(*record, issue.override.code)) {
            continue;
        }

        PlacedPrefabIssue noted;
        noted.key = record->key;
        noted.code = issue.override.code;
        noted.blocksSave = blocks;
        const Span<const PrefabArchetypePath> paths = record->archetype->Paths();
        if (issue.override.node != Guid{} && issue.override.path < paths.Size()) {
            auto node = FindPrefabNode(self.prefabs_, issue.instance,
                                       paths[issue.override.path].path.View(), issue.override.node);
            noted.node = node ? node.Value() : ObjectHandle{};
        }

        // 할당에 실패하면 목록이 짧아질 뿐이다. 저장의 결과와 로그는 그대로다.
        (void)self.issues_.TryPushBack(noted);
    }
}

bool PrefabEditService::NoteOutsideHolders(const PrefabInstanceRecord& record,
                                           AssetDiagnosticCode code) noexcept {
    World& world = prefabs_.GetWorld();
    Array<ObjectHandle> nodes(allocator_);
    const detail::PlacedPrefabTarget target{record.key, record.level, record.instanceGuid};
    if (!detail::AppendInstanceNodes(world, prefabs_, target, nodes)) {
        return false;
    }

    bool any = false;
    for (const ObjectHandle node : nodes) {
        if (rules_.HoldsOutsideReference(node)) {
            any =
                issues_.TryPushBack(PlacedPrefabIssue{record.key, node, code, true}).IsOk() || any;
        }
    }

    return any;
}

} // namespace rocks::editor
