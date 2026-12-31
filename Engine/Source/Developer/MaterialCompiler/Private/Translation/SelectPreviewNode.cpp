#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/NodePropertyReader.h>

#include "FunctionNodeNames.h"
#include "LoweringContext.h"
#include "PreviewColor.h"
#include "Translator.h"

// 노드 미리보기 번역의 그래프다(Docs/Design/MaterialEditor 12.5b절 MED42). 출력 노드의 연결을 모두
// 떼고 고른 노드의 첫 출력을 previewRoot의 핀에 잇는다. 그 노드의 상류만 남긴다. 그래서 그래프의
// 다른 곳이 틀려도 이 노드의 그림은 나온다. 함수의 출력 노드에는 출력 핀이 없으므로 그 입력에 이은
// 값을 보인다(15.6절 — 함수 창의 임시 머티리얼). 결과 노드도 previewPin을 주면 그렇다.
namespace rocks::material::detail {

namespace {

// 노드마다 들어오는 간선의 연결 목록이다. 값은 간선 번호 + 1이고 0이면 끝이다.
struct IncomingEdges {
    explicit IncomingEdges(Allocator& allocator) noexcept
        : nodes(allocator), first(allocator), next(allocator) {
    }

    Result<void> Build(const nodegraph::Graph& graph) noexcept {
        if (auto sized = first.TryResize(graph.nodes.Size()); !sized) {
            return sized;
        }

        if (auto sized = next.TryResize(graph.edges.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < graph.nodes.Size(); ++index) {
            first[index] = 0;
            if (auto added = nodes.InsertOrAssign(graph.nodes[index].id, index); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        for (usize index = 0; index < graph.edges.Size(); ++index) {
            next[index] = 0;
            if (const usize* target = nodes.Find(graph.edges[index].toNode)) {
                next[index] = first[*target];
                first[*target] = index + 1;
            }
        }

        return Result<void>::Success();
    }

    HashMap<Guid, usize> nodes;
    Array<usize> first;
    Array<usize> next;
};

// 미리보는 값을 잇는 출력 노드의 핀이다.
StringView PreviewRootPin(MaterialPreviewRoot root) noexcept {
    switch (root) {
    case MaterialPreviewRoot::Color:
        return "EmissiveColor";
    case MaterialPreviewRoot::Attributes:
        return "Attributes";
    case MaterialPreviewRoot::Surface:
        return "Surface";
    }

    return "EmissiveColor";
}

} // namespace

bool Translator::IsPreviewInput(const nodegraph::GraphNode& consumer) const noexcept {
    return !(input_.previewNode == Guid{}) && input_.previewRoot == MaterialPreviewRoot::Color &&
           outputNode_ != nullptr && consumer.id == outputNode_->id;
}

Result<IrValueId> Translator::PreviewInput(LoweringContext& context, IrValueId value) noexcept {
    if (previewIsShadingModel_) {
        // shading model은 색이 없다(UE UMaterialExpressionShadingModel::CompilePreview).
        out_.previewComponents = 1;
        return context.Zero(IrFloat(3));
    }

    const IrType type = context.TypeOf(value);
    out_.previewRoot = type.IsSurface()      ? MaterialPreviewRoot::Surface
                       : type.IsAttributes() ? MaterialPreviewRoot::Attributes
                                             : MaterialPreviewRoot::Color;
    return PreviewColorOf(context, value, input_.previewAttribute, out_.previewComponents);
}

Result<void> Translator::CheckPreviewShown() noexcept {
    if (input_.previewNode == Guid{} || input_.previewRoot != MaterialPreviewRoot::Color ||
        errorCount_ != 0 || out_.previewComponents != 0) {
        return Result<void>::Success();
    }

    const nodegraph::GraphNode* node = FindNode(input_.previewNode);
    return Report(nodegraph::GraphDiagnosticSeverity::Error, MaterialDiagnosticCode::MissingInput,
                  input_.previewNode, Name(),
                  node != nullptr && node->enableState == nodegraph::NodeEnableState::Disabled
                      ? StringView("The node is disabled")
                      : StringView("The node has no value to show"));
}

Result<bool> Translator::FirstOutputPin(const nodegraph::GraphNode& node, Name& pin) noexcept {
    auto rerouteType = input_.names.TryFind(nodegraph::RerouteNodeTypeName);
    if (rerouteType && node.type == rerouteType.Value()) {
        // 공통 재경유는 머티리얼 노드 정의가 없다.
        auto name = input_.names.TryIntern(nodegraph::ReroutePinOut);
        if (!name) {
            return Result<bool>::Failure(name.Error());
        }

        pin = name.Value();
        return Result<bool>::Success(true);
    }

    const MaterialNodeDefinition* definition = input_.catalog.Find(node.type);
    if (definition == nullptr) {
        return Result<bool>::Success(false);
    }

    for (const MaterialPinDefinition& item : definition->pins) {
        if (item.direction == nodegraph::PinDirection::Output) {
            auto name = input_.names.TryIntern(item.key);
            if (!name) {
                return Result<bool>::Failure(name.Error());
            }

            pin = name.Value();
            return Result<bool>::Success(true);
        }
    }

    if (definition->dynamicPins == nullptr) {
        return Result<bool>::Success(false);
    }

    nodegraph::PinList pins(allocator_);
    const nodegraph::DynamicPinsInput input{input_.document, *graph_, node, input_.names};
    if (auto computed = definition->dynamicPins(input, pins); !computed) {
        // 속성을 읽지 못한 노드에는 출력이 없다.
        return computed.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(computed.Error())
                                                          : Result<bool>::Success(false);
    }

    for (const nodegraph::PinDescriptor& item : pins.View()) {
        if (item.direction == nodegraph::PinDirection::Output) {
            pin = item.key;
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

bool Translator::IsFunctionOutputNode(const nodegraph::GraphNode& node) const noexcept {
    for (const StringView name : {FunctionOutputTypeName, LayerOutputTypeName}) {
        auto type = input_.names.TryFind(name);
        if (type && node.type == type.Value()) {
            return true;
        }
    }

    return false;
}

Result<void> Translator::ReportEmptyFunctionOutput(const nodegraph::GraphNode& node) noexcept {
    SystemAllocator scratch;
    StringView name;
    const MaterialNodeDefinition* definition = input_.catalog.Find(node.type);
    Result<nodegraph::NodePropertyReader> opened =
        definition != nullptr && definition->propertiesSchema != nullptr
            ? nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(),
                                                  definition->propertiesSchema())
            : Result<nodegraph::NodePropertyReader>::Failure(ErrorCode::NotFound);
    if (opened) {
        auto text = opened.Value().ReadText("outputName");
        name = text ? text.Value() : StringView();
    }

    // UE UMaterialExpressionFunctionOutput::Compile의 문구다(ME:16999).
    String message(scratch);
    for (const StringView part : {StringView("Missing function output '"), name, StringView("'")}) {
        if (auto built = message.TryAppend(part); !built) {
            return built;
        }
    }

    return Report(nodegraph::GraphDiagnosticSeverity::Error, MaterialDiagnosticCode::MissingInput,
                  node.id, Name(), message.View());
}

Result<bool> Translator::ShowsShadingModel(const nodegraph::GraphNode& node, Name pin) noexcept {
    auto rerouteType = input_.names.TryFind(nodegraph::RerouteNodeTypeName);
    auto declarationType = input_.names.TryFind(NamedRerouteDeclarationTypeName);
    auto usageType = input_.names.TryFind(NamedRerouteUsageTypeName);
    const nodegraph::GraphNode* at = &node;
    const auto nodeOf = [this](Guid id) noexcept -> const nodegraph::GraphNode* {
        for (const nodegraph::GraphNode& item : graph_->nodes) {
            if (item.id == id) {
                return &item;
            }
        }

        return nullptr;
    };

    // 재경유를 거슬러 값을 만드는 핀을 찾는다. 순환이면 노드 수에서 멈춘다(번역이 진단한다).
    for (usize step = 0; step <= graph_->nodes.Size() && at != nullptr; ++step) {
        if (usageType && at->type == usageType.Value()) {
            at = nodeOf(ReadRerouteDeclaration(*at));
            continue;
        }

        const bool isReroute = (rerouteType && at->type == rerouteType.Value()) ||
                               (declarationType && at->type == declarationType.Value());
        if (!isReroute) {
            const MaterialNodeDefinition* definition = input_.catalog.Find(at->type);
            if (definition == nullptr) {
                return Result<bool>::Success(false);
            }

            for (const MaterialPinDefinition& item : definition->pins) {
                auto key = input_.names.TryFind(item.key);
                if (key && key.Value() == pin &&
                    item.direction == nodegraph::PinDirection::Output) {
                    return Result<bool>::Success(item.type == MaterialPinType::ShadingModel);
                }
            }

            return Result<bool>::Success(false);
        }

        const nodegraph::GraphNode* next = nullptr;
        for (const nodegraph::GraphEdge& edge : graph_->edges) {
            if (edge.toNode == at->id) {
                next = nodeOf(edge.fromNode);
                pin = edge.fromPin;
                break;
            }
        }

        at = next;
    }

    return Result<bool>::Success(false);
}

bool Translator::IsNodeOfDocument(Guid id) const noexcept {
    for (const nodegraph::Graph& graph : input_.document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return true;
            }
        }
    }

    return false;
}

Result<bool> Translator::SelectPreviewNode(const nodegraph::FlattenProblem& problem) noexcept {
    const bool isFlat = problem.kind == nodegraph::FlattenProblemKind::None;
    const auto reportFlatten = [&]() noexcept {
        auto reported = ReportFlattenProblem(problem);
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    };
    SystemAllocator scratch;
    IncomingEdges incoming(scratch);
    if (auto built = incoming.Build(*graph_); !built) {
        return Result<bool>::Failure(built.Error());
    }

    auto outputType = input_.names.TryFind(MaterialOutputNodeTypeName);
    const nodegraph::GraphNode* output = nullptr;
    for (const nodegraph::GraphNode& node : graph_->nodes) {
        if (outputType && output == nullptr && node.type == outputType.Value()) {
            output = &node;
        }
    }

    const usize* previewed = incoming.nodes.Find(input_.previewNode);
    if (previewed == nullptr && !isFlat && IsNodeOfDocument(input_.previewNode)) {
        // 펼치지 못한 하위 그래프 안의 노드다.
        return reportFlatten();
    }

    auto shownPin = input_.names.TryIntern(PreviewRootPin(input_.previewRoot));
    if (!shownPin) {
        return Result<bool>::Failure(shownPin.Error());
    }

    Name pin;
    Guid source = input_.previewNode;
    Result<bool> hasOutput = Result<bool>::Success(false);
    if (previewed != nullptr && output != nullptr &&
        IsFunctionOutputNode(graph_->nodes[*previewed])) {
        const nodegraph::GraphNode& node = graph_->nodes[*previewed];
        const usize edge = incoming.first[*previewed];
        previewed = edge != 0 ? incoming.nodes.Find(graph_->edges[edge - 1].fromNode) : nullptr;
        if (previewed == nullptr) {
            auto reported = ReportEmptyFunctionOutput(node);
            return reported ? Result<bool>::Success(false)
                            : Result<bool>::Failure(reported.Error());
        }

        source = graph_->edges[edge - 1].fromNode;
        pin = graph_->edges[edge - 1].fromPin;
        hasOutput = Result<bool>::Success(true);
    } else if (previewed != nullptr && output != nullptr && input_.previewNode == output->id &&
               !input_.previewPin.IsEmpty()) {
        auto shown = input_.names.TryFind(input_.previewPin);
        usize edge = incoming.first[*previewed];
        while (edge != 0 && !(shown && graph_->edges[edge - 1].toPin == shown.Value())) {
            edge = incoming.next[edge - 1];
        }

        previewed = edge != 0 ? incoming.nodes.Find(graph_->edges[edge - 1].fromNode) : nullptr;
        if (previewed == nullptr) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        source = graph_->edges[edge - 1].fromNode;
        pin = graph_->edges[edge - 1].fromPin;
        hasOutput = Result<bool>::Success(true);
    } else if (previewed != nullptr && output != nullptr) {
        hasOutput = FirstOutputPin(graph_->nodes[*previewed], pin);
    }

    if (!hasOutput) {
        return hasOutput;
    }

    if (!hasOutput.Value()) {
        if (output == nullptr || input_.previewNode == output->id ||
            !IsNodeOfDocument(input_.previewNode)) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        // 종류를 모르거나 속성을 읽지 못해 핀이 없는 노드, 펼치면서 사라진 접힌 노드와 그
        // 경계다.
        auto reported =
            Report(nodegraph::GraphDiagnosticSeverity::Error, MaterialDiagnosticCode::MissingInput,
                   input_.previewNode, Name(), "The node has no output to show");
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    }

    auto isShadingModel = ShowsShadingModel(graph_->nodes[*previewed], pin);
    if (!isShadingModel) {
        return isShadingModel;
    }

    previewIsShadingModel_ = isShadingModel.Value();

    // 고른 노드에서 간선과 이름 있는 재경유를 거슬러 닿는 노드를 모은다.
    Array<bool> reached(scratch);
    Array<usize> pending(scratch);
    if (auto sized = reached.TryResize(graph_->nodes.Size()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    for (bool& mark : reached) {
        mark = false;
    }

    const auto reach = [&](Guid id) noexcept -> Result<void> {
        const usize* index = incoming.nodes.Find(id);
        if (index == nullptr || reached[*index]) {
            return Result<void>::Success();
        }

        reached[*index] = true;
        return pending.TryPushBack(*index);
    };
    if (auto added = reach(source); !added) {
        return Result<bool>::Failure(added.Error());
    }

    auto usageType = input_.names.TryFind(NamedRerouteUsageTypeName);
    auto collapsedType = input_.names.TryFind(nodegraph::CollapsedNodeTypeName);
    while (!pending.IsEmpty()) {
        const usize at = pending[pending.Size() - 1];
        if (auto removed = pending.TryRemoveAt(pending.Size() - 1); !removed) {
            return Result<bool>::Failure(removed.Error());
        }

        for (usize edge = incoming.first[at]; edge != 0; edge = incoming.next[edge - 1]) {
            if (auto added = reach(graph_->edges[edge - 1].fromNode); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }

        const nodegraph::GraphNode& node = graph_->nodes[at];
        if (!isFlat && collapsedType && node.type == collapsedType.Value()) {
            // 펼치지 못한 그래프의 접힌 노드에 닿는다. 닿지 않으면 그 문제는 이 그림과 무관하다.
            return reportFlatten();
        }

        if (usageType && node.type == usageType.Value()) {
            if (auto added = reach(ReadRerouteDeclaration(node)); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }
    }

    preview_.id = graph_->id;
    for (usize index = 0; index < graph_->nodes.Size(); ++index) {
        const nodegraph::GraphNode& node = graph_->nodes[index];
        const bool isOutput = node.id == output->id;
        if (!reached[index] && !isOutput) {
            continue;
        }

        nodegraph::GraphNode copy(allocator_);
        if (auto cloned = nodegraph::CloneGraphNode(node, copy); !cloned) {
            return Result<bool>::Failure(cloned.Error());
        }

        if (isOutput) {
            // 출력 핀에 적은 값은 미리보는 노드의 것이 아니다.
            copy.inputDefaults.Clear();
        }

        if (auto added = preview_.nodes.TryPushBack(Move(copy)); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    for (const nodegraph::GraphEdge& edge : graph_->edges) {
        const usize* target = incoming.nodes.Find(edge.toNode);
        if (target == nullptr || !reached[*target] || edge.toNode == output->id) {
            continue;
        }

        if (auto added = preview_.edges.TryPushBack(edge); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    nodegraph::GraphEdge shown;
    shown.fromNode = source;
    shown.fromPin = pin;
    shown.toNode = output->id;
    shown.toPin = shownPin.Value();
    if (auto added = preview_.edges.TryPushBack(shown); !added) {
        return Result<bool>::Failure(added.Error());
    }

    graph_ = &preview_;
    return Result<bool>::Success(true);
}

} // namespace rocks::material::detail
