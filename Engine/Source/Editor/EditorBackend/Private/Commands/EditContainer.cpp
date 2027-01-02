#include <EditorBackend/Commands/EditCommands.h>

#include "../InlineObjects/InlineObjectFields.h"
#include "../InlineObjects/InlineObjectSweep.h"
#include "CommandDefaults.h"
#include "CommandValidation.h"

#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

// 컨테이너 구조 변경 명령이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 명령 표, 29장
// ST6b3b 세부 2 — UE FPropertyHandleArray·Set·Map의 AddItem·EmptyArray·Insert·DeleteItem·
// DuplicateItem).
namespace rocks::editor {

namespace {

// 명령이 여는 범위 이름이다(29장 STD110 — UE "Add Child" 등에서 원소 낱말만 Rocks 식).
constexpr StringView AddElementTitle = "Add Element";
constexpr StringView ClearElementsTitle = "Clear Elements";
constexpr StringView InsertElementTitle = "Insert Element";
constexpr StringView DeleteElementTitle = "Delete Element";
constexpr StringView DuplicateElementTitle = "Duplicate Element";

StringView DefaultTitle(ContainerOp op) noexcept {
    switch (op) {
    case ContainerOp::Add:
        return AddElementTitle;
    case ContainerOp::Clear:
        return ClearElementsTitle;
    case ContainerOp::Insert:
        return InsertElementTitle;
    case ContainerOp::Delete:
        return DeleteElementTitle;
    case ContainerOp::Duplicate:
        return DuplicateElementTitle;
    }

    return AddElementTitle;
}

EditChangeKind ChangeKind(ContainerOp op) noexcept {
    switch (op) {
    case ContainerOp::Add:
    case ContainerOp::Insert:
        return EditChangeKind::ElementAdded;
    case ContainerOp::Clear:
        return EditChangeKind::Cleared;
    case ContainerOp::Delete:
        return EditChangeKind::ElementRemoved;
    case ContainerOp::Duplicate:
        return EditChangeKind::ElementDuplicated;
    }

    return EditChangeKind::General;
}

// op가 원소 경로를 받는지다(Insert·Delete·Duplicate).
bool TakesElement(ContainerOp op) noexcept {
    return op == ContainerOp::Insert || op == ContainerOp::Delete || op == ContainerOp::Duplicate;
}

// op가 원소를 하나 늘리는지다(상한 검사).
bool Grows(ContainerOp op) noexcept {
    return op == ContainerOp::Add || op == ContainerOp::Insert || op == ContainerOp::Duplicate;
}

bool IsKeyed(ValueKind kind) noexcept {
    return kind == ValueKind::Set || kind == ValueKind::Map;
}

// 대상 하나의 쓰기 문맥이다(EditObjects 쓰기 함수 — 대상마다 부른다). container는 끝 선택자 없는
// 컨테이너 경로, element는 원소 경로(Insert·Delete·Duplicate) 또는 새 키 경로(Set·Map Add)다.
// fill은 새 원소·Map 값(struct 원소·값 struct Map이면 null)이다.
struct ContainerWrite {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    ContainerOp op;
    ValueKind shape;
    PropertyPath container;
    PropertyPath element;
    const FieldValue* fill;
    // 대상마다 복제한 안쪽 객체다(Duplicate). 비었거나 null이면 원소를 그대로 복사한다.
    Span<const ObjectHandle> copies;
};

// 원소를 바로 뒤에 복제하고, 안쪽 객체면 새 원소가 사본을 가리키게 한다.
EditWrite WriteDuplicate(ContainerWrite& write, ObjectHandle object, uint32 objectIndex) noexcept {
    auto made = PathDuplicateElement(write.registry, write.access, object, write.element);
    const ObjectHandle copy =
        objectIndex < write.copies.Size() ? write.copies[objectIndex] : ObjectHandle{};
    if (!made || copy.IsNull()) {
        return WrittenOf(Move(made));
    }

    const uint32 source = write.element.steps[write.element.steps.Size() - 1].index;
    PathStep steps[MaxPropertyPathSteps];
    FieldValue value(write.fill->GetAllocator());
    value.kind = write.fill->kind;
    value.present = true;
    value.reference = copy;
    auto linked = PathWrite(write.registry, write.access, object,
                            IndexPath(write.container, source + 1, steps), value);
    return linked ? WrittenOf(Move(linked))
                  : EditWrite{
                        .state = EditWriteState::Partial, .changed = true, .error = linked.Error()};
}

EditWrite WriteArray(ContainerWrite& write, ObjectHandle object, uint32 objectIndex) noexcept {
    PathStep steps[MaxPropertyPathSteps];
    switch (write.op) {
    case ContainerOp::Add: {
        auto count = PathCount(write.registry, write.access, object, write.container);
        if (!count) {
            return WrittenOf(Result<void>::Failure(count.Error()));
        }

        const PropertyPath end =
            IndexPath(write.container, static_cast<uint32>(count.Value()), steps);
        return WrittenOf(PathInsertElement(write.registry, write.access, object, end, write.fill));
    }
    case ContainerOp::Clear:
        return WrittenOf(PathClear(write.registry, write.access, object, write.container));
    case ContainerOp::Insert:
        return WrittenOf(
            PathInsertElement(write.registry, write.access, object, write.element, write.fill));
    case ContainerOp::Delete:
        return WrittenOf(PathRemoveElement(write.registry, write.access, object, write.element));
    case ContainerOp::Duplicate:
        // 원소를 깊게 복사해 바로 뒤에 넣는다(struct 원소 포함 — 리플렉션 27절, UE
        // DuplicateArrayEntry).
        return WriteDuplicate(write, object, objectIndex);
    }

    return WrittenOf(Result<void>::Failure(ErrorCode::Unsupported));
}

EditWrite WriteKeyed(ContainerWrite& write, ObjectHandle object) noexcept {
    switch (write.op) {
    case ContainerOp::Add: {
        if (write.fill != nullptr) {
            return WrittenOf(
                PathWrite(write.registry, write.access, object, write.element, *write.fill));
        }

        auto inserted = PathInsertKey(write.registry, write.access, object, write.element);
        if (!inserted) {
            return WrittenOf(Result<void>::Failure(inserted.Error()));
        }

        return WrittenOf(Result<void>::Success());
    }
    case ContainerOp::Clear:
        return WrittenOf(PathClear(write.registry, write.access, object, write.container));
    case ContainerOp::Delete:
        return WrittenOf(PathEraseKey(write.registry, write.access, object, write.element));
    case ContainerOp::Insert:
    case ContainerOp::Duplicate:
        break;
    }

    return WrittenOf(Result<void>::Failure(ErrorCode::Unsupported));
}

EditWrite WriteContainer(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    auto& write = *static_cast<ContainerWrite*>(user);
    return IsKeyed(write.shape) ? WriteKeyed(write, object)
                                : WriteArray(write, object, objectIndex);
}

// Clear만 쓴다: 이미 빈 대상은 바뀌지 않는다(읽지 못하면 쓰기에서 오류를 낸다).
bool ContainerNotEmpty(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<ContainerWrite*>(user);
    auto count = PathCount(write.registry, write.access, object, write.container);
    return !count || count.Value() > 0;
}

// path 끝 선택자가 op와 컨테이너 종류에 맞는지다(Add·Clear는 없음, 배열 원소는 Index, Set·Map
// Delete는 Key, Set·Map의 Insert·Duplicate는 받지 않는다).
bool SelectorFits(ContainerOp op, ValueKind shape, PathSelector selector) noexcept {
    if (!TakesElement(op)) {
        return selector == PathSelector::None;
    }

    if (IsKeyed(shape)) {
        return op == ContainerOp::Delete && selector == PathSelector::Key;
    }

    return selector == PathSelector::Index;
}

// 대상마다 원소 element가 가리키는 안쪽 객체를 복제해 copies에 담는다. 비었거나 대상의 것이 아닌
// 원소는 null이다. 사본은 sweep에 더해 쓰기가 실패하면 지워지게 한다. 오류: 읽기와 복제의 오류.
Result<void> CopyInlineElements(EditDocument& document, Span<const ObjectHandle> targets,
                                PropertyPath element, detail::InlineObjectSweep& sweep,
                                Array<ObjectHandle>& copies) noexcept {
    ObjectRegistry& registry = document.History().Registry();
    const ObjectAccessContext& access = document.History().Access();
    for (const ObjectHandle target : targets) {
        if (auto added = copies.TryPushBack(ObjectHandle{}); !added) {
            return added;
        }

        FieldValue value(copies.GetAllocator());
        if (auto read = PathRead(registry, access, target, element, value); !read) {
            return read;
        }

        if (value.reference.IsNull()) {
            continue;
        }

        auto outer = registry.GetOuter(access, value.reference);
        auto lease = registry.AcquireType(access, value.reference);
        if (!outer || !lease) {
            return Result<void>::Failure(outer ? lease.Error() : outer.Error());
        }

        if (outer.Value() != target) {
            continue;
        }

        String name(copies.GetAllocator());
        if (auto named =
                detail::MakeInlineObjectName(registry, access, target, lease.Value().Id(), name);
            !named) {
            return named;
        }

        const Guid field = element.steps[0].fieldId;
        auto made = document.InlineObjects()->Duplicate(value.reference, field, name.View());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        copies[copies.Size() - 1] = made.Value();
        if (auto tracked = sweep.Track({made.Value(), target, field}); !tracked) {
            return tracked;
        }
    }

    return Result<void>::Success();
}

} // namespace

CommandResult EditCommands::EditContainer(const CommandHeader& header,
                                          Span<const ObjectHandle> targets, PropertyPath path,
                                          ContainerOp op, StringView title) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, true, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    if (!CheckValueTargets(*document, registry, access, targets, path, ToEditOrigin(header.origin),
                           result)) {
        return result;
    }

    if (path.steps.IsEmpty() || path.steps.Size() > MaxPropertyPathSteps) {
        Reject(result, CommandIssue::UnknownField, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    // 필드 몫은 컨테이너 필드로 본다(원소 경로면 끝 선택자를 뗀다).
    PathStep containerSteps[MaxPropertyPathSteps];
    const PathStep last = path.steps[path.steps.Size() - 1];
    const PropertyPath container = FieldPath(path, containerSteps);
    if (!CheckField(*document, registry, access, allocator_, targets, container,
                    ToEditOrigin(header.origin), result)) {
        return result;
    }

    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(registry, access, targets[0], container, chain);
        !resolved) {
        Reject(result, CommandIssue::UnknownField, 0, resolved.Error());
        return result;
    }

    const FieldSchema& field = *chain.fields[chain.count - 1];
    const ValueKind shape = field.value.kind;
    if (shape == ValueKind::StaticArray) {
        // 고정 길이다(UE도 C 배열에 추가·지우기 단추가 없다).
        Reject(result, CommandIssue::NotEditable, NoTargetIndex, ErrorCode::Unsupported);
        return result;
    }

    if ((shape != ValueKind::Array && !IsKeyed(shape)) || !SelectorFits(op, shape, last.selector)) {
        Reject(result, CommandIssue::TypeMismatch, NoTargetIndex, ErrorCode::TypeMismatch);
        return result;
    }

    // struct·InstancedStruct·PropertyBag 원소·값은 aggregate다(넣기는 기본·빈 값 — 값을 주지
    // 않는다, 리플렉션 B9j·28.6절 B9n4b).
    const bool structValue =
        field.element.kind == ValueKind::Struct || ValueKindHoldsContent(field.element.kind);
    if (op == ContainerOp::Duplicate) {
        // StructRefArray 원소와 복사 함수가 없는 struct 원소는 복제하지 않는다(29장 ST6b3b4 —
        // 리플렉션 27절 PathElementDuplicable).
        auto duplicable = PathElementDuplicable(registry.Types(), field);
        if (!duplicable) {
            Reject(result, CommandIssue::UnknownField, NoTargetIndex, duplicable.Error());
            return result;
        }

        if (!duplicable.Value()) {
            Reject(result, CommandIssue::NotEditable, NoTargetIndex, ErrorCode::Unsupported);
            return result;
        }
    }

    // 새 원소·Map 값과 Set·Map Add의 새 키 경로다.
    FieldValue fill(allocator_);
    const FieldValue* fillValue = nullptr;
    const bool inlineCopy = op == ContainerOp::Duplicate && document->InlineObjects() != nullptr &&
                            detail::IsInlineObjectField(field);
    const bool needsFill = op == ContainerOp::Insert || inlineCopy ||
                           (op == ContainerOp::Add && shape != ValueKind::Set && !structValue);
    if (needsFill && !structValue) {
        if (auto made = MakeDefaultValue(registry.Types(), field.element, fill); !made) {
            Reject(result, CommandIssue::InvalidValue, NoTargetIndex, made.Error());
            return result;
        }

        fillValue = &fill;
    }

    Array<uint8> keyWire(allocator_);
    Array<PathKey> keys(allocator_);
    PathStep keySteps[MaxPropertyPathSteps];
    PropertyPath element = path;
    if (op == ContainerOp::Add && IsKeyed(shape)) {
        const ValueType keyType = shape == ValueKind::Set ? field.element : field.key;
        if (auto made = AppendDefaultKey(registry.Types(), keyType, keyWire); !made) {
            Reject(result, CommandIssue::InvalidValue, NoTargetIndex, made.Error());
            return result;
        }

        if (auto reserved = keys.TryReserve(path.keys.Size() + 1); !reserved) {
            Fail(result, reserved.Error());
            return result;
        }

        (void)keys.TryAppend(path.keys);
        (void)keys.TryPushBack(PathKey{.kind = keyType.kind, .wire = keyWire.View()});
        element = IndexPath(container, 0, keySteps);
        keySteps[path.steps.Size() - 1].selector = PathSelector::Key;
        keySteps[path.steps.Size() - 1].index = static_cast<uint32>(path.keys.Size());
        element.keys = keys.View();
    }

    // 대상마다 원소 번호·상한·키를 본다(쓰기 전에 모두 — 18.6절 STD23).
    for (uint32 index = 0; index < targets.Size(); ++index) {
        auto count = PathCount(registry, access, targets[index], container);
        if (!count) {
            Reject(result, CommandIssue::InvalidValue, index, count.Error());
            return result;
        }

        if (Grows(op) && field.maxElements != 0 && count.Value() >= field.maxElements) {
            Reject(result, CommandIssue::InvalidValue, index, ErrorCode::CapacityExceeded);
            return result;
        }

        if (TakesElement(op) && !IsKeyed(shape) && last.index >= count.Value()) {
            Reject(result, CommandIssue::InvalidValue, index, ErrorCode::InvalidArgument);
            return result;
        }

        if (IsKeyed(shape) && (op == ContainerOp::Add || op == ContainerOp::Delete)) {
            auto present = PathContains(registry, access, targets[index], element);
            if (!present) {
                Reject(result, CommandIssue::InvalidValue, index, present.Error());
                return result;
            }

            if (op == ContainerOp::Add && present.Value()) {
                // UE도 기본 키 원소가 이미 있으면 추가하지 않는다.
                Reject(result, CommandIssue::InvalidValue, index, ErrorCode::AlreadyExists);
                return result;
            }

            if (op == ContainerOp::Delete && !present.Value()) {
                Reject(result, CommandIssue::InvalidValue, index, ErrorCode::NotFound);
                return result;
            }
        }
    }

    if (CheckRevision(header, *document, result)) {
        return result;
    }

    detail::InlineObjectSweep sweep(allocator_, *document);
    if (auto prepared = sweep.Prepare(targets, Span<const Guid>(&path.steps[0].fieldId, 1));
        !prepared) {
        Fail(result, prepared.Error());
        return result;
    }

    const bool nested = history.IsOpen();
    const StringView scopeTitle = title.IsEmpty() ? DefaultTitle(op) : title;
    auto begun = history.Begin(scopeTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    Array<ObjectHandle> copies(allocator_);
    if (inlineCopy) {
        if (auto made = CopyInlineElements(*document, targets, path, sweep, copies); !made) {
            // 만든 사본을 지운 기록이 실행 취소 목록에 남지 않도록 통째로 취소한다. 바깥 범위가
            // 열려 있으면 바깥의 일은 두고 사본만 지운다.
            if (nested) {
                detail::CloseInlineEdit(sweep, history, begun.Value(), nested, scopeTitle, result);
            } else {
                (void)CancelFailedEdit(history, begun.Value(), scopeTitle);
            }

            Fail(result, made.Error());
            result.revision = document->Revision();
            return result;
        }
    }

    ContainerWrite write{.registry = registry,
                         .access = access,
                         .op = op,
                         .shape = shape,
                         .container = container,
                         .element = element,
                         .fill = fillValue,
                         .copies = copies.View()};
    // 원소 번호는 hook이 원소 묶음을 맞출 때 쓴다(CN-D16 개정 27 — 끝에 더하기는 번호 없음).
    const uint32 elementIndex = TakesElement(op) && !IsKeyed(shape) ? last.index : NoEditElement;
    const EditItem items[] = {
        {.path = container, .kind = ChangeKind(op), .elementIndex = elementIndex}};
    const EditRequest request{
        .objects = targets, .items = items, .origin = ToEditOrigin(header.origin)};
    auto edited = EditObjects(registry, access, request, WriteContainer, &write,
                              op == ContainerOp::Clear ? ContainerNotEmpty : nullptr);
    if (!edited) {
        Fail(result, edited.Error());
    } else {
        result.outcome = edited.Value();
        if (result.outcome.failed + result.outcome.partial > 0) {
            Fail(result, result.outcome.firstError);
        }
    }

    // 사본을 만들었지만 아무 대상도 쓰지 못했으면 만든 기록까지 취소한다.
    if (inlineCopy && !nested && !result.IsSuccess() && result.outcome.written == 0) {
        (void)CancelFailedEdit(history, begun.Value(), scopeTitle);
    } else {
        detail::CloseInlineEdit(sweep, history, begun.Value(), nested, scopeTitle, result);
    }

    result.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
