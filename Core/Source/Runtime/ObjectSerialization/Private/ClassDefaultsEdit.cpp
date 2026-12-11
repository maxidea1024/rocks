#include <ObjectSerialization/ClassDefaults.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectRecord.h>

// 클래스 기본값 되돌리기 편집이다(Docs/Design/ChangeNotification.ko.md CN-D29 — CN3c): 타입마다
// 계획 한 번(사전 단계) → EditObjects(값이 같은 객체 제외 → CanEdit → Before → ApplyRevert →
// After).
namespace rocks {
namespace {

// 서로 다른 타입의 계획과 요청 객체마다의 계획 색인이다(콜백의 objectIndex는 요청 색인이다).
struct RevertEdit {
    explicit RevertEdit(ObjectRegistry& registry_, const ObjectAccessContext& access_,
                        Allocator& allocator) noexcept
        : registry(registry_), access(access_), types(allocator), plans(allocator),
          planOf(allocator) {
    }

    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    Array<TypeId> types;
    Array<RevertPlan> plans;
    Array<uint32> planOf;
};

bool RevertDiffers(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    const auto& edit = *static_cast<const RevertEdit*>(user);
    return detail::RevertWouldChange(edit.registry, edit.access, object,
                                     edit.plans[edit.planOf[objectIndex]]);
}

EditWrite RevertWrite(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    const auto& edit = *static_cast<const RevertEdit*>(user);
    usize applied = 0;
    auto reverted = detail::ApplyRevertCounted(
        edit.registry, edit.access, object, edit.plans[edit.planOf[objectIndex]], nullptr, applied);
    if (reverted) {
        return EditWrite{EditWriteState::Written, true, ErrorCode::None};
    }

    // 연산마다 원자다 — 적용한 연산이 있으면 일부 쓰였다.
    return EditWrite{applied == 0 ? EditWriteState::NotWritten : EditWriteState::Partial,
                     applied != 0, reverted.Error()};
}

// 노드 기준 되돌리기의 문맥이다(계획은 객체마다 하나 — planOf[i] = i, 다름은 사전 단계 결과).
struct NodeRevertEdit {
    RevertEdit& edit;
    Span<const bool> differs;
};

bool NodeRevertDiffers(void* user, ObjectHandle, uint32 objectIndex) noexcept {
    return static_cast<const NodeRevertEdit*>(user)->differs[objectIndex];
}

EditWrite NodeRevertWrite(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    return RevertWrite(&static_cast<NodeRevertEdit*>(user)->edit, object, objectIndex);
}

} // namespace

Result<EditOutcome> EditRevertToClassDefault(ObjectRegistry& registry,
                                             const ObjectAccessContext& access,
                                             Span<const ObjectHandle> objects,
                                             const PropertyPathBuffer& path, Allocator& scratch,
                                             EditOrigin origin,
                                             ClassDefaultsDiagnostic* diagnostic) noexcept {
    if (objects.IsEmpty() || path.count == 0) {
        return Result<EditOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    // 사전 단계: 서로 다른 타입마다 계획한다(계획 값은 타입 레코드에서만 나온다 — 대상 값을 읽지
    // 않는다). 실패는 hook·관찰자 전이다.
    RevertEdit edit(registry, access, scratch);
    if (auto sized = edit.planOf.TryResize(objects.Size()); !sized) {
        return Result<EditOutcome>::Failure(sized.Error());
    }

    for (usize index = 0; index < objects.Size(); ++index) {
        auto lease = registry.AcquireType(access, objects[index]);
        if (!lease) {
            return Result<EditOutcome>::Failure(lease.Error());
        }

        const TypeId type = lease.Value().Id();
        usize found = edit.types.Size();
        for (usize known = 0; known < edit.types.Size(); ++known) {
            found = edit.types[known] == type ? known : found;
        }

        if (found == edit.types.Size()) {
            RevertPlan plan(scratch);
            if (auto made =
                    PlanRevert(registry, access, objects[index], path, scratch, plan, diagnostic);
                !made) {
                return Result<EditOutcome>::Failure(made.Error());
            }

            if (auto pushed = edit.types.TryPushBack(type); !pushed) {
                return Result<EditOutcome>::Failure(pushed.Error());
            }

            if (auto pushed = edit.plans.TryPushBack(Move(plan)); !pushed) {
                return Result<EditOutcome>::Failure(pushed.Error());
            }
        }

        edit.planOf[index] = static_cast<uint32>(found);
    }

    const EditItem items[] = {
        {path.View(), EditChangeKind::Committed | EditChangeKind::ResetToDefault}};
    return EditObjects(registry, access, {objects, items, origin}, &RevertWrite, &edit,
                       &RevertDiffers);
}

Result<EditOutcome> EditRevertToNodeBaseline(ObjectRegistry& registry,
                                             const ObjectAccessContext& access,
                                             Span<const ObjectHandle> objects, PropertyPath path,
                                             Allocator& scratch, EditOrigin origin) noexcept {
    using Out = Result<EditOutcome>;
    if (objects.IsEmpty() || path.steps.IsEmpty() || path.steps.Size() > MaxPropertyPathSteps) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 기준 레코드의 단위는 필드 ID 사슬로 찾는다(선택자 있는 단계는 저장 차이 단위가 아니다).
    Guid chain[MaxPropertyPathSteps];
    for (usize index = 0; index < path.steps.Size(); ++index) {
        if (path.steps[index].selector != PathSelector::None) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        chain[index] = path.steps[index].fieldId;
    }

    // 사전 단계: 객체마다 기준·다름·계획(기준이 객체마다 다르다 — 선언 subobject). 다르지 않은
    // 객체는 빈 계획이고 다름 콜백이 거짓이다.
    RevertEdit edit(registry, access, scratch);
    if (auto sized = edit.planOf.TryResize(objects.Size()); !sized) {
        return Out::Failure(sized.Error());
    }

    Array<bool> differs(scratch);
    if (auto sized = differs.TryResize(objects.Size()); !sized) {
        return Out::Failure(sized.Error());
    }

    Array<PropertyPathBuffer> changed(scratch);
    for (usize index = 0; index < objects.Size(); ++index) {
        auto baseline = AcquireObjectBaseline(registry, access, objects[index],
                                              ClassDefaultsConfiguration::Editor, scratch);
        if (!baseline) {
            return Out::Failure(baseline.Error());
        }

        const NodeBaseline& record = baseline.Value().baseline;
        if (auto found =
                FindChangedFields(registry, access, objects[index], record, scratch, changed);
            !found) {
            return Out::Failure(found.Error());
        }

        RevertPlan plan(scratch);
        differs[index] = ChangedFieldsTouch(changed.View(), path);
        if (differs[index]) {
            RecordUnit unit;
            bool present = false;
            if (auto read =
                    FindRecordUnit(scratch, record.record,
                                   Span<const Guid>(chain, path.steps.Size()), unit, present);
                !read) {
                return Out::Failure(read.Error());
            }

            if (!present) {
                return Out::Failure(ErrorCode::NotFound);
            }

            const RevertBaseline value{.wire = unit.wireType,
                                       .payload = unit.payload,
                                       .resolve = nullptr,
                                       .user = nullptr};
            if (auto planned =
                    PlanRevertTo(registry, access, objects[index], path, value, scratch, plan);
                !planned) {
                return Out::Failure(planned.Error());
            }
        }

        if (auto pushed = edit.plans.TryPushBack(Move(plan)); !pushed) {
            return Out::Failure(pushed.Error());
        }

        edit.planOf[index] = static_cast<uint32>(index);
    }

    NodeRevertEdit node{.edit = edit, .differs = differs.View()};
    const EditItem items[] = {{path, EditChangeKind::Committed | EditChangeKind::ResetToDefault}};
    return EditObjects(registry, access, {objects, items, origin}, &NodeRevertWrite, &node,
                       &NodeRevertDiffers);
}

} // namespace rocks

#endif
