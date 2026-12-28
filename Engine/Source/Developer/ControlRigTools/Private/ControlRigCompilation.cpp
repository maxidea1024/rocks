#include "ControlRigCompilation.h"

#include <ContentHashing/ContentHasher.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigProgramFile.h>
#include <ControlRig/RigProgramLimits.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <ControlRigTools/ControlRigSourceMap.h>
#include <Core/Algorithms.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 문서의 확인, 그래프의 색인, 결과의 확인이다.
namespace rocks {

ControlRigCompilation::ControlRigCompilation(const ControlRigCompileInput& input,
                                             Allocator& allocator,
                                             nodegraph::GraphDiagnosticList& diagnostics) noexcept
    : input_(input), allocator_(allocator), diagnostics_(diagnostics),
      names_(input.registry.Names()), flat_(allocator), owners_(allocator), nodes_(allocator),
      reached_(allocator), connections_(allocator), uses_(allocator), ends_(allocator),
      events_(allocator), calls_(allocator), namedEvents_(allocator), variableIndices_(allocator),
      variableTypes_(allocator), reported_(allocator), instructions_(allocator),
      instructionNodes_(allocator), operands_(allocator), constants_(allocator),
      constantIndices_(allocator), nextConstants_(allocator), pendingNumbers_(allocator),
      numbers_(allocator), constantNames_(allocator), nameIndices_(allocator), works_(allocator),
      variables_(allocator), programNodes_(allocator), programNodeSources_(allocator),
      copies_(allocator), jumps_(allocator), loops_(allocator), programEvents_(allocator),
      code_(allocator), codeNodes_(allocator), insertions_(allocator), insertionKeys_(allocator),
      blocks_(allocator), places_(allocator), pending_(allocator) {
}

Result<void> ControlRigCompilation::Run(Array<uint8>& out) noexcept {
    if (!input_.catalog.IsCurrent()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    using Step = Result<void> (ControlRigCompilation::*)() noexcept;
    constexpr Step Steps[] = {
        &ControlRigCompilation::CheckDocument,
        &ControlRigCompilation::CheckVariables,
        &ControlRigCompilation::Flatten,
        &ControlRigCompilation::IndexGraph,
        &ControlRigCompilation::FindEvents,
        &ControlRigCompilation::Gather,
        &ControlRigCompilation::SettleAnyTypes,
        &ControlRigCompilation::CheckConnections,
        &ControlRigCompilation::CheckVariableNodes,
        &ControlRigCompilation::CheckCycles,
        &ControlRigCompilation::WalkEvents,
        &ControlRigCompilation::CheckEventCalls,
        &ControlRigCompilation::WarnUnexecuted,
        &ControlRigCompilation::MarkLive,
        &ControlRigCompilation::EmitEvents,
    };
    for (const Step step : Steps) {
        if (auto done = (this->*step)(); !done) {
            return done;
        }

        if (hasErrors_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto written = Write(out); !written) {
        return written;
    }

    return hasErrors_ ? Result<void>::Failure(ErrorCode::InvalidArgument) : Result<void>::Success();
}

Result<void> ControlRigCompilation::CheckDocument() noexcept {
    if (!(input_.document.domain == input_.catalog.Domain())) {
        return Report(Code::WrongDomain, None, Name(), "The document is not a control rig graph");
    }

    nodegraph::GraphViolationList violations(allocator_);
    auto valid = nodegraph::ValidateGraphDocument(input_.document, nullptr, input_.registry,
                                                  allocator_, violations);
    if (valid) {
        return Result<void>::Success();
    }

    if (valid.Error() != ErrorCode::InvalidArgument || violations.items.IsEmpty()) {
        return valid;
    }

    hasErrors_ = true;
    return nodegraph::AppendViolationDiagnostics(violations, input_.asset, diagnostics_);
}

Result<void> ControlRigCompilation::Flatten() noexcept {
    view_.Emplace(input_.document, input_.registry);
    graph_ = view_->FindGraph(input_.document.mainGraph);
    if (graph_ == nullptr) {
        // 불변식(GI12)이 막는다.
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    nodegraph::Graph flat(allocator_);
    nodegraph::FlattenProblem problem;
    auto flattened =
        nodegraph::FlattenCollapsedGraphs(input_.document, *graph_, names_, flat, owners_, problem);
    if (!flattened) {
        return Result<void>::Failure(flattened.Error());
    }

    if (problem.kind != nodegraph::FlattenProblemKind::None) {
        hasErrors_ = true;
        return diagnostics_.Add(nodegraph::GraphDiagnosticSeverity::Error,
                                static_cast<uint32>(Code::CollapsedInvalid), input_.asset,
                                graph_->id, problem.node, Name(),
                                "The collapsed graph cannot be expanded");
    }

    if (flattened.Value()) {
        flat_.domain = input_.document.domain;
        flat_.mainGraph = flat.id;
        if (auto pushed = flat_.graphs.TryPushBack(Move(flat)); !pushed) {
            return pushed;
        }

        // 찾기는 정규 순서를 쓴다.
        if (auto sorted = nodegraph::CanonicalizeGraphDocument(flat_, nullptr, names_, allocator_);
            !sorted) {
            return sorted;
        }

        view_.Emplace(flat_, input_.registry);
        graph_ = &flat_.graphs[0];
        algo::Sort(owners_.View(), [](const nodegraph::FlattenedNodeOwner& left,
                                      const nodegraph::FlattenedNodeOwner& right) noexcept {
            return GuidLess(left.node, right.node);
        });
    }

    links_.Emplace(*view_, *graph_, nothingPending_, allocator_);
    return Result<void>::Success();
}

Result<void> ControlRigCompilation::IndexGraph() noexcept {
    if (auto reserved = nodes_.TryReserve(graph_->nodes.Size()); !reserved) {
        return reserved;
    }

    for (const nodegraph::GraphNode& source : graph_->nodes) {
        Node node;
        node.graph = &source;
        node.type = input_.catalog.Find(source.type);
        (void)nodes_.TryPushBack(Move(node));
    }

    return Result<void>::Success();
}

RigProgramTables ControlRigCompilation::Tables() const noexcept {
    RigProgramTables tables;
    tables.instructions = instructions_.View();
    tables.operands = operands_.View();
    tables.constants = constants_.View();
    tables.numbers = numbers_.View();
    tables.names = constantNames_.View();
    tables.works = works_.View();
    tables.variables = variables_.View();
    tables.nodes = programNodes_.View();
    tables.copies = copies_.View();
    tables.jumps = jumps_.View();
    tables.loops = loops_.View();
    tables.events = programEvents_.View();
    return tables;
}

Result<void> ControlRigCompilation::Write(Array<uint8>& out) noexcept {
    auto written = WriteRigProgram(Tables(), names_, out);
    if (!written && written.Error() != ErrorCode::CapacityExceeded) {
        return written;
    }

    if (!written || out.Size() > RigMaxProgramBytes) {
        return Report(Code::ProgramTooLarge, None, Name(), "The compiled rig is too large");
    }

    // 게임이 읽는 길로 다시 읽어 본다. 여기서 걸리면 문서가 아니라 컴파일러가 틀린 것이다.
    auto loaded = LoadRigProgram(out.View(), input_.catalog.Nodes(), names_, allocator_);
    if (loaded) {
        return Result<void>::Success();
    }

    return IsControlRigDocumentError(loaded.Error())
               ? ReportFormat(Code::InternalError, None, Name(),
                              "The compiled program cannot be read back (error {})",
                              static_cast<uint32>(loaded.Error()))
               : Result<void>::Failure(loaded.Error());
}

Result<void> ControlRigCompilation::FillSourceMap(Span<const uint8> program,
                                                  ControlRigSourceMap& out) const noexcept {
    out.Clear();
    for (const uint32 node : programNodeSources_) {
        if (auto added = out.nodes.TryPushBack(SourceOf(node)); !added) {
            return added;
        }
    }

    for (const uint32 node : instructionNodes_) {
        if (auto added = out.instructions.TryPushBack(SourceOf(node)); !added) {
            return added;
        }
    }

    out.program = ContentHasher::Hash(program);
    return Result<void>::Success();
}

uint32 ControlRigCompilation::IndexOf(Guid id) const noexcept {
    const nodegraph::GraphNode* const found = view_->FindNode(*graph_, id);
    return found != nullptr ? static_cast<uint32>(found - graph_->nodes.Data()) : None;
}

bool ControlRigCompilation::IsFlow(uint32 node, Kind kind) const noexcept {
    const ControlRigCatalogNode* const type = nodes_[node].type;
    return type != nullptr && type->flow != nullptr && type->flow->kind == kind;
}

bool ControlRigCompilation::IsLoop(uint32 node) const noexcept {
    return IsFlow(node, Kind::ForLoop) || IsFlow(node, Kind::ForEach);
}

bool ControlRigCompilation::IsValueNode(uint32 node) const noexcept {
    const ControlRigCatalogNode* const type = nodes_[node].type;
    if (type == nullptr) {
        return false;
    }

    return type->flow != nullptr ? IsFlow(node, Kind::If) || IsFlow(node, Kind::Select) ||
                                       IsFlow(node, Kind::Constant)
                                 : type->node.type.kind == RigNodeKind::Pure;
}

bool ControlRigCompilation::IsExecuted(const ControlRigCatalogNode& type) const noexcept {
    if (type.flow == nullptr) {
        return type.node.type.kind == RigNodeKind::Execution;
    }

    return !IsControlRigEvent(type.flow->kind) && type.flow->kind != Kind::If &&
           type.flow->kind != Kind::Select && type.flow->kind != Kind::GetVariable &&
           type.flow->kind != Kind::Constant;
}

Span<const ControlRigNodePin> ControlRigCompilation::PinsOf(uint32 node) const noexcept {
    const UniquePtr<ControlRigNodePinList>& pins = nodes_[node].pins;
    return pins ? pins->View() : Span<const ControlRigNodePin>();
}

uint32 ControlRigCompilation::FindPinIndex(uint32 node, StringView key) const noexcept {
    const Span<const ControlRigNodePin> pins = PinsOf(node);
    for (uint32 index = 0; index < pins.Size(); ++index) {
        if (pins[index].pin.key == key) {
            return index;
        }
    }

    return None;
}

uint32 ControlRigCompilation::TargetOf(uint32 node, StringView key) const noexcept {
    return uses_[nodes_[node].firstUse + FindPinIndex(node, key)].target;
}

uint32 ControlRigCompilation::NextOf(uint32 node) const noexcept {
    const Span<const ControlRigNodePin> pins = PinsOf(node);
    for (uint32 index = 0; index < pins.Size(); ++index) {
        if (pins[index].pin.kind == RigPinKind::Execution &&
            pins[index].pin.direction == RigPinDirection::Output) {
            return uses_[nodes_[node].firstUse + index].target;
        }
    }

    return None;
}

bool ControlRigCompilation::HasAnyPin(uint32 node) const noexcept {
    for (const ControlRigNodePin& pin : PinsOf(node)) {
        if (IsRigAnyPinType(pin.type)) {
            return true;
        }
    }

    return false;
}

nodegraph::PinTypeId ControlRigCompilation::TypeOf(uint32 node, uint32 pin) const noexcept {
    const nodegraph::PinTypeId type = PinsOf(node)[pin].type;
    return IsRigAnyPinType(type) ? RigPinTypeAs(nodes_[node].element, type == RigAnyArrayPinType ||
                                                                          nodes_[node].isAnyArray)
                                 : type;
}

nodegraph::PinTypeId ControlRigCompilation::TypeOf(uint32 node, uint32 pin,
                                                   RigValueComponent component) const noexcept {
    const nodegraph::PinTypeId type = TypeOf(node, pin);
    RigComponentLayout layout;
    return component != RigValueComponent::Whole &&
                   FindRigValueComponent(RigPinValueType(type), component, layout)
               ? RigPinTypeOf(layout.type, false)
               : type;
}

StringView ControlRigCompilation::TypeName(nodegraph::PinTypeId type) const noexcept {
    const Span<const nodegraph::PinTypeInfo> types = input_.catalog.PinTypes().Table().types;
    return type < types.Size() ? types[type].name : StringView("None");
}

ControlRigSourceNode ControlRigCompilation::SourceOf(uint32 node) const noexcept {
    const Guid id = nodes_[node].graph->id;
    const usize at =
        algo::LowerBound(owners_.View(), id,
                         [](const nodegraph::FlattenedNodeOwner& owner, const Guid& key) noexcept {
                             return GuidLess(owner.node, key);
                         });
    const bool isFlattened = at < owners_.Size() && owners_[at].node == id;
    return {isFlattened ? owners_[at].graph : input_.document.mainGraph, id};
}

Result<void> ControlRigCompilation::Report(Code code, uint32 node, Name pin, StringView message,
                                           nodegraph::GraphDiagnosticSeverity severity) noexcept {
    hasErrors_ = hasErrors_ || severity == nodegraph::GraphDiagnosticSeverity::Error;
    if (node == None) {
        return diagnostics_.Add(severity, static_cast<uint32>(code), input_.asset,
                                input_.document.mainGraph, Guid{}, pin, message);
    }

    // 값 노드는 블록마다 다시 만들므로 같은 잘못을 여러 번 만난다.
    uint64 key = HashCombine(Hash<Name>{}(pin), static_cast<uint64>(node));
    key = HashCombine(key, static_cast<uint64>(code));
    auto added = reported_.FindOrAdd(key, uint32(node));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value().outcome == InsertOutcome::AlreadyPresent) {
        return Result<void>::Success();
    }

    const ControlRigSourceNode source = SourceOf(node);
    return diagnostics_.Add(severity, static_cast<uint32>(code), input_.asset, source.graph,
                            source.node, pin, message);
}

Result<void> ControlRigCompilation::Stop(Code code, uint32 node, StringView message) noexcept {
    if (auto reported = Report(code, node, Name(), message); !reported) {
        return reported;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> CompileControlRigGraph(const ControlRigCompileInput& input, Allocator& allocator,
                                    nodegraph::GraphDiagnosticList& diagnostics, Array<uint8>& out,
                                    ControlRigSourceMap* sourceMap) noexcept {
    out.Clear();
    if (sourceMap != nullptr) {
        sourceMap->Clear();
    }

    ControlRigCompilation compilation(input, allocator, diagnostics);
    auto compiled = compilation.Run(out);
    if (compiled && sourceMap != nullptr) {
        compiled = compilation.FillSourceMap(out.View(), *sourceMap);
    }

    if (!compiled) {
        out.Clear();
        if (sourceMap != nullptr) {
            sourceMap->Clear();
        }
    }

    return compiled;
}

} // namespace rocks
