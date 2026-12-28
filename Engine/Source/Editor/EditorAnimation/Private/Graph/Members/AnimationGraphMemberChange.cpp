#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMemberChange.h"

#include "../../EditorAnimationLog.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>

namespace rocks::editor {

namespace animation_graph_member_change {

// 에셋의 파라미터 필드 이름이다.
constexpr StringView ParametersField = "parameters";

using Kind = AnimationParameterChange::Kind;
using Changed = Result<bool>;

Changed Insert(Array<AnimationGraphParameter>& parameters,
               AnimationParameterChange& change) noexcept {
    if (change.index > parameters.Size()) {
        return Changed::Failure(ErrorCode::InvalidArgument);
    }

    if (parameters.Size() >= AnimationMaxParameters) {
        return Changed::Failure(ErrorCode::CapacityExceeded);
    }

    auto inserted = parameters.TryInsert(Move(change.value), change.index);
    return inserted ? Changed::Success(true) : Changed::Failure(inserted.Error());
}

Changed MoveTo(Array<AnimationGraphParameter>& parameters,
               const AnimationParameterChange& change) noexcept {
    if (change.to >= parameters.Size()) {
        return Changed::Failure(ErrorCode::InvalidArgument);
    }

    // 이웃과 맞바꾸며 간다. 할당이 없어 도중에 실패하지 않는다.
    for (usize at = change.index; at != change.to;) {
        const usize next = at < change.to ? at + 1 : at - 1;
        AnimationGraphParameter moved = Move(parameters[at]);
        parameters[at] = Move(parameters[next]);
        parameters[next] = Move(moved);
        at = next;
    }

    return Changed::Success(change.index != change.to);
}

Changed ChangeParameters(Array<AnimationGraphParameter>& parameters,
                         AnimationParameterChange& change) noexcept {
    if (change.kind == Kind::Insert) {
        return Insert(parameters, change);
    }

    if (change.index >= parameters.Size()) {
        return Changed::Failure(ErrorCode::InvalidArgument);
    }

    switch (change.kind) {
    case Kind::None:
    case Kind::Insert:
        break;
    case Kind::Remove: {
        auto removed = parameters.TryRemoveAt(change.index);
        return removed ? Changed::Success(true) : Changed::Failure(removed.Error());
    }
    case Kind::Rename:
        parameters[change.index].name = change.name;
        return Changed::Success(true);
    case Kind::Move:
        return MoveTo(parameters, change);
    case Kind::Retype: {
        AnimationGraphParameter& parameter = parameters[change.index];
        if (parameter.type == change.type) {
            break;
        }

        parameter.type = change.type;
        parameter.defaultValue = {};
        return Changed::Success(true);
    }
    }

    return Changed::Success(false);
}

CommandResult EditParameters(const AnimationGraphMemberTarget& target, const CommandHeader& header,
                             AnimationParameterChange& change, StringView title) noexcept {
    const Guid fields[] = {
        detail::FindDeclaredFieldId(GeneratedType<AnimationGraph>::Schema(), ParametersField)};
    return target.edits->EditFields(
        header, Span<const ObjectHandle>(&target.object, 1), fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&target, &change](ObjectHandle object, uint32) noexcept {
                bool changed = false;
                auto written = WriteObject<AnimationGraph>(
                    target.packages->Registry(), target.packages->Access(), object,
                    [&](AnimationGraph& graph) noexcept {
                        auto done = ChangeParameters(graph.parameters, change);
                        changed = done && done.Value();
                        return done ? Result<void>::Success() : Result<void>::Failure(done.Error());
                    });
                return written ? Changed::Success(changed) : Changed::Failure(written.Error());
            }),
        title);
}

Result<void> Refused(const CommandResult& result, StringView title,
                     const nodegraph::GraphCommandFailure& failure) noexcept {
    Log::Warning(LogEditorAnimation,
                 "The animation graph edit '{Title}' was not made: {Status} ({Issue}, {Error}, "
                 "{Reason} in command {Command})",
                 title, CommandStatusName(result.status), CommandIssueName(result.issue),
                 ErrorCodeName(result.error), nodegraph::GraphCommandReasonName(failure.reason),
                 failure.command);
    // 까닭 코드가 없는 거절(읽기 전용 등)도 실패다.
    return Result<void>::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                 : result.error);
}

} // namespace animation_graph_member_change

Result<void> ApplyAnimationGraphMemberChange(const AnimationGraphMemberTarget& target,
                                             AnimationGraphMemberChange& change,
                                             const TextLiteral& title) noexcept {
    using namespace animation_graph_member_change;
    const bool hasParameter = change.parameter.kind != Kind::None;
    const bool hasCommands = change.commands.Size() != 0;
    if (!hasParameter && !hasCommands) {
        return Result<void>::Success();
    }

    // 실행하는 동안 창이 놓여도 모델은 남는다.
    const SharedPtr<GraphSessionModel> model = target.model;
    CommandHeader header;
    header.document = model->Document();
    nodegraph::GraphCommandFailure failure;
    const CommandResult begun = target.edits->BeginTransaction(header, title.Source());
    if (!begun.IsSuccess()) {
        return Refused(begun, title.Source(), failure);
    }

    header.transactionId = begun.transactionId;
    CommandResult last = begun;
    if (hasParameter) {
        last = EditParameters(target, header, change.parameter, title.Source());
    }

    if (last.IsSuccess() && hasCommands) {
        last = target.graphs->Execute(header, target.object, change.commands, title.Source(),
                                      &failure);
    }

    last = FinishCommandScope(*target.edits, header.document, begun.transactionId, last,
                              title.Source());
    return last.IsSuccess() ? Result<void>::Success() : Refused(last, title.Source(), failure);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
