#include "Translator.h"

#include "LoweringContext.h"
#include "ParameterValues.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialCompiler/MaterialCustomOutputs.h>
#include <MaterialCompiler/MaterialListedParameter.h>
#include <MaterialCompiler/MaterialStaticParameterValue.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/NodePropertyReader.h>

// 펼친 그래프에서 파라미터를 모으고 결과에 닿는 노드를 찾는다(Docs/Design/MaterialEditor 15.4절).
// 노드를 IR로 번역하지 않으므로 그래프에 오류가 있어도 목록이 나온다. static 값만 번역기의 값
// 규칙을 그대로 쓴다.
namespace rocks::material::detail {

namespace {

constexpr StringView StaticSwitchParameterType = "Material.StaticSwitchParameter";
constexpr StringView StaticSwitchType = "Material.StaticSwitch";
// 두 static 스위치의 핀 키다.
constexpr StringView StaticSwitchValuePin = "Value";
constexpr StringView StaticSwitchTruePin = "A";
constexpr StringView StaticSwitchFalsePin = "B";
// Masked로 바꾼 조합만 쓰는 결과 노드 핀이다.
constexpr StringView MaskPin = "OpacityMask";

bool SameOriginKey(const IrParameterOrigin& left, const IrParameterOrigin& right) noexcept {
    if (!(left.owner == right.owner) || !(left.parameterId == right.parameterId) ||
        left.scope != right.scope || !(left.layer == right.layer)) {
        return false;
    }

    return SameMaterialCallPath(left.callPath.View(), right.callPath.View());
}

// 문서 어느 그래프에든 있는 노드다(없으면 nullptr).
const nodegraph::GraphNode* FindDocumentNode(const nodegraph::GraphDocument& document,
                                             Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return &node;
            }
        }
    }

    return nullptr;
}

} // namespace

bool Translator::IsNodeType(const nodegraph::GraphNode& node, StringView type) const noexcept {
    auto name = input_.names.TryFind(type);
    return name && node.type == name.Value();
}

Result<void> Translator::AddReachSource(const nodegraph::GraphNode& consumer, StringView pin,
                                        Array<usize>& out) noexcept {
    auto name = input_.names.TryFind(pin);
    if (!name) {
        return name.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                   : Result<void>::Failure(name.Error());
    }

    const usize* edge = edges_.Find(PinKey{consumer.id, name.Value()});
    const usize* source = edge != nullptr ? ResolveSource(graph_->edges[*edge]) : nullptr;
    return source != nullptr ? out.TryPushBack(*source) : Result<void>::Success();
}

Result<bool> Translator::AddStaticSwitchSources(const nodegraph::GraphNode& node,
                                                Array<usize>& out) noexcept {
    const bool isParameter = IsNodeType(node, StaticSwitchParameterType);
    if (!isParameter && !IsNodeType(node, StaticSwitchType)) {
        return Result<bool>::Success(false);
    }

    const MaterialNodeDefinition* definition = input_.catalog.Find(node.type);
    if (definition == nullptr) {
        return Result<bool>::Success(false);
    }

    LoweringContext context(*this, node, *definition);
    bool value = false;
    bool isKnown = false;
    if (isParameter) {
        auto read = StaticBoolValue(context, isKnown);
        if (!read) {
            return Result<bool>::Failure(read.Error());
        }

        value = read.Value();
    } else {
        if (auto added = AddReachSource(node, StaticSwitchValuePin, out); !added) {
            return Result<bool>::Failure(added.Error());
        }

        auto connected = context.IsConnected(StaticSwitchValuePin);
        if (!connected) {
            return Result<bool>::Failure(connected.Error());
        }

        if (connected.Value()) {
            auto condition = context.Input(StaticSwitchValuePin);
            if (!condition) {
                return Result<bool>::Failure(condition.Error());
            }

            isKnown =
                condition.Value() != NoIrValue && context.ConstantBool(condition.Value(), value);
        } else {
            auto read = context.ReadBool("defaultValue", false, value);
            if (!read) {
                return read;
            }

            isKnown = read.Value();
        }
    }

    // 값을 모르면(그래프 오류) 두 쪽 다 따라간다.
    if (!isKnown || value) {
        if (auto added = AddReachSource(node, StaticSwitchTruePin, out); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (!isKnown || !value) {
        if (auto added = AddReachSource(node, StaticSwitchFalsePin, out); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(true);
}

Result<void> Translator::CollectReachSources(usize index, Array<usize>& out) noexcept {
    out.Clear();
    const nodegraph::GraphNode& node = graph_->nodes[index];
    const bool isEnabled = node.enableState != nodegraph::NodeEnableState::Disabled;
    if (isEnabled) {
        auto switched = AddStaticSwitchSources(node, out);
        if (!switched || switched.Value()) {
            return switched ? Result<void>::Success() : Result<void>::Failure(switched.Error());
        }

        // 부른 쪽이 이었으면 그 값만 쓴다. 아니면 함수 안의 Preview다.
        if (const PinKey* binding = functionInputs_.Find(node.id)) {
            const nodegraph::GraphNode* caller = FindNode(binding->node);
            if (caller != nullptr && HasConnection(*caller, binding->pin)) {
                const usize* source =
                    ResolveSource(graph_->edges[*edges_.Find(PinKey{caller->id, binding->pin})]);
                return source != nullptr ? out.TryPushBack(*source) : Result<void>::Success();
            }
        }
    }

    SystemAllocator scratch;
    Array<Dependency> dependencies(scratch);
    if (auto collected = CollectDependencies(index, false, dependencies); !collected) {
        return collected;
    }

    const LayerResult* layer = layers_.Find(node.id);
    for (const Dependency& dependency : dependencies) {
        // 레이어 노드의 입력은 레이어 함수가 읽는다(합성 간선). 활성 레이어가 없거나 구성이 틀렸을
        // 때만 그대로 나간다. 핀 이름이 없는 의존이 사슬의 끝이다.
        if (isEnabled && layer != nullptr && layer->valid && !layer->passThrough &&
            dependency.input.node == node.id && !dependency.input.pin.IsNone()) {
            continue;
        }

        if (auto added = out.TryPushBack(dependency.source); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<bool> Translator::MaskedVariantUsesPin(const nodegraph::GraphNode& output,
                                              StringView key) noexcept {
    if (key != MaskPin || input_.traits.domain != MaterialDomain::Surface ||
        input_.traits.blendMode != BlendMode::Opaque) {
        return Result<bool>::Success(false);
    }

    SystemAllocator scratch;
    Array<uint8> visited(scratch);
    Array<usize> pending(scratch);
    Array<Dependency> dependencies(scratch);
    if (auto sized = visited.TryResize(graph_->nodes.Size()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    if (auto started = AddReachSource(output, key, pending); !started) {
        return Result<bool>::Failure(started.Error());
    }

    while (!pending.IsEmpty()) {
        const usize index = pending.Last();
        if (auto shrunk = pending.TryResize(pending.Size() - 1); !shrunk) {
            return Result<bool>::Failure(shrunk.Error());
        }

        if (visited[index] != 0) {
            continue;
        }

        visited[index] = 1;
        const nodegraph::GraphNode& node = graph_->nodes[index];
        const MaterialNodeDefinition* definition = input_.catalog.Find(node.type);
        if (definition != nullptr && node.enableState != nodegraph::NodeEnableState::Disabled &&
            HasNodeFlag(definition->flags, MaterialNodeFlags::MasksOpaqueVariant)) {
            return Result<bool>::Success(true);
        }

        if (auto collected = CollectDependencies(index, false, dependencies); !collected) {
            return Result<bool>::Failure(collected.Error());
        }

        for (const Dependency& dependency : dependencies) {
            if (auto added = pending.TryPushBack(dependency.source); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }
    }

    return Result<bool>::Success(false);
}

Result<void> Translator::CollectReachStarts(Array<usize>& out) noexcept {
    const MaterialNodeDefinition* definition = input_.catalog.Find(outputNode_->type);
    if (definition == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const MaterialPinDefinition& pin : definition->pins) {
        if (!OutputPinActive(pin.key, nullptr)) {
            continue;
        }

        if (auto added = AddReachSource(*outputNode_, pin.key, out); !added) {
            return added;
        }
    }

    // custom 출력 노드도 뿌리다. MaterialSample 안의 것은 이 머티리얼의 출력이 아니다. 주 그래프에
    // 있는 함수의 출력 노드도 뿌리다: 함수를 보이는 임시 머티리얼이다(MaterialEditor 15.7절).
    for (usize index = 0; index < graph_->nodes.Size(); ++index) {
        const nodegraph::GraphNode& node = graph_->nodes[index];
        if (node.enableState == nodegraph::NodeEnableState::Disabled || IsSampledCopy(node.id)) {
            continue;
        }

        const MaterialNodeDefinition* found = input_.catalog.Find(node.type);
        const bool isCustomOutput =
            found != nullptr && IsMaterialCustomOutputNode(found->type, input_.nodes);
        if (isCustomOutput || (IsFunctionOutputNode(node) && !origins_.Contains(node.id))) {
            if (auto added = out.TryPushBack(index); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::CollectReachedNodes(ReachedNodes& out) noexcept {
    use_ = GraphUse::Reach;
    auto prepared = PrepareGraph();
    if (!prepared || !prepared.Value()) {
        return prepared ? Result<void>::Success() : Result<void>::Failure(prepared.Error());
    }

    out.isUnknown = hasFlattenProblem_;

    context_ = EvaluationContext::Pixel;
    SystemAllocator scratch;
    Array<usize> pending(scratch);
    Array<usize> sources(scratch);
    if (auto started = CollectReachStarts(pending); !started) {
        return started;
    }

    while (!pending.IsEmpty()) {
        const usize index = pending.Last();
        if (auto shrunk = pending.TryResize(pending.Size() - 1); !shrunk) {
            return shrunk;
        }

        const nodegraph::GraphNode& node = graph_->nodes[index];
        if (out.nodes.Contains(node.id)) {
            continue;
        }

        const LayerResult* layer = layers_.Find(node.id);
        const bool isBroken = layer != nullptr && !layer->valid &&
                              node.enableState != nodegraph::NodeEnableState::Disabled;
        if (auto added = out.nodes.Insert(node.id, isBroken); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto collected = CollectReachSources(index, sources); !collected) {
            return collected;
        }

        if (auto added = pending.TryAppend(sources.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool Translator::IsReached(Guid id, const ReachedNodes& reached) const noexcept {
    if (reached.isUnknown || reached.nodes.Contains(id)) {
        return true;
    }

    Guid at = id;
    const ExpandedOrigin* origin = nullptr;
    while (ClimbOrigin(at, origin)) {
        const bool* inside = reached.nodes.Find(at);
        if (inside != nullptr && *inside) {
            return true;
        }
    }

    return false;
}

Result<void> Translator::CollectCallNames(Guid node, Array<String>& out) const noexcept {
    Guid at = node;
    const ExpandedOrigin* origin = nullptr;
    while (ClimbOrigin(at, origin)) {
        // 레이어 노드로 오르는 칸에는 부른 함수가 없다(그 함수는 앞 칸이 적었다).
        if (origin == nullptr) {
            continue;
        }

        String name(out.GetAllocator());
        if (auto assigned = name.TryAssign(snapshots_[origin->snapshot]->name); !assigned) {
            return assigned;
        }

        if (auto added = out.TryInsert(Move(name), 0); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<bool> Translator::DescribeListedParameter(const nodegraph::GraphNode& node,
                                                 MaterialListedParameter& out) noexcept {
    const MaterialNodeDefinition* definition = input_.catalog.Find(node.type);
    if (definition == nullptr || definition->parameterValue == nullptr ||
        definition->propertiesSchema == nullptr) {
        return Result<bool>::Success(false);
    }

    // 읽지 못하는 노드는 번역이 진단한다. 여기서는 빼기만 한다.
    const auto skip = [](ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory ? Result<bool>::Failure(error)
                                               : Result<bool>::Success(false);
    };
    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(),
                                                      definition->propertiesSchema());
    if (!reader) {
        return skip(reader.Error());
    }

    MaterialParameterMetadata metadata;
    auto read = definition->parameterValue(reader.Value(), metadata);
    if (!read) {
        return skip(read.Error());
    }

    if (!read.Value() || metadata.name.IsEmpty() ||
        (IsStaticParameterType(metadata.type) && IsSampledCopy(node.id))) {
        return Result<bool>::Success(false);
    }

    // shared가 없는 노드의 출처는 공유와 같다(LoweringContext::SharedParameter).
    auto shared = reader.Value().ReadBool("shared", false);
    if (!shared && shared.Error() != ErrorCode::NotFound) {
        return skip(shared.Error());
    }

    const bool isShared = !shared || shared.Value();
    FunctionOverrideHit override;
    if (auto found =
            FindFunctionOverride(node.id, metadata.parameterId, metadata.type, isShared, override);
        !found) {
        return found;
    }

    if (auto described = DescribeParameterOrigin(
            node.id, ParameterIdentity(node.id, metadata.parameterId, isShared),
            metadata.parameterId, metadata.name, isShared, override, out.origin);
        !described) {
        return Result<bool>::Failure(described.Error());
    }

    // static 값은 호출 위치와 무관하게 걸린다(MaterialStaticParameterValue::scope).
    if (IsStaticParameterType(metadata.type)) {
        out.origin.callPath.Clear();
        if (!IsLayerStaticScope(out.origin.scope)) {
            out.origin.scope = ParameterScopeKind::Global;
        }
    }

    const ExpandedOrigin* copy = origins_.Find(node.id);
    const nodegraph::GraphDocument& document =
        copy != nullptr ? *snapshots_[copy->snapshot]->document : input_.document;
    out.type = metadata.type;
    out.node = FindDocumentNode(document, copy != nullptr ? copy->original : node.id);
    out.functionOverride = override.entry;
    if (out.node == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto named = CollectCallNames(node.id, out.calls); !named) {
        return Result<bool>::Failure(named.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> Translator::ListParameters(const ReachedNodes& reached,
                                        Array<MaterialListedParameter>& out) noexcept {
    use_ = GraphUse::List;
    auto prepared = PrepareGraph();
    if (!prepared || !prepared.Value()) {
        return prepared ? Result<void>::Success() : Result<void>::Failure(prepared.Error());
    }

    for (const nodegraph::GraphNode& node : graph_->nodes) {
        MaterialListedParameter parameter(out.GetAllocator());
        auto described = DescribeListedParameter(node, parameter);
        if (!described) {
            return Result<void>::Failure(described.Error());
        }

        if (!described.Value()) {
            continue;
        }

        // 끈 노드는 위쪽으로 지나가기만 하고 값을 내지 않는다.
        parameter.reachesResult =
            node.enableState != nodegraph::NodeEnableState::Disabled && IsReached(node.id, reached);
        // 같은 키의 노드가 여럿이면 하나다. 닿는 노드가 먼저다. 쓰는 기본값이 그 노드의 것이기
        // 때문이다. 닿는 것끼리 값이 다르면 번역이 충돌로 진단한다. static 값은 노드를
        // 담은 에셋을 가리지 않으므로 parameterId만 본다.
        MaterialListedParameter* same = nullptr;
        for (MaterialListedParameter& existing : out) {
            const bool isSameStatic = IsStaticParameterType(parameter.type) &&
                                      existing.type == parameter.type &&
                                      existing.origin.parameterId == parameter.origin.parameterId &&
                                      existing.origin.scope == parameter.origin.scope &&
                                      existing.origin.layer == parameter.origin.layer;
            if (isSameStatic || SameOriginKey(existing.origin, parameter.origin)) {
                same = &existing;
            }
        }

        if (same != nullptr) {
            if (!same->reachesResult && parameter.reachesResult) {
                *same = Move(parameter);
            }

            continue;
        }

        if (auto added = out.TryPushBack(Move(parameter)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::material::detail
