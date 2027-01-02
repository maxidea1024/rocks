#include <EditorBackend/Commands/EditCommands.h>

#include "../InlineObjects/InlineObjectFields.h"
#include "../InlineObjects/InlineObjectSweep.h"
#include "CommandValidation.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>

// 기본값 되돌리기 명령이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 명령 표, 29장
// STD114·ST6c2 세부 3 — UE FPropertyHandleBase::ResetToDefault).
namespace rocks::editor {

namespace {

// 명령이 여는 범위 이름이다(UE PropertyHandleImpl.cpp "Reset to Default"와 같다).
constexpr StringView ResetToDefaultTitle = "Reset to Default";

constexpr EditChangeKind ResetKind = EditChangeKind::Committed | EditChangeKind::ResetToDefault;

// 안쪽 객체의 배열이나 Map을 비우는 쓰기다. 강한 참조의 컨테이너는 코어가 통째로 되돌리지 못하고,
// 기본값은 늘 비어 있다.
struct ClearWrite {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    PropertyPath path;
};

EditWrite WriteClear(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<ClearWrite*>(user);
    return WrittenOf(PathClear(write.registry, write.access, object, write.path));
}

bool HasElements(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<ClearWrite*>(user);
    auto count = PathCount(write.registry, write.access, object, write.path);
    return !count || count.Value() > 0;
}

} // namespace

CommandResult EditCommands::ResetToDefault(const CommandHeader& header,
                                           Span<const ObjectHandle> targets, PropertyPath path,
                                           StringView title) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
    if (!CheckDocument(documents_, header, true, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    if (!CheckValueTargets(*document, registry, access, targets, path, ToEditOrigin(header.origin),
                           result, ResetKind)) {
        return result;
    }

    if (path.steps.IsEmpty() || path.steps.Size() > MaxPropertyPathSteps) {
        Reject(result, CommandIssue::UnknownField, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    if (!CheckField(*document, registry, access, allocator_, targets, path,
                    ToEditOrigin(header.origin), result, {}, ResetKind)) {
        return result;
    }

    // 되돌리기 단위는 저장 차이 단위다(선택자 없는 필드 단계 — 원소·키 자리는 머리 행이 한다).
    for (const PathStep& step : path.steps) {
        if (step.selector != PathSelector::None) {
            Reject(result, CommandIssue::TypeMismatch, NoTargetIndex, ErrorCode::Unsupported);
            return result;
        }
    }

    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(registry, access, targets[0], path, chain); !resolved) {
        Reject(result, CommandIssue::UnknownField, 0, resolved.Error());
        return result;
    }

    const FieldSchema& field = *chain.fields[chain.count - 1];
    const bool inlineContainer =
        document->InlineObjects() != nullptr && detail::IsInlineObjectField(field) &&
        (field.value.kind == ValueKind::Array || field.value.kind == ValueKind::Map);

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
    const StringView scopeTitle = title.IsEmpty() ? ResetToDefaultTitle : title;
    auto begun = history.Begin(scopeTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    ClearWrite write{.registry = registry, .access = access, .path = path};
    const EditItem items[] = {{.path = path, .kind = ResetKind | EditChangeKind::Cleared}};
    const EditRequest request{
        .objects = targets, .items = items, .origin = ToEditOrigin(header.origin)};
    auto edited =
        inlineContainer
            ? EditObjects(registry, access, request, WriteClear, &write, HasElements)
            : document->RevertToDefault(targets, path, allocator_, ToEditOrigin(header.origin));
    if (!edited) {
        Fail(result, edited.Error());
    } else {
        result.outcome = edited.Value();
        if (result.outcome.failed + result.outcome.partial > 0) {
            Fail(result, result.outcome.firstError);
        }
    }

    detail::CloseInlineEdit(sweep, history, begun.Value(), nested, scopeTitle, result);
    result.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
