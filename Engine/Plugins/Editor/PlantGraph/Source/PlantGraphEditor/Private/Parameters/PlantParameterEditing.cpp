#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantParameterEditing.h"

#include "../PlantGraphEditorLog.h"
#include "PlantParameterHash.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraphTools/Parameters/PlantParameterList.h>

namespace rocks::plant {

namespace {

constexpr StringView ParametersFieldName = "parameters";
constexpr TextLiteral DeleteNodesTitle =
    Loc("PlantGraphEditor.Transaction.DeleteNodes", "Delete Nodes");

Result<void> Refused(const editor::CommandResult& result, StringView title) noexcept {
    Log::Warning(LogPlantGraphEditor,
                 "The plant graph edit '{Title}' was not made: {Status} ({Issue}, {Error})", title,
                 editor::CommandStatusName(result.status), editor::CommandIssueName(result.issue),
                 ErrorCodeName(result.error));
    return Result<void>::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                 : result.error);
}

} // namespace

void PlantParameterEditing::Connect(const Args& args) noexcept {
    args_ = args;
    seenRevision_ = 0;
    (void)Poll();
}

void PlantParameterEditing::Release() noexcept {
    args_ = {};
}

bool PlantParameterEditing::CanEdit() const noexcept {
    return args_.document != nullptr && !args_.document->IsReadOnly();
}

Result<void> PlantParameterEditing::Read(const Reader& reader) const noexcept {
    if (args_.packages == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return editor::ReadObject<PlantGraph>(args_.packages->Registry(), args_.packages->Access(),
                                          args_.graph, [&reader](const PlantGraph& graph) noexcept {
                                              return reader.Execute(graph.parameters.View());
                                          });
}

Result<void> PlantParameterEditing::Change(const TextLiteral& title, const Edit& edit) noexcept {
    if (args_.packages == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Guid fields[] = {editor::detail::FindDeclaredFieldId(GeneratedType<PlantGraph>::Schema(),
                                                               ParametersFieldName)};
    editor::CommandHeader header;
    header.document = args_.document->Id();
    const editor::CommandResult done = args_.commands->EditFields(
        header, Span<const ObjectHandle>(&args_.graph, 1), fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [this, &edit](ObjectHandle object, uint32) noexcept {
                bool isChanged = false;
                auto written = editor::WriteObject<PlantGraph>(
                    args_.packages->Registry(), args_.packages->Access(), object,
                    [&](PlantGraph& graph) noexcept {
                        auto changed = edit.Execute(graph);
                        isChanged = changed && changed.Value();
                        return changed ? Result<void>::Success()
                                       : Result<void>::Failure(changed.Error());
                    });
                return written ? Result<bool>::Success(isChanged)
                               : Result<bool>::Failure(written.Error());
            }),
        title.Source());
    return done.IsSuccess() ? Result<void>::Success() : Refused(done, title.Source());
}

bool PlantParameterEditing::RemoveNodes(const Delegate<void()>& removeNodes) noexcept {
    bool hasTargets = false;
    auto read = Read(
        Reader::CreateLambda([&hasTargets](Span<const PlantGraphParameter> parameters) noexcept {
            for (const PlantGraphParameter& parameter : parameters) {
                hasTargets = hasTargets || !parameter.targets.IsEmpty();
            }

            return Result<void>::Success();
        }));
    if (!read || !hasTargets) {
        return false;
    }

    editor::CommandHeader header;
    header.document = args_.document->Id();
    const editor::CommandResult begun =
        args_.commands->BeginTransaction(header, DeleteNodesTitle.Source());
    if (!begun.IsSuccess()) {
        (void)Refused(begun, DeleteNodesTitle.Source());
        return true;
    }

    // 지운 뒤에 남은 노드를 본다. 접은 노드 안의 노드도 함께 없어지고, 지울 수 없는 노드는 남는다.
    removeNodes.Execute();
    editor::CommandResult last = begun;
    if (auto dropped = Change(DeleteNodesTitle, Edit::CreateLambda([](PlantGraph& graph) noexcept {
                                  return Result<bool>::Success(
                                      DropPlantParameterTargets(graph.parameters, graph.document));
                              }));
        !dropped) {
        // 노드를 지운 것은 남긴다. 남은 넣을 곳은 계산이 문제로 알린다.
        Log::Warning(LogPlantGraphEditor,
                     "The parameters of the deleted nodes were not disconnected ({Error})",
                     ErrorCodeName(dropped.Error()));
    }

    last = editor::FinishCommandScope(*args_.commands, header.document, begun.transactionId, last,
                                      DeleteNodesTitle.Source());
    if (!last.IsSuccess()) {
        (void)Refused(last, DeleteNodesTitle.Source());
    }

    return true;
}

bool PlantParameterEditing::NeedsPoll() const noexcept {
    return args_.document != nullptr && args_.document->Revision() != seenRevision_;
}

PlantParameterEditing::Seen PlantParameterEditing::Poll() noexcept {
    if (!NeedsPoll()) {
        return Seen::Nothing;
    }

    ContentHash rows{};
    ContentHash values{};
    if (auto read =
            Read(Reader::CreateLambda([&](Span<const PlantGraphParameter> parameters) noexcept {
                rows = HashPlantParameterRows(parameters);
                values = HashPlantParameterNumbers(parameters);
                return Result<void>::Success();
            }));
        !read) {
        // 다음 프레임에 다시 읽는다.
        return Seen::Nothing;
    }

    seenRevision_ = args_.document->Revision();
    const Seen seen = rows != seenRows_       ? Seen::Rows
                      : values != seenValues_ ? Seen::Values
                                              : Seen::Nothing;
    seenRows_ = rows;
    seenValues_ = values;
    return seen;
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
