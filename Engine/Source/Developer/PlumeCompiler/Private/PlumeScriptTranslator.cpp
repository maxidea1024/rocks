#include "PlumeScriptTranslator.h"
#include "PlumeCompileMessageRules.h"
#include "PlumeCompilerLog.h"
#include "PlumeTranslatorNames.h"

#include <Core/Math/Float16.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Platform/Memory.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeGraphSchema.h>
#include <PlumeSchema/PlumeOpDefault.h>
#include <PlumeSchema/PlumeOpNodeProperties.generated.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>
#include <PlumeSchema/PlumeOpTable.h>
#include <PlumeSchema/PlumePinNames.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeSchema/PlumePinValue.generated.h>
#include <PlumeVm/PlumeVmProgram.h>

// 단계 스크립트 번역기의 순회·값이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절).
namespace rocks::plume_compiler_detail {

namespace {

// 데이터셋 성분 상한을 넘었을 때 ScriptTooLarge의 대상이다.
constexpr StringView TranslatorComponentLimitSubject = "particle data set components";

// 데이터셋 성분 종류 수(float·int32·half — PlumeVmDataSetLayout 배열 길이)다.
constexpr usize TranslatorComponentKinds =
    sizeof(PlumeVmDataSetLayout{}.inputs) / sizeof(PlumeVmDataSetLayout{}.inputs[0]);

Name TranslatorFindName(NamePool& names, StringView text) noexcept {
    auto found = names.TryFind(text);
    return found ? found.Value() : Name();
}

bool TranslatorIsSpawnRole(PlumeScriptRole role) noexcept {
    return role == PlumeScriptRole::ParticleSpawn || role == PlumeScriptRole::EmitterSpawn ||
           role == PlumeScriptRole::SystemSpawn;
}

// 단계 틀 문맥이다(시스템 단계 System, 이미터 단계 Emitter, 그 밖 Particle — 06.12.11 PU4e1).
PlumeScriptContext TranslatorStageContext(PlumeScriptRole role) noexcept {
    switch (role) {
    case PlumeScriptRole::SystemSpawn:
    case PlumeScriptRole::SystemUpdate:
        return PlumeScriptContext::System;
    case PlumeScriptRole::EmitterSpawn:
    case PlumeScriptRole::EmitterUpdate:
        return PlumeScriptContext::Emitter;
    default:
        break;
    }

    return PlumeScriptContext::Particle;
}

} // namespace

PlumeScriptTranslator::PlumeScriptTranslator(const PlumeScriptCompileRequest& request,
                                             Allocator& allocator, bool collect) noexcept
    : request_(request), allocator_(allocator), collect_(collect), gathered_(allocator),
      codeUnknownNames_(allocator), spawn_(TranslatorIsSpawnRole(request.role)),
      instance_(TranslatorStageContext(request.role) != PlumeScriptContext::Particle),
      event_(request.role == PlumeScriptRole::ParticleEvent),
      stage_(request.role == PlumeScriptRole::ParticleSimulationStage),
      stageBlocksParticles_(stage_ && request.stageSource != PlumeIterationSource::Particles),
      calledNames_(allocator), loweredEmitters_(allocator), messages_(allocator),
      uniforms_(allocator), uniformValues_(allocator), linkSlots_(allocator),
      parameters_(allocator), ports_(allocator), externals_(allocator), parameterValues_(allocator),
      written_(allocator), read_(allocator), missing_(allocator), storedBytes_(allocator),
      chainWritten_(allocator), staticWritten_(allocator), compileTags_(allocator),
      compileTagsEditorOnly_(allocator), compileTagsErased_(allocator),
      compileTagsEditorOnlyErased_(allocator), eventsWritten_(allocator),
      eventWriteNames_(allocator), eventsRead_(allocator), eventWrites_(allocator),
      eventValues_(allocator), spawnTouched_(allocator), spawnDeferred_(allocator),
      attributes_(allocator), frames_(allocator), nodes_(allocator), outputs_(allocator),
      values_(allocator), components_(allocator), entries_(allocator), implicit_(allocator),
      moduleAliased_(allocator), defaultSites_(allocator), ignoredDefaults_(allocator),
      stack_(allocator), codeVariables_(allocator), codeMapWrites_(allocator), codeWork_(allocator),
      codeValues_(allocator), codePinNames_(allocator), history_(allocator), walked_(allocator),
      walkTouches_(allocator) {
    NamePool& names = request.registry.Names();
    sourcePin_ = TranslatorFindName(names, PlumeSourcePinName);
    destPin_ = TranslatorFindName(names, PlumeDestPinName);
    conditionPin_ = TranslatorFindName(names, PlumeConditionPinName);
    selectorPin_ = TranslatorFindName(names, PlumeSelectorPinName);
    inPin_ = TranslatorFindName(names, PlumeAutoConvertInPinName);
    outPin_ = TranslatorFindName(names, PlumeAutoConvertOutPinName);
    outputPin_ = TranslatorFindName(names, PlumeInputNodeOutputPinName);
    defaultPin_ = TranslatorFindName(names, PlumeInputNodeDefaultPinName);
    dataInstanceAlive_ = TranslatorFindName(names, TranslatorDataInstanceAlive);
    particleIdName_ = TranslatorFindName(names, TranslatorParticleIdName);
    inputMapPin_ = TranslatorFindName(names, PlumeInputMapPinName);
    outputMapPin_ = TranslatorFindName(names, PlumeOutputMapPinName);
    for (uint32 index = 0; index < PlumeNodeKindCount; ++index) {
        kindTypes_[index] =
            TranslatorFindName(names, PlumeNodeTypeName(static_cast<PlumeNodeKind>(index)));
    }
}

Result<void>
PlumeScriptTranslator::Translate(const PlumeDataSetLayout& layout,
                                 Span<const PlumeScriptAttribute> attributes) noexcept {
    const nodegraph::GraphReadView view(request_.document, request_.registry);
    const nodegraph::Graph* graph = view.FindGraph(request_.document.mainGraph);
    ErrorValue();
    if (graph != nullptr) {
        OpenFrame(request_.document, request_.variables, *graph, FrontNone, FrontNone, Name());
        if (outOfMemory_) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        frames_[0].context = TranslatorStageContext(request_.role);
        frames_[0].emitter = request_.emitterName;
    }

    const int32 output = graph != nullptr ? NodeIndex(0, request_.outputNode) : -1;
    PlumeNodeKind kind = PlumeNodeKind::Input;
    if (output < 0 || !KindOf(static_cast<uint32>(output), kind) || kind != PlumeNodeKind::Output) {
        Report(PlumeCompileMessageCode::OutputNodeMissing, request_.outputNode, Name(),
               StringView());
        return outOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory)
                            : Result<void>::Success();
    }

    // 출력 노드의 역할이 요청 역할과 달라도 그 단계의 출력 노드가 아니다.
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, GraphNodeOf(static_cast<uint32>(output)).properties.bytes.View(),
        GeneratedType<PlumeOutputNodeProperties>::Schema());
    auto role =
        reader ? reader.Value().ReadInteger("role", static_cast<int64>(PlumeScriptRole::Module))
               : Result<int64>::Failure(reader.Error());
    if (!role) {
        outOfMemory_ = outOfMemory_ || role.Error() == ErrorCode::OutOfMemory;
        Report(PlumeCompileMessageCode::InvalidNodeProperties, request_.outputNode, Name(),
               StringView());
        return outOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory)
                            : Result<void>::Success();
    }

    if (role.Value() != static_cast<int64>(request_.role)) {
        Report(PlumeCompileMessageCode::OutputNodeMissing, request_.outputNode, Name(),
               StringView());
        return outOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory)
                            : Result<void>::Success();
    }

    // 처리기·시뮬레이션 단계 출력은 stageId(UE ScriptTypeId)로 짝을 찾는다 — 빈 값이거나 읽지
    // 못하면 그 출력은 쓸 수 없다(08.21.2절·8.21.3절 역할 열기).
    if (request_.role == PlumeScriptRole::ParticleEvent ||
        request_.role == PlumeScriptRole::ParticleSimulationStage) {
        Guid stageId;
        if (!ReadOutputStageId(GraphNodeOf(static_cast<uint32>(output)), stageId) ||
            stageId == Guid()) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, request_.outputNode, Name(),
                   StringView());
            return outOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                : Result<void>::Success();
        }
    }

    frames_[0].output = static_cast<uint32>(output);
    CheckDuplicateOutputs(request_.outputNode);
    for (usize index = 0; index < attributes.Size(); ++index) {
        const PlumeDataSetVariable variable = layout.Variable(static_cast<int32>(index));
        FrontAttribute attribute;
        attribute.name = attributes[index].name;
        attribute.type = attributes[index].type;
        attribute.storage = attributes[index].storageType.IsValid() ? attributes[index].storageType
                                                                    : attributes[index].type;
        attribute.floatStart = variable.floatStart;
        attribute.intStart = variable.int32Start;
        attribute.halfStart = variable.halfStart;
        if (!attributes_.TryPushBack(attribute)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    PlumeVmDataSetLayout dataSet;
    const uint32 counts[] = {layout.FloatComponentCount(), layout.Int32ComponentCount(),
                             layout.HalfComponentCount()};
    for (usize kindIndex = 0; kindIndex < TranslatorComponentKinds; ++kindIndex) {
        if (counts[kindIndex] > NumericLimits<uint16>::Max()) {
            Report(PlumeCompileMessageCode::ScriptTooLarge, request_.outputNode, Name(),
                   TranslatorComponentLimitSubject);
            return Result<void>::Success();
        }

        dataSet.inputs[kindIndex] = static_cast<uint16>(counts[kindIndex]);
        dataSet.outputs[kindIndex] = static_cast<uint16>(counts[kindIndex]);
    }

    builder_.AddDataSet(dataSet);
    nodes_[static_cast<usize>(output)].state = FrontNodeState::Visiting;
    if (!stack_.TryPushBack(static_cast<uint32>(output))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    RunStack(0);
    lowering_ = FrontNone;
    // 모으기 번역은 맵 히스토리 표를 걷는다(마지막 번역의 호출 입구 평가 — 06.12.17 PU4f2d1b).
    if (collect_ && !outOfMemory_) {
        static_cast<void>(WalkHistory());
    }

    if (!outOfMemory_) {
        ReportMissingEmitterRefs();
    }

    return outOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory) : Result<void>::Success();
}

bool PlumeScriptTranslator::HasErrors() const noexcept {
    return HasErrorsSince(0);
}

bool PlumeScriptTranslator::HasErrorsSince(usize first) const noexcept {
    for (usize index = first; index < messages_.Size(); ++index) {
        if (messages_[index].severity == PlumeCompileSeverity::Error) {
            return true;
        }
    }

    return false;
}

void PlumeScriptTranslator::Report(PlumeCompileMessageCode code, Guid node, Name pin,
                                   StringView subject, Guid emitter) noexcept {
    ReportAt(code, node, pin, subject, 0, 0, emitter);
}

void PlumeScriptTranslator::ReportAt(PlumeCompileMessageCode code, Guid node, Name pin,
                                     StringView subject, uint32 line, uint32 column,
                                     Guid emitter) noexcept {
    ReportSeverityAt(code, PlumeCompileMessageSeverity(code), node, pin, subject, line, column,
                     emitter);
}

void PlumeScriptTranslator::ReportSeverityAt(PlumeCompileMessageCode code,
                                             PlumeCompileSeverity severity, Guid node, Name pin,
                                             StringView subject, uint32 line, uint32 column,
                                             Guid emitter) noexcept {
    PlumeCompileMessage message(allocator_);
    message.severity = severity;
    message.code = code;
    message.node = node;
    message.pin = pin;
    message.line = line;
    message.column = column;
    if (!message.subject.TryAppend(subject)) {
        outOfMemory_ = true;
        return;
    }

    AddMessage(Move(message), emitter);
}

void PlumeScriptTranslator::ReportDetail(PlumeCompileMessageCode code, Guid node,
                                         StringView subject, StringView detail,
                                         StringView suggestion) noexcept {
    PlumeCompileMessage message(allocator_);
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    message.node = node;
    if (!message.subject.TryAppend(subject) || !message.detail.TryAppend(detail) ||
        !message.suggestion.TryAppend(suggestion)) {
        outOfMemory_ = true;
        return;
    }

    AddMessage(Move(message), Guid());
}

void PlumeScriptTranslator::AddMessage(PlumeCompileMessage&& message, Guid emitter) noexcept {
    if (!PlaceMessage(message)) {
        outOfMemory_ = true;
        return;
    }

    if (!(emitter == Guid())) {
        message.emitter = emitter;
    }

    for (const PlumeCompileMessage& earlier : messages_) {
        if (detail::PlumeSameCompileMessage(earlier, message)) {
            return;
        }
    }

    if (!messages_.TryPushBack(Move(message))) {
        outOfMemory_ = true;
    }
}

uint32 PlumeScriptTranslator::MessageFrame(Guid node) const noexcept {
    if (frames_.IsEmpty()) {
        return FrontNone;
    }

    const uint32 current = messageFrame_ != FrontNone ? messageFrame_
                           : lowering_ != FrontNone   ? nodes_[lowering_].frame
                                                      : 0;
    if (node == Guid() || NodeIndex(current, node) >= 0) {
        return current;
    }

    // 지금 노드가 연 틀(호출·이미터 틀 — 피호출 출력 노드 결함 등)이다.
    if (lowering_ != FrontNone) {
        for (uint32 frame = current + 1; frame < frames_.Size(); ++frame) {
            const FrontFrame& state = frames_[frame];
            if ((state.caller == lowering_ || state.emitterRef == lowering_) &&
                NodeIndex(frame, node) >= 0) {
                return frame;
            }
        }
    }

    // 조상 틀이다(호출 노드 자신의 결함 등).
    for (uint32 frame = frames_[current].parent; frame != FrontNone;
         frame = frames_[frame].parent) {
        if (NodeIndex(frame, node) >= 0) {
            return frame;
        }
    }

    // 메시지 node가 찾는 틀 어디에도 없다 — 컴파일러 결함이다(자리는 지금 틀로 둔다).
    Log::Warning(LogPlumeCompiler,
                 "Plume compile message node is not in the frames searched; the message is placed "
                 "in the current frame");
    return current;
}

bool PlumeScriptTranslator::PlaceMessage(PlumeCompileMessage& message) noexcept {
    const uint32 frame = MessageFrame(message.node);
    if (frame == FrontNone) {
        message.role = request_.role;
        return true;
    }

    const FrontFrame& state = frames_[frame];
    message.role = state.role;
    if (state.emitterSlot >= 0) {
        message.emitter = request_.emitters[static_cast<usize>(state.emitterSlot)].id;
    }

    // 틀을 연 노드를 안쪽부터 모은 뒤 뒤집는다(바깥부터).
    for (uint32 open = frame; open != FrontNone; open = frames_[open].parent) {
        const FrontFrame& opened = frames_[open];
        const uint32 opener = opened.caller != FrontNone ? opened.caller : opened.emitterRef;
        if (opener != FrontNone && !message.callPath.TryPushBack(GraphNodeOf(opener).id)) {
            return false;
        }
    }

    const usize count = message.callPath.Size();
    for (usize index = 0; index < count / 2; ++index) {
        const Guid outer = message.callPath[count - 1 - index];
        message.callPath[count - 1 - index] = message.callPath[index];
        message.callPath[index] = outer;
    }

    return true;
}

void PlumeScriptTranslator::ReportName(PlumeCompileMessageCode code, Guid node, Name pin,
                                       Name subject) noexcept {
    NameLease lease;
    Report(code, node, pin, NameText(subject, lease));
}

void PlumeScriptTranslator::ReportType(PlumeCompileMessageCode code, Guid node, Name pin,
                                       PlumeTypeId type) noexcept {
    Report(code, node, pin, PlumeTypeRegistry::Name(type));
}

StringView PlumeScriptTranslator::NameText(Name name, NameLease& lease) const noexcept {
    auto acquired = request_.registry.Names().Acquire(name);
    if (!acquired) {
        return StringView();
    }

    lease = Move(acquired.Value());
    return lease.View();
}

int32 PlumeScriptTranslator::NodeIndex(uint32 frame, Guid id) const noexcept {
    const FrontFrame& state = frames_[frame];
    const nodegraph::GraphReadView view(*state.document, request_.registry);
    const nodegraph::GraphNode* found = view.FindNode(*state.graph, id);
    return found != nullptr
               ? static_cast<int32>(state.firstNode + (found - state.graph->nodes.Data()))
               : -1;
}

const nodegraph::GraphNode& PlumeScriptTranslator::GraphNodeOf(uint32 node) const noexcept {
    const FrontFrame& frame = frames_[nodes_[node].frame];
    return frame.graph->nodes[node - frame.firstNode];
}

const nodegraph::Graph& PlumeScriptTranslator::GraphOf(uint32 node) const noexcept {
    return *frames_[nodes_[node].frame].graph;
}

nodegraph::GraphReadView PlumeScriptTranslator::ViewOf(uint32 node) const noexcept {
    return nodegraph::GraphReadView(*frames_[nodes_[node].frame].document, request_.registry);
}

uint32 PlumeScriptTranslator::OpenFrame(const nodegraph::GraphDocument& document,
                                        Span<const PlumeCompileVariable> variables,
                                        const nodegraph::Graph& graph, uint32 parent, uint32 caller,
                                        Name alias) noexcept {
    FrontFrame frame;
    frame.document = &document;
    frame.graph = &graph;
    frame.variables = variables;
    frame.firstNode = static_cast<uint32>(nodes_.Size());
    frame.parent = parent;
    frame.caller = caller;
    frame.depth = parent == FrontNone ? 0 : frames_[parent].depth + 1;
    frame.alias = alias;
    frame.role = request_.role;
    // 호출 틀은 부른 틀의 이미터·문맥·역할이다(이미터 틀은 OpenEmitterFrame이 다시 정한다).
    if (parent != FrontNone) {
        frame.emitter = frames_[parent].emitter;
        frame.emitterSlot = frames_[parent].emitterSlot;
        frame.context = frames_[parent].context;
        frame.role = frames_[parent].role;
    }
    const auto index = static_cast<uint32>(frames_.Size());
    // 틀마다 정확 크기로 예약하면 인라인이 제곱 비용이라 기하 성장으로 늘린다.
    if (!frames_.TryPushBack(frame) ||
        !nodes_.TryEnsureCapacity(nodes_.Size() + graph.nodes.Size())) {
        outOfMemory_ = true;
        return FrontNone;
    }

    for (usize node = 0; node < graph.nodes.Size(); ++node) {
        FrontNode state(allocator_);
        state.frame = index;
        if (!nodes_.TryPushBack(Move(state))) {
            outOfMemory_ = true;
            return FrontNone;
        }
    }

    return index;
}

uint32 PlumeScriptTranslator::CallerOf(uint32 node) const noexcept {
    return frames_[nodes_[node].frame].caller;
}

bool PlumeScriptTranslator::KindOf(uint32 node, PlumeNodeKind& out) const noexcept {
    const Name type = GraphNodeOf(node).type;
    for (uint32 index = 0; index < PlumeNodeKindCount; ++index) {
        if (!kindTypes_[index].IsNone() && kindTypes_[index] == type) {
            out = static_cast<PlumeNodeKind>(index);
            return true;
        }
    }

    return false;
}

bool PlumeScriptTranslator::IsReroute(uint32 node) const noexcept {
    return request_.registry.IsReroute(GraphNodeOf(node).type);
}

Span<const nodegraph::PinDescriptor> PlumeScriptTranslator::Pins(uint32 node) noexcept {
    // 노드마다 따로 가진다(다른 노드 핀을 모아도 앞서 돌려준 Span이 그대로다).
    FrontNode& state = nodes_[node];
    if (!state.pinsCollected) {
        state.pinsCollected = true;
        nodegraph::PinList list(allocator_);
        auto collected = ViewOf(node).CollectPins(GraphOf(node), GraphNodeOf(node), list);
        if (!collected) {
            if (collected.Error() == ErrorCode::OutOfMemory) {
                outOfMemory_ = true;
            } else {
                NameLease lease;
                Report(PlumeCompileMessageCode::InvalidNodeProperties, GraphNodeOf(node).id, Name(),
                       NameText(GraphNodeOf(node).type, lease));
            }
        } else if (!state.pins.TryAppend(list.View())) {
            outOfMemory_ = true;
        }
    }

    return state.pins.View();
}

const nodegraph::PinDescriptor* PlumeScriptTranslator::FindPin(uint32 node, Name key) noexcept {
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.key == key) {
            return &pin;
        }
    }

    return nullptr;
}

uint32 PlumeScriptTranslator::FindOutput(uint32 node, Name pin) const noexcept {
    const FrontNode& state = nodes_[node];
    for (uint32 index = 0; index < state.outputCount; ++index) {
        const FrontNodeOutput& output = outputs_[state.firstOutput + index];
        if (output.pin == pin) {
            return output.value;
        }
    }

    return FrontNone;
}

bool PlumeScriptTranslator::AddOutput(uint32 node, Name pin, uint32 value) noexcept {
    FrontNode& state = nodes_[node];
    if (state.outputCount == 0) {
        state.firstOutput = static_cast<uint32>(outputs_.Size());
    }

    if (!outputs_.TryPushBack(FrontNodeOutput{pin, value})) {
        outOfMemory_ = true;
        return false;
    }

    ++state.outputCount;
    return true;
}

bool PlumeScriptTranslator::FindStoredValue(uint32 node, Name pin, Span<const uint8>& bytes,
                                            bool& valid) noexcept {
    valid = true;
    for (const nodegraph::PinValueEntry& entry : GraphNodeOf(node).inputDefaults) {
        if (entry.pin != pin) {
            continue;
        }

        auto reader = nodegraph::NodePropertyReader::Open(allocator_, entry.value.bytes.View(),
                                                          GeneratedType<PlumePinValue>::Schema());
        auto value = reader ? reader.Value().ReadBytes("value")
                            : Result<Span<const uint8>>::Failure(reader.Error());
        if (!value) {
            if (value.Error() == ErrorCode::OutOfMemory) {
                outOfMemory_ = true;
            }

            Report(PlumeCompileMessageCode::InvalidPinValue, GraphNodeOf(node).id, pin,
                   StringView());
            bytes = Span<const uint8>();
            valid = false;
            return true;
        }

        bytes = value.Value();
        return true;
    }

    return false;
}

bool PlumeScriptTranslator::NodeDisabled(uint32 node) const noexcept {
    return GraphNodeOf(node).enableState == nodegraph::NodeEnableState::Disabled;
}

FrontSource PlumeScriptTranslator::ResolveSource(uint32 node, Name pin,
                                                 bool throughDisabled) noexcept {
    uint32 current = node;
    Name currentPin = pin;
    const uint32 frame = nodes_[node].frame;
    const nodegraph::Graph& graph = GraphOf(node);
    const nodegraph::GraphReadView view = ViewOf(node);
    const nodegraph::GraphSchema* schema =
        request_.registry.FindSchema(frames_[frame].document->domain);
    for (usize step = 0; step <= graph.nodes.Size(); ++step) {
        const nodegraph::GraphEdge* edge = nullptr;
        for (const nodegraph::GraphEdge& candidate :
             view.EdgesInto(graph, GraphNodeOf(current).id)) {
            if (candidate.toPin == currentPin) {
                edge = &candidate;
                break;
            }
        }

        if (edge == nullptr) {
            return FrontSource{FrontSource::Kind::Default, current, currentPin};
        }

        const int32 source = NodeIndex(frame, edge->fromNode);
        if (source < 0) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, GraphNodeOf(current).id,
                   currentPin, StringView());
            return FrontSource{};
        }

        const nodegraph::GraphNode& sourceNode = GraphNodeOf(static_cast<uint32>(source));
        if (sourceNode.enableState != nodegraph::NodeEnableState::Disabled || !throughDisabled) {
            return FrontSource{FrontSource::Kind::Node, static_cast<uint32>(source), edge->fromPin};
        }

        // 비활성 노드는 통과 쌍의 출력만 넘긴다(UE 비활성 노드).
        nodegraph::PassThroughPair pair;
        bool found = false;
        if (schema != nullptr) {
            auto pairFound = schema->FindPassThroughPins(view, graph, sourceNode, allocator_, pair);
            if (!pairFound && pairFound.Error() == ErrorCode::OutOfMemory) {
                outOfMemory_ = true;
            }

            found = pairFound && pairFound.Value();
        }

        if (!found || pair.output != edge->fromPin) {
            Report(PlumeCompileMessageCode::DisabledNodeUsed, sourceNode.id, edge->fromPin,
                   StringView());
            return FrontSource{};
        }

        current = static_cast<uint32>(source);
        currentPin = pair.input;
    }

    Report(PlumeCompileMessageCode::GraphCycle, GraphNodeOf(node).id, pin, StringView());
    return FrontSource{};
}

bool PlumeScriptTranslator::Require(uint32 node, Name pin) noexcept {
    const FrontSource source = ResolveSource(node, pin);
    if (source.kind != FrontSource::Kind::Node ||
        nodes_[source.node].state != FrontNodeState::Unvisited) {
        return true;
    }

    pendingNode_ = source.node;
    return false;
}

bool PlumeScriptTranslator::RequireInputs(uint32 node) noexcept {
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction == nodegraph::PinDirection::Input && !Require(node, pin.key)) {
            return false;
        }
    }

    return true;
}

bool PlumeScriptTranslator::PeekStatic(uint32 node, Name pin, int32& out) noexcept {
    const FrontSource source = ResolveSource(node, pin);
    if (source.kind != FrontSource::Kind::Node ||
        nodes_[source.node].state != FrontNodeState::Done) {
        return false;
    }

    const uint32 value = FindOutput(source.node, source.pin);
    return value != FrontNone && StaticOf(value, out);
}

uint32 PlumeScriptTranslator::InputValue(uint32 node, Name pin, PlumePinTypeRef type) noexcept {
    const uint32 value = ForwardValue(node, pin, type);
    if (value == FrontNone) {
        return value;
    }

    // 포트 마커를 소비하는 자리다(포트 호출은 InputPortValue로 받는다 — 9.8.2절, PUD112).
    if (values_[value].IsBlockedPort()) {
        ReportPortMarker(GraphNodeOf(node).id, pin, values_[value]);
        return ErrorValue();
    }

    // 포트는 선택·계산 대상이 아니다(Select·If·Op·Convert·코드 노드 — 9.8.2절 그 밖의 소비).
    if (values_[value].IsPort()) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, GraphNodeOf(node).id, pin,
                   values_[value].type);
        return ErrorValue();
    }

    return value;
}

uint32 PlumeScriptTranslator::ForwardValue(uint32 node, Name pin, PlumePinTypeRef type) noexcept {
    const FrontSource source = ResolveSource(node, pin);
    const uint32 value = SourceValue(source, type);
    if (value == FrontNone || values_[value].IsError() || values_[value].IsBlockedPort() ||
        values_[value].IsPort() || !type.type.IsValid() ||
        type.type == PlumeTypes::GenericNumeric || type.type == PlumeTypes::Wildcard) {
        return value;
    }

    if (type.isStatic && !values_[value].isStatic) {
        Report(PlumeCompileMessageCode::StaticNotResolved, GraphNodeOf(node).id, pin, StringView());
        return ErrorValue();
    }

    // 일반 수치 출력(Op·Select 등의 수치 wildcard 핀)이 스칼라로 풀려 벡터 입력에 닿으면 성분마다
    // 퍼진다(06.12.4절 PUD408 — UE는 Static Switch·Select가 값을 타입 그대로 넘기고 HLSL 스칼라
    // 확장이 퍼뜨린다. UE 편집기 연결은 스칼라 → 벡터를 막으므로 이 흐름은 일반 수치 핀으로만
    // 생긴다).
    if (BroadcastsFromNumeric(source, value, type)) {
        return FitValue(value, type.type, GraphNodeOf(node).id, pin);
    }

    // 일반 수치 출력이 position으로 풀려 vec3 입력에 닿거나 그 반대면 성분 그대로다(06.12.4절
    // PUD410 — 예: Traverse Skeletal Mesh의 위치 + 벡터 Add를 vec3 디버그 칸에 쓴다).
    if (RelabelsFromNumeric(source, value, type)) {
        Array<PlumeIrValue> parts(allocator_);
        for (const PlumeIrValue part : Components(value)) {
            if (!parts.TryPushBack(part)) {
                outOfMemory_ = true;
                return ErrorValue();
            }
        }

        return MakeValue(type.type, parts.View());
    }

    return Retype(value, type, GraphNodeOf(node).id, pin);
}

bool PlumeScriptTranslator::RelabelsFromNumeric(const FrontSource& source, uint32 value,
                                                PlumePinTypeRef type) noexcept {
    const FrontValue& found = values_[value];
    const bool pair = (found.type == PlumeTypes::Position && type.type == PlumeTypes::Vec3) ||
                      (found.type == PlumeTypes::Vec3 && type.type == PlumeTypes::Position);
    if (!pair || source.kind != FrontSource::Kind::Node || found.isStatic || found.isMap ||
        type.isStatic) {
        return false;
    }

    const nodegraph::PinDescriptor* declared = FindPin(source.node, source.pin);
    return declared != nullptr && PlumePinTypeOf(declared->type).type == PlumeTypes::GenericNumeric;
}

bool PlumeScriptTranslator::BroadcastsFromNumeric(const FrontSource& source, uint32 value,
                                                  PlumePinTypeRef type) noexcept {
    const FrontValue& found = values_[value];
    if (source.kind != FrontSource::Kind::Node || found.isStatic || found.isMap || type.isStatic ||
        (found.type != PlumeTypes::Float && found.type != PlumeTypes::Int)) {
        return false;
    }

    const bool vector = type.type == PlumeTypes::Vec2 || type.type == PlumeTypes::Vec3 ||
                        type.type == PlumeTypes::Vec4 || type.type == PlumeTypes::Color ||
                        type.type == PlumeTypes::Quat || type.type == PlumeTypes::Position;
    const nodegraph::PinDescriptor* declared = FindPin(source.node, source.pin);
    return vector && declared != nullptr &&
           PlumePinTypeOf(declared->type).type == PlumeTypes::GenericNumeric;
}

PlumeTypeId PlumeScriptTranslator::LinkedType(uint32 node, Name pin) noexcept {
    // 낮춘 근원은 값 타입, 아직이면 근원 출력 핀의 선언 타입이다(일반 수치·wildcard는 모름).
    const FrontSource source = ResolveSource(node, pin);
    if (source.kind != FrontSource::Kind::Node) {
        return PlumeTypeId();
    }

    if (nodes_[source.node].state == FrontNodeState::Done) {
        const uint32 value = FindOutput(source.node, source.pin);
        return value != FrontNone && !values_[value].IsError() ? values_[value].type
                                                               : PlumeTypeId();
    }

    const nodegraph::PinDescriptor* declared = FindPin(source.node, source.pin);
    const PlumeTypeId type =
        declared != nullptr ? PlumePinTypeOf(declared->type).type : PlumeTypeId();
    return type == PlumeTypes::GenericNumeric || type == PlumeTypes::Wildcard ? PlumeTypeId()
                                                                              : type;
}

uint32 PlumeScriptTranslator::SourceValue(const FrontSource& source,
                                          PlumePinTypeRef type) noexcept {
    switch (source.kind) {
    case FrontSource::Kind::Error:
        return ErrorValue();
    case FrontSource::Kind::Node: {
        const Guid id = GraphNodeOf(source.node).id;
        if (nodes_[source.node].state != FrontNodeState::Done) {
            Report(PlumeCompileMessageCode::GraphCycle, id, source.pin, StringView());
            return ErrorValue();
        }

        const uint32 value = FindOutput(source.node, source.pin);
        if (value == FrontNone) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, id, source.pin, StringView());
            return ErrorValue();
        }

        return value;
    }
    case FrontSource::Kind::Default:
        break;
    }

    const Guid id = GraphNodeOf(source.node).id;
    if (type.type == PlumeTypes::ParameterMap) {
        return MakeMap(FrontNone);
    }

    if (type.type == PlumeTypes::GenericNumeric || !type.type.IsValid() ||
        type.type == PlumeTypes::Wildcard) {
        Report(PlumeCompileMessageCode::UnresolvedNumeric, id, source.pin, StringView());
        return ErrorValue();
    }

    Span<const uint8> stored;
    bool valid = true;
    if (FindStoredValue(source.node, source.pin, stored, valid)) {
        return valid ? BytesValue(type, stored, id, source.pin) : ErrorValue();
    }

    const uint32 opDefault = OpPinDefault(source.node, source.pin, type);
    if (opDefault != FrontNone) {
        return opDefault;
    }

    return ZeroValue(type, id, source.pin);
}

uint32 PlumeScriptTranslator::OpPinDefault(uint32 node, Name pin, PlumePinTypeRef type) noexcept {
    PlumeNodeKind kind = PlumeNodeKind::Input;
    if (!KindOf(node, kind)) {
        return FrontNone;
    }

    // 조건 핀 기본값이 없는 WriteEvent는 늘 쓴다(UE 조건 pin 없음 = 참 — 08.21.3절).
    if (kind == PlumeNodeKind::WriteEvent && pin == conditionPin_ &&
        type.type == PlumeTypes::Bool) {
        const PlumeIrValue always = builder_.ConstantBool(true);
        return MakeValue(PlumeTypes::Bool, Span<const PlumeIrValue>(&always, 1));
    }

    if (kind != PlumeNodeKind::Op) {
        return FrontNone;
    }

    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, GraphNodeOf(node).properties.bytes.View(),
                                            GeneratedType<PlumeOpNodeProperties>::Schema());
    auto opName =
        reader ? reader.Value().ReadText("op") : Result<StringView>::Failure(reader.Error());
    const PlumeOp* op = opName ? FindPlumeOp(opName.Value()) : nullptr;
    if (op == nullptr) {
        return FrontNone;
    }

    NameLease lease;
    const StringView pinText = NameText(pin, lease);
    for (const PlumeOpPin& opPin : op->inputs) {
        // 일반 수치 표 핀의 기본값 문자열은 pinTypes로 정한 타입에 쓰지 않는다(그 타입의 0
        // — 6.12.5절).
        if (opPin.name != pinText || opPin.defaultValue.IsEmpty() ||
            opPin.type == PlumeTypes::GenericNumeric) {
            continue;
        }

        Array<uint8> bytes(allocator_);
        if (auto parsed = ParsePlumeOpDefault(type.type, opPin.defaultValue, bytes); !parsed) {
            if (parsed.Error() == ErrorCode::OutOfMemory) {
                outOfMemory_ = true;
            }

            Report(PlumeCompileMessageCode::InvalidPinValue, GraphNodeOf(node).id, pin,
                   opPin.defaultValue);
            return ErrorValue();
        }

        return BytesValue(type, bytes.View(), GraphNodeOf(node).id, pin);
    }

    return FrontNone;
}

uint32 PlumeScriptTranslator::AddValue(const FrontValue& value) noexcept {
    if (!values_.TryPushBack(value)) {
        outOfMemory_ = true;
        return ErrorValueIndex();
    }

    return static_cast<uint32>(values_.Size() - 1);
}

uint32 PlumeScriptTranslator::ErrorValueIndex() noexcept {
    // 0번 값은 늘 오류 값이다(할당 실패 때도 돌려줄 자리).
    return 0;
}

uint32 PlumeScriptTranslator::ErrorValue() noexcept {
    if (values_.IsEmpty() && !values_.TryPushBack(FrontValue{})) {
        outOfMemory_ = true;
    }

    return ErrorValueIndex();
}

uint32 PlumeScriptTranslator::MakeValue(PlumeTypeId type,
                                        Span<const PlumeIrValue> components) noexcept {
    ErrorValue();
    FrontValue value;
    value.type = type;
    value.first = static_cast<uint32>(components_.Size());
    value.count = static_cast<uint32>(components.Size());
    if (!components_.TryAppend(components)) {
        outOfMemory_ = true;
        return ErrorValueIndex();
    }

    return AddValue(value);
}

uint32 PlumeScriptTranslator::MakeStatic(PlumeTypeId type, int32 staticValue) noexcept {
    ErrorValue();
    FrontValue value;
    value.type = type;
    value.isStatic = true;
    // static bool은 0·1이다(UE SetConstantByStaticVariable의 GetValue<bool>). 저장 byte·핀 기본값의
    // 참은 mask(−1)라 여기서 맞춘다 — 접기 비교(LogicEq 등)가 표현 차이로 틀리지 않는다.
    value.staticValue = type == PlumeTypes::Bool ? (staticValue != 0 ? 1 : 0) : staticValue;
    return AddValue(value);
}

uint32 PlumeScriptTranslator::MakeMap(uint32 head) noexcept {
    ErrorValue();
    FrontValue value;
    value.type = PlumeTypes::ParameterMap;
    value.isMap = true;
    value.map = head;
    return AddValue(value);
}

uint32 PlumeScriptTranslator::MakeBlockedPort(PlumeTypeId type, Name subject) noexcept {
    ErrorValue();
    FrontValue value;
    value.type = type;
    value.blockedPort = subject;
    return AddValue(value);
}

bool PlumeScriptTranslator::IsDataPort(PlumeTypeId type) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    return layout != nullptr && layout->typeClass == PlumeTypeClass::DataPort;
}

bool PlumeScriptTranslator::StaticOf(uint32 value, int32& out) const noexcept {
    if (value == FrontNone || !values_[value].isStatic) {
        return false;
    }

    out = values_[value].staticValue;
    return true;
}

bool PlumeScriptTranslator::ComponentTypes(PlumeTypeId type, Array<PlumeIrType>& out) noexcept {
    out.Clear();
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || !layout->IsDataSetType()) {
        return false;
    }

    bool ok = true;
    for (usize index = 0; index < layout->floatOffsets.Size(); ++index) {
        ok = ok && out.TryPushBack(PlumeIrType::Float);
    }

    ok = ok && AppendIntComponentTypes(type, out);
    for (usize index = 0; index < layout->halfOffsets.Size(); ++index) {
        ok = ok && out.TryPushBack(PlumeIrType::Float);
    }

    if (!ok) {
        outOfMemory_ = true;
    }

    return ok;
}

bool PlumeScriptTranslator::AppendIntComponentTypes(PlumeTypeId type,
                                                    Array<PlumeIrType>& out) noexcept {
    if (type == PlumeTypes::Bool) {
        return static_cast<bool>(out.TryPushBack(PlumeIrType::Bool));
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr) {
        return true;
    }

    if (layout->typeClass == PlumeTypeClass::Struct) {
        // struct의 int32 성분은 성분 선언 순서다(bool 성분은 Bool).
        for (const PlumeStructMember& member : PlumeTypeRegistry::StructMembers(type)) {
            if (!AppendIntComponentTypes(member.type, out)) {
                return false;
            }
        }

        return true;
    }

    for (usize index = 0; index < layout->int32Offsets.Size(); ++index) {
        if (!out.TryPushBack(PlumeIrType::Int)) {
            return false;
        }
    }

    return true;
}

PlumeIrValue PlumeScriptTranslator::ConstantOf(PlumeIrType type, uint32 bits) noexcept {
    return type == PlumeIrType::Bool ? builder_.ConstantBool(bits != 0)
                                     : builder_.Constant(type, bits);
}

uint32 PlumeScriptTranslator::ZeroValue(PlumePinTypeRef type, Guid node, Name pin) noexcept {
    if (type.type == PlumeTypes::ParameterMap) {
        return MakeMap(FrontNone);
    }

    if (type.isStatic) {
        return MakeStatic(type.type, 0);
    }

    Array<PlumeIrType> types(allocator_);
    if (!ComponentTypes(type.type, types)) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, type.type);
        return ErrorValue();
    }

    Array<PlumeIrValue> components(allocator_);
    for (const PlumeIrType component : types) {
        if (!components.TryPushBack(ConstantOf(component, 0))) {
            outOfMemory_ = true;
            return ErrorValue();
        }
    }

    return MakeValue(type.type, components.View());
}

uint32 PlumeScriptTranslator::BytesValue(PlumePinTypeRef type, Span<const uint8> bytes, Guid node,
                                         Name pin) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type.type);
    Array<PlumeIrType> types(allocator_);
    if (layout == nullptr || !ComponentTypes(type.type, types)) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, type.type);
        return ErrorValue();
    }

    if (bytes.Size() != layout->valueBytes) {
        ReportType(PlumeCompileMessageCode::InvalidPinValue, node, pin, type.type);
        return ErrorValue();
    }

    if (type.isStatic) {
        int32 value = 0;
        if (!layout->int32Offsets.IsEmpty()) {
            platform::MemoryCopy(&value, bytes.Data() + layout->int32Offsets[0], sizeof(value));
        }

        return MakeStatic(type.type, value);
    }

    Array<PlumeIrValue> components(allocator_);
    usize component = 0;
    bool ok = true;
    for (const uint16 offset : layout->floatOffsets) {
        uint32 bits = 0;
        platform::MemoryCopy(&bits, bytes.Data() + offset, sizeof(bits));
        ok = ok && components.TryPushBack(ConstantOf(types[component++], bits));
    }

    for (const uint16 offset : layout->int32Offsets) {
        uint32 bits = 0;
        platform::MemoryCopy(&bits, bytes.Data() + offset, sizeof(bits));
        ok = ok && components.TryPushBack(ConstantOf(types[component++], bits));
    }

    for (const uint16 offset : layout->halfOffsets) {
        uint16 bits = 0;
        platform::MemoryCopy(&bits, bytes.Data() + offset, sizeof(bits));
        ok =
            ok && components.TryPushBack(builder_.ConstantFloat(Float16::FromBits(bits).ToFloat()));
        ++component;
    }

    if (!ok) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    // 저장 값 byte를 값에 표지한다(갱신만 읽는 속성의 기본값 — 6.12.13절 PU4f1b).
    const uint32 value = MakeValue(type.type, components.View());
    if (values_[value].IsError()) {
        return value;
    }

    const usize offset = storedBytes_.Size();
    if (!storedBytes_.TryAppend(bytes)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    values_[value].stored = true;
    values_[value].storedOffset = static_cast<uint32>(offset);
    values_[value].storedSize = static_cast<uint32>(bytes.Size());
    return value;
}

Span<const PlumeIrValue> PlumeScriptTranslator::Components(uint32 value) noexcept {
    FrontValue& entry = values_[value];
    if (entry.isStatic && entry.count == 0 && !entry.IsError()) {
        // static 값은 쓸 때 int32 상수 하나가 된다(bool은 0이 아니면 참).
        const PlumeIrValue constant = entry.type == PlumeTypes::Bool
                                          ? builder_.ConstantBool(entry.staticValue != 0)
                                          : builder_.ConstantInt(entry.staticValue);
        const uint32 first = static_cast<uint32>(components_.Size());
        if (!components_.TryPushBack(constant)) {
            outOfMemory_ = true;
            return Span<const PlumeIrValue>();
        }

        values_[value].first = first;
        values_[value].count = 1;
    }

    const FrontValue& stored = values_[value];
    return Span<const PlumeIrValue>(components_.Data() + stored.first, stored.count);
}

uint32 PlumeScriptTranslator::Retype(uint32 value, PlumePinTypeRef type, Guid node,
                                     Name pin) noexcept {
    const FrontValue source = values_[value];
    if (source.IsError() || source.type == type.type) {
        return value;
    }

    // 대입 규칙은 연결 규칙과 같다(UE TypesAreAssignable 엄격 모드 — int ↔ float ↔ bool,
    // color ↔ vec4, enum → int).
    if (source.isMap || type.type == PlumeTypes::ParameterMap ||
        !PlumeGraphSchema::Assignable(type, PlumePinTypeRef{source.type, source.isStatic})) {
        ReportType(PlumeCompileMessageCode::IncompatiblePinType, node, pin, source.type);
        return ErrorValue();
    }

    if (source.isStatic) {
        // static 값은 기반이 같은 타입(enum → int)으로만 온다 — 값 그대로다.
        FrontValue retyped = source;
        retyped.type = type.type;
        return AddValue(retyped);
    }

    Array<PlumeIrType> to(allocator_);
    if (!ComponentTypes(type.type, to)) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, type.type);
        return ErrorValue();
    }

    const Span<const PlumeIrValue> parts = Components(value);
    if (parts.Size() != to.Size()) {
        ReportType(PlumeCompileMessageCode::IncompatiblePinType, node, pin, source.type);
        return ErrorValue();
    }

    Array<PlumeIrValue> converted(allocator_);
    for (usize index = 0; index < parts.Size(); ++index) {
        if (!converted.TryPushBack(ConvertComponent(parts[index], to[index]))) {
            outOfMemory_ = true;
            return ErrorValue();
        }
    }

    return MakeValue(type.type, converted.View());
}

uint32 PlumeScriptTranslator::FitValue(uint32 value, PlumeTypeId type, Guid node,
                                       Name pin) noexcept {
    const FrontValue source = values_[value];
    if (source.IsError() || source.type == type) {
        return value;
    }

    // 일반 수치 출력에 맞춘다: 성분 수가 같으면 성분마다 바꾸고, 성분 하나면 모든 성분에 퍼진다
    // (HLSL 스칼라 확장).
    Array<PlumeIrType> to(allocator_);
    if (!ComponentTypes(type, to)) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, type);
        return ErrorValue();
    }

    const Span<const PlumeIrValue> parts = Components(value);
    if (parts.Size() != to.Size() && parts.Size() != 1) {
        ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin, source.type);
        return ErrorValue();
    }

    Array<PlumeIrValue> converted(allocator_);
    for (usize index = 0; index < to.Size(); ++index) {
        const PlumeIrValue part = parts[parts.Size() == 1 ? 0 : index];
        if (!converted.TryPushBack(ConvertComponent(part, to[index]))) {
            outOfMemory_ = true;
            return ErrorValue();
        }
    }

    return MakeValue(type, converted.View());
}

PlumeIrValue PlumeScriptTranslator::ConvertComponent(PlumeIrValue value, PlumeIrType to) noexcept {
    const PlumeIrType from = builder_.TypeOf(value);
    if (from == to) {
        return value;
    }

    PlumeVmOp op = PlumeVmOp::F2I;
    if (from == PlumeIrType::Float) {
        op = to == PlumeIrType::Int ? PlumeVmOp::F2I : PlumeVmOp::F2B;
    } else if (from == PlumeIrType::Int) {
        op = to == PlumeIrType::Float ? PlumeVmOp::I2F : PlumeVmOp::I2B;
    } else {
        op = to == PlumeIrType::Float ? PlumeVmOp::B2F : PlumeVmOp::B2I;
    }

    const PlumeIrValue operands[] = {value};
    return builder_.Compute(op, operands);
}

} // namespace rocks::plume_compiler_detail
