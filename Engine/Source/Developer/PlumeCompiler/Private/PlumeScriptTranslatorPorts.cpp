#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeCompileTagLookup.h>
#include <Plume/PlumePortArgumentDefault.h>
#include <Plume/PlumeTypeEditorDefault.h>
#include <Plume/PlumePortLimits.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRoles.h>
#include <Plume/PlumePortSpecifierValue.generated.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumePinNames.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeVm/PlumeVmProgram.h>

// 단계 스크립트 번역기의 데이터 포트다(Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md
// 9.8.2–9.8.6절 — UE RegisterDataInterface·HandleDataInterfaceCall). 포트 값은 포트 테이블 원소
// 번호이고 성분이 없다. 포트 함수 호출은 IR 외부 함수 호출이다.
namespace rocks::plume_compiler_detail {

namespace {

// 상한을 넘은 테이블 이름이다(ScriptTooLarge subject — 9.8.3절 상한).
constexpr StringView PortTableSubject = "ports";
constexpr StringView ExternalTableSubject = "externals";
// 근원이 다른 같은 기본 이름 원소의 접미다(#2부터 — PUD251).
constexpr uint32 PortFirstSuffix = 2;
// 이미터 별칭 앞머리다(Emitter.X → <이미터>.X, UE GetDataInterfaceName).
constexpr StringView PortEmitterPrefix = "Emitter";
constexpr StringView PortSeparator = ".";
// 포트 원소를 만들지 않는 외부 이름공간이다(9.8.4절 읽기 2).
constexpr StringView PortEnginePrefix = "Engine.";
constexpr StringView PortArrayPrefix = "Array.";

PlumePortTargets PortTargetOf(PlumeSimTarget target) noexcept {
    return target == PlumeSimTarget::Gpu ? PlumePortTargets::Gpu : PlumePortTargets::Cpu;
}

// 포트 함수 호출 노드가 가져야 할 핀 하나다(9.7.4절 차례).
struct PortExpectedPin {
    StringView text;
    StringView display;
    bool output = false;
    PlumeTypeId type;
    // 출력 key가 "<이름>#Out"이다(입력 목록에 같은 이름 — PUD100).
    bool outKey = false;
};

// 두 이름의 글이 byte로 같은가(Name 비교는 ASCII 대소문자를 무시한다).
bool PortSameText(Name left, Name right, NamePool& names) noexcept {
    auto leftText = names.Acquire(left);
    auto rightText = names.Acquire(right);
    return leftText && rightText && leftText.Value().View() == rightText.Value().View();
}

// specifier 값 목록이 같은가(key·값 글을 byte로 — 9.8.6절 선언 열쇠).
bool PortSameSpecifiers(Span<const PlumePortSpecifierValue> left,
                        Span<const PlumePortSpecifierValue> right, NamePool& names) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!PortSameText(left[index].key, right[index].key, names) ||
            !PortSameText(left[index].value, right[index].value, names)) {
            return false;
        }
    }

    return true;
}

// 두 가변 핀 목록이 (이름 글, 타입) 차례까지 같은가다(12.15.3절).
bool PortSameVariadic(Span<const PlumeCompiledVariadicName> left,
                      Span<const PlumeCompiledVariadicName> right, NamePool& names) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!PortSameText(left[index].name, right[index].name, names) ||
            left[index].type != right[index].type) {
            return false;
        }
    }

    return true;
}

} // namespace

bool PlumeScriptTranslator::IsPortType(PlumeTypeId type) noexcept {
    return type.IsValid() && PlumePortRegistry::Find(type) != nullptr;
}

uint32 PlumeScriptTranslator::MakePortValue(PlumeTypeId type, uint32 port) noexcept {
    ErrorValue();
    FrontValue value;
    value.type = type;
    value.port = port;
    return AddValue(value);
}

uint32 PlumeScriptTranslator::MakeMissingPort(PlumeTypeId type, Name subject) noexcept {
    ErrorValue();
    FrontValue value;
    value.type = type;
    value.blockedPort = subject;
    value.portMissing = true;
    return AddValue(value);
}

void PlumeScriptTranslator::ReportPortMarker(Guid node, Name pin,
                                             const FrontValue& value) noexcept {
    ReportName(value.portMissing ? PlumeCompileMessageCode::PortValueMissing
                                 : PlumeCompileMessageCode::UnsupportedFeature,
               node, pin, value.blockedPort);
}

uint32 PlumeScriptTranslator::InputPortValue(uint32 node, Name pin, PlumeTypeId type,
                                             bool member) noexcept {
    const Guid id = GraphNodeOf(node).id;
    const FrontSource source = ResolveSource(node, pin);
    if (source.kind == FrontSource::Kind::Default) {
        // 핀 저장 값 Record는 객체를 담지 못한다(9.7.4절) — 0 성분 값으로 메우지 않는다.
        ReportName(member ? PlumeCompileMessageCode::PortCallUnbound
                          : PlumeCompileMessageCode::PortValueMissing,
                   id, pin, pin);
        return ErrorValue();
    }

    const uint32 value = SourceValue(source, PlumePinTypeRef{});
    if (value == FrontNone) {
        return ErrorValue();
    }

    const FrontValue found = values_[value];
    if (found.IsError()) {
        return value;
    }

    if (found.IsBlockedPort()) {
        ReportPortMarker(id, pin, found);
        return ErrorValue();
    }

    // 연결 규칙이 같은 포트 타입만 잇는다(9.7.4절). 다르면 지금 값 통로와 같은 메시지다.
    if (!found.IsPort() || found.type != type) {
        ReportType(PlumeCompileMessageCode::IncompatiblePinType, id, pin, found.type);
        return ErrorValue();
    }

    return value;
}

uint32 PlumeScriptTranslator::AddPort(PlumeCompiledPort&& port, StringView baseName, Guid node,
                                      Name pin) noexcept {
    if (ports_.Size() >= PlumeMaxScriptPorts) {
        // 번역 전체에 한 번 알린다(뒤 원소도 같은 이유로 생기지 않는다).
        if (!portsTooLarge_) {
            Report(PlumeCompileMessageCode::ScriptTooLarge, node, pin, PortTableSubject);
        }

        portsTooLarge_ = true;
        return FrontNone;
    }

    // 이름은 테이블 안 고유다(대소문자 무시). 겹치면 처음 비는 #n이다(낮추는 차례라 결정적 —
    // PUD251).
    StringBuilder<> name(allocator_);
    if (!name.TryAppend(baseName)) {
        outOfMemory_ = true;
        return FrontNone;
    }

    for (uint32 suffix = PortFirstSuffix; PortNameTaken(name.View()); ++suffix) {
        name.Clear();
        if (!name.TryAppendFormat("{}#{}", baseName, suffix)) {
            outOfMemory_ = true;
            return FrontNone;
        }
    }

    auto interned = request_.registry.Names().TryIntern(name.View());
    if (!interned) {
        outOfMemory_ = outOfMemory_ || interned.Error() == ErrorCode::OutOfMemory;
        Report(PlumeCompileMessageCode::InternalError, node, pin, name.View());
        return FrontNone;
    }

    // 글자 "None"(대소문자 무관)은 Name None이 되어 이름 없는 원소가 된다 — 형식 읽기가 빈 이름을
    // 거절하므로 여기서 Input 속성 오류로 알린다.
    if (interned.Value().IsNone()) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, node, pin, name.View());
        return FrontNone;
    }

    port.name = interned.Value();
    if (!ports_.TryPushBack(Move(port))) {
        outOfMemory_ = true;
        return FrontNone;
    }

    return static_cast<uint32>(ports_.Size() - 1);
}

bool PlumeScriptTranslator::PortNameTaken(StringView text) const noexcept {
    for (const PlumeCompiledPort& port : ports_) {
        NameLease lease;
        if (EqualsIgnoringAsciiCase(NameText(port.name, lease), text)) {
            return true;
        }
    }

    return false;
}

Name PlumeScriptTranslator::FrameEmitterName(uint32 node) noexcept {
    const StringView emitter = frames_[nodes_[node].frame].emitter;
    if (emitter.IsEmpty()) {
        return Name();
    }

    auto interned = request_.registry.Names().TryIntern(emitter);
    if (!interned) {
        outOfMemory_ = true;
        return Name();
    }

    return interned.Value();
}

uint32 PlumeScriptTranslator::NodePortValue(uint32 node, Name name, PlumeTypeId type) noexcept {
    const Guid id = GraphNodeOf(node).id;
    // 틀이 owner·이름 접두·sourceEmitter를 정한다(UE 틀 단위 이미터 별칭 — 9.8.3절 틀과 owner).
    const FrontFrame frame = frames_[nodes_[node].frame];
    PlumeCompiledPort port(allocator_);
    port.type = type;
    port.kind = PlumeCompiledPortKind::Node;
    port.owner = PlumePortOwnerKind::Request;
    port.node = id;
    port.sourceEmitter = FrameEmitterName(node);
    if (frame.caller != FrontNone) {
        port.owner = PlumePortOwnerKind::Script;
        port.script = frame.script;
        port.scriptVersion = frame.scriptVersion;
    } else if (frame.emitterRef != FrontNone) {
        port.owner = PlumePortOwnerKind::StageEmitter;
        port.emitter = frame.emitterSlot;
    }

    // 같은 근원은 한 원소다: 같은 모듈의 두 호출이 받지 않은 포트 매개변수는 같은 객체다.
    for (usize index = 0; index < ports_.Size(); ++index) {
        const PlumeCompiledPort& earlier = ports_[index];
        if (earlier.kind == PlumeCompiledPortKind::Node && earlier.owner == port.owner &&
            earlier.script == port.script && earlier.scriptVersion == port.scriptVersion &&
            earlier.emitter == port.emitter && earlier.node == port.node &&
            earlier.sourceEmitter == port.sourceEmitter) {
            return MakePortValue(type, static_cast<uint32>(index));
        }
    }

    // 기본 이름: 이미터 틀이면 Emitter.X는 <이미터>.X, 그 밖은 <이미터>.<이름>이다.
    NameLease lease;
    const StringView text = NameText(name, lease);
    StringBuilder<> base(allocator_);
    StringView first;
    StringView rest;
    const bool split = text.Split(PortSeparator, first, rest, StringComparison::CaseSensitive);
    bool appended = true;
    if (frame.emitter.IsEmpty()) {
        appended = static_cast<bool>(base.TryAppend(text));
    } else if (split && first == PortEmitterPrefix) {
        appended =
            base.TryAppend(frame.emitter) && base.TryAppend(PortSeparator) && base.TryAppend(rest);
    } else {
        appended =
            base.TryAppend(frame.emitter) && base.TryAppend(PortSeparator) && base.TryAppend(text);
    }

    if (!appended) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    const uint32 added = AddPort(Move(port), base.View(), id, outputPin_);
    return added == FrontNone ? ErrorValue() : MakePortValue(type, added);
}

bool PlumeScriptTranslator::PortParameterNamed(StringView text) const noexcept {
    for (const PlumeCompiledPort& port : ports_) {
        NameLease lease;
        if (port.kind == PlumeCompiledPortKind::Parameter &&
            NameText(port.mapRead, lease) == text) {
            return true;
        }
    }

    return false;
}

uint32 PlumeScriptTranslator::ParameterPortValue(uint32 node, Name mapRead, PlumeTypeId type,
                                                 Guid id, Name pin) noexcept {
    NameLease lease;
    const StringView text = NameText(mapRead, lease);
    // 같은 외부 이름을 숫자로 읽었으면 타입이 다르다(포트 읽기는 uniform 테이블을 지나지 않아 따로
    // 본다 — 9.8.3절 같은 근원).
    bool numeric = false;
    for (const PlumeCompiledUniform& uniform : uniforms_) {
        numeric = numeric || uniform.name.View() == text;
    }

    for (const PlumeCompiledParameter& parameter : parameters_) {
        numeric = numeric || parameter.name.View() == text;
    }

    if (numeric) {
        Report(PlumeCompileMessageCode::TypeMismatch, id, pin, text);
        return ErrorValue();
    }

    for (usize index = 0; index < ports_.Size(); ++index) {
        const PlumeCompiledPort& earlier = ports_[index];
        // 같은 근원은 mapRead 글이 byte로 같을 때다(대소문자 구별 — 9.8.3절).
        NameLease earlierLease;
        if (earlier.kind != PlumeCompiledPortKind::Parameter ||
            NameText(earlier.mapRead, earlierLease) != text) {
            continue;
        }

        if (earlier.type != type) {
            Report(PlumeCompileMessageCode::TypeMismatch, id, pin, text);
            return ErrorValue();
        }

        return MakePortValue(type, static_cast<uint32>(index));
    }

    PlumeCompiledPort port(allocator_);
    port.type = type;
    port.kind = PlumeCompiledPortKind::Parameter;
    port.owner = PlumePortOwnerKind::None;
    port.mapRead = mapRead;
    port.sourceEmitter = FrameEmitterName(node);
    const uint32 added = AddPort(Move(port), text, id, pin);
    return added == FrontNone ? ErrorValue() : MakePortValue(type, added);
}

bool PlumeScriptTranslator::PortExternalRead(uint32 node, Name name, PlumeTypeId type, Guid id,
                                             Name pin, uint32& out) noexcept {
    NameLease lease;
    const StringView text = NameText(name, lease);
    if (!IsExternalName(text)) {
        return false;
    }

    if (text.StartsWith(PortEnginePrefix, StringComparison::CaseSensitive)) {
        // 엔진이 주는 포트 값은 없다.
        ReportType(PlumeCompileMessageCode::UnsupportedType, id, pin, type);
        out = ErrorValue();
    } else if (text.StartsWith(PortArrayPrefix, StringComparison::CaseSensitive)) {
        // 배열 포트(PU8f)가 근원을 더한다. 포트는 0으로 채울 수 없다.
        Report(PlumeCompileMessageCode::UnsupportedFeature, id, pin, text);
        out = ErrorValue();
    } else {
        // User.·NPC.(매개변수 컬렉션 — Docs/Design/Plume/12-GameplayIntegration/
        // 12.11-Pu11a1CollectionCompile.ko.md 12.11.6절)과 입자 스크립트의 System.·이미터 이름은
        // 합성이 이름으로 근원을 묶는 원소다.
        out = ParameterPortValue(node, name, type, id, pin);
    }

    return true;
}

uint32 PlumeScriptTranslator::PortChainValue(uint32 value, PlumeTypeId type, Guid id, Name pin,
                                             Name name) noexcept {
    const FrontValue found = values_[value];
    if (!found.IsError() && found.type != type) {
        ReportName(PlumeCompileMessageCode::TypeMismatch, id, pin, name);
        return ErrorValue();
    }

    return value;
}

uint32 PlumeScriptTranslator::PortMapRead(uint32 node, Name key, PlumeTypeId type, Name defaultPin,
                                          FrontDefaultUse use, uint32 map) noexcept {
    // UE HandleParameterRead 차례다(9.8.4절 읽기 1–5).
    const Guid id = GraphNodeOf(node).id;
    if (values_[map].IsError() || use == FrontDefaultUse::Failed) {
        return ErrorValue();
    }

    const Name name = AliasName(node, key, id, key);
    if (name.IsNone()) {
        return ErrorValue();
    }

    uint32 value = FrontNone;
    if (PortExternalRead(node, name, type, id, key, value)) {
        return value;
    }

    const uint32 head = values_[map].map;
    if (LatestWrite(head, name, value)) {
        return PortChainValue(value, type, id, key, name);
    }

    const uint32 frame = DefaultsFrame(node, key);
    NameLease lease;
    const StringView text = NameText(name, lease);
    const PlumeCompileVariable* variable = FindVariable(frame, key, type);
    if (MapGetMode(variable, PlumePinTypeRef{type, false}, name, text) ==
        PlumeDefaultMode::Binding) {
        return PortBindingRead(node, frame, *variable, type, head, id, key);
    }

    if (use == FrontDefaultUse::Needed && !defaultPin.IsNone()) {
        return InputPortValue(node, defaultPin, type, false);
    }

    // 인스턴스 스크립트의 인스턴스 이름(System.·활성 이미터 이름 — mapWrites와 같은 판정)은 다른
    // 스크립트나 앞 프레임이 쓴 포트 매개변수다(UE 외부 DI 등록 — 9.9.3절 PUD266). 쓰는 곳은 시스템
    // 합성의 근원 풀이가 찾는다.
    if (instance_ && IsInstanceName(text)) {
        return ParameterPortValue(node, name, type, id, key);
    }

    // 값을 찾지 못했다. 소비 자리가 PortValueMissing을 낸다(UE는 외부 DI 자리 표시로 조용히 돎 —
    // PUD252).
    return MakeMissingPort(type, key);
}

uint32 PlumeScriptTranslator::PortBindingRead(uint32 node, uint32 frame,
                                              const PlumeCompileVariable& variable,
                                              PlumeTypeId type, uint32 head, Guid id,
                                              Name pin) noexcept {
    // 묶은 이름을 규칙 2·3으로만 본다(UE는 기본값 핀 없이 다시 읽는다 — 7714–7731). 호출 틀은
    // 입구 맵(ReadBindingName과 같다)이다.
    uint32 readHead = head;
    const uint32 caller = frames_[frame].caller;
    if (caller != FrontNone) {
        const uint32 entry =
            InputValue(caller, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
        if (values_[entry].IsError()) {
            return ErrorValue();
        }

        readHead = values_[entry].map;
    }

    const Name bound = AliasNameIn(frame, variable.binding, id, pin);
    if (bound.IsNone()) {
        return ErrorValue();
    }

    uint32 value = FrontNone;
    if (PortExternalRead(node, bound, type, id, pin, value)) {
        return value;
    }

    if (LatestWrite(readHead, bound, value)) {
        return PortChainValue(value, type, id, pin, bound);
    }

    // 묶은 이름도 인스턴스 이름이면 포트 매개변수다(UE는 묶은 이름을 HandleParameterRead로 다시
    // 읽는다 — 9.9.3절).
    NameLease boundLease;
    if (instance_ && IsInstanceName(NameText(bound, boundLease))) {
        return ParameterPortValue(node, bound, type, id, pin);
    }

    ReportName(PlumeCompileMessageCode::CannotFindBinding, id, pin, variable.binding);
    return ErrorValue();
}

FrontDefaultUse PlumeScriptTranslator::ClassifyPortDefault(uint32 node, Name key, Name name,
                                                           StringView text, uint32 head,
                                                           bool mapFailed) noexcept {
    // 그래프 결함(DefaultPinLinkNotCustom)은 부른 쪽이 먼저 봤다. 그다음 외부 이름 → 사슬 쓰기 →
    // 연결(9.8.4절 기본값 분류).
    if (mapFailed || name.IsNone()) {
        return FrontDefaultUse::Unused;
    }

    if (IsExternalName(text)) {
        return FrontDefaultUse::Ignored;
    }

    uint32 existing = FrontNone;
    if (LatestWrite(head, name, existing)) {
        return FrontDefaultUse::Unused;
    }

    // 다른 틀 표가 푸는 이름의 연결은 깊이 1 문맥 컴파일이 필요하다(PU17 전 — 숫자 분류와 같다).
    if (DefaultsFrame(node, key) != nodes_[node].frame) {
        NameLease lease;
        Report(PlumeCompileMessageCode::UnsupportedFeature, GraphNodeOf(node).id, key,
               NameText(key, lease));
        return FrontDefaultUse::Failed;
    }

    return FrontDefaultUse::Needed;
}

bool PlumeScriptTranslator::PortPinsMatch(uint32 node, const PlumePortClassDesc& desc,
                                          const PlumePortFunction& function, PlumeTypeId portType,
                                          Array<PlumeCompiledVariadicName>& variadicInputs,
                                          Array<PlumeCompiledVariadicName>& variadicOutputs,
                                          Array<Name>& inputKeys,
                                          Array<Name>& outputKeys) noexcept {
    variadicInputs.Clear();
    variadicOutputs.Clear();
    inputKeys.Clear();
    outputKeys.Clear();
    const nodegraph::GraphNode& graphNode = GraphNodeOf(node);
    const bool exec =
        HasPlumePortFunctionFlag(function.flags, PlumePortFunctionFlags::RequiresExecPin);
    Array<PortExpectedPin> expected(allocator_);
    bool built = true;
    if (exec) {
        built =
            built && expected.TryPushBack(PortExpectedPin{PlumeSourcePinName, PlumeSourcePinName,
                                                          false, PlumeTypes::ParameterMap, false});
    }

    built = built && expected.TryPushBack(PortExpectedPin{desc.memberPinName, desc.memberPinName,
                                                          false, portType, false});
    for (const PlumePortArgument& argument : function.inputs) {
        auto type = PlumeTypeRegistry::Find(argument.type);
        built = built && type &&
                expected.TryPushBack(
                    PortExpectedPin{argument.name, argument.name, false, type.Value(), false});
    }

    const usize inputCount = expected.Size();
    if (exec) {
        built =
            built && expected.TryPushBack(PortExpectedPin{PlumeDestPinName, PlumeDestPinName, true,
                                                          PlumeTypes::ParameterMap, false});
    }

    for (const PlumePortArgument& argument : function.outputs) {
        auto type = PlumeTypeRegistry::Find(argument.type);
        bool sharesInput = false;
        for (usize index = 0; index < inputCount; ++index) {
            // 노드 key 규칙과 같이 대소문자를 무시한다(PlumeCallOutputPinKey — PUD100).
            sharesInput =
                sharesInput || EqualsIgnoringAsciiCase(expected[index].text, argument.name);
        }

        built = built && type &&
                expected.TryPushBack(
                    PortExpectedPin{argument.name, argument.name, true, type.Value(), sharesInput});
    }

    if (!built) {
        // 서술은 등록 검사를 지났다 — 인자 타입을 못 찾으면 할당 실패다.
        outOfMemory_ = true;
        Report(PlumeCompileMessageCode::InternalError, graphNode.id, Name(), function.name);
        return false;
    }

    // 서명이 만드는 핀마다 같은 key·방향·타입의 산 핀이 있어야 한다.
    Array<Name> matched(allocator_);
    for (const PortExpectedPin& pin : expected) {
        StringBuilder<> keyText(allocator_);
        if (!keyText.TryAppend(pin.text) ||
            (pin.outKey && !keyText.TryAppend(PlumeCallSharedOutputPinSuffix))) {
            outOfMemory_ = true;
            return false;
        }

        auto key = request_.registry.Names().TryFind(keyText.View());
        const nodegraph::PinDescriptor* found = key ? FindPin(node, key.Value()) : nullptr;
        const bool same = found != nullptr &&
                          (found->direction == nodegraph::PinDirection::Output) == pin.output &&
                          PlumePinTypeOf(found->type).type == pin.type &&
                          !PlumePinTypeOf(found->type).isStatic;
        if (!same) {
            Report(PlumeCompileMessageCode::CallInterfaceMismatch, graphNode.id,
                   key ? key.Value() : Name(), pin.display);
            return false;
        }

        if (!matched.TryPushBack(key.Value())) {
            outOfMemory_ = true;
            return false;
        }
    }

    // 서명에 없는 산 핀은 그 방향이 가변일 때만 가변 핀이다(12.15.3절 — UE VariadicInput·Output).
    const bool variadicIn =
        HasPlumePortFunctionFlag(function.flags, PlumePortFunctionFlags::VariadicInputs);
    const bool variadicOut =
        HasPlumePortFunctionFlag(function.flags, PlumePortFunctionFlags::VariadicOutputs);
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        bool known = false;
        for (const Name key : matched) {
            known = known || key == pin.key;
        }

        if (known) {
            continue;
        }

        const bool output = pin.direction == nodegraph::PinDirection::Output;
        const PlumePinTypeRef pinType = PlumePinTypeOf(pin.type);
        const PlumeTypeLayout* layout =
            pinType.type.IsValid() ? PlumeTypeRegistry::Layout(pinType.type) : nullptr;
        bool accepted = (output ? variadicOut : variadicIn) && !pinType.isStatic &&
                        layout != nullptr && layout->IsDataSetType() &&
                        pin.kind == nodegraph::PinKind::Data;
        const StringView typeName = accepted ? PlumeTypeRegistry::Name(pinType.type) : StringView();
        bool listed = function.variadicTypes.IsEmpty();
        for (const StringView allowed : function.variadicTypes) {
            listed = listed || allowed == typeName;
        }

        // 가변 핀 이름은 노드 key다. 출력 key의 "#Out"(입력과 같은 이름 — PUD100)은 뗀다.
        NameLease lease;
        StringView text = NameText(pin.key, lease);
        if (output && text.EndsWith(PlumeCallSharedOutputPinSuffix)) {
            text =
                text.SliceBytes(0, text.ByteCount() - PlumeCallSharedOutputPinSuffix.ByteCount());
        }

        if (!accepted || !listed || text.IsEmpty()) {
            Report(PlumeCompileMessageCode::CallInterfaceMismatch, graphNode.id, pin.key,
                   pin.displayName);
            return false;
        }

        auto name = request_.registry.Names().TryIntern(text);
        if (!name) {
            outOfMemory_ = true;
            return false;
        }

        Array<PlumeCompiledVariadicName>& pins = output ? variadicOutputs : variadicInputs;
        Array<Name>& keys = output ? outputKeys : inputKeys;
        if (!pins.TryPushBack(PlumeCompiledVariadicName{name.Value(), pinType.type}) ||
            !keys.TryPushBack(pin.key)) {
            outOfMemory_ = true;
            return false;
        }
    }

    // 값이나 간선이 남은 고아 핀은 갱신이 끝나지 않은 호출이다(subject 옛 key — 9.8.5절 9의 끝).
    if (!graphNode.retainedPins.IsEmpty()) {
        const Name key = graphNode.retainedPins[0].key;
        ReportName(PlumeCompileMessageCode::CallInterfaceMismatch, graphNode.id, key, key);
        return false;
    }

    return true;
}

uint32 PlumeScriptTranslator::FindOrAddExternal(
    uint32 port, const PlumePortFunction& function, Span<const PlumePortSpecifierValue> specifiers,
    Span<const PlumeCompiledVariadicName> variadicInputs,
    Span<const PlumeCompiledVariadicName> variadicOutputs, Span<const PlumeIrType> inputs,
    Span<const PlumeIrType> outputs, Guid node) noexcept {
    auto name = request_.registry.Names().TryIntern(function.name);
    if (!name) {
        outOfMemory_ = outOfMemory_ || name.Error() == ErrorCode::OutOfMemory;
        Report(PlumeCompileMessageCode::InternalError, node, Name(), function.name);
        return FrontNone;
    }

    // 선언 열쇠는 (원소, 함수, specifier 값, 가변 핀)이다(UE Functions.FindOrAdd — 9.8.6절, 가변
    // 목록은 UE FindFunctionInfoIndex — 12.15.3절).
    for (usize index = 0; index < externals_.Size(); ++index) {
        const PlumeCompiledExternal& earlier = externals_[index];
        if (earlier.port == port && earlier.function == name.Value() &&
            PortSameSpecifiers(earlier.specifiers.View(), specifiers, request_.registry.Names()) &&
            PortSameVariadic(earlier.variadicInputs.View(), variadicInputs,
                             request_.registry.Names()) &&
            PortSameVariadic(earlier.variadicOutputs.View(), variadicOutputs,
                             request_.registry.Names())) {
            return static_cast<uint32>(index);
        }
    }

    if (externals_.Size() >= PlumeVmMaxExternals) {
        if (!externalsTooLarge_) {
            Report(PlumeCompileMessageCode::ScriptTooLarge, node, Name(), ExternalTableSubject);
        }

        externalsTooLarge_ = true;
        return FrontNone;
    }

    PlumeCompiledExternal external(allocator_);
    external.port = static_cast<uint16>(port);
    external.function = name.Value();
    external.functionVersion = function.version;
    if (!external.specifiers.TryAppend(specifiers) ||
        !external.variadicInputs.TryAppend(variadicInputs) ||
        !external.variadicOutputs.TryAppend(variadicOutputs) ||
        !externals_.TryPushBack(Move(external))) {
        outOfMemory_ = true;
        return FrontNone;
    }

    uint8 flags = 0;
    if (HasPlumePortFunctionFlag(function.flags, PlumePortFunctionFlags::RequiresSerial)) {
        flags = static_cast<uint8>(flags | PlumeVmExternalRequiresSerial);
    }

    if (!HasPlumePortFunctionFlag(function.flags, PlumePortFunctionFlags::RequiresExecPin)) {
        flags = static_cast<uint8>(flags | PlumeVmExternalPure);
    }

    if (HasPlumePortFunctionFlag(function.flags, PlumePortFunctionFlags::UsesRandomCounter)) {
        flags = static_cast<uint8>(flags | PlumeVmExternalUsesRandomCounter);
    }

    // IR 선언은 이 표와 같은 차례다(번역기만 선언한다 — 9.8.6절 불변식).
    return builder_.AddExternal(static_cast<uint16>(port), function.name, inputs, outputs, flags);
}

bool PlumeScriptTranslator::ReadPortSpecifiers(uint32 node, const PlumePortFunction& function,
                                               nodegraph::NodePropertyList& list,
                                               Array<PlumePortSpecifierValue>& out) noexcept {
    const Guid id = GraphNodeOf(node).id;
    Array<StringView> keys(allocator_);
    Array<StringView> values(allocator_);
    for (usize index = 0; index < list.Count(); ++index) {
        auto element = list.Element(index);
        auto key = element ? element.Value().ReadText("key")
                           : Result<StringView>::Failure(element.Error());
        auto value = element ? element.Value().ReadText("value")
                             : Result<StringView>::Failure(element.Error());
        if (!key || !value) {
            // LowerPortCall 검사 1이 이미 읽었다 — 여기서 실패하면 내부 오류다.
            Report(PlumeCompileMessageCode::InternalError, id, Name(), function.name);
            return false;
        }

        // key는 서명에 있어야 하고(대소문자 구별) 노드 안에서 한 번이다.
        bool known = false;
        for (const PlumePortSpecifier& specifier : function.specifiers) {
            known = known || specifier.key == key.Value();
        }

        for (const StringView earlier : keys) {
            known = known && earlier != key.Value();
        }

        if (!known) {
            Report(PlumeCompileMessageCode::PortSpecifierInvalid, id, Name(), key.Value());
            return false;
        }

        if (!keys.TryPushBack(key.Value()) || !values.TryPushBack(value.Value())) {
            outOfMemory_ = true;
            return false;
        }
    }

    // 결과는 서명 차례의 모든 key다(노드가 주지 않은 key는 서술 기본값).
    out.Clear();
    for (const PlumePortSpecifier& specifier : function.specifiers) {
        StringView value = specifier.defaultValue;
        for (usize index = 0; index < keys.Size(); ++index) {
            value = keys[index] == specifier.key ? values[index] : value;
        }

        auto key = request_.registry.Names().TryIntern(specifier.key);
        auto interned = request_.registry.Names().TryIntern(value);
        if (!key || !interned) {
            outOfMemory_ = true;
            return false;
        }

        PlumePortSpecifierValue entry;
        entry.key = key.Value();
        entry.value = interned.Value();
        if (!out.TryPushBack(entry)) {
            outOfMemory_ = true;
            return false;
        }
    }

    return true;
}

uint32 PlumeScriptTranslator::PortArgumentValue(uint32 node, const PlumePortArgument& argument,
                                                PlumeTypeId type, Name key) noexcept {
    const Guid id = GraphNodeOf(node).id;
    const PlumePinTypeRef pinType{type, false};
    if (ResolveSource(node, key).kind != FrontSource::Kind::Default) {
        return InputValue(node, key, pinType);
    }

    // 연결 없는 입력: 노드 저장 값 → 서술 기본값 → 타입 편집기 기본값(9.8.5절 11 — 공용 helper가
    // 서술 기본값이 없으면 타입 편집기 기본값을 쓴다, 09.19.9절 PUD340).
    Span<const uint8> stored;
    bool valid = true;
    if (FindStoredValue(node, key, stored, valid)) {
        return valid ? BytesValue(pinType, stored, id, key) : ErrorValue();
    }

    // 타입 편집기 기본값이 0인 타입(데이터셋이 아닌 타입 포함)은 지금처럼 0 값이다.
    if (argument.defaultFloats.IsEmpty() && argument.defaultInts.IsEmpty() &&
        PlumeTypeEditorDefaultIsZero(type)) {
        return ZeroValue(pinType, id, key);
    }

    Array<uint8> bytes(allocator_);
    if (auto made = PlumePortArgumentDefaultBytes(argument, type, bytes); !made) {
        outOfMemory_ = outOfMemory_ || made.Error() == ErrorCode::OutOfMemory;
        Report(PlumeCompileMessageCode::InternalError, id, key, argument.name);
        return ErrorValue();
    }

    return BytesValue(pinType, bytes.View(), id, key);
}

bool PlumeScriptTranslator::PortCompileTags(uint32 node, const PlumePortFunction& function,
                                            Span<const uint32> values,
                                            Array<PlumePortSpecifierValue>& specifiers) noexcept {
    const Guid id = GraphNodeOf(node).id;
    // 1. 접두: 생성 함수의 specifier는 하나다(서술 검사 — UE GenerateCompilerTagPrefix). 값이 None
    // (빈 글·"None")이면 접두가 없다. None의 글은 "None"이라 글이 아니라 Name으로 본다(UE IsNone).
    NameLease prefixLease;
    const bool named = specifiers.Size() == 1 && !specifiers[0].value.IsNone();
    const StringView prefix = named ? NameText(specifiers[0].value, prefixLease) : StringView();
    if (prefix.IsEmpty()) {
        Report(PlumeCompileMessageCode::PortCompileTagPrefixMissing, id, Name(), function.name);
        return false;
    }

    // 3. 시스템·이미터 단계의 이미터 별칭(UE와 다름 — 태그 이름과 같은 규칙, PUD333).
    StringBuilder<> key(allocator_);
    const StringView emitter = frames_[nodes_[node].frame].emitter;
    if (instance_ && !emitter.IsEmpty() &&
        (!key.TryAppend(emitter) || !key.TryAppend(TranslatorNameSeparator))) {
        outOfMemory_ = true;
        return false;
    }

    // 2. 맨 위 호출이면 Module.<접두>를 틀 별칭으로 푼다(UE InTopLevelFunctionCall·
    // ResolveAliases — 모듈 틀이면 "<모듈 호출 이름>.<접두>", 단계 틀이면 "Module.<접두>").
    bool appended = true;
    if (DepthOf(node) <= 1) {
        NameLease aliasLease;
        const StringView alias = FrameAlias(node, aliasLease);
        appended = key.TryAppend(alias.IsEmpty() ? TranslatorModuleNamespace : alias) &&
                   key.TryAppend(TranslatorNameSeparator);
    }

    if (!appended || !key.TryAppend(prefix)) {
        outOfMemory_ = true;
        return false;
    }

    // 4. 외부 함수 선언의 specifier 끝에 CompilerTagKey(선언 열쇠에도 들어간다).
    auto keyName = request_.registry.Names().TryIntern(PlumeCompilerTagKeySpecifier);
    auto keyValue = request_.registry.Names().TryIntern(key.View());
    if (!keyName || !keyValue) {
        outOfMemory_ = true;
        return false;
    }

    PlumePortSpecifierValue entry;
    entry.key = keyName.Value();
    entry.value = keyValue.Value();
    if (!specifiers.TryPushBack(entry)) {
        outOfMemory_ = true;
        return false;
    }

    // 5. 서명 입력마다 태그 "<key>.<서명 입력 이름>"(메시지 없음 — UE bEmitMessageOnFailure false).
    for (usize index = 0; index < function.inputs.Size() && index < values.Size(); ++index) {
        auto pin = request_.registry.Names().TryFind(function.inputs[index].name);
        if (!WriteCompileTag(node, key.View(), function.inputs[index].name,
                             pin ? pin.Value() : Name(), values[index], false, false,
                             PlumeCompileSeverity::Display)) {
            return false;
        }
    }

    return true;
}

bool PlumeScriptTranslator::LowerPortCall(uint32 node) noexcept {
    const nodegraph::GraphNode& graphNode = GraphNodeOf(node);
    const Guid id = graphNode.id;
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, graphNode.properties.bytes.View(),
                                            GeneratedType<PlumeCallNodeProperties>::Schema());
    auto function =
        reader ? reader.Value().ReadText("function") : Result<StringView>::Failure(reader.Error());
    auto portTypeText =
        reader ? reader.Value().ReadText("portType") : Result<StringView>::Failure(reader.Error());
    auto version = reader ? reader.Value().ReadInteger("functionVersion", 0)
                          : Result<int64>::Failure(reader.Error());
    auto script =
        reader ? reader.Value().ReadGuid("script", Guid{}) : Result<Guid>::Failure(reader.Error());
    auto specifiers = reader ? reader.Value().OpenStructArray(
                                   "specifiers", GeneratedType<PlumePortSpecifierValue>::Schema())
                             : Result<nodegraph::NodePropertyList>::Failure(reader.Error());
    // 1. 속성 읽기 실패·스크립트가 있는 포트 호출(9.8.5절 — 호출 이름 검사는 하지 않는다).
    if (!function || !portTypeText || !version || !script || !specifiers) {
        outOfMemory_ =
            outOfMemory_ || (!specifiers && specifiers.Error() == ErrorCode::OutOfMemory);
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        return FailOutputs(node);
    }

    if (script.Value() != Guid{} || version.Value() < 0 ||
        version.Value() > static_cast<int64>(NumericLimits<uint32>::Max())) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), function.Value());
        return FailOutputs(node);
    }

    // specifier 원소의 key·value 글 읽기도 속성 읽기다(검사 8보다 먼저).
    for (usize index = 0; index < specifiers.Value().Count(); ++index) {
        auto element = specifiers.Value().Element(index);
        auto key = element ? element.Value().ReadText("key")
                           : Result<StringView>::Failure(element.Error());
        auto value = element ? element.Value().ReadText("value")
                             : Result<StringView>::Failure(element.Error());
        if (!key || !value) {
            const ErrorCode error = !key ? key.Error() : value.Error();
            outOfMemory_ = outOfMemory_ || error == ErrorCode::OutOfMemory;
            Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), function.Value());
            return FailOutputs(node);
        }
    }

    // 2. 일반 dataPort는 막힌 포트다(PUD112). 3. 포트 타입이 아님.
    auto found = PlumeTypeRegistry::Find(portTypeText.Value());
    const PlumeTypeId portType = found ? found.Value() : PlumeTypeId();
    if (portType == PlumeTypes::DataPort) {
        Report(PlumeCompileMessageCode::UnsupportedFeature, id, Name(), function.Value());
        return FailOutputs(node);
    }

    const PlumePortClassDesc* desc =
        IsPortType(portType) ? PlumePortRegistry::Find(portType) : nullptr;
    if (desc == nullptr) {
        Report(PlumeCompileMessageCode::PortTypeUnknown, id, Name(), portTypeText.Value());
        return FailOutputs(node);
    }

    // 4. 함수(대소문자 구별 — PUD245). 5. 판(컴파일은 갱신하지 않는다 — PUD255).
    const PlumePortFunction* signature =
        PlumePortRegistry::FindFunction(portType, function.Value());
    if (signature == nullptr) {
        Report(PlumeCompileMessageCode::PortFunctionUnknown, id, Name(), function.Value());
        return FailOutputs(node);
    }

    const auto nodeVersion = static_cast<uint32>(version.Value());
    if (nodeVersion != signature->version) {
        Report(nodeVersion < signature->version
                   ? PlumeCompileMessageCode::PortFunctionVersionMismatch
                   : PlumeCompileMessageCode::PortFunctionVersionNewer,
               id, Name(), function.Value());
        return FailOutputs(node);
    }

    // 6. 대상(UE FunctionCallDataInterfaceCPUMissing). 7. 번역 단계 역할(UE TranslationStages
    // usage — 틀 역할이 아니다, PUD257).
    const PlumePortTargets target = PortTargetOf(request_.target);
    if (!HasAllPlumePortTargets(signature->targets, target) ||
        !HasAllPlumePortTargets(desc->targets, target)) {
        Report(PlumeCompileMessageCode::PortFunctionTargetUnsupported, id, Name(),
               function.Value());
        return FailOutputs(node);
    }

    if (!PlumePortRoleAllowed(signature->roles, request_.role)) {
        Report(PlumeCompileMessageCode::PortFunctionRoleUnsupported, id, Name(), function.Value());
        return FailOutputs(node);
    }

    // 8. specifier. 9. 핀 대조.
    Array<PlumePortSpecifierValue> specifierValues(allocator_);
    Array<PlumeCompiledVariadicName> variadicInputs(allocator_);
    Array<PlumeCompiledVariadicName> variadicOutputs(allocator_);
    Array<Name> variadicInputKeys(allocator_);
    Array<Name> variadicOutputKeys(allocator_);
    if (!ReadPortSpecifiers(node, *signature, specifiers.Value(), specifierValues) ||
        !PortPinsMatch(node, *desc, *signature, portType, variadicInputs, variadicOutputs,
                       variadicInputKeys, variadicOutputKeys)) {
        return FailOutputs(node);
    }

    if (!RequireInputs(node)) {
        return false;
    }

    // 10. 멤버 핀(UE FunctionCallDataInterfaceMissingRegistration).
    auto memberKey = request_.registry.Names().TryFind(desc->memberPinName);
    const uint32 member =
        memberKey ? InputPortValue(node, memberKey.Value(), portType, true) : ErrorValue();
    if (values_[member].IsError()) {
        return FailOutputs(node);
    }

    // 11. 서명 입력: 성분을 서명 입력 차례, 입력마다 값 성분 차례로 편다(PU8d 결합 계약).
    Array<PlumeIrValue> arguments(allocator_);
    Array<PlumeIrType> inputTypes(allocator_);
    Array<PlumeIrType> types(allocator_);
    Array<uint32> argumentValues(allocator_);
    bool failed = false;
    for (const PlumePortArgument& argument : signature->inputs) {
        auto type = PlumeTypeRegistry::Find(argument.type);
        auto key = request_.registry.Names().TryFind(argument.name);
        const uint32 value = type && key
                                 ? PortArgumentValue(node, argument, type.Value(), key.Value())
                                 : ErrorValue();
        if (values_[value].IsError()) {
            failed = true;
            continue;
        }

        if (!ComponentTypes(type.Value(), types) || !inputTypes.TryAppend(types.View()) ||
            !arguments.TryAppend(Components(value)) || !argumentValues.TryPushBack(value)) {
            outOfMemory_ = true;
            return FailOutputs(node);
        }
    }

    // 가변 입력은 서명 입력 뒤에 노드 핀 차례로 편다(12.15.3절). 연결이 없으면 저장 값 → 0이다.
    for (usize index = 0; index < variadicInputs.Size(); ++index) {
        const PlumeTypeId type = variadicInputs[index].type;
        NameLease lease;
        const PlumePortArgument argument{
            NameText(variadicInputs[index].name, lease), PlumeTypeRegistry::Name(type), {}, {}, {}};
        const uint32 value = PortArgumentValue(node, argument, type, variadicInputKeys[index]);
        if (values_[value].IsError()) {
            failed = true;
            continue;
        }

        if (!ComponentTypes(type, types) || !inputTypes.TryAppend(types.View()) ||
            !arguments.TryAppend(Components(value))) {
            outOfMemory_ = true;
            return FailOutputs(node);
        }
    }

    if (failed) {
        return FailOutputs(node);
    }

    // 태그 생성 함수(9.19.3절): 접두 → CompilerTagKey specifier, 서명 입력마다 태그.
    if (HasPlumePortFunctionFlag(signature->flags, PlumePortFunctionFlags::CompileTagGenerator) &&
        !PortCompileTags(node, *signature, argumentValues.View(), specifierValues)) {
        return outOfMemory_ ? false : FailOutputs(node);
    }

    Array<PlumeIrType> outputTypes(allocator_);
    for (const PlumePortArgument& argument : signature->outputs) {
        auto type = PlumeTypeRegistry::Find(argument.type);
        if (!type || !ComponentTypes(type.Value(), types) || !outputTypes.TryAppend(types.View())) {
            outOfMemory_ = true;
            return FailOutputs(node);
        }
    }

    for (const PlumeCompiledVariadicName& pin : variadicOutputs) {
        if (!ComponentTypes(pin.type, types) || !outputTypes.TryAppend(types.View())) {
            outOfMemory_ = true;
            return FailOutputs(node);
        }
    }

    // 13. 외부 함수 선언(9.8.6절).
    const uint32 external = FindOrAddExternal(
        values_[member].port, *signature, specifierValues.View(), variadicInputs.View(),
        variadicOutputs.View(), inputTypes.View(), outputTypes.View(), id);
    if (external == FrontNone) {
        return FailOutputs(node);
    }

    // 12. exec: Dest는 Source 맵을 그대로 넘긴다(사슬 머리를 바꾸지 않는다). 호출이 사슬 순서에
    // 묶이는 것은 뒤 노드가 Dest를 따라 이 노드를 낮추기 때문이다.
    const bool exec =
        HasPlumePortFunctionFlag(signature->flags, PlumePortFunctionFlags::RequiresExecPin);
    uint32 map = FrontNone;
    if (exec) {
        auto source = request_.registry.Names().TryFind(PlumeSourcePinName);
        map =
            source && ResolveSource(node, source.Value()).kind != FrontSource::Kind::Default
                ? InputValue(node, source.Value(), PlumePinTypeRef{PlumeTypes::ParameterMap, false})
                : MakeMap(FrontNone);
    }

    const PlumeIrValue call = builder_.ExternalCall(external, arguments.View());
    // 14. 출력: 서명 출력 차례로 같은 성분 차례만큼 Project한다.
    uint32 component = 0;
    for (const PlumePortArgument& argument : signature->outputs) {
        auto type = PlumeTypeRegistry::Find(argument.type);
        Array<PlumeIrValue> parts(allocator_);
        if (!type || !ComponentTypes(type.Value(), types)) {
            outOfMemory_ = true;
            return FailOutputs(node);
        }

        for (usize index = 0; index < types.Size(); ++index) {
            if (!parts.TryPushBack(builder_.Project(call, component++))) {
                outOfMemory_ = true;
                return FailOutputs(node);
            }
        }

        // PortPinsMatch와 같이 대소문자를 무시한다(PlumeCallOutputPinKey — PUD100).
        bool sharesInput = EqualsIgnoringAsciiCase(argument.name, desc->memberPinName) ||
                           (exec && EqualsIgnoringAsciiCase(argument.name, PlumeSourcePinName));
        for (const PlumePortArgument& input : signature->inputs) {
            sharesInput = sharesInput || EqualsIgnoringAsciiCase(input.name, argument.name);
        }

        StringBuilder<> keyText(allocator_);
        if (!keyText.TryAppend(argument.name) ||
            (sharesInput && !keyText.TryAppend(PlumeCallSharedOutputPinSuffix))) {
            outOfMemory_ = true;
            return FailOutputs(node);
        }

        auto key = request_.registry.Names().TryFind(keyText.View());
        if (!key) {
            Report(PlumeCompileMessageCode::InternalError, id, Name(), keyText.View());
            return FailOutputs(node);
        }

        AddOutput(node, key.Value(), MakeValue(type.Value(), parts.View()));
    }

    // 가변 출력은 서명 출력 성분 뒤에 노드 핀 차례로 온다(12.15.3절).
    for (usize index = 0; index < variadicOutputs.Size(); ++index) {
        const PlumeTypeId type = variadicOutputs[index].type;
        Array<PlumeIrValue> parts(allocator_);
        if (!ComponentTypes(type, types)) {
            outOfMemory_ = true;
            return FailOutputs(node);
        }

        for (usize part = 0; part < types.Size(); ++part) {
            if (!parts.TryPushBack(builder_.Project(call, component++))) {
                outOfMemory_ = true;
                return FailOutputs(node);
            }
        }

        AddOutput(node, variadicOutputKeys[index], MakeValue(type, parts.View()));
    }

    if (exec) {
        auto dest = request_.registry.Names().TryFind(PlumeDestPinName);
        if (dest) {
            AddOutput(node, dest.Value(), map);
        }
    }

    return true;
}

bool PlumeScriptTranslator::NotePortWrites(uint32 head) noexcept {
    // 인스턴스 스크립트가 주 이름공간(System.·풀린 이미터 이름)에 쓴 포트 값이다(UE
    // IsPrimaryDataSetOutput(bAllowDataInterfaces) — 9.8.4절 mapWrites). 이름마다 가장 늦은 쓰기만
    // 보고, 처음 쓴 차례로 담는다.
    if (!instance_) {
        return true;
    }

    // 사슬은 head(가장 늦은 쓰기)에서 parent로 간다. 이름마다 처음 만나는 항목이 가장 늦은
    // 쓰기이고, 마지막에 만나는 자리가 처음 쓴 차례다.
    Array<uint32> latest(allocator_);
    Array<usize> first(allocator_);
    usize position = 0;
    for (uint32 entry = head; entry != FrontNone; entry = entries_[entry].parent) {
        bool seen = false;
        for (usize index = 0; index < latest.Size(); ++index) {
            if (entries_[latest[index]].name == entries_[entry].name) {
                first[index] = position;
                seen = true;
            }
        }

        if (!seen && (!latest.TryPushBack(entry) || !first.TryPushBack(position))) {
            return false;
        }

        ++position;
    }

    // 처음 쓴 차례(사슬 자리가 큰 것부터)로 담는다. 자리는 이름마다 다르므로 앞서 고른 자리보다
    // 작은 것 가운데 가장 큰 것을 고른다.
    usize bound = position;
    for (usize step = 0; step < latest.Size(); ++step) {
        usize pick = latest.Size();
        for (usize index = 0; index < latest.Size(); ++index) {
            if (first[index] < bound && (pick == latest.Size() || first[index] > first[pick])) {
                pick = index;
            }
        }

        bound = first[pick];
        const FrontMapEntry& write = entries_[latest[pick]];
        const FrontValue& value = values_[write.value];
        NameLease lease;
        if (!value.IsPort() || !IsDataSetName(NameText(write.name, lease))) {
            continue;
        }

        Array<Name>& writes = ports_[value.port].mapWrites;
        bool listed = false;
        for (const Name name : writes) {
            listed = listed || name == write.name;
        }

        if (!listed && !writes.TryPushBack(write.name)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::plume_compiler_detail
