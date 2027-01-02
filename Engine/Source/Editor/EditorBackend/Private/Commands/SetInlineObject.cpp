#include <EditorBackend/Commands/EditCommands.h>

#include "../InlineObjects/InlineObjectFields.h"
#include "../InlineObjects/InlineObjectSweep.h"
#include "CommandDefaults.h"
#include "CommandValidation.h"

#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/InlineObjects/InlineObjectEdits.h>
#include <EditorBackend/InlineObjects/InlineObjectTypes.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>

// 속성 안에 객체를 만들거나 비우는 명령이다(Docs/Design/RocksStrata/64-InlineObjects.ko.md 64.3절 —
// UE SPropertyEditorEditInline::OnClassPicked "Set Class").
namespace rocks::editor {

namespace {

constexpr StringView SetClassTitle = "Set Class";

// 대상마다 새 객체의 참조를 쓴다. 비우기면 objects가 비었다.
struct InlineWrite {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    PropertyPath path;
    FieldValue& value;
    Span<const ObjectHandle> objects;
};

EditWrite WriteInline(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    auto& write = *static_cast<InlineWrite*>(user);
    write.value.reference = write.objects.IsEmpty() ? ObjectHandle{} : write.objects[objectIndex];
    return WrittenOf(PathWrite(write.registry, write.access, object, write.path, write.value));
}

// 비우기만 쓴다: 이미 빈 대상은 바뀌지 않는다(읽지 못하면 쓰기에서 오류를 낸다).
bool InlineHasObject(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<InlineWrite*>(user);
    FieldValue current(write.registry.ObjectAllocator());
    auto read = PathRead(write.registry, write.access, object, write.path, current);
    return !read || !current.reference.IsNull();
}

// path의 끝 단계가 객체 참조 하나를 가리키는지다(필드 자신, 배열 원소, Map 값).
bool PointsAtReference(const FieldSchema& field, PathSelector selector) noexcept {
    switch (field.value.kind) {
    case ValueKind::Array:
    case ValueKind::StaticArray:
        return selector == PathSelector::Index;
    case ValueKind::Map:
        return selector == PathSelector::Key;
    default:
        return selector == PathSelector::None;
    }
}

// 모든 대상에 type을 만들 수 있는지 본다.
bool CheckInlineType(ObjectRegistry& registry, const ObjectAccessContext& access,
                     Span<const ObjectHandle> targets, TypeId type, TypeId expected,
                     const FieldEditorMeta* meta, CommandResult& result) noexcept {
    auto candidate = registry.Types().Acquire(type);
    if (!candidate) {
        Reject(result, CommandIssue::InvalidValue, NoTargetIndex, candidate.Error());
        return false;
    }

    for (uint32 index = 0; index < targets.Size(); ++index) {
        auto outer = registry.AcquireType(access, targets[index]);
        if (!outer) {
            Reject(result, CommandIssue::InvalidTarget, index, outer.Error());
            return false;
        }

        auto accepted =
            AcceptsInlineObject(registry.Types(), outer.Value(), expected, meta, candidate.Value());
        if (!accepted || !accepted.Value()) {
            Reject(result, CommandIssue::InvalidValue, index,
                   accepted ? ErrorCode::InvalidArgument : accepted.Error());
            return false;
        }
    }

    return true;
}

// 대상마다 객체를 만들어 objects에 담고 sweep에 더한다. 오류: 만들기의 오류, 할당 실패.
Result<void> CreateInlineObjects(EditDocument& document, Span<const ObjectHandle> targets,
                                 Guid field, TypeId type, detail::InlineObjectSweep& sweep,
                                 Array<ObjectHandle>& objects) noexcept {
    TransactionHistory& history = document.History();
    if (auto reserved = objects.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    String name(objects.GetAllocator());
    for (const ObjectHandle target : targets) {
        if (auto named = detail::MakeInlineObjectName(history.Registry(), history.Access(), target,
                                                      type, name);
            !named) {
            return named;
        }

        auto made = document.InlineObjects()->Create(target, field, type, name.View());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        (void)objects.TryPushBack(made.Value()); // 예약했다
        if (auto tracked = sweep.Track({made.Value(), target, field}); !tracked) {
            return tracked;
        }
    }

    return Result<void>::Success();
}

} // namespace

CommandResult EditCommands::SetInlineObject(const CommandHeader& header,
                                            Span<const ObjectHandle> targets, PropertyPath path,
                                            TypeId type, StringView title) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, true, document, result)) {
        return result;
    }

    if (document->InlineObjects() == nullptr) {
        Reject(result, CommandIssue::UnsupportedDocument, NoTargetIndex, ErrorCode::Unsupported);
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

    PathStep fieldSteps[MaxPropertyPathSteps];
    const PropertyPath fieldPath = FieldPath(path, fieldSteps);
    if (!CheckField(*document, registry, access, allocator_, targets, fieldPath,
                    ToEditOrigin(header.origin), result)) {
        return result;
    }

    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(registry, access, targets[0], fieldPath, chain);
        !resolved) {
        Reject(result, CommandIssue::UnknownField, 0, resolved.Error());
        return result;
    }

    const FieldSchema& field = *chain.fields[chain.count - 1];
    const PathSelector selector = path.steps[path.steps.Size() - 1].selector;
    if (!detail::IsInlineObjectField(field) || !PointsAtReference(field, selector)) {
        Reject(result, CommandIssue::TypeMismatch, NoTargetIndex, ErrorCode::TypeMismatch);
        return result;
    }

    const ValueType held = selector == PathSelector::None ? field.value : field.element;
    const bool clears = type == TypeId{};
    if (clears && HasFlag(field.editor->flags, FieldEditFlags::NoClear)) {
        Reject(result, CommandIssue::InvalidValue, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    if (!clears &&
        !CheckInlineType(registry, access, targets, type, held.type, field.editor, result)) {
        return result;
    }

    if (!CheckElement(registry, access, targets, fieldPath, path, result) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    FieldValue value(allocator_);
    Result<void> ready = MakeDefaultValue(registry.Types(), held, value);
    const Guid topField = path.steps[0].fieldId;
    detail::InlineObjectSweep sweep(allocator_, *document);
    if (ready) {
        ready = sweep.Prepare(targets, Span<const Guid>(&topField, 1));
    }

    if (!ready) {
        Fail(result, ready.Error());
        return result;
    }

    const bool nested = history.IsOpen();
    const StringView scopeTitle = title.IsEmpty() ? SetClassTitle : title;
    auto begun = history.Begin(scopeTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    Array<ObjectHandle> objects(allocator_);
    Result<void> made =
        clears ? Result<void>::Success()
               : CreateInlineObjects(*document, targets, topField, type, sweep, objects);
    if (!made) {
        Fail(result, made.Error());
    } else {
        InlineWrite write{.registry = registry,
                          .access = access,
                          .path = path,
                          .value = value,
                          .objects = objects.View()};
        const EditItem items[] = {{.path = path, .kind = EditChangeKind::Committed}};
        const EditRequest request{
            .objects = targets, .items = items, .origin = ToEditOrigin(header.origin)};
        auto edited = EditObjects(registry, access, request, WriteInline, &write,
                                  clears ? InlineHasObject : nullptr);
        if (!edited) {
            Fail(result, edited.Error());
        } else {
            result.outcome = edited.Value();
            if (result.outcome.failed + result.outcome.partial > 0) {
                Fail(result, result.outcome.firstError);
            }
        }
    }

    // 실패하면 만든 객체까지 되돌린다. 바깥 범위가 열려 있으면 취소가 바깥의 일까지 되돌리므로
    // 가리키지 않는 객체만 지운다.
    if (!result.IsSuccess() && !nested) {
        if (CancelFailedEdit(history, begun.Value(), scopeTitle)) {
            result.outcome = {};
        }
    } else {
        detail::CloseInlineEdit(sweep, history, begun.Value(), nested, scopeTitle, result);
    }

    result.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
