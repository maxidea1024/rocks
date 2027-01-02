#include <Core/Text/StringBuilder.h>
#include <PlantGraphTools/Parameters/PlantParameterList.h>

namespace rocks::plant {

namespace {

bool IsSamePath(Span<const PropertyBindingSegment> left,
                Span<const PropertyBindingSegment> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (left[at].field != right[at].field) {
            return false;
        }
    }

    return true;
}

bool HoldsNode(const nodegraph::GraphDocument& document, const Guid& wanted) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == wanted) {
                return true;
            }
        }
    }

    return false;
}

// except가 아닌 값 가운데 이름이 name인 것이 있는지다.
bool IsNameTaken(Span<const PlantGraphParameter> parameters, StringView name,
                 usize except) noexcept {
    for (usize at = 0; at < parameters.Size(); ++at) {
        if (at != except && parameters[at].name.View() == name) {
            return true;
        }
    }

    return false;
}

} // namespace

PlantParameterPlace FindPlantParameter(Span<const PlantGraphParameter> parameters, const Guid& node,
                                       Span<const PropertyBindingSegment> path) noexcept {
    for (usize parameter = 0; parameter < parameters.Size(); ++parameter) {
        const Span<const PlantParameterTarget> targets = parameters[parameter].targets.View();
        for (usize target = 0; target < targets.Size(); ++target) {
            if (targets[target].node == node && IsSamePath(targets[target].path.View(), path)) {
                return {parameter, target};
            }
        }
    }

    return {};
}

Result<void> AddPlantParameter(Array<PlantGraphParameter>& parameters,
                               PlantGraphParameter&& parameter) noexcept {
    StringBuilder name(parameters.GetAllocator());
    auto named = name.TryAppend(parameter.name.View());
    for (usize number = 2; named && IsNameTaken(parameters.View(), name.View(), parameters.Size());
         ++number) {
        name.Clear();
        named = name.TryAppendFormat("{} {}", parameter.name, number);
    }

    named = named ? parameter.name.TryAssign(name.View()) : Move(named);
    return named ? parameters.TryPushBack(Move(parameter)) : Move(named);
}

Result<void> RenamePlantParameter(Array<PlantGraphParameter>& parameters, usize index,
                                  StringView name) noexcept {
    const StringView trimmed = name.TrimAscii();
    if (index >= parameters.Size() || trimmed.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsNameTaken(parameters.View(), trimmed, index)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return parameters[index].name.TryAssign(trimmed);
}

Result<void> ConnectPlantParameter(Array<PlantGraphParameter>& parameters, const Guid& id,
                                   const Guid& node,
                                   Span<const PropertyBindingSegment> path) noexcept {
    if (FindPlantParameter(parameters.View(), node, path).IsFound()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    for (PlantGraphParameter& parameter : parameters) {
        if (parameter.id != id) {
            continue;
        }

        PlantParameterTarget target(parameter.targets.GetAllocator());
        target.node = node;
        target.atMinimum = parameter.minimum;
        target.atMaximum = parameter.maximum;
        auto added = target.path.TryAppend(path);
        return added ? parameter.targets.TryPushBack(Move(target)) : Move(added);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

bool DropPlantParameterTargets(Array<PlantGraphParameter>& parameters,
                               const nodegraph::GraphDocument& document) noexcept {
    bool isChanged = false;
    for (PlantGraphParameter& parameter : parameters) {
        for (usize at = parameter.targets.Size(); at > 0; --at) {
            if (!HoldsNode(document, parameter.targets[at - 1].node)) {
                // 있는 자리라 실패하지 않는다.
                (void)parameter.targets.TryRemoveAt(at - 1);
                isChanged = true;
            }
        }
    }

    return isChanged;
}

bool CanSetPlantField(PlantParameterType parameter, PlantParameterType field) noexcept {
    return parameter == field ||
           (parameter == PlantParameterType::Integer && field == PlantParameterType::Number);
}

} // namespace rocks::plant
