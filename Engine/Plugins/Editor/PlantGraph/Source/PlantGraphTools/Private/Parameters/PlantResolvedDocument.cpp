#include "../Subgraph/PlantSubgraphOpener.h"
#include "PlantParameterApplying.h"
#include "PlantParameterWriter.h"

#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Math/MathUtility.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlantGraphTools/Parameters/PlantResolvedDocument.h>

namespace rocks::plant {

namespace {

constexpr StringView PeekIdDomain = "Rocks.PlantGraph.SubgraphPeek.v1";

bool UsesNumber(PlantParameterType type) noexcept {
    return type != PlantParameterType::Mesh && type != PlantParameterType::Material;
}

bool HasRange(PlantParameterType type) noexcept {
    return type == PlantParameterType::Number || type == PlantParameterType::Integer;
}

bool IsSamePlace(const PlantParameterTarget& left, const PlantParameterTarget& right) noexcept {
    if (left.node != right.node || left.path.Size() != right.path.Size()) {
        return false;
    }

    for (usize at = 0; at < left.path.Size(); ++at) {
        if (left.path[at].field != right.path[at].field) {
            return false;
        }
    }

    return true;
}

// parameters[parameter]의 target번째보다 앞에 같은 필드에 넣는 것이 있는지다.
bool IsTaken(Span<const PlantGraphParameter> parameters, usize parameter, usize target) noexcept {
    const PlantParameterTarget& place = parameters[parameter].targets[target];
    for (usize at = 0; at <= parameter; ++at) {
        const Span<const PlantParameterTarget> others = parameters[at].targets.View();
        const usize count = at == parameter ? target : others.Size();
        for (usize other = 0; other < count; ++other) {
            if (IsSamePlace(others[other], place)) {
                return true;
            }
        }
    }

    return false;
}

const PlantParameterOverride* FindOverride(Span<const PlantParameterOverride> overrides,
                                           const Guid& id) noexcept {
    for (const PlantParameterOverride& value : overrides) {
        if (value.id == id) {
            return &value;
        }
    }

    return nullptr;
}

struct FoundNode {
    nodegraph::GraphNode* node = nullptr;
    Guid graph{};
};

FoundNode FindParameterNode(nodegraph::GraphDocument& document, const Guid& id) noexcept {
    for (nodegraph::Graph& graph : document.graphs) {
        for (nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return {&node, graph.id};
            }
        }
    }

    return {};
}

// 값 하나를 모든 곳에 넣는다. 잘못은 problems에 더한다.
struct ParameterApplier {
    Result<void> Apply(usize index) noexcept {
        const PlantGraphParameter& parameter = parameters[index];
        const PlantParameterOverride* replaced = FindOverride(overrides, parameter.id);
        if (replaced != nullptr && replaced->type != parameter.type) {
            replaced = nullptr;
            if (auto added = Report(parameter, PlantGraphProblemKind::ParameterTypeChanged);
                !added) {
                return added;
            }
        }

        double number = replaced != nullptr ? replaced->number : parameter.number;
        if (UsesNumber(parameter.type) && !math::IsFinite(number)) {
            return Report(parameter, PlantGraphProblemKind::BadParameter);
        }

        if (HasRange(parameter.type)) {
            if (!math::IsFinite(parameter.minimum) || !math::IsFinite(parameter.maximum) ||
                parameter.minimum > parameter.maximum) {
                return Report(parameter, PlantGraphProblemKind::BadParameter);
            }

            if (number < parameter.minimum || number > parameter.maximum) {
                number = number < parameter.minimum ? parameter.minimum : parameter.maximum;
                if (auto added = Report(parameter, PlantGraphProblemKind::ParameterOutOfRange);
                    !added) {
                    return added;
                }
            }
        }

        const PlantParameterValue value{parameter, number,
                                        replaced != nullptr ? replaced->object : parameter.object};
        for (usize at = 0; at < parameter.targets.Size(); ++at) {
            const PlantParameterTarget& target = parameter.targets[at];
            const FoundNode found = FindParameterNode(document, target.node);
            const PlantNodeType* const type =
                found.node != nullptr ? nodes.Catalog().Find(found.node->type) : nullptr;
            auto kind = PlantGraphProblemKind::BadParameter;
            if (type != nullptr && !IsTaken(parameters, index, at)) {
                auto written = writer.Write(value, target, *type, *found.node);
                if (!written) {
                    return Result<void>::Failure(written.Error());
                }

                kind = written.Value();
            }

            if (kind == PlantGraphProblemKind::None) {
                continue;
            }

            if (auto added = Report(parameter, kind, target.node, found.graph); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Report(const PlantGraphParameter& parameter, PlantGraphProblemKind kind,
                        Guid node = {}, Guid graph = {}) noexcept {
        PlantGraphProblem problem{.kind = kind, .node = node, .graph = graph};
        problem.parameter = parameter.id;
        hasFailed = hasFailed || !problem.IsWarning();
        return problems.TryPushBack(problem);
    }

    const PlantGraphNodeRegistry& nodes;
    nodegraph::GraphDocument& document;
    Span<const PlantGraphParameter> parameters;
    Span<const PlantParameterOverride> overrides;
    Array<PlantGraphProblem>& problems;
    PlantParameterWriter writer;
    bool hasFailed = false;
};

} // namespace

Result<void> ApplyPlantParameters(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                                  const ObjectAccessContext& access,
                                  const nodegraph::GraphDocument& document,
                                  Span<const PlantGraphParameter> parameters,
                                  Span<const PlantParameterOverride> overrides,
                                  Array<PlantGraphProblem>& problems,
                                  nodegraph::GraphDocument& out) noexcept {
    Allocator& allocator = out.graphs.GetAllocator();
    nodegraph::GraphDocument resolved(allocator);
    if (auto cloned = nodegraph::CloneGraphDocument(document, resolved); !cloned) {
        return cloned;
    }

    ParameterApplier applier{nodes,     resolved, parameters,
                             overrides, problems, PlantParameterWriter(allocator, objects, access)};
    for (usize at = 0; at < parameters.Size(); ++at) {
        if (auto applied = applier.Apply(at); !applied) {
            return applied;
        }
    }

    if (applier.hasFailed) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = Move(resolved);
    return Result<void>::Success();
}

PlantResolvedDocument::PlantResolvedDocument(Allocator& allocator) noexcept
    : allocator_(allocator), document_(allocator), origins_(allocator) {
}

Result<void> PlantResolvedDocument::Build(
    const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects, const ObjectAccessContext& access,
    const nodegraph::GraphDocument& document, Span<const PlantGraphParameter> parameters,
    Span<const PlantParameterOverride> overrides, Array<PlantGraphProblem>& problems) noexcept {
    document_ = nodegraph::GraphDocument(allocator_);
    origins_ = PlantNodeOrigins(allocator_);
    return ApplyPlantParameters(nodes, objects, access, document, parameters, overrides, problems,
                                document_);
}

Result<void> PlantResolvedDocument::OpenSubgraphs(const PlantGraphNodeRegistry& nodes,
                                                  ObjectRegistry& objects,
                                                  const ObjectAccessContext& access, AssetId self,
                                                  PlantSubgraphSource& source,
                                                  Array<PlantGraphProblem>& problems) noexcept {
    PlantSubgraphOpener opener({nodes, objects, access, source, document_, origins_, problems});
    auto opened = opener.Run(self);
    if (!opened) {
        document_ = nodegraph::GraphDocument(allocator_);
        origins_ = PlantNodeOrigins(allocator_);
    }

    return opened;
}

Result<Guid> PlantResolvedDocument::AddPeek(const PlantGraphNodeRegistry& nodes, const Guid& node,
                                            Name pin) noexcept {
    using Made = Result<Guid>;
    auto in = nodes.Names().TryIntern(nodegraph::ReroutePinIn);
    if (!in) {
        return Made::Failure(in.Error());
    }

    for (nodegraph::Graph& graph : document_.graphs) {
        for (const nodegraph::GraphNode& found : graph.nodes) {
            if (found.id != node) {
                continue;
            }

            nodegraph::GraphNode peek(allocator_);
            peek.id = DeriveGuid(PeekIdDomain, node, node);
            peek.type = nodes.Registry().RerouteType();
            peek.typeSchemaVersion = nodegraph::RerouteSchemaVersion;
            nodegraph::GraphEdge edge;
            edge.fromNode = node;
            edge.fromPin = pin;
            edge.toNode = peek.id;
            edge.toPin = in.Value();
            const Guid id = peek.id;
            auto added = graph.edges.TryPushBack(edge);
            added = added ? graph.nodes.TryPushBack(Move(peek)) : Move(added);
            return added ? Made::Success(id) : Made::Failure(added.Error());
        }
    }

    return Made::Failure(ErrorCode::NotFound);
}

Result<void> PlantResolvedDocument::SetMaterial(const PlantGraphNodeRegistry& nodes,
                                                ObjectRegistry& objects,
                                                const ObjectAccessContext& access, const Guid& node,
                                                const Guid& field, AssetId material) noexcept {
    const FoundNode found = FindParameterNode(document_, node);
    const PlantNodeType* const type =
        found.node != nullptr ? nodes.Catalog().Find(found.node->type) : nullptr;
    if (type == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    PlantGraphParameter parameter(allocator_);
    parameter.type = PlantParameterType::Material;
    PlantParameterTarget target(allocator_);
    target.node = node;
    PropertyBindingSegment segment;
    segment.field = field;
    auto step = parameter.object.TryAssign(material, StringView());
    if (step) {
        step = target.path.TryPushBack(segment);
    }

    if (!step) {
        return step;
    }

    const PlantParameterWriter writer(allocator_, objects, access);
    auto written = writer.Write({parameter, 0.0, parameter.object}, target, *type, *found.node);
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    return written.Value() == PlantGraphProblemKind::None
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::plant
