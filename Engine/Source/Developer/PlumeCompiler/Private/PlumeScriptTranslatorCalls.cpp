#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeScriptRole.h>
#include <PlumeSchema/PlumeAssignmentNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>
#include <PlumeSchema/PlumePinType.h>

// 단계 스크립트 번역기의 호출 인라인과 이름 별칭이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile.ko.md 6.12.7절, UE FunctionCall·FNiagaraAliasContext). 피호출 그래프는
// 호출 노드마다 새 틀로 펼친다(PUD61).
namespace rocks::plume_compiler_detail {

namespace {

// 호출 이름으로 쓸 수 없는 첫 마디다(5.2절 예약 이름공간 — 별칭 뒤 Module.X가 외부 상수·
// 속성·지역 이름이 되지 않게).
constexpr StringView CallReservedNames[] = {
    "Engine", "User",         "System",           "Emitter",        "Particles", "Module",
    "Local",  "Output",       "Transient",        "StackContext",   "Constants", "NPC",
    "Array",  "DataInstance", "ScriptPersistent", "ScriptTransient"};

// 인라인 노드 상태 수 상한이다(순환 없는 인라인도 지수로 늘 수 있다 — 6.12.7절).
constexpr usize PlumeTranslatorMaxNodeStates = usize{1} << 20;
// 상한을 넘었을 때 ScriptTooLarge의 대상이다.
constexpr StringView CallNodeStateLimitSubject = "inlined node states";

// FindCalleeOutput 결과: 역할 맞는 출력 노드 없음, 속성을 읽지 못한 출력 노드(알림 끝).
constexpr int32 CallOutputMissing = -1;
constexpr int32 CallOutputInvalid = -2;

bool CallIsCalleeRole(int64 role, bool& module) noexcept {
    module = role == static_cast<int64>(PlumeScriptRole::Module);
    return module || role == static_cast<int64>(PlumeScriptRole::Function) ||
           role == static_cast<int64>(PlumeScriptRole::DynamicInput);
}

bool CallSamePinType(const PlumePinTypeRef& left, const PlumePinTypeRef& right) noexcept {
    return left.type == right.type && left.isStatic == right.isStatic;
}

} // namespace

int32 PlumeScriptTranslator::FindCalleeOutput(const nodegraph::Graph& graph,
                                              bool& module) noexcept {
    const Name outputType = kindTypes_[static_cast<uint32>(PlumeNodeKind::Output)];
    for (usize index = 0; index < graph.nodes.Size(); ++index) {
        const nodegraph::GraphNode& node = graph.nodes[index];
        if (outputType.IsNone() || node.type != outputType) {
            continue;
        }

        auto reader =
            nodegraph::NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                                GeneratedType<PlumeOutputNodeProperties>::Schema());
        auto role =
            reader ? reader.Value().ReadInteger("role", static_cast<int64>(PlumeScriptRole::Module))
                   : Result<int64>::Failure(reader.Error());
        if (!role) {
            outOfMemory_ = outOfMemory_ || role.Error() == ErrorCode::OutOfMemory;
            Report(PlumeCompileMessageCode::InvalidNodeProperties, node.id, Name(), StringView());
            return CallOutputInvalid;
        }

        if (CallIsCalleeRole(role.Value(), module)) {
            return static_cast<int32>(index);
        }
    }

    return CallOutputMissing;
}

uint32 PlumeScriptTranslator::OpenCallFrame(uint32 node, StringView callName, AssetId script,
                                            Guid version) noexcept {
    const Guid id = GraphNodeOf(node).id;
    if (request_.scripts == nullptr) {
        Report(PlumeCompileMessageCode::ScriptNotFound, id, Name(), callName);
        return FrontNone;
    }

    auto document = request_.scripts->ResolveScript(script, version);
    if (!document || document.Value() == nullptr) {
        if (!document && document.Error() == ErrorCode::OutOfMemory) {
            outOfMemory_ = true;
            return FrontNone;
        }

        Report(PlumeCompileMessageCode::ScriptNotFound, id, Name(), callName);
        return FrontNone;
    }

    // 부른 틀 사슬에 같은 문서가 있으면 순환이다(키는 해석기가 돌려준 문서 — 빈 버전과 노출
    // 버전이 같은 문서면 같은 키다).
    const uint32 parent = nodes_[node].frame;
    for (uint32 frame = parent; frame != FrontNone; frame = frames_[frame].parent) {
        if (frames_[frame].document == document.Value()) {
            Report(PlumeCompileMessageCode::CallCycle, id, Name(), callName);
            return FrontNone;
        }
    }

    const nodegraph::GraphDocument& calleeDocument = *document.Value();
    const nodegraph::GraphReadView view(calleeDocument, request_.registry);
    const nodegraph::Graph* graph = view.FindGraph(calleeDocument.mainGraph);
    bool module = false;
    const int32 output = graph != nullptr ? FindCalleeOutput(*graph, module) : CallOutputMissing;
    if (output == CallOutputInvalid) {
        return FrontNone;
    }

    if (output < 0) {
        Report(PlumeCompileMessageCode::OutputNodeMissing, id, Name(), callName);
        return FrontNone;
    }

    // 모듈 별칭은 부른 틀 별칭과 호출 이름을 점으로 잇는다(UE BuildCurrentAliases).
    StringBuilder<> aliasText(allocator_);
    NameLease lease;
    const StringView parentAlias = FrameAlias(node, lease);
    if ((!parentAlias.IsEmpty() &&
         (!aliasText.TryAppend(parentAlias) || !aliasText.TryAppend(TranslatorNameSeparator))) ||
        !aliasText.TryAppend(callName)) {
        outOfMemory_ = true;
        return FrontNone;
    }

    auto alias = request_.registry.Names().TryIntern(aliasText.View());
    if (!alias) {
        outOfMemory_ = outOfMemory_ || alias.Error() == ErrorCode::OutOfMemory;
        Report(PlumeCompileMessageCode::InternalError, id, Name(), aliasText.View());
        return FrontNone;
    }

    if (!CheckStaticSetDirectly(node, aliasText.View())) {
        return FrontNone;
    }

    // 상한은 번역 전체 한 번만 알린다(뒤 호출도 같은 이유로 열리지 않는다).
    if (tooLarge_ || nodes_.Size() + graph->nodes.Size() > PlumeTranslatorMaxNodeStates) {
        if (!tooLarge_) {
            Report(PlumeCompileMessageCode::ScriptTooLarge, id, Name(), CallNodeStateLimitSubject);
        }

        tooLarge_ = true;
        return FrontNone;
    }

    const uint32 frame = OpenFrame(calleeDocument, *graph, parent, node, alias.Value());
    if (frame == FrontNone) {
        return FrontNone;
    }

    frames_[frame].output = frames_[frame].firstNode + static_cast<uint32>(output);
    frames_[frame].module = module;
    return frame;
}

StringView PlumeScriptTranslator::FrameAlias(uint32 node, NameLease& lease) const noexcept {
    // 단계 틀 별칭은 None이다(글자 "None"이 아니라 빈 별칭).
    const Name alias = frames_[nodes_[node].frame].alias;
    return alias.IsNone() ? StringView() : NameText(alias, lease);
}

bool PlumeScriptTranslator::CheckStaticSetDirectly(uint32 node, StringView alias) noexcept {
    if (FindPin(node, sourcePin_) == nullptr) {
        return true;
    }

    const uint32 map =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    if (values_[map].IsError()) {
        return true;
    }

    const Guid id = GraphNodeOf(node).id;
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction != nodegraph::PinDirection::Input || !PlumePinTypeOf(pin.type).isStatic) {
            continue;
        }

        NameLease pinLease;
        StringBuilder<> written(allocator_);
        if (!written.TryAppend(alias) || !written.TryAppend(TranslatorNameSeparator) ||
            !written.TryAppend(NameText(pin.key, pinLease))) {
            outOfMemory_ = true;
            return false;
        }

        auto writtenName = request_.registry.Names().TryFind(written.View());
        uint32 value = FrontNone;
        if (writtenName && LatestWrite(values_[map].map, writtenName.Value(), value)) {
            Report(PlumeCompileMessageCode::StaticSwitchSetDirectly, id, pin.key, written.View());
        }
    }

    return true;
}

bool PlumeScriptTranslator::CheckCallName(uint32 node, StringView callName) noexcept {
    const Guid id = GraphNodeOf(node).id;
    bool valid = !callName.IsEmpty() &&
                 callName.Find(TranslatorNameSeparator, StringComparison::CaseSensitive) ==
                     StringView::NotFound;
    for (const StringView reserved : CallReservedNames) {
        valid = valid && !EqualsIgnoringAsciiCase(callName, reserved);
    }

    // 같은 틀의 다른 호출·Assignment와 이름이 같으면 override·즉시 상수가 조용히 합쳐진다.
    const Name callType = kindTypes_[static_cast<uint32>(PlumeNodeKind::Call)];
    const Name assignmentType = kindTypes_[static_cast<uint32>(PlumeNodeKind::Assignment)];
    for (const nodegraph::GraphNode& other : GraphOf(node).nodes) {
        if (!valid) {
            break;
        }

        const bool isCall = !callType.IsNone() && other.type == callType;
        const bool isAssignment = !assignmentType.IsNone() && other.type == assignmentType;
        if (other.id == id || (!isCall && !isAssignment)) {
            continue;
        }

        auto reader = nodegraph::NodePropertyReader::Open(
            allocator_, other.properties.bytes.View(),
            isCall ? GeneratedType<PlumeCallNodeProperties>::Schema()
                   : GeneratedType<PlumeAssignmentNodeProperties>::Schema());
        auto otherName =
            reader ? reader.Value().ReadText("name") : Result<StringView>::Failure(reader.Error());
        if (!otherName) {
            outOfMemory_ = outOfMemory_ || otherName.Error() == ErrorCode::OutOfMemory;
            continue;
        }

        valid = !EqualsIgnoringAsciiCase(otherName.Value(), callName);
    }

    if (!valid) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), callName);
    }

    return valid;
}

bool PlumeScriptTranslator::LowerCall(uint32 node) noexcept {
    const Guid id = GraphNodeOf(node).id;
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, GraphNodeOf(node).properties.bytes.View(),
                                            GeneratedType<PlumeCallNodeProperties>::Schema());
    auto callName =
        reader ? reader.Value().ReadText("name") : Result<StringView>::Failure(reader.Error());
    auto script =
        reader ? reader.Value().ReadGuid("script", Guid{}) : Result<Guid>::Failure(reader.Error());
    auto version = reader ? reader.Value().ReadGuid("scriptVersion", Guid{})
                          : Result<Guid>::Failure(reader.Error());
    auto function =
        reader ? reader.Value().ReadText("function") : Result<StringView>::Failure(reader.Error());
    if (!callName || !script || !version || !function) {
        outOfMemory_ = outOfMemory_ || (!callName && callName.Error() == ErrorCode::OutOfMemory);
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        return FailOutputs(node);
    }

    // 포트 함수 호출은 데이터 포트(PU7·PU8)다.
    if (!function.Value().IsEmpty()) {
        Report(PlumeCompileMessageCode::UnsupportedFeature, id, Name(), function.Value());
        return FailOutputs(node);
    }

    if (script.Value() == Guid{}) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), callName.Value());
        return FailOutputs(node);
    }

    // 입력·피호출 출력을 기다리며 다시 들어와도 이름은 한 번만 검사한다.
    if (!nodes_[node].nameChecked) {
        if (!CheckCallName(node, callName.Value())) {
            return FailOutputs(node);
        }

        nodes_[node].nameChecked = true;
    }

    if (!RequireInputs(node)) {
        return false;
    }

    // 노드 표가 늘면(OpenFrame) 앞서 얻은 FrontNode 참조가 무효라 번호로만 다룬다.
    if (!nodes_[node].childTried) {
        nodes_[node].childTried = true;
        const uint32 child =
            OpenCallFrame(node, callName.Value(), AssetId{script.Value()}, version.Value());
        nodes_[node].child = child;
    }

    const uint32 child = nodes_[node].child;
    if (child == FrontNone) {
        return FailOutputs(node);
    }

    const uint32 calleeOutput = frames_[child].output;
    if (nodes_[calleeOutput].state == FrontNodeState::Unvisited) {
        pendingNode_ = calleeOutput;
        return false;
    }

    // 모듈은 맵 하나, 함수·동적 입력은 같은 이름 출력이다.
    const bool module = frames_[child].module;
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction != nodegraph::PinDirection::Output) {
            continue;
        }

        const PlumePinTypeRef type = PlumePinTypeOf(pin.type);
        uint32 value = FrontNone;
        if (module) {
            if (type.type == PlumeTypes::ParameterMap) {
                value = FindOutput(calleeOutput, sourcePin_);
            }
        } else {
            const nodegraph::PinDescriptor* calleePin = FindPin(calleeOutput, pin.key);
            if (calleePin != nullptr && CallSamePinType(PlumePinTypeOf(calleePin->type), type)) {
                value = FindOutput(calleeOutput, pin.key);
            }
        }

        if (value == FrontNone) {
            ReportName(PlumeCompileMessageCode::CallInterfaceMismatch, id, pin.key, pin.key);
            value = ErrorValue();
        }

        AddOutput(node, pin.key, value);
    }

    return true;
}

bool PlumeScriptTranslator::LowerFunctionInput(uint32 node, uint32 caller, Name name,
                                               PlumePinTypeRef type, bool required,
                                               Span<const uint8> defaultBytes) noexcept {
    // 노출 입력에 맞는 호출 핀이 없으면 낡은 호출이다(UE StaleFunctionCallError).
    const nodegraph::PinDescriptor* callPin = nullptr;
    for (const nodegraph::PinDescriptor& pin : Pins(caller)) {
        if (pin.direction == nodegraph::PinDirection::Input && pin.key == name) {
            callPin = &pin;
        }
    }

    if (callPin == nullptr || !CallSamePinType(PlumePinTypeOf(callPin->type), type)) {
        ReportName(PlumeCompileMessageCode::CallInterfaceMismatch, GraphNodeOf(caller).id, name,
                   name);
        AddOutput(node, outputPin_, ErrorValue());
        return true;
    }

    // 연결 → 그 값, 연결 없는 required → 호출 핀 저장 값(없으면 피호출 기본값 — PUD65), optional
    // → 피호출 기본값(UE INDEX_NONE). 피호출 기본값 근원을 먼저 확인해야 값이 한 번만 나온다.
    const FrontSource source = ResolveSource(caller, name);
    Span<const uint8> stored;
    bool valid = true;
    const bool linked = source.kind != FrontSource::Kind::Default;
    const bool storedValue = !linked && required && FindStoredValue(caller, name, stored, valid);
    const bool hasDefaultPin = FindPin(node, defaultPin_) != nullptr;
    if (!linked && !storedValue && hasDefaultPin && !Require(node, defaultPin_)) {
        return false;
    }

    const Guid id = GraphNodeOf(node).id;
    uint32 value = FrontNone;
    if (linked) {
        value = InputValue(caller, name, type);
    } else if (storedValue) {
        value = valid ? BytesValue(type, stored, GraphNodeOf(caller).id, name) : ErrorValue();
    } else {
        if (hasDefaultPin) {
            const FrontSource defaultSource = ResolveSource(node, defaultPin_);
            Span<const uint8> defaultStored;
            bool defaultValid = true;
            if (defaultSource.kind != FrontSource::Kind::Default ||
                FindStoredValue(node, defaultPin_, defaultStored, defaultValid)) {
                value = InputValue(node, defaultPin_, type);
            }
        }

        if (value == FrontNone && !defaultBytes.IsEmpty()) {
            value = BytesValue(type, defaultBytes, id, outputPin_);
        }

        if (value == FrontNone) {
            value = ZeroValue(type, id, outputPin_);
        }
    }

    AddOutput(node, outputPin_, value);
    return true;
}

Name PlumeScriptTranslator::AliasName(uint32 node, Name name, Guid id, Name pin) noexcept {
    NameLease aliasLease;
    return AliasNameWith(FrameAlias(node, aliasLease), name, id, pin);
}

Name PlumeScriptTranslator::AliasNameWith(StringView alias, Name name, Guid id, Name pin) noexcept {
    NameLease lease;
    const StringView text = NameText(name, lease);
    StringView first;
    StringView rest;
    if (!text.Split(TranslatorNameSeparator, first, rest, StringComparison::CaseSensitive)) {
        return name;
    }

    // 규칙은 차례로 건다(6.12.7절): StackContext.Module.X → Particles.Module.X →
    // Particles.<별칭>.X.
    StringBuilder<> context(allocator_);
    bool appended = true;
    bool changed = false;
    if (EqualsIgnoringAsciiCase(first, TranslatorStackContextNamespace)) {
        appended = context.TryAppend(TranslatorParticlesNamespace) &&
                   context.TryAppend(TranslatorNameSeparator) && context.TryAppend(rest);
        changed = true;
        first = TranslatorParticlesNamespace;
    }

    StringBuilder<> aliased(allocator_);
    StringView second;
    StringView tail;
    if (alias.IsEmpty()) {
        // 단계 틀은 Module 규칙이 없다.
    } else if (EqualsIgnoringAsciiCase(first, TranslatorModuleNamespace)) {
        appended = appended && aliased.TryAppend(alias) &&
                   aliased.TryAppend(TranslatorNameSeparator) && aliased.TryAppend(rest);
        changed = true;
    } else if (rest.Split(TranslatorNameSeparator, second, tail, StringComparison::CaseSensitive) &&
               EqualsIgnoringAsciiCase(second, TranslatorModuleNamespace)) {
        appended = appended && aliased.TryAppend(first) &&
                   aliased.TryAppend(TranslatorNameSeparator) && aliased.TryAppend(alias) &&
                   aliased.TryAppend(TranslatorNameSeparator) && aliased.TryAppend(tail);
        changed = true;
    }

    if (!appended) {
        outOfMemory_ = true;
        return Name();
    }

    if (!changed) {
        return name;
    }

    if (aliased.View().IsEmpty()) {
        appended = static_cast<bool>(aliased.TryAppend(context.View()));
    }

    if (!appended) {
        outOfMemory_ = true;
        return Name();
    }

    auto interned = request_.registry.Names().TryIntern(aliased.View());
    if (!interned) {
        outOfMemory_ = outOfMemory_ || interned.Error() == ErrorCode::OutOfMemory;
        Report(PlumeCompileMessageCode::InternalError, id, pin, aliased.View());
        return Name();
    }

    return interned.Value();
}

} // namespace rocks::plume_compiler_detail
