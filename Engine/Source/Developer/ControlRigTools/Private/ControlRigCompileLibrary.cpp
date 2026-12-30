#include "ControlRigCompileLibrary.h"

#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFunctionSource.h>
#include <Core/Move.h>
#include <NodeGraph/GraphValidation.h>

namespace rocks {

const nodegraph::GraphDocument*
ControlRigCompileLibrary::Find(Guid rig, const ControlRigCompileDocument& from) const noexcept {
    if (rig == Guid{} || rig == from.Asset()) {
        return &from.Source();
    }

    // 부른 rig를 되부르는 함수도 지금 컴파일하는 문서를 본다.
    if (rig == input_.asset) {
        return &input_.document;
    }

    return input_.functions != nullptr ? input_.functions->Find(rig) : nullptr;
}

Result<const ControlRigCompileDocument*>
ControlRigCompileLibrary::Add(const nodegraph::GraphDocument& document, Guid asset) noexcept {
    using Added = Result<const ControlRigCompileDocument*>;
    auto made =
        UniquePtr<ControlRigCompileDocument>::TryMake(allocator_, document, asset, allocator_);
    if (!made) {
        return Added::Failure(made.Error());
    }

    if (auto prepared = made.Value()->Prepare(*this); !prepared) {
        return Added::Failure(prepared.Error());
    }

    const ControlRigCompileDocument* const added = made.Value().Get();
    auto pushed = documents_.TryPushBack(Move(made.Value()));
    return pushed ? Added::Success(added) : Added::Failure(pushed.Error());
}

Result<const ControlRigCompileDocument*> ControlRigCompileLibrary::OpenMain() noexcept {
    return Add(input_.document, input_.asset);
}

Result<const ControlRigCompileDocument*>
ControlRigCompileLibrary::Open(Guid rig, const ControlRigCompileDocument& from) noexcept {
    using Opened = Result<const ControlRigCompileDocument*>;
    const Guid asset = rig == Guid{} ? from.Asset() : rig;
    for (const UniquePtr<ControlRigCompileDocument>& document : documents_) {
        if (document->Asset() == asset) {
            return Opened::Success(document.Get());
        }
    }

    const nodegraph::GraphDocument* const found = Find(rig, from);
    if (found == nullptr || !(found->domain == input_.catalog.Domain())) {
        return Opened::Success(nullptr);
    }

    nodegraph::GraphViolationList violations(allocator_);
    if (auto valid = nodegraph::ValidateGraphDocument(*found, nullptr, input_.registry, allocator_,
                                                      violations);
        !valid) {
        return valid.Error() == ErrorCode::InvalidArgument ? Opened::Success(nullptr)
                                                           : Opened::Failure(valid.Error());
    }

    return Add(*found, asset);
}

const ControlRigCompileGraph*
ControlRigCompileLibrary::FindGraph(const ControlRigCompileDocument& document,
                                    Guid graph) const noexcept {
    for (const UniquePtr<ControlRigCompileGraph>& opened : graphs_) {
        if (&opened->Document() == &document && opened->Id() == graph) {
            return opened.Get();
        }
    }

    return nullptr;
}

Result<const ControlRigCompileGraph*>
ControlRigCompileLibrary::OpenGraph(const ControlRigCompileDocument& document, Guid graph,
                                    nodegraph::FlattenProblem& problem) noexcept {
    using Opened = Result<const ControlRigCompileGraph*>;
    if (const ControlRigCompileGraph* const opened = FindGraph(document, graph)) {
        return Opened::Success(opened);
    }

    auto made = UniquePtr<ControlRigCompileGraph>::TryMake(allocator_, document, graph, allocator_);
    if (!made) {
        return Opened::Failure(made.Error());
    }

    if (auto prepared = made.Value()->Prepare(input_.registry, problem); !prepared) {
        return Opened::Failure(prepared.Error());
    }

    if (problem.kind != nodegraph::FlattenProblemKind::None) {
        return Opened::Success(nullptr);
    }

    const ControlRigCompileGraph* const added = made.Value().Get();
    auto pushed = graphs_.TryPushBack(Move(made.Value()));
    return pushed ? Opened::Success(added) : Opened::Failure(pushed.Error());
}

} // namespace rocks
