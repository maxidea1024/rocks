#include <ObjectSerialization/EditDefaults.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Object/EditRanges.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <Object/ValueLocation.h>
#include <ObjectSerialization/ClassDefaults.h>

// 편집 기본값 범위 검사다(Docs/Design/EditorMetadata 4.4절). 클래스는 기본값 레코드를 되돌리기
// 계획(detail::PlanDefaultValues — ReadOnly 포함)으로 풀어 값마다, struct는 기본 생성 값을 경로
// 읽기로 검사한다. Registry 컨테이너를 담은 struct는 경로의 시작 위치가 될 수 없어 값 자리로
// 읽는다.
namespace rocks {

namespace {

// 강제 범위(Min·Max)가 있는 블록이다.
bool HasEditLimits(const FieldEditorMeta* meta) noexcept {
    return meta != nullptr &&
           (meta->min.kind != EditNumber::Kind::None || meta->max.kind != EditNumber::Kind::None);
}

bool IsEditContainer(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Array || field.value.kind == ValueKind::StaticArray ||
           field.value.kind == ValueKind::Map || field.value.kind == ValueKind::Set;
}

bool IsEditNumber(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Float32:
    case ValueKind::Float64:
        return true;
    default:
        return false;
    }
}

// view(struct) 멤버 어딘가에 강제 범위가 있는지다(컨테이너 멤버는 보지 않는다).
bool StructHasEditLimits(StructView view, usize depth) noexcept {
    if (view.IsEmpty() || depth > MaxStructDepth) {
        return false;
    }

    const TypeSchema& schema = view.Schema();
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const FieldSchema& member = schema.fields[index];
        if (IsEditContainer(member)) {
            continue;
        }

        if (HasEditLimits(member.editor)) {
            return true;
        }

        // 자기 대상(`Optional<self>` — ExternalFieldStorage XF-D29)은 새 범위를 더하지 않는다.
        const StructView inner = view.FieldStruct(index);
        if (!inner.IsEmpty() && inner.Schema().id == view.Schema().id) {
            continue;
        }

        if (StructHasEditLimits(inner, depth + 1)) {
            return true;
        }
    }

    return false;
}

Result<void> AddEditDefaultViolation(Array<EditDefaultViolation>& out, TypeId type,
                                     Span<const PathStep> path, ErrorCode error) noexcept {
    EditDefaultViolation violation;
    violation.type = type;
    violation.steps = path.Size() < MaxPropertyPathSteps ? path.Size() : MaxPropertyPathSteps;
    for (usize index = 0; index < violation.steps; ++index) {
        violation.path[index] = path[index];
    }

    violation.error = error;
    return out.TryPushBack(violation);
}

// value가 editors(경로 위 강제 범위 블록들) 모두의 범위 안인지 본다. 밖이거나 검사 오류면 위반을
// 붙인다.
Result<void> CheckEditDefaultValue(Allocator& scratch, const FieldValue& value,
                                   Span<const FieldEditorMeta* const> editors, TypeId type,
                                   Span<const PathStep> path,
                                   Array<EditDefaultViolation>& out) noexcept {
    // unset Optional 값은 값이 없다(범위 밖이 아니다).
    if (!value.present) {
        return Result<void>::Success();
    }

    for (const FieldEditorMeta* meta : editors) {
        FieldValue probe(scratch);
        probe.kind = value.kind;
        probe.signedInteger = value.signedInteger;
        probe.unsignedInteger = value.unsignedInteger;
        probe.float32 = value.float32;
        probe.float64 = value.float64;
        auto clamped = ClampToEditRange(*meta, probe);
        if (!clamped || clamped.Value()) {
            return AddEditDefaultViolation(out, type, path,
                                           clamped ? ErrorCode::None : clamped.Error());
        }
    }

    return Result<void>::Success();
}

// 클래스 하나의 기본값 레코드를 검사한다.
Result<void> CheckClassDefaults(ObjectRegistry& registry, const TypeLease& lease,
                                Allocator& scratch, Array<EditDefaultViolation>& out) noexcept {
    // 강제 범위가 있는 필드가 없으면 레코드를 만들지 않는다(범위와 무관한 레코드 실패를 위반으로
    // 내지 않는다).
    bool limited = false;
    for (usize index = 0; index < lease.Schema().fields.Size() && !limited; ++index) {
        const FieldSchema& field = lease.Schema().fields[index];
        limited = field.kind != FieldKind::Event && !IsEditContainer(field) &&
                  !HasFlag(field.flags, FieldFlags::Transient) &&
                  (HasEditLimits(field.editor) || StructHasEditLimits(lease.FieldStruct(index), 1));
    }

    if (!limited) {
        return Result<void>::Success();
    }

    ClassDefaultsDiagnostic diagnostic;
    auto defaults = AcquireClassDefaults(lease, scratch, &diagnostic);
    if (!defaults) {
        // 레코드 없는 정상 타입(추상·손 함수표·객체 밖 필드 등)은 건너뛴다.
        if (IsClassWithoutDefaults(diagnostic.reason)) {
            return Result<void>::Success();
        }

        return AddEditDefaultViolation(out, lease.Id(), diagnostic.FieldPath(), defaults.Error());
    }

    const TypeSchema& schema = lease.Schema();
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const FieldSchema& field = schema.fields[index];
        // Transient 필드는 기본값 레코드에 없다(저장 정책 — 생성자 값은 저장되지 않으므로 검사할
        // 기준도 없다).
        if (field.kind == FieldKind::Event || IsEditContainer(field) ||
            HasFlag(field.flags, FieldFlags::Transient) ||
            (!HasEditLimits(field.editor) && !StructHasEditLimits(lease.FieldStruct(index), 1))) {
            continue;
        }

        PropertyPathBuffer path;
        path.steps[0] = PathStep{field.id};
        path.count = 1;
        RevertPlan plan(scratch);
        if (auto planned = detail::PlanDefaultValues(registry.Types(), registry.Names(), lease,
                                                     path, scratch, plan, nullptr, true);
            !planned) {
            if (auto added = AddEditDefaultViolation(
                    out, lease.Id(), Span<const PathStep>(path.steps, 1), planned.Error());
                !added) {
                return added;
            }

            continue;
        }

        for (const RevertOperation& operation : plan.operations) {
            if (operation.kind != RevertOperation::Kind::Write ||
                !IsEditNumber(operation.value.kind)) {
                continue;
            }

            // 경로 위 강제 범위 블록: 최상위 필드(숫자 struct 범위는 모든 멤버에 닿는다)와 지나는
            // struct 멤버들.
            const FieldEditorMeta* editors[MaxPropertyPathSteps];
            usize editorCount = 0;
            if (HasEditLimits(field.editor)) {
                editors[editorCount++] = field.editor;
            }

            StructView view = lease.FieldStruct(index);
            for (usize step = 1; step < operation.stepCount && !view.IsEmpty(); ++step) {
                const usize member = view.FieldIndex(operation.steps[step].fieldId);
                if (member == StructView::NoField) {
                    break;
                }

                const FieldSchema& schemaMember = view.Schema().fields[member];
                if (HasEditLimits(schemaMember.editor)) {
                    editors[editorCount++] = schemaMember.editor;
                }

                view = view.FieldStruct(member);
            }

            if (auto checked =
                    CheckEditDefaultValue(scratch, operation.value,
                                          Span<const FieldEditorMeta* const>(editors, editorCount),
                                          lease.Id(), operation.Path().steps, out);
                !checked) {
                return checked;
            }
        }
    }

    return Result<void>::Success();
}

// address의 kind 수를 out에 담는다. kind가 수가 아니면 거짓이다.
bool ReadNumberAt(ValueKind kind, const void* address, FieldValue& out) noexcept {
    out.kind = kind;
    switch (kind) {
    case ValueKind::Int8:
        out.signedInteger = *static_cast<const int8*>(address);
        return true;
    case ValueKind::Int16:
        out.signedInteger = *static_cast<const int16*>(address);
        return true;
    case ValueKind::Int32:
        out.signedInteger = *static_cast<const int32*>(address);
        return true;
    case ValueKind::Int64:
        out.signedInteger = *static_cast<const int64*>(address);
        return true;
    case ValueKind::UInt8:
        out.unsignedInteger = *static_cast<const uint8*>(address);
        return true;
    case ValueKind::UInt16:
        out.unsignedInteger = *static_cast<const uint16*>(address);
        return true;
    case ValueKind::UInt32:
        out.unsignedInteger = *static_cast<const uint32*>(address);
        return true;
    case ValueKind::UInt64:
        out.unsignedInteger = *static_cast<const uint64*>(address);
        return true;
    case ValueKind::Float32:
        out.float32 = *static_cast<const float*>(address);
        return true;
    case ValueKind::Float64:
        out.float64 = *static_cast<const double*>(address);
        return true;
    default:
        return false;
    }
}

// lease가 가리키는 struct의 기본 생성 값(storage)에서 path의 수를 읽는다. target은 같은 값의 경로
// 시작 위치다. Registry 컨테이너(ObjectRefArray·StructRefArray·ObjectRefMap)를 담은 struct는 경로가
// 시작 위치로 받지 않으므로(Object/PathTarget.h) 컨테이너를 지나지 않는 멤버의 주소를 바로 푼다.
Result<void> ReadStructNumber(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const PathTarget& target, const TypeLease& lease, void* storage,
                              PropertyPath path, FieldValue& out) noexcept {
    if (!lease.Struct().ContainsReferenceArray()) {
        return PathRead(registry, access, target, path, out);
    }

    ValueLocation location;
    if (auto resolved = ResolveValueLocation(registry.Types(), lease, path, {}, location);
        !resolved) {
        return resolved;
    }

    // 런타임 struct의 수는 C++ 값의 주소가 없다(칸에 있다).
    if (location.SlotAccess() != nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const void* address = ResolveValueSteps(location.Steps(), storage);
    return address != nullptr && ReadNumberAt(location.Kind(), address, out)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::Unsupported);
}

// struct 값(lease 형식의 storage, target의 prefix 경로)의 멤버를 재귀로 검사한다. editors는 바깥
// struct 멤버들의 범위다.
Result<void> CheckStructMembers(ObjectRegistry& registry, const ObjectAccessContext& access,
                                const PathTarget& target, const TypeLease& lease, void* storage,
                                StructView view, PathStep* steps, usize depth,
                                const FieldEditorMeta** editors, usize editorCount,
                                Allocator& scratch, Array<EditDefaultViolation>& out) noexcept {
    if (view.IsEmpty() || depth >= MaxPropertyPathSteps) {
        return Result<void>::Success();
    }

    const TypeSchema& schema = view.Schema();
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const FieldSchema& member = schema.fields[index];
        if (IsEditContainer(member)) {
            continue;
        }

        steps[depth] = PathStep{member.id};
        usize count = editorCount;
        if (HasEditLimits(member.editor)) {
            editors[count++] = member.editor;
        }

        const StructView inner = view.FieldStruct(index);
        if (!inner.IsEmpty()) {
            // unset Optional<struct> 멤버는 들어갈 값이 없다. Registry 컨테이너를 담은 struct의
            // 것은 set 여부를 물을 수 없어 Unsupported 위반으로 드러난다.
            if (member.value.kind == ValueKind::Optional) {
                auto set = PathIsOptionalSet(registry, access, target,
                                             PropertyPath{Span<const PathStep>(steps, depth + 1)});
                if (!set) {
                    if (auto added = AddEditDefaultViolation(
                            out, lease.Id(), Span<const PathStep>(steps, depth + 1), set.Error());
                        !added) {
                        return added;
                    }

                    continue;
                }

                if (!set.Value()) {
                    continue;
                }
            }

            if (auto nested = CheckStructMembers(registry, access, target, lease, storage, inner,
                                                 steps, depth + 1, editors, count, scratch, out);
                !nested) {
                return nested;
            }

            continue;
        }

        if (count == 0 || !IsEditNumber(member.value.kind)) {
            continue;
        }

        const Span<const PathStep> path(steps, depth + 1);
        FieldValue value(scratch);
        if (auto read = ReadStructNumber(registry, access, target, lease, storage,
                                         PropertyPath{path}, value);
            !read) {
            if (auto added = AddEditDefaultViolation(out, lease.Id(), path, read.Error()); !added) {
                return added;
            }

            continue;
        }

        if (auto checked = CheckEditDefaultValue(scratch, value,
                                                 Span<const FieldEditorMeta* const>(editors, count),
                                                 lease.Id(), path, out);
            !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

// struct 하나의 기본 생성 값을 검사한다.
Result<void> CheckStructDefaults(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 const TypeLease& lease, Allocator& scratch,
                                 Array<EditDefaultViolation>& out) noexcept {
    const StructView view = lease.Struct();
    if (!StructHasEditLimits(view, 1)) {
        return Result<void>::Success();
    }

    const RuntimeStructOps& ops = lease.StructOps();
    auto memory = scratch.Allocate(ops.size, ops.alignment);
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    // 생성 실패(OutOfMemory)면 저장소는 빈 채다 — 반납하고 그 오류를 돌려준다.
    if (auto constructed = detail::ConstructValue(ops, memory.Value(), scratch); !constructed) {
        (void)scratch.Deallocate(memory.Value());
        return constructed;
    }

    const PathTarget target = PathTarget::Value(lease, view, memory.Value(), scratch);
    PathStep steps[MaxPropertyPathSteps];
    const FieldEditorMeta* editors[MaxPropertyPathSteps];
    auto checked = CheckStructMembers(registry, access, target, lease, memory.Value(), view, steps,
                                      0, editors, 0, scratch, out);
    ops.destroy(memory.Value());
    (void)scratch.Deallocate(memory.Value());
    return checked;
}

} // namespace

Result<void> CheckEditDefaults(ObjectRegistry& registry, const ObjectAccessContext& access,
                               Allocator& scratch, Array<EditDefaultViolation>& out) noexcept {
    TypeRegistry& types = registry.Types();
    Array<TypeVersionEntry> entries(scratch);
    if (auto listed = types.ListTypeVersions(entries); !listed) {
        return listed;
    }

    for (const TypeVersionEntry& entry : entries) {
        if (entry.kind == TypeKind::Class) {
            auto lease = types.Acquire(entry.type);
            if (!lease) {
                if (auto added = AddEditDefaultViolation(out, entry.type, {}, lease.Error());
                    !added) {
                    return added;
                }

                continue;
            }

            if (auto checked = CheckClassDefaults(registry, lease.Value(), scratch, out);
                !checked) {
                return checked;
            }
        } else if (entry.kind == TypeKind::Struct) {
            auto lease = types.AcquireValueType(entry.type, TypeKind::Struct);
            if (!lease) {
                if (auto added = AddEditDefaultViolation(out, entry.type, {}, lease.Error());
                    !added) {
                    return added;
                }

                continue;
            }

            if (auto checked = CheckStructDefaults(registry, access, lease.Value(), scratch, out);
                !checked) {
                return checked;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
#endif
