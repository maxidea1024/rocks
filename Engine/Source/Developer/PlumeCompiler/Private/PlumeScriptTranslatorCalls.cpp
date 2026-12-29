#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeEmitterNameRules.h>
#include <Plume/PlumeScriptRole.h>
#include <PlumeSchema/PlumeAssignmentNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeGraphSchema.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>
#include <PlumeSchema/PlumePinType.h>
#include <TextLayout/Whitespace.h>

// 단계 스크립트 번역기의 호출 인라인과 이름 별칭이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile.ko.md 6.12.7절, UE FunctionCall·FNiagaraAliasContext). 피호출 그래프는
// 호출 노드마다 새 틀로 펼친다(PUD61).
namespace rocks::plume_compiler_detail {

namespace {

// FindCalleeOutput 결과: 역할 맞는 출력 노드 없음, 속성을 읽지 못한 출력 노드(알림 끝).
constexpr int32 CallOutputMissing = -1;
constexpr int32 CallOutputInvalid = -2;

bool CallIsCalleeRole(int64 role, bool& module) noexcept {
    module = role == static_cast<int64>(PlumeScriptRole::Module);
    return module || role == static_cast<int64>(PlumeScriptRole::Function) ||
           role == static_cast<int64>(PlumeScriptRole::DynamicInput);
}

// text가 비었거나 모두 공백인지다(UE FText::IsEmptyOrWhitespace — ICU u_isWhitespace 집합이라
// U+3000 같은 Unicode 공백도 공백이다). 잘못된 UTF-8은 공백이 아니다(글 그대로 이유로 보인다).
bool CallNoteIsBlank(StringView text) noexcept {
    auto points = text.TryCodePoints();
    if (!points) {
        return false;
    }

    for (const char32_t point : points.Value()) {
        if (!text::IsWhitespace(point)) {
            return false;
        }
    }

    return true;
}

bool CallSamePinType(const PlumePinTypeRef& left, const PlumePinTypeRef& right) noexcept {
    return left.type == right.type && left.isStatic == right.isStatic;
}

// 호출 핀(call)이 피호출 핀(callee)에 맞는가: 같은 타입이거나, 피호출 핀이 genericNumeric이고 호출
// 핀이 그 자리에 대입할 수 있는 수치 타입이다(UE 함수 permutation — 호출 핀이 구체 타입으로 정해진
// 호출, 6.12.15절 PUD97 일반 수치 함수 입력). static 표지는 같아야 한다.
bool CallPinFits(const PlumePinTypeRef& call, const PlumePinTypeRef& callee) noexcept {
    if (CallSamePinType(call, callee)) {
        return true;
    }

    return callee.type == PlumeTypes::GenericNumeric && call.isStatic == callee.isStatic &&
           PlumeGraphSchema::Assignable(call, callee);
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
    // 판 없는 결과는 찾지 못한 것과 같다(쿠킹이 다시 찾을 수 없다 — 9.8.6절 해석기 판).
    if (!document || document.Value().document == nullptr || document.Value().version == Guid{}) {
        if (!document && document.Error() == ErrorCode::OutOfMemory) {
            outOfMemory_ = true;
            return FrontNone;
        }

        Report(PlumeCompileMessageCode::ScriptNotFound, id, Name(), callName);
        return FrontNone;
    }

    // 폐기된 판을 부르는 켜진 호출은 Warning이다(UE NiagaraNodeFunctionCall Compile — 이유는
    // 공백뿐이면 없는 것으로 본다(UE IsEmptyOrWhitespace), 09.21.14절 PUD393).
    const PlumeResolvedScript& resolved = document.Value();
    if (resolved.deprecated &&
        GraphNodeOf(node).enableState != nodegraph::NodeEnableState::Disabled) {
        const StringView reason =
            CallNoteIsBlank(resolved.deprecationNote) ? StringView() : resolved.deprecationNote;
        ReportDetail(PlumeCompileMessageCode::ScriptDeprecated, id, callName, reason,
                     resolved.deprecationRecommendation);
    }

    // 부른 틀 사슬에 같은 문서가 있으면 순환이다(키는 해석기가 돌려준 문서 — 빈 버전과 노출
    // 버전이 같은 문서면 같은 키다).
    const uint32 parent = nodes_[node].frame;
    for (uint32 frame = parent; frame != FrontNone; frame = frames_[frame].parent) {
        if (frames_[frame].document == document.Value().document) {
            Report(PlumeCompileMessageCode::CallCycle, id, Name(), callName);
            return FrontNone;
        }
    }

    const nodegraph::GraphDocument& calleeDocument = *document.Value().document;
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

    if (!CheckStaticSetDirectly(node, aliasText.View()) || !NoteCalled(aliasText.View())) {
        return FrontNone;
    }

    // 상한은 번역 전체 한 번만 알린다(뒤 호출도 같은 이유로 열리지 않는다).
    if (tooLarge_ || nodes_.Size() + graph->nodes.Size() > TranslatorMaxNodeStates) {
        if (!tooLarge_) {
            Report(PlumeCompileMessageCode::ScriptTooLarge, id, Name(),
                   TranslatorNodeStateLimitSubject);
        }

        tooLarge_ = true;
        return FrontNone;
    }

    const uint32 frame =
        OpenFrame(calleeDocument, document.Value().variables, *graph, parent, node, alias.Value());
    if (frame == FrontNone) {
        return FrontNone;
    }

    frames_[frame].output = frames_[frame].firstNode + static_cast<uint32>(output);
    frames_[frame].module = module;
    frames_[frame].script = script;
    frames_[frame].scriptVersion = document.Value().version;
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
    for (const StringView reserved : PlumeReservedNamespaces) {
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

        // 포트 함수 호출은 틀을 열지 않아 별칭이 아니다(9.8.5절 검사 1).
        if (isCall) {
            auto otherFunction = reader.Value().ReadText("function");
            if (otherFunction && !otherFunction.Value().IsEmpty()) {
                continue;
            }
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

    // 포트 함수 호출은 외부 함수 호출로 낮춘다(9.8.5절).
    if (!function.Value().IsEmpty()) {
        return LowerPortCall(node);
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

    // 호출 입구 평가: 이 호출 구간에서 처음 등록된 변수의 기본값을 피호출 몸체보다 먼저 정한다
    // (06.12.17 PU4f2d1b — 기본값 그래프를 기다리면 다시 들어와 이어서 한다).
    if (!EvaluateEntry(node, child)) {
        return false;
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
            // 피호출 출력 이름은 목록 이름(표시 이름)이다: 입력과 이름이 같은 출력은 키가
            // "<이름>#Out"이다(6.11.3절 핀 세부, PUD100). 피호출에 없는 이름이면 낡은 호출이다.
            auto calleeName = request_.registry.Names().TryFind(pin.displayName);
            // genericNumeric 출력은 피호출이 정한 타입이다: 호출 핀이 구체 타입이면 그 타입과
            // 같아야 한다(다르면 낡은 호출 — 조용히 바꾸지 않는다).
            // 피호출 출력이 구체 타입이면 값 타입은 그 타입이다(다르면 번역기 결함).
            const nodegraph::PinDescriptor* calleePin =
                calleeName ? FindPin(calleeOutput, calleeName.Value()) : nullptr;
            const PlumePinTypeRef calleeType =
                calleePin != nullptr ? PlumePinTypeOf(calleePin->type) : PlumePinTypeRef{};
            if (calleePin != nullptr && CallPinFits(type, calleeType)) {
                value = FindOutput(calleeOutput, calleePin->key);
                const bool concrete = type.type != PlumeTypes::GenericNumeric;
                const bool differs = value != FrontNone && !values_[value].IsError() && concrete &&
                                     values_[value].type != type.type;
                if (differs && calleeType.type != PlumeTypes::GenericNumeric) {
                    Report(PlumeCompileMessageCode::InternalError, id, pin.key, StringView());
                    value = ErrorValue();
                } else if (differs) {
                    value = FrontNone;
                }
            }
        }

        if (value == FrontNone) {
            // subject는 목록 이름(표시 이름)이다 — 키 "<이름>#Out"은 화면에 없다(PUD100).
            Report(PlumeCompileMessageCode::CallInterfaceMismatch, id, pin.key, pin.displayName);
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

    if (callPin == nullptr || !CallPinFits(PlumePinTypeOf(callPin->type), type)) {
        ReportName(PlumeCompileMessageCode::CallInterfaceMismatch, GraphNodeOf(caller).id, name,
                   name);
        AddOutput(node, outputPin_, ErrorValue());
        return true;
    }

    // genericNumeric 입력은 호출 핀 타입으로 값을 받는다(구체 타입 호출 핀의 저장 값도 그
    // 타입이다). 호출 핀도 genericNumeric이면 연결된 값의 타입을 그대로 받는다(PUD97).
    const PlumePinTypeRef callType = PlumePinTypeOf(callPin->type);
    if (type.type == PlumeTypes::GenericNumeric) {
        type = callType;
    }

    // 연결 → 그 값, 연결 없는 required → 호출 핀 저장 값(없으면 피호출 기본값 — PUD65), optional
    // → 피호출 기본값(UE INDEX_NONE). 피호출 기본값 근원을 먼저 확인해야 값이 한 번만 나온다.
    const FrontSource source = ResolveSource(caller, name);
    Span<const uint8> stored;
    bool valid = true;
    const bool linked = source.kind != FrontSource::Kind::Default;
    // 포트 매개변수(9.8.3절 원소 자리 2): 연결 → 부른 쪽 포트 값(새 원소 없음 — UE
    // GetFunctionParameter), 연결 없음 → 피호출 Input의 기본 포트(owner Script). 호출 핀 저장 값·
    // required 규칙(PUD65)은 포트에 쓰지 않는다.
    if (IsPortType(type.type)) {
        AddOutput(node, outputPin_,
                  linked ? InputPortValue(caller, name, type.type, false)
                         : NodePortValue(node, name, type.type));
        return true;
    }

    // 연결 없는 일반 dataPort 매개변수는 막힌 포트 마커다(포트 기본값 자리가 없다 — PUD114).
    // 피호출 안 소비 자리가 메시지 하나를 낸다(06.12.19절 PUD112 — 0 성분 값을 조용히 쓰지 않는다).
    if (!linked && IsDataPort(type.type)) {
        AddOutput(node, outputPin_, MakeBlockedPort(type.type, name));
        return true;
    }

    const bool storedValue = !linked && required && FindStoredValue(caller, name, stored, valid);
    const bool hasDefaultPin = FindPin(node, defaultPin_) != nullptr;
    if (!linked && !storedValue && hasDefaultPin && !Require(node, defaultPin_)) {
        return false;
    }

    const Guid id = GraphNodeOf(node).id;
    uint32 value = FrontNone;
    if (linked) {
        value = InputValue(caller, name, type);
    } else if (type.type == PlumeTypes::GenericNumeric) {
        // 연결도 구체 타입 호출 핀도 없으면 타입을 정할 수 없다(UE와 같다 — 기본값으로 메우지
        // 않는다).
        Report(PlumeCompileMessageCode::UnresolvedNumeric, GraphNodeOf(caller).id, name,
               StringView());
        value = ErrorValue();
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
    return AliasNameIn(nodes_[node].frame, name, id, pin);
}

Name PlumeScriptTranslator::AliasNameIn(uint32 frameIndex, Name name, Guid id, Name pin) noexcept {
    const FrontFrame& frame = frames_[frameIndex];
    // 단계 틀 별칭은 None이다(글자 "None"이 아니라 빈 별칭).
    NameLease aliasLease;
    const StringView alias =
        frame.alias.IsNone() ? StringView() : NameText(frame.alias, aliasLease);
    NameLease lease;
    const StringView text = NameText(name, lease);
    StringView first;
    StringView rest;
    if (!text.Split(TranslatorNameSeparator, first, rest, StringComparison::CaseSensitive)) {
        return name;
    }

    StringBuilder<> aliased(allocator_);
    bool appended = true;
    bool fromModule = false;
    StringView second;
    StringView tail;
    const bool hasSecond =
        rest.Split(TranslatorNameSeparator, second, tail, StringComparison::CaseSensitive);
    if (EqualsIgnoringAsciiCase(first, TranslatorEngineNamespace)) {
        // 엔진 이름은 둘째 마디 Emitter만 바꾼다(UE AliasEngineSuppliedEmitterValue).
        if (frame.emitter.IsEmpty() || !hasSecond ||
            !EqualsIgnoringAsciiCase(second, TranslatorEmitterNamespace)) {
            return name;
        }

        appended = aliased.TryAppend(first) && aliased.TryAppend(TranslatorNameSeparator) &&
                   aliased.TryAppend(frame.emitter) && aliased.TryAppend(TranslatorNameSeparator) &&
                   aliased.TryAppend(tail);
    } else {
        // 차례는 UE AliasStandardParameter다: StackContext → 틀 문맥, 첫 마디 Emitter → 이미터
        // 이름(아니면 Module → 모듈 별칭), 첫 마디 Module 규칙을 쓰지 않았으면 둘째 마디 Module →
        // 모듈 별칭(PUD67).
        bool changed = false;
        StringView head = first;
        if (EqualsIgnoringAsciiCase(head, TranslatorStackContextNamespace)) {
            head = TranslatorContextNamespace(frame.context);
            changed = true;
        }

        bool moduleFirst = false;
        if (!frame.emitter.IsEmpty() && EqualsIgnoringAsciiCase(head, TranslatorEmitterNamespace)) {
            head = frame.emitter;
            changed = true;
        } else if (!alias.IsEmpty() && EqualsIgnoringAsciiCase(head, TranslatorModuleNamespace)) {
            head = alias;
            changed = true;
            moduleFirst = true;
            fromModule = true;
        }

        const bool moduleSecond = !moduleFirst && !alias.IsEmpty() && hasSecond &&
                                  EqualsIgnoringAsciiCase(second, TranslatorModuleNamespace);
        if (!changed && !moduleSecond) {
            return name;
        }

        appended = aliased.TryAppend(head) && aliased.TryAppend(TranslatorNameSeparator);
        if (moduleSecond) {
            appended = appended && aliased.TryAppend(alias) &&
                       aliased.TryAppend(TranslatorNameSeparator) && aliased.TryAppend(tail);
        } else {
            appended = appended && static_cast<bool>(aliased.TryAppend(rest));
        }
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

    // Module.로 별칭된 이름은 이미터 경계에서 가린다(UE ConditionalUpdateAliasedVariable — 한 번
    // Module.로 만나면 그 이름은 모듈 매개변수로 남는다).
    if (fromModule && !moduleAliased_.Contains(interned.Value()) &&
        !moduleAliased_.TryPushBack(interned.Value())) {
        outOfMemory_ = true;
        return Name();
    }

    return interned.Value();
}

bool PlumeScriptTranslator::AppendAssignmentTarget(uint32 node, StringView target,
                                                   StringBuilderBase& out) noexcept {
    const FrontFrame& frame = frames_[nodes_[node].frame];
    StringView first;
    StringView rest;
    if (!target.Split(TranslatorNameSeparator, first, rest, StringComparison::CaseSensitive)) {
        return static_cast<bool>(out.TryAppend(target));
    }

    // UE AliasAssignmentInputNamespace: StackContext → 틀 문맥, 그다음 Emitter → 이미터 이름.
    StringView head = first;
    if (EqualsIgnoringAsciiCase(head, TranslatorStackContextNamespace)) {
        head = TranslatorContextNamespace(frame.context);
    }

    if (!frame.emitter.IsEmpty() && EqualsIgnoringAsciiCase(head, TranslatorEmitterNamespace)) {
        head = frame.emitter;
    }

    return out.TryAppend(head) && out.TryAppend(TranslatorNameSeparator) && out.TryAppend(rest);
}

} // namespace rocks::plume_compiler_detail
