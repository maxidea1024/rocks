#include "ControlRigGraphTypes.h"

#include "ControlRigAnyResolver.h"

#include <ControlRigTools/ControlRigAnyType.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Optional.h>
#include <NodeGraph/GraphFlatten.h>

namespace rocks {

Result<nodegraph::PinTypeId> ControlRigGraphTypes::TypeOf(Guid node, Name pin) noexcept {
    using Found = Result<nodegraph::PinTypeId>;
    constexpr nodegraph::PinTypeId Unknown = nodegraph::UnresolvedPinType;
    if (!isOpened_) {
        auto document = library_.OpenMain();
        if (!document) {
            return Found::Failure(document.Error());
        }

        Array<nodegraph::FlattenProblem> problems(scratch_);
        auto graph = library_.OpenGraph(*document.Value(), context_, problems);
        if (!graph) {
            return Found::Failure(graph.Error());
        }

        graph_ = graph.Value();
        isOpened_ = true;
    }

    const uint32 index = graph_ != nullptr ? graph_->IndexOf(node) : ControlRigCompileGraph::NoNode;
    if (index == ControlRigCompileGraph::NoNode) {
        return Found::Success(nodegraph::PinTypeId(Unknown));
    }

    nodegraph::PinList pins(scratch_);
    if (auto collected =
            graph_->View().CollectPins(graph_->Source(), graph_->Source().nodes[index], pins);
        !collected) {
        return collected.Error() == ErrorCode::OutOfMemory
                   ? Found::Failure(collected.Error())
                   : Found::Success(nodegraph::PinTypeId(Unknown));
    }

    const nodegraph::PinDescriptor* const found = pins.Find(pin);
    if (found == nullptr || !IsRigAnyPinType(found->type)) {
        const bool isKnown = found != nullptr && IsRigValuePinType(found->type) &&
                             !IsRigUnknownEnumPinType(found->type);
        return Found::Success(isKnown ? nodegraph::PinTypeId(found->type)
                                      : nodegraph::PinTypeId(Unknown));
    }

    ControlRigAnyType type(scratch_);
    const Optional<ControlRigPendingEdge> none{};
    if (auto resolved = ResolveControlRigAnyType(graph_->View(), graph_->Source(), input_.catalog,
                                                 node, none, scratch_, type);
        !resolved) {
        return Found::Failure(resolved.Error());
    }

    return Found::Success(type.PinType(node, found->type));
}

} // namespace rocks
