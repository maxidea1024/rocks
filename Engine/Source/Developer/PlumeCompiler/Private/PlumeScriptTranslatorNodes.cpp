#include "PlumeScriptTranslator.h"

#include "PlumeNumericOutput.h"

#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeCommonAttributes.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeConvertConnection.generated.h>
#include <PlumeSchema/PlumeConvertNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputUsage.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeSchema/PlumeStaticSwitchNodeProperties.generated.h>
#include <PlumeSchema/PlumeStaticSwitchType.h>

// 단계 스크립트 번역기의 노드 낮추기다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절
// 노드 규칙). 모든 낮추기는 먼저 필요한 근원을 확인(Require — 아직이면 false)하고, 그 뒤에만 값을
// 만든다.
namespace rocks::plume_compiler_detail {

namespace {

// 대상 선택(CPU VM)이 고르는 경우 번호다(경우 이름 테이블의 첫 칸).
constexpr uint32 NodeCpuTargetCase = 0;

// If·Select bool의 경우 수(참·거짓)다. StaticSwitch caseCount 기본값도 같다(UE 기본 bool).
constexpr usize NodeTwoCases = 2;

// 내장 타입 성분 이름이다(UE 구조체 속성 이름 — FVector·FLinearColor·FQuat·FNiagaraID).
constexpr StringView NodeVectorComponents[] = {"X", "Y", "Z", "W"};
constexpr StringView NodeColorComponents[] = {"R", "G", "B", "A"};
constexpr StringView NodeIdComponents[] = {"Index", "AcquireTag"};
constexpr StringView NodeScalarComponent = "Value";

bool NodeFindIn(Span<const StringView> names, StringView name, usize count, uint32& out) noexcept {
    for (usize index = 0; index < count && index < names.Size(); ++index) {
        if (names[index] == name) {
            out = static_cast<uint32>(index);
            return true;
        }
    }

    return false;
}

// 내장(struct가 아닌) 타입 성분 이름의 타입 안 성분 번호다. 없으면 false.
bool NodeBuiltinIndex(PlumeTypeId type, StringView name, usize count, uint32& out) noexcept {
    if (count == 1) {
        out = 0;
        return name == NodeScalarComponent;
    }

    if (type == PlumeTypes::Color) {
        return NodeFindIn(Span<const StringView>(NodeColorComponents), name, count, out);
    }

    if (type == PlumeTypes::Id) {
        return NodeFindIn(Span<const StringView>(NodeIdComponents), name, count, out);
    }

    return NodeFindIn(Span<const StringView>(NodeVectorComponents), name, count, out);
}

// struct 안 값(type)의 path 성분 번호를 부모 값 성분 차례로 out 끝에 더한다. floatBase·intBase는
// 이 값의 float·int32 성분이 부모 값 성분 차례에서 시작하는 번호다(struct 값은 float 성분 다음
// int32 성분 — 필드마다 제 float·int32 성분이 그 구역 안에 차례로 있다). half 성분은 struct
// 필드로 옮기지 않는다(false). 결과: 찾으면 참, 모르는 이름·half면 거짓, 할당 실패 OutOfMemory.
Result<bool> NodeMemberPath(PlumeTypeId type, StringView path, uint32 floatBase, uint32 intBase,
                            Array<uint32>& out) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || !layout->IsDataSetType() || !layout->halfOffsets.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    const uint32 floats = static_cast<uint32>(layout->floatOffsets.Size());
    const uint32 ints = static_cast<uint32>(layout->int32Offsets.Size());
    if (path.IsEmpty()) {
        for (uint32 index = 0; index < floats + ints; ++index) {
            const uint32 component = index < floats ? floatBase + index : intBase + index - floats;
            if (auto pushed = out.TryPushBack(component); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }

        return Result<bool>::Success(true);
    }

    // 첫 점 앞이 이 값의 이름, 뒤가 그 안의 경로다(빈 이름·빈 나머지는 모르는 경로).
    StringView head = path;
    StringView rest;
    const bool dotted = path.Split(".", head, rest, StringComparison::CaseSensitive);
    if (head.IsEmpty() || (dotted && rest.IsEmpty())) {
        return Result<bool>::Success(false);
    }

    if (layout->typeClass != PlumeTypeClass::Struct) {
        uint32 index = 0;
        if (!rest.IsEmpty() || !NodeBuiltinIndex(type, head, floats + ints, index)) {
            return Result<bool>::Success(false);
        }

        const uint32 component = index < floats ? floatBase + index : intBase + index - floats;
        if (auto pushed = out.TryPushBack(component); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        return Result<bool>::Success(true);
    }

    uint32 floatsBefore = 0;
    uint32 intsBefore = 0;
    for (const PlumeStructMember& member : PlumeTypeRegistry::StructMembers(type)) {
        const PlumeTypeLayout* memberLayout = PlumeTypeRegistry::Layout(member.type);
        if (memberLayout == nullptr) {
            return Result<bool>::Success(false);
        }

        if (member.name == head) {
            return NodeMemberPath(member.type, rest, floatBase + floatsBefore, intBase + intsBefore,
                                  out);
        }

        floatsBefore += static_cast<uint32>(memberLayout->floatOffsets.Size());
        intsBefore += static_cast<uint32>(memberLayout->int32Offsets.Size());
    }

    return Result<bool>::Success(false);
}

// Convert 연결 성분 경로 path(UE FNiagaraConvertConnection 경로를 점으로 이은 글 — 빈 글은 값
// 전체)의 성분 번호를 값 성분 차례(float → int32 → half)로 out에 쓴다(06.12.4절 PUD407). 값 전체는
// half까지 모든 성분이다. 내장 타입은 성분 이름 하나(X·R·Index·Value), struct는 필드 이름과 그
// 안의 경로(BaryCoord·BaryCoord.X)다. 결과: 찾으면 참, 모르는 경로는 거짓, 할당 실패 OutOfMemory.
Result<bool> NodeComponentPath(PlumeTypeId type, StringView path, Array<uint32>& out) noexcept {
    out.Clear();
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || !layout->IsDataSetType()) {
        return Result<bool>::Success(false);
    }

    const uint32 floats = static_cast<uint32>(layout->floatOffsets.Size());
    const uint32 ints = static_cast<uint32>(layout->int32Offsets.Size());
    const uint32 count = floats + ints + static_cast<uint32>(layout->halfOffsets.Size());
    if (path.IsEmpty()) {
        for (uint32 index = 0; index < count; ++index) {
            if (auto pushed = out.TryPushBack(index); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }

        return Result<bool>::Success(true);
    }

    if (layout->typeClass != PlumeTypeClass::Struct) {
        // 내장 타입은 성분 차례 그대로다(half 벡터 포함).
        uint32 index = 0;
        if (!NodeBuiltinIndex(type, path, count, index)) {
            return Result<bool>::Success(false);
        }

        if (auto pushed = out.TryPushBack(index); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        return Result<bool>::Success(true);
    }

    return NodeMemberPath(type, path, 0, floats, out);
}

} // namespace

bool PlumeScriptTranslator::LowerNode(uint32 node) noexcept {
    if (IsReroute(node)) {
        return LowerReroute(node);
    }

    PlumeNodeKind kind = PlumeNodeKind::Input;
    if (!KindOf(node, kind)) {
        NameLease lease;
        return LowerUnsupported(node, NameText(GraphNodeOf(node).type, lease));
    }

    switch (kind) {
    case PlumeNodeKind::Input:
        return LowerInput(node);
    case PlumeNodeKind::Output:
        return LowerOutput(node);
    case PlumeNodeKind::MapGet:
        return LowerMapGet(node);
    case PlumeNodeKind::MapSet:
        return LowerMapSet(node);
    case PlumeNodeKind::Select:
        return LowerSelect(node);
    case PlumeNodeKind::If:
        return LowerIf(node);
    case PlumeNodeKind::StaticSwitch:
        return LowerStaticSwitch(node);
    case PlumeNodeKind::UsageSelect:
        return PassCase(node, UsageCase(node), false);
    case PlumeNodeKind::TargetSelect:
        return PassCase(node, NodeCpuTargetCase, false);
    case PlumeNodeKind::Convert:
        return LowerConvert(node);
    case PlumeNodeKind::AutoConvert:
        return LowerAutoConvert(node);
    case PlumeNodeKind::Op:
        return LowerOp(node);
    case PlumeNodeKind::Call:
        return LowerCall(node);
    case PlumeNodeKind::CustomCode:
        return LowerCustomCode(node);
    case PlumeNodeKind::Assignment:
        return LowerAssignment(node);
    case PlumeNodeKind::EmitterRef:
        return LowerEmitterRef(node);
    case PlumeNodeKind::OutputTag:
        return LowerOutputTag(node);
    case PlumeNodeKind::WriteEvent:
        return LowerWriteEvent(node);
    case PlumeNodeKind::ReadEvent:
        return LowerReadEvent(node);
    default:
        break;
    }

    return LowerUnsupported(node, PlumeNodeTypeName(kind));
}

bool PlumeScriptTranslator::FailOutputs(uint32 node) noexcept {
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction == nodegraph::PinDirection::Output) {
            AddOutput(node, pin.key, ErrorValue());
        }
    }

    return true;
}

bool PlumeScriptTranslator::LowerUnsupported(uint32 node, StringView subject) noexcept {
    Report(PlumeCompileMessageCode::UnsupportedNode, GraphNodeOf(node).id, Name(), subject);
    return FailOutputs(node);
}

bool PlumeScriptTranslator::LowerReroute(uint32 node) noexcept {
    if (!Require(node, inPin_)) {
        return false;
    }

    // Reroute는 값을 넘기는 자리다(막힌 포트 마커도 그대로 — 06.12.19절 PUD112).
    AddOutput(node, outPin_, ForwardValue(node, inPin_, PlumePinTypeRef{}));
    return true;
}

bool PlumeScriptTranslator::LowerInput(uint32 node) noexcept {
    const nodegraph::GraphNode& graphNode = GraphNodeOf(node);
    const nodegraph::PinDescriptor* output = FindPin(node, outputPin_);
    if (output == nullptr) {
        return true;
    }

    const PlumePinTypeRef type = PlumePinTypeOf(output->type);
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, graphNode.properties.bytes.View(),
                                            GeneratedType<PlumeInputNodeProperties>::Schema());
    auto usage =
        reader ? reader.Value().ReadInteger("usage", static_cast<int64>(PlumeInputUsage::Parameter))
               : Result<int64>::Failure(reader.Error());
    auto exposed =
        reader ? reader.Value().ReadBool("exposed", true) : Result<bool>::Failure(reader.Error());
    auto required =
        reader ? reader.Value().ReadBool("required", true) : Result<bool>::Failure(reader.Error());
    auto nameText =
        reader ? reader.Value().ReadText("name") : Result<StringView>::Failure(reader.Error());
    auto defaultBytes = reader ? reader.Value().ReadBytes("defaultValue")
                               : Result<Span<const uint8>>::Failure(reader.Error());
    // 입력 이름은 이 노드가 정한다. 그래서 pool에 아직 없으면 만든다(TryFind는 다른 곳이 먼저
    // 만든 이름만 찾아, 처음 보는 이름이 속성 오류가 됐다).
    auto name = nameText ? request_.registry.Names().TryIntern(nameText.Value())
                         : Result<Name>::Failure(nameText.Error());
    if (!usage || !exposed || !required || !defaultBytes || !name) {
        outOfMemory_ = outOfMemory_ || (!name && name.Error() == ErrorCode::OutOfMemory);
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, output->key,
               nameText ? nameText.Value() : StringView());
        AddOutput(node, output->key, ErrorValue());
        return true;
    }

    // usage가 parameterMap 판정보다 먼저다(6.12.7절 — 번역기 상수·즉시 상수 Input).
    const auto inputUsage = static_cast<PlumeInputUsage>(usage.Value());
    // 포트 타입 Input은 Parameter usage만 받는다(UE도 DI는 Parameter Input만 등록한다 — 9.8.3절
    // 원소 자리 1). 다른 usage의 먼저 오는 메시지보다 앞선다.
    if (IsPortType(type.type) && inputUsage != PlumeInputUsage::Parameter) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, graphNode.id, output->key, type.type);
        AddOutput(node, output->key, ErrorValue());
        return true;
    }

    if (inputUsage == PlumeInputUsage::TranslatorConstant) {
        AddOutput(node, output->key,
                  TranslatorConstantValue(node, nameText.Value(), type, graphNode.id, output->key));
        return true;
    }

    if (inputUsage == PlumeInputUsage::RapidIterationParameter) {
        AddOutput(node, output->key,
                  RapidInputValue(node, nameText.Value(), type, defaultBytes.Value(), graphNode.id,
                                  output->key));
        return true;
    }

    // 피호출 틀의 노출된 매개변수 입력은 호출 핀 값이다(UE GetFunctionParameter — 6.12.7절). 이름이
    // 아는 변수(엔진 상수·흔한 입자 속성 테이블 — 매개변수 이름처럼 byte 비교)면 호출 핀을 보지
    // 않는다 (UE GetKnownConstant). 그 뒤 읽기는 Rocks Input 규칙(6.12.4절)이다 — UE와 다른 경우는
    // 06.12.11절 PUD103.
    const uint32 caller = CallerOf(node);
    const bool known = FindPlumeEngineConstant(nameText.Value()) != nullptr ||
                       IsPlumeCommonParticleAttribute(nameText.Value());
    const bool parameter = caller != FrontNone && exposed.Value() &&
                           inputUsage == PlumeInputUsage::Parameter && !known;
    if (type.type == PlumeTypes::ParameterMap) {
        // 이미터 틀의 맵 뿌리는 EmitterRef InputMap 값(입구 가리기 뒤)이다(06.12.11 PU4e1).
        const FrontFrame& frame = frames_[nodes_[node].frame];
        if (caller == FrontNone && frame.emitterRef != FrontNone) {
            AddOutput(node, output->key, frame.mapRoot);
            return true;
        }

        // 맵을 받는 피호출인데 호출에 맵 핀이 없으면 낡은 호출이다(빈 맵으로 대신하지 않는다).
        const nodegraph::PinDescriptor* callerMap =
            parameter ? FindPin(caller, sourcePin_) : nullptr;
        if (parameter &&
            (callerMap == nullptr || callerMap->direction != nodegraph::PinDirection::Input ||
             PlumePinTypeOf(callerMap->type).type != PlumeTypes::ParameterMap)) {
            ReportName(PlumeCompileMessageCode::CallInterfaceMismatch, GraphNodeOf(caller).id,
                       sourcePin_, sourcePin_);
            AddOutput(node, output->key, ErrorValue());
            return true;
        }

        AddOutput(node, output->key,
                  parameter ? InputValue(caller, sourcePin_,
                                         PlumePinTypeRef{PlumeTypes::ParameterMap, false})
                            : MakeMap(FrontNone));
        return true;
    }

    // 포트 타입 Input(9.8.3절 원소 자리 1·2): 피호출 노출 매개변수는 호출 핀 값, 그 밖(단계·이미터
    // 틀의 모든 Input, 호출 틀의 노출 안 된·아는 이름 Input)은 Node 원소다. 컴파일 상수·모은 이름
    // 기록보다 먼저다.
    if (IsPortType(type.type)) {
        if (parameter) {
            return LowerFunctionInput(node, caller, name.Value(), type, required.Value(),
                                      defaultBytes.Value());
        }

        AddOutput(node, output->key, NodePortValue(node, name.Value(), type.type));
        return true;
    }

    // 맨 위(호출 틀 밖) 일반 dataPort Input은 막힌 포트 마커다(06.12.19절 PUD112). 컴파일
    // 상수·모은 이름 기록보다 먼저다. 피호출 매개변수(모듈의 숨은 노출 LatheCurve 등)는 호출 핀
    // 값이라(LowerFunctionInput) 메시지는 피호출이 그 매개변수를 읽을 때 호출 자리 하나다.
    if (!parameter && IsDataPort(type.type)) {
        AddOutput(node, output->key, MakeBlockedPort(type.type, name.Value()));
        return true;
    }

    // Parameter·외부 상수 Input은 어느 틀이든 컴파일 상수를 먼저 본다(UE GetParameter가 아는
    // 상수를 함수 매개변수보다 먼저 접는다 — 노출된 함수 매개변수도 호출 핀보다 먼저, 함수 안
    // Emitter.LocalSpace도 상수, 06.12.11 PU4e1·PU4f2b1).
    uint32 constant = FrontNone;
    const bool constantCandidate =
        inputUsage == PlumeInputUsage::Parameter || inputUsage == PlumeInputUsage::SystemConstant;
    if (constantCandidate &&
        ReadCompileConstant(node, name.Value(), type, graphNode.id, output->key, false, constant)) {
        AddOutput(node, output->key, constant);
        return true;
    }

    if (parameter) {
        return LowerFunctionInput(node, caller, name.Value(), type, required.Value(),
                                  defaultBytes.Value());
    }

    uint32 defaultValue = FrontNone;
    if (!defaultBytes.Value().IsEmpty()) {
        defaultValue = BytesValue(type, defaultBytes.Value(), graphNode.id, output->key);
    }

    // 코드 노드 맵 읽기의 타입·기본값 근원이다(6.12.9절 PU4d4c1 — 읽지 못한 기본값은 담지 않는다).
    int32 fallback = 0;
    StaticOf(defaultValue, fallback);
    const bool storedValid = defaultValue != FrontNone && !values_[defaultValue].IsError();
    if (!NoteGathered(name.Value(), type, storedValid ? defaultBytes.Value() : Span<const uint8>(),
                      fallback)) {
        return true;
    }

    uint32 value = FrontNone;
    if (type.isStatic) {
        value = MakeStatic(type.type, FindStatic(name.Value(), fallback));
    } else {
        switch (static_cast<PlumeInputUsage>(usage.Value())) {
        case PlumeInputUsage::Parameter:
            value = ReadParameter(name.Value(), type.type, FrontNone, defaultValue, graphNode.id,
                                  output->key);
            break;
        case PlumeInputUsage::SystemConstant: {
            // 외부 상수 이름도 맵 읽기와 같이 별칭을 푼다(이미터 틀의 Emitter.X → <이미터>.X —
            // 6.12.4절).
            const Name aliased = AliasName(node, name.Value(), graphNode.id, output->key);
            NameLease aliasedLease;
            value = aliased.IsNone() ? ErrorValue()
                                     : ReadExternal(NameText(aliased, aliasedLease), type.type,
                                                    graphNode.id, output->key);
            break;
        }
        case PlumeInputUsage::Attribute:
            value = InstanceReadsParticles(nameText.Value(), graphNode.id, output->key)
                        ? ErrorValue()
                        : ReadAttribute(name.Value(), nameText.Value(), type.type, defaultValue,
                                        graphNode.id, output->key);
            break;
        default:
            Report(PlumeCompileMessageCode::UnsupportedFeature, graphNode.id, output->key,
                   nameText.Value());
            value = ErrorValue();
            break;
        }
    }

    AddOutput(node, output->key, value);
    return true;
}

bool PlumeScriptTranslator::LowerMapGet(uint32 node) noexcept {
    // 맵 입력이 먼저다. 기본값 핀 연결은 읽기가 쓰는 것만 낮춘다(06.12.17 PU4f2d1a — 쓰지 않는 연결
    // 그래프는 컴파일하지 않는다).
    if (!Require(node, sourcePin_)) {
        return false;
    }

    const Span<const nodegraph::PinDescriptor> pins = Pins(node);
    const uint32 map =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    const bool mapFailed = values_[map].IsError();
    // 출력 k번째의 기본값 입력은 Source 밖 입력 k번째다(MapGet 핀 순서 — 6.11.3절).
    Array<Name> defaults(allocator_);
    for (const nodegraph::PinDescriptor& pin : pins) {
        if (pin.direction == nodegraph::PinDirection::Input && pin.key != sourcePin_ &&
            !defaults.TryPushBack(pin.key)) {
            outOfMemory_ = true;
            return true;
        }
    }

    if (!nodes_[node].defaultsPrepared && !PrepareDefaults(node, map)) {
        return true;
    }

    // 쓰는 기본값 그래프를 낮춘다. 그동안 이 자리가 Begin Defaults 맵이다(호출 틀은 입구 맵 —
    // Binding 읽는 자리와 같다, 단계·이미터 틀은 MapGet 자리 맵).
    for (usize index = 0; index < nodes_[node].defaultUses.Size() && index < defaults.Size();
         ++index) {
        if (nodes_[node].defaultUses[index] != FrontDefaultUse::Needed) {
            continue;
        }

        if (!PushDefaultSite(node, mapFailed ? FrontNone : values_[map].map)) {
            return true;
        }

        if (!Require(node, defaults[index])) {
            return false;
        }
    }

    PopDefaultSite(node);
    usize outputIndex = 0;
    for (const nodegraph::PinDescriptor& pin : pins) {
        if (pin.direction != nodegraph::PinDirection::Output) {
            continue;
        }

        FrontDefaultUse use = FrontDefaultUse::Unlinked;
        Name defaultPin;
        if (outputIndex < defaults.Size()) {
            defaultPin = defaults[outputIndex];
            if (outputIndex < nodes_[node].defaultUses.Size()) {
                use = nodes_[node].defaultUses[outputIndex];
            }
        }

        ++outputIndex;
        const uint32 value =
            MapGetOutputValue(node, pin.key, PlumePinTypeOf(pin.type), defaultPin, use, map, false);
        if (value == FrontNone) {
            return true;
        }

        AddOutput(node, pin.key, value);
    }

    return true;
}

uint32 PlumeScriptTranslator::MapGetOutputValue(uint32 node, Name key, PlumePinTypeRef type,
                                                Name defaultPin, FrontDefaultUse use, uint32 map,
                                                bool entry) noexcept {
    const Guid id = GraphNodeOf(node).id;
    const bool mapFailed = values_[map].IsError();
    // 구체 포트 타입 맵 읽기는 숫자 읽기 길보다 먼저다(9.8.4절 읽기 — UE HandleParameterRead 차례).
    if (IsPortType(type.type)) {
        return PortMapRead(node, key, type.type, defaultPin, use, map);
    }

    // 일반 데이터 포트 맵 읽기는 PU8 전에는 메시지 없는 막힌 포트 마커다(subject 별칭 전 변수 이름
    // — 06.12.19절 PUD112). 기본값·사슬 읽기보다 먼저다: 포트 class가 없어 값을 만들 수 없고(조용히
    // 0을 쓰지 않는다), 소비 자리가 막는다. 기본값 연결 결함(Failed)은 이미 보고했다. 별칭·기본값
    // 모드 진단은 포트 값이 생기는 PU8 몫이다(지금 마커는 소비 자리에서 늘 메시지가 난다).
    if (IsDataPort(type.type)) {
        return mapFailed || use == FrontDefaultUse::Failed ? ErrorValue()
                                                           : MakeBlockedPort(type.type, key);
    }

    const uint32 head = mapFailed ? FrontNone : values_[map].map;
    uint32 defaultValue = FrontNone;
    Span<const uint8> stored;
    bool storedValid = false;
    const bool defaultLinked = use != FrontDefaultUse::Unlinked;
    if (!defaultPin.IsNone()) {
        bool valid = true;
        if (use == FrontDefaultUse::Needed) {
            defaultValue = InputValue(node, defaultPin, type);
        } else if (!defaultLinked && FindStoredValue(node, defaultPin, stored, valid)) {
            // 저장 값은 즉시 상수 길이 아니면 아래에서 값으로 만든다(즉시 상수 길은 byte).
            storedValid = valid;
            defaultValue = valid ? FrontNone : ErrorValue();
        }
    }

    // 컴파일 상수는 사슬 쓰기보다 먼저다(별칭 전 이름 — 06.12.11 PU4e1).
    uint32 constant = FrontNone;
    if (!mapFailed && ReadCompileConstant(node, key, type, id, key, true, constant)) {
        return constant;
    }

    // 맵 이름은 별칭을 푼 이름이다(6.12.7절). 즉시 상수 후보: 별칭 전 Module. 이름, 깊이 ≤ 1,
    // 기본값 핀 연결 없음(타입 조건은 static이 아닌 읽기만). 맵 입력이 오류여도 이름은 모은다
    // (앞 코드 노드가 모르는 이름으로 실패해도 이 타입으로 모으기를 다시 한다).
    const Name name = AliasName(node, key, id, key);
    // 스크립트 변수 기본값 모드(06.12.16 PU4f2c1): Binding 읽기는 즉시 상수 후보가 아니다(UE
    // bIsCandidateForRapidIteration 거짓).
    const uint32 defaultsFrame = DefaultsFrame(node, key);
    const PlumeCompileVariable* variable = FindVariable(defaultsFrame, key, type.type);
    NameLease aliasedLease;
    const StringView aliasedText = name.IsNone() ? StringView() : NameText(name, aliasedLease);
    PlumeDefaultMode mode = MapGetMode(variable, type, name, aliasedText);
    // 노드 틀 테이블의 모드다(숨은 기본값 핀·FailIfPreviouslyNotSet 진단은 MapGet 그래프의 테이블 —
    // UE 7351). 입구가 푸는 FailIfPreviouslyNotSet은 진단하지 않는다(UE bIgnoreDefaultSetFirst —
    // 다른 틀 테이블이 푸는 이름과 호출 입구 평가).
    const bool entryDefaults = defaultsFrame != nodes_[node].frame;
    const PlumeCompileVariable* ownVariable =
        entryDefaults ? FindVariable(nodes_[node].frame, key, type.type) : variable;
    PlumeDefaultMode ownMode =
        entryDefaults ? MapGetMode(ownVariable, type, name, aliasedText) : mode;
    if ((entryDefaults || entry) && mode == PlumeDefaultMode::FailIfPreviouslyNotSet) {
        mode = PlumeDefaultMode::Value;
    }

    // 연결 없는 Custom은 Value와 같다(06.12.17 규칙 1 — 즉시 상수 후보 포함).
    if (!defaultLinked && mode == PlumeDefaultMode::Custom) {
        mode = PlumeDefaultMode::Value;
    }

    if (!defaultLinked && ownMode == PlumeDefaultMode::Custom) {
        ownMode = PlumeDefaultMode::Value;
    }

    const bool bound = mode == PlumeDefaultMode::Binding;
    const bool candidate = !bound && IsModuleInputName(key) && DepthOf(node) <= 1 && !defaultLinked;
    const bool rapidPath = candidate && !type.isStatic && IsRapidIterationType(type.type);
    if (storedValid && !rapidPath) {
        defaultValue = BytesValue(type, stored, id, defaultPin);
    }

    // 코드 노드 맵 읽기의 타입·기본값 근원이다(6.12.9절 PU4d4c1). 저장 기본값 byte와 static
    // 기본값을 담는다(연결 기본값의 값은 담지 못한다 — PUO12).
    int32 fallback = 0;
    StaticOf(defaultValue, fallback);
    const bool storedUsable =
        storedValid && (defaultValue == FrontNone || !values_[defaultValue].IsError());
    if (!name.IsNone() &&
        !NoteGathered(name, type, storedUsable ? stored : Span<const uint8>(), fallback)) {
        return FrontNone;
    }

    // 생성 단계 속성의 Binding·연결 값은 속성 읽기 길(ReadAttribute)을 지나지 않으므로 읽은 속성에
    // 직접 넣는다(PUD108 — 06.12.17 PU4f2d1b).
    const bool attribute = !name.IsNone() && ReadsAttribute(aliasedText);
    // 입자 갱신 단계 속성 읽기는 모드를 보지 않는다(데이터셋 입력·미룬 속성 — 06.12.20절 PUD116
    // 규칙 1). 노드 틀 테이블의 원래 모드(variable 없으면 Value)가 미룸 묶음을 정한다. static
    // 읽기는 속성 이름이어도 static 길이 먼저다(UE bIsStaticConstant 7558–7562가 기본값 무시
    // 7675보다 앞). 생성 코드 노드 맵 읽기(codeRead_)는 첫 접촉을 남기지 않는다(경계 — 06.12.20절
    // 미룸).
    const bool updateAttribute = attribute && !type.isStatic && !spawn_ && !instance_;
    const PlumeDefaultMode graphMode =
        ownVariable != nullptr ? ownVariable->mode : PlumeDefaultMode::Value;
    if (spawn_ && !instance_ && attribute && !type.isStatic && !mapFailed && !codeRead_ &&
        !NoteSpawnTouch(name, head,
                        defaultLinked || graphMode == PlumeDefaultMode::Binding ||
                            graphMode == PlumeDefaultMode::FailIfPreviouslyNotSet)) {
        return FrontNone;
    }

    uint32 value = FrontNone;
    // 숨은 기본값 핀 읽기의 기록은 숨은 기록이다(FrontMapEntry::hidden — 노드 틀 테이블의 원래
    // 모드).
    recordHidden_ = DefaultPinHidden(key, ownVariable);
    if (mapFailed || name.IsNone() || use == FrontDefaultUse::Failed) {
        value = ErrorValue();
    } else if (updateAttribute) {
        // FailIfPreviouslyNotSet은 앞선 쓰기(이 단계 사슬 쓰기·입자 생성 사슬 쓰기 — 합성이 넘긴
        // 이름)가 있어야 한다(규칙 7 — 진단은 PU17). 입구가 푸는 읽기는 진단하지 않는다(UE
        // bIgnoreDefaultSetFirst). 수식 속성은 원본 이름으로 찾는다(PUD409 — UE
        // GetSourceForPreviousValue).
        const bool checked = !entry && graphMode == PlumeDefaultMode::FailIfPreviouslyNotSet;
        const Name search = checked ? FailIfNotSetSearchName(name, aliasedText, id, key) : name;
        uint32 written = FrontNone;
        bool set = !checked || (!search.IsNone() && LatestWrite(head, search, written));
        for (const Name spawned : request_.spawnWrittenAttributes) {
            set = set || (!search.IsNone() && spawned == search);
        }

        if (search.IsNone()) {
            value = ErrorValue();
        } else if (!set) {
            NameLease keyLease;
            Report(PlumeCompileMessageCode::UnsupportedFeature, id, key, NameText(key, keyLease));
            value = ErrorValue();
        } else {
            readDefaultNode_ = defaultPin.IsNone() ? FrontNone : node;
            readDefaultOutput_ = key;
            readDefaultPin_ = defaultPin;
            value = ReadParameter(name, type.type, head, defaultValue, id, key);
            readDefaultNode_ = FrontNone;
            readDefaultOutput_ = Name();
            readDefaultPin_ = Name();
        }
    } else if (!ModeSupported(node, defaultsFrame, mode, ownMode, key, name, aliasedText, type,
                              rapidPath, head, id)) {
        value = ErrorValue();
    } else if (use == FrontDefaultUse::Needed && !type.isStatic && (!attribute || spawn_)) {
        // 연결 기본값은 기본값 그래프 안 같은 이름 읽기가 남긴 기록보다 먼저다(06.12.17 규칙 2
        // — UE LastSetChunkIdx = CompileInputPin 7812). 분류가 사슬 쓰기·앞 기록 없음을
        // 확인했다. 갱신 단계 속성은 미룬 속성 읽기(ReadParameter)가 연결 값을 쓴다.
        value =
            RecordDefault(name, Retype(defaultValue, PlumePinTypeRef{type.type, false}, id, key));
        // 속성이면 여기는 생성 단계다: 입자 속성의 연결 값은 단계 끝 생성 값이라 쓴 속성이기도
        // 하다(합성 layout에 든다 — UE 입구가 맵에 쓴다). 인스턴스 이름은 layout이 쓴 이름에서
        // 오고 그 밖은 uniform이다(PU4e1 규칙 6 — 그대로).
        if (attribute && !values_[value].IsError() &&
            (!NoteRead(name) || (!instance_ && !NoteCommitted(name, type.type)))) {
            value = ErrorValue();
        }
    } else if (bound) {
        value = ReadBound(node, defaultsFrame, *variable, name, type.type, head, id, key);
    } else if (type.isStatic) {
        NameLease lease;
        StringBuilder<> rapid(allocator_);
        if (candidate && !RapidName(node, NameText(name, lease), rapid)) {
            outOfMemory_ = true;
            recordHidden_ = false;
            return FrontNone;
        }

        value =
            ReadStaticParameter(node, name, type.type, head, defaultValue, rapid.View(), id, key);
    } else if (rapidPath) {
        // 읽지 못한 저장 값은 이미 보고했다(InvalidPinValue).
        value = defaultValue != FrontNone
                    ? defaultValue
                    : ReadRapidParameter(node, name, type.type, head,
                                         storedValid ? stored : Span<const uint8>(), id, key);
    } else {
        value = ReadParameter(name, type.type, head, defaultValue, id, key);
    }

    recordHidden_ = false;
    return value;
}

bool PlumeScriptTranslator::LowerMapSet(uint32 node) noexcept {
    if (!RequireInputs(node)) {
        return false;
    }

    const Guid id = GraphNodeOf(node).id;
    const uint32 map =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    if (values_[map].IsError()) {
        // 맵 입력이 오류여도 쓰는 이름은 모은다(UE 이력은 모든 이름을 모은다 — 6.12.9절).
        for (const nodegraph::PinDescriptor& pin : Pins(node)) {
            if (pin.direction != nodegraph::PinDirection::Input || pin.key == sourcePin_) {
                continue;
            }

            const Name name = AliasName(node, pin.key, id, pin.key);
            if (!name.IsNone() &&
                !NoteGathered(name, PlumePinTypeOf(pin.type), Span<const uint8>(), 0)) {
                return true;
            }
        }

        AddOutput(node, destPin_, ErrorValue());
        return true;
    }

    uint32 head = values_[map].map;
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction != nodegraph::PinDirection::Input || pin.key == sourcePin_) {
            continue;
        }

        // static 타입 쓰기는 static 값이어야 하고(InputValue가 StaticNotResolved를 낸다) 사슬에
        // static으로 남는다(static 값 전파 — 6.12.7절). 이름은 별칭을 푼 이름이다.
        const PlumePinTypeRef type = PlumePinTypeOf(pin.type);
        // 포트 타입 값 핀은 포트 값 통로로 받는다(연결 없음은 PortValueMissing — 9.8.2절).
        const uint32 value = IsPortType(type.type) ? InputPortValue(node, pin.key, type.type, false)
                                                   : InputValue(node, pin.key, type);
        const Name name = AliasName(node, pin.key, id, pin.key);
        if (name.IsNone()) {
            continue;
        }

        // 코드 노드 맵 읽기의 타입 근원이다(UE는 다른 사슬의 쓰기 이력도 찾는다 — PU4d4c1).
        if (!NoteGathered(name, type, Span<const uint8>(), 0)) {
            return true;
        }

        head = WriteParameter(node, head, name, pin.key, value, id, pin.key, type.isStatic);
    }

    AddOutput(node, destPin_, MakeMap(head));
    return true;
}

bool PlumeScriptTranslator::LowerOutput(uint32 node) noexcept {
    // 피호출 출력은 커밋하지 않고 틀 결과다: 입력 핀 값을 그 핀 이름의 출력으로 둔다(모듈은
    // Source 맵, 함수·동적 입력은 outputs 핀 — 6.12.7절). 이미터 틀 출력도 틀 결과다(EmitterRef의
    // OutputMap — 06.12.11 PU4e1).
    if (CallerOf(node) != FrontNone || frames_[nodes_[node].frame].emitterRef != FrontNone) {
        if (!RequireInputs(node)) {
            return false;
        }

        for (const nodegraph::PinDescriptor& pin : Pins(node)) {
            if (pin.direction != nodegraph::PinDirection::Input) {
                continue;
            }

            // 포트 타입 출력은 포트 값을 그대로 돌려준다(9.8.2절 받는 통로).
            const PlumePinTypeRef type = PlumePinTypeOf(pin.type);
            AddOutput(node, pin.key,
                      IsPortType(type.type) ? InputPortValue(node, pin.key, type.type, false)
                                            : InputValue(node, pin.key, type));
        }

        return true;
    }

    if (!Require(node, sourcePin_)) {
        return false;
    }

    const uint32 map =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    if (!values_[map].IsError()) {
        Commit(values_[map].map, GraphNodeOf(node).id);
    }

    return true;
}

uint32 PlumeScriptTranslator::SelectValues(uint32 condition, uint32 whenTrue, uint32 whenFalse,
                                           PlumeTypeId type, Guid node, Name pin) noexcept {
    if (values_[condition].IsError() || values_[whenTrue].IsError() ||
        values_[whenFalse].IsError()) {
        return ErrorValue();
    }

    // static 값은 처음 쓸 때 성분을 만든다 — 셋 모두 만든 뒤에 Span을 잡는다.
    Components(condition);
    Components(whenTrue);
    Components(whenFalse);
    const Span<const PlumeIrValue> conditionParts = Components(condition);
    const Span<const PlumeIrValue> first = Components(whenTrue);
    const Span<const PlumeIrValue> second = Components(whenFalse);
    if (conditionParts.Size() != 1) {
        ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                   values_[condition].type);
        return ErrorValue();
    }

    if (first.Size() != second.Size()) {
        ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                   values_[whenFalse].type);
        return ErrorValue();
    }

    const PlumeIrValue mask = ConvertComponent(conditionParts[0], PlumeIrType::Bool);
    Array<PlumeIrValue> components(allocator_);
    for (usize index = 0; index < first.Size(); ++index) {
        const PlumeIrValue operands[] = {
            mask, first[index], ConvertComponent(second[index], builder_.TypeOf(first[index]))};
        if (!components.TryPushBack(builder_.Compute(PlumeVmOp::Select, operands))) {
            outOfMemory_ = true;
            return ErrorValue();
        }
    }

    return MakeValue(type, components.View());
}

// 분기 노드 핀을 나눈다: 경우 입력(경우 바깥·출력 안 순서)·출력. selector·condition 핀은 뺀다.
bool PlumeScriptTranslator::CasePins(uint32 node, Array<Name>& caseInputs,
                                     Array<Name>& outputs) noexcept {
    caseInputs.Clear();
    outputs.Clear();
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        const bool control = pin.key == selectorPin_ || pin.key == conditionPin_;
        if (pin.direction == nodegraph::PinDirection::Output) {
            if (!outputs.TryPushBack(pin.key)) {
                outOfMemory_ = true;
                return false;
            }
        } else if (!control && !caseInputs.TryPushBack(pin.key)) {
            outOfMemory_ = true;
            return false;
        }
    }

    return outputs.IsEmpty() ? caseInputs.IsEmpty() : caseInputs.Size() % outputs.Size() == 0;
}

PlumeTypeId PlumeScriptTranslator::CaseOutputType(uint32 node, Span<const Name> caseInputs,
                                                  usize outputCount, usize output,
                                                  PlumeTypeId declared) noexcept {
    if (declared != PlumeTypes::GenericNumeric) {
        return declared;
    }

    // UE NumericResolutionByPins: 타입이 정해진 입력만 본다.
    Array<PlumeTypeId> types(allocator_);
    for (usize base = 0; base + output < caseInputs.Size(); base += outputCount) {
        const PlumeTypeId linked = LinkedType(node, caseInputs[base + output]);
        if (linked.IsValid() && !types.TryPushBack(linked)) {
            outOfMemory_ = true;
            return PlumeTypes::GenericNumeric;
        }
    }

    return PlumeNumericOutputType(types.View(), PlumeNumericOutputTypeSelection::Largest);
}

bool PlumeScriptTranslator::PassCase(uint32 node, uint32 chosenCase, bool resolveGeneric) noexcept {
    const Guid id = GraphNodeOf(node).id;
    Array<Name> caseInputs(allocator_);
    Array<Name> outputs(allocator_);
    if (!CasePins(node, caseInputs, outputs)) {
        if (!outOfMemory_) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        }

        return FailOutputs(node);
    }

    const usize base = chosenCase * outputs.Size();
    if (base + outputs.Size() > caseInputs.Size()) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        return FailOutputs(node);
    }

    // 맵 히스토리 걷기는 고른 경우만 따라간다(06.12.17 PU4f2d1b).
    nodes_[node].chosenCase = static_cast<int32>(chosenCase);

    for (usize index = 0; index < outputs.Size(); ++index) {
        if (!Require(node, caseInputs[base + index])) {
            return false;
        }
    }

    for (usize index = 0; index < outputs.Size(); ++index) {
        const nodegraph::PinDescriptor* output = FindPin(node, outputs[index]);
        const PlumePinTypeRef declared =
            output != nullptr ? PlumePinTypeOf(output->type) : PlumePinTypeRef{};
        if (declared.type != PlumeTypes::GenericNumeric) {
            // 고른 경우 값을 그대로 넘긴다(막힌 포트 마커도 — 소비 자리가 막는다, PUD112).
            AddOutput(node, outputs[index], ForwardValue(node, caseInputs[base + index], declared));
            continue;
        }

        const PlumeTypeId resolved =
            resolveGeneric
                ? CaseOutputType(node, caseInputs.View(), outputs.Size(), index, declared.type)
                : PlumeTypes::GenericNumeric;
        if (resolved == PlumeTypes::GenericNumeric) {
            Report(PlumeCompileMessageCode::UnresolvedNumeric, id, outputs[index], StringView());
            AddOutput(node, outputs[index], ErrorValue());
            continue;
        }

        const uint32 value = InputValue(node, caseInputs[base + index], declared);
        AddOutput(node, outputs[index], FitValue(value, resolved, id, outputs[index]));
    }

    return true;
}

bool PlumeScriptTranslator::CaseValues(PlumeTypeId selectorType, usize cases,
                                       Array<int32>& out) noexcept {
    out.Clear();
    if (selectorType == PlumeTypes::Bool) {
        // 첫 경우가 참이다(UE Select bool 순서 — 참, 거짓).
        if (cases != NodeTwoCases) {
            return false;
        }

        return out.TryPushBack(1) && out.TryPushBack(0);
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(selectorType);
    if (layout != nullptr && layout->typeClass == PlumeTypeClass::Enum) {
        // 숨긴 enum 값은 경우가 아니다(UE IsEnumIndexVisible).
        for (const PlumeEnumValue& value : PlumeTypeRegistry::EnumValues(selectorType)) {
            if (!value.hidden && !out.TryPushBack(value.value)) {
                outOfMemory_ = true;
                return false;
            }
        }

        return out.Size() == cases;
    }

    for (usize index = 0; index < cases; ++index) {
        if (!out.TryPushBack(static_cast<int32>(index))) {
            outOfMemory_ = true;
            return false;
        }
    }

    return true;
}

bool PlumeScriptTranslator::LowerSelect(uint32 node) noexcept {
    const Guid id = GraphNodeOf(node).id;
    const nodegraph::PinDescriptor* selector = FindPin(node, selectorPin_);
    if (selector == nullptr) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        return FailOutputs(node);
    }

    // UE Select는 모든 경우를 컴파일한다(selector가 static이어도 VM select다).
    if (!RequireInputs(node)) {
        return false;
    }

    Array<Name> caseInputs(allocator_);
    Array<Name> outputs(allocator_);
    Array<int32> caseValues(allocator_);
    const PlumePinTypeRef selectorType = PlumePinTypeOf(selector->type);
    const bool shaped =
        CasePins(node, caseInputs, outputs) && !outputs.IsEmpty() &&
        CaseValues(selectorType.type, caseInputs.Size() / outputs.Size(), caseValues) &&
        !caseValues.IsEmpty();
    if (!shaped) {
        if (!outOfMemory_) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        }

        return FailOutputs(node);
    }

    const bool boolSelector = selectorType.type == PlumeTypes::Bool;
    const usize cases = caseValues.Size();
    const uint32 selectorValue = InputValue(node, selectorPin_, selectorType);
    for (usize output = 0; output < outputs.Size(); ++output) {
        const nodegraph::PinDescriptor* pin = FindPin(node, outputs[output]);
        const PlumePinTypeRef type = pin != nullptr ? PlumePinTypeOf(pin->type) : PlumePinTypeRef{};
        if (type.type == PlumeTypes::GenericNumeric) {
            // UE Select는 수치 해석이 없다(ENiagaraNumericOutputTypeSelectionMode::None).
            Report(PlumeCompileMessageCode::UnresolvedNumeric, id, outputs[output], StringView());
            AddOutput(node, outputs[output], ErrorValue());
            continue;
        }

        // 첫 경우가 기본이고 뒤 경우가 selector == 값일 때 덮는다(UE 번역 — 맞는 경우가 없으면 첫
        // 경우).
        uint32 result = InputValue(node, caseInputs[output], type);
        for (usize index = 1; index < cases; ++index) {
            const uint32 caseInput =
                InputValue(node, caseInputs[index * outputs.Size() + output], type);
            if (boolSelector) {
                result =
                    SelectValues(selectorValue, result, caseInput, type.type, id, outputs[output]);
                continue;
            }

            uint32 condition = ErrorValue();
            if (!values_[selectorValue].IsError()) {
                const Span<const PlumeIrValue> parts = Components(selectorValue);
                const PlumeIrValue operands[] = {ConvertComponent(parts[0], PlumeIrType::Int),
                                                 builder_.ConstantInt(caseValues[index])};
                const PlumeIrValue equal = builder_.Compute(PlumeVmOp::CmpEqI, operands);
                condition = MakeValue(PlumeTypes::Bool, Span<const PlumeIrValue>(&equal, 1));
            }

            result = SelectValues(condition, caseInput, result, type.type, id, outputs[output]);
        }

        AddOutput(node, outputs[output], result);
    }

    return true;
}

bool PlumeScriptTranslator::LowerIf(uint32 node) noexcept {
    // UE If는 static 조건이어도 두 쪽을 컴파일한다(VM select).
    if (!RequireInputs(node)) {
        return false;
    }

    const Guid id = GraphNodeOf(node).id;
    Array<Name> caseInputs(allocator_);
    Array<Name> outputs(allocator_);
    if (!CasePins(node, caseInputs, outputs) ||
        caseInputs.Size() != NodeTwoCases * outputs.Size()) {
        if (!outOfMemory_) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        }

        return FailOutputs(node);
    }

    const uint32 condition =
        InputValue(node, conditionPin_, PlumePinTypeRef{PlumeTypes::Bool, false});
    for (usize output = 0; output < outputs.Size(); ++output) {
        const nodegraph::PinDescriptor* pin = FindPin(node, outputs[output]);
        const PlumePinTypeRef declared =
            pin != nullptr ? PlumePinTypeOf(pin->type) : PlumePinTypeRef{};
        // 일반 수치 출력은 두 입력 타입의 Largest다(UE If ResolveNumerics).
        const PlumeTypeId type =
            CaseOutputType(node, caseInputs.View(), outputs.Size(), output, declared.type);
        if (type == PlumeTypes::GenericNumeric) {
            Report(PlumeCompileMessageCode::UnresolvedNumeric, id, outputs[output], StringView());
            AddOutput(node, outputs[output], ErrorValue());
            continue;
        }

        const uint32 whenTrue =
            FitValue(InputValue(node, caseInputs[output], declared), type, id, outputs[output]);
        const uint32 whenFalse =
            FitValue(InputValue(node, caseInputs[outputs.Size() + output], declared), type, id,
                     outputs[output]);
        AddOutput(node, outputs[output],
                  SelectValues(condition, whenTrue, whenFalse, type, id, outputs[output]));
    }

    return true;
}

bool PlumeScriptTranslator::CalleeStaticDefault(uint32 node, Name parameter, PlumeTypeId type,
                                                int32& selector) noexcept {
    selector = 0;
    const FrontFrame& frame = frames_[nodes_[node].frame];
    const usize count = frame.graph->nodes.Size();
    for (usize index = 0; index < count; ++index) {
        const uint32 input = frame.firstNode + static_cast<uint32>(index);
        PlumeNodeKind kind = PlumeNodeKind::Op;
        if (!KindOf(input, kind) || kind != PlumeNodeKind::Input) {
            continue;
        }

        const nodegraph::PinDescriptor* output = FindPin(input, outputPin_);
        if (output == nullptr) {
            continue;
        }

        const PlumePinTypeRef outputType = PlumePinTypeOf(output->type);
        if (!outputType.isStatic || outputType.type != type) {
            continue;
        }

        const nodegraph::GraphNode& graphNode = GraphNodeOf(input);
        auto reader =
            nodegraph::NodePropertyReader::Open(allocator_, graphNode.properties.bytes.View(),
                                                GeneratedType<PlumeInputNodeProperties>::Schema());
        auto nameText =
            reader ? reader.Value().ReadText("name") : Result<StringView>::Failure(reader.Error());
        auto usage = reader ? reader.Value().ReadInteger(
                                  "usage", static_cast<int64>(PlumeInputUsage::Parameter))
                            : Result<int64>::Failure(reader.Error());
        auto exposed = reader ? reader.Value().ReadBool("exposed", true)
                              : Result<bool>::Failure(reader.Error());
        auto defaultBytes = reader ? reader.Value().ReadBytes("defaultValue")
                                   : Result<Span<const uint8>>::Failure(reader.Error());
        if (!nameText || !usage || !exposed || !defaultBytes) {
            outOfMemory_ =
                outOfMemory_ || (!nameText && nameText.Error() == ErrorCode::OutOfMemory);
            Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, output->key,
                   StringView());
            return false;
        }

        auto name = request_.registry.Names().TryFind(nameText.Value());
        if (!name || name.Value() != parameter || !exposed.Value() ||
            static_cast<PlumeInputUsage>(usage.Value()) != PlumeInputUsage::Parameter) {
            continue;
        }

        // Default 핀 저장 값이 defaultValue보다 먼저다(6.12.7절 피호출 기본값).
        Span<const uint8> bytes = defaultBytes.Value();
        Span<const uint8> stored;
        bool valid = true;
        if (FindStoredValue(input, defaultPin_, stored, valid)) {
            if (!valid) {
                return false;
            }

            bytes = stored;
        }

        if (bytes.IsEmpty()) {
            return true;
        }

        const uint32 value = BytesValue(outputType, bytes, graphNode.id, output->key);
        if (values_[value].IsError()) {
            return false;
        }

        StaticOf(value, selector);
        return true;
    }

    return true;
}

bool PlumeScriptTranslator::LowerStaticSwitch(uint32 node) noexcept {
    const nodegraph::GraphNode& graphNode = GraphNodeOf(node);
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, graphNode.properties.bytes.View(),
        GeneratedType<PlumeStaticSwitchNodeProperties>::Schema());
    auto switchType = reader ? reader.Value().ReadInteger(
                                   "switchType", static_cast<int64>(PlumeStaticSwitchType::Bool))
                             : Result<int64>::Failure(reader.Error());
    auto exposeAsPin = reader ? reader.Value().ReadBool("exposeAsPin", false)
                              : Result<bool>::Failure(reader.Error());
    auto parameter = reader ? reader.Value().ReadText("inputParameter")
                            : Result<StringView>::Failure(reader.Error());
    auto switchConstant = reader ? reader.Value().ReadText("switchConstant")
                                 : Result<StringView>::Failure(reader.Error());
    auto enumName =
        reader ? reader.Value().ReadText("enumType") : Result<StringView>::Failure(reader.Error());
    if (!switchType || !exposeAsPin || !parameter || !enumName || !switchConstant) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(), StringView());
        return FailOutputs(node);
    }

    int32 selector = 0;
    if (!switchConstant.Value().IsEmpty()) {
        // 컴파일러가 정하는 switch는 핀·매개변수보다 먼저다(UE IsSetByCompiler — 06.12.11절).
        if (!SwitchConstantSelector(node, switchConstant.Value(), selector)) {
            return FailOutputs(node);
        }
    } else if (exposeAsPin.Value()) {
        const nodegraph::PinDescriptor* pin = FindPin(node, selectorPin_);
        if (pin == nullptr) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, selectorPin_,
                   StringView());
            return FailOutputs(node);
        }

        if (!Require(node, selectorPin_)) {
            return false;
        }

        const uint32 value = InputValue(node, selectorPin_, PlumePinTypeOf(pin->type));
        if (values_[value].IsError()) {
            return FailOutputs(node);
        }

        if (!StaticOf(value, selector)) {
            Report(PlumeCompileMessageCode::StaticNotResolved, graphNode.id, selectorPin_,
                   StringView());
            return FailOutputs(node);
        }
    } else if (!parameter.Value().IsEmpty()) {
        // 노출하지 않은 선택자는 그 이름의 static 값이다(없으면 0 — UE 기본). 피호출 틀은 이름과
        // switch 타입이 같은 호출 입력 핀 값이다(UE EvaluateBranches — 6.12.7절).
        auto name = request_.registry.Names().TryFind(parameter.Value());
        const uint32 caller = CallerOf(node);
        if (!name) {
            selector = 0;
        } else if (caller == FrontNone) {
            selector = FindStatic(name.Value(), 0);
        } else {
            const auto switchKind = static_cast<PlumeStaticSwitchType>(switchType.Value());
            PlumeTypeId expected = PlumeTypes::Int;
            if (switchKind == PlumeStaticSwitchType::Bool) {
                expected = PlumeTypes::Bool;
            } else if (switchKind == PlumeStaticSwitchType::Enum) {
                auto enumType = PlumeTypeRegistry::Find(enumName.Value());
                expected = enumType ? enumType.Value() : PlumeTypeId();
            }

            for (const nodegraph::PinDescriptor& pin : Pins(caller)) {
                const PlumePinTypeRef pinType = PlumePinTypeOf(pin.type);
                if (pin.direction != nodegraph::PinDirection::Input || pin.key != name.Value() ||
                    !pinType.isStatic || pinType.type != expected) {
                    continue;
                }

                // 연결도 저장 값도 없으면 피호출 기본값이다(PUD65 — UE 호출 핀은
                // StaticSwitchDefaultValue를 담는다).
                Span<const uint8> stored;
                bool valid = true;
                const bool linked =
                    ResolveSource(caller, pin.key).kind != FrontSource::Kind::Default;
                if (!linked && !FindStoredValue(caller, pin.key, stored, valid)) {
                    if (!CalleeStaticDefault(node, name.Value(), expected, selector)) {
                        return FailOutputs(node);
                    }

                    continue;
                }

                const uint32 value = InputValue(caller, pin.key, pinType);
                if (values_[value].IsError()) {
                    return FailOutputs(node);
                }

                StaticOf(value, selector);
            }
        }
    }

    // 경우 수는 핀이 정한다(caseCount·enum 보이는 값 수로 schema가 만든 경우 입력).
    Array<Name> caseInputs(allocator_);
    Array<Name> outputs(allocator_);
    if (!CasePins(node, caseInputs, outputs)) {
        if (!outOfMemory_) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(),
                   StringView());
        }

        return FailOutputs(node);
    }

    if (outputs.IsEmpty()) {
        return true;
    }

    const int64 cases = static_cast<int64>(caseInputs.Size() / outputs.Size());
    if (cases == 0) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(), StringView());
        return FailOutputs(node);
    }

    // UE GetBaseInputChannel: bool은 참이 첫 경우, 정수·enum은 경우 번호를 [0, 경우 수 - 1]로
    // 자른다. Rocks는 enum을 값으로 찾고(PUD56), 범위 밖이면 Warning을 남긴다.
    int64 chosen = selector;
    const auto type = static_cast<PlumeStaticSwitchType>(switchType.Value());
    bool matched = type != PlumeStaticSwitchType::Enum;
    if (type == PlumeStaticSwitchType::Bool) {
        chosen = selector != 0 ? 0 : 1;
    } else if (type == PlumeStaticSwitchType::Enum) {
        auto enumType = PlumeTypeRegistry::Find(enumName.Value());
        int64 visible = 0;
        if (enumType) {
            for (const PlumeEnumValue& value : PlumeTypeRegistry::EnumValues(enumType.Value())) {
                if (value.hidden) {
                    continue;
                }

                if (value.value == selector) {
                    chosen = visible;
                    matched = true;
                    break;
                }

                ++visible;
            }
        }
    }

    if (!matched || chosen < 0 || chosen >= cases) {
        StringBuilder<> text(allocator_);
        static_cast<void>(text.TryAppendFormat("{}", selector));
        Report(PlumeCompileMessageCode::StaticSwitchOutOfRange, graphNode.id, Name(), text.View());
        chosen = chosen < 0 ? 0 : (chosen >= cases ? cases - 1 : chosen);
    }

    return PassCase(node, static_cast<uint32>(chosen), true);
}

bool PlumeScriptTranslator::LowerConvert(uint32 node) noexcept {
    if (!RequireInputs(node)) {
        return false;
    }

    const nodegraph::GraphNode& graphNode = GraphNodeOf(node);
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, graphNode.properties.bytes.View(),
                                            GeneratedType<PlumeConvertNodeProperties>::Schema());
    auto connections = reader ? reader.Value().OpenStructArray(
                                    "connections", GeneratedType<PlumeConvertConnection>::Schema())
                              : Result<nodegraph::NodePropertyList>::Failure(reader.Error());
    if (!connections) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(), StringView());
        return FailOutputs(node);
    }

    // 연결마다 toPin이 출력 목록 이름 중 하나여야 한다. 맞는 출력이 없는 연결을 건너뛰면 그
    // 성분이 조용히 0이 된다(PUD115 뒤 키 "<이름>#Out"을 적은 연결 등).
    for (usize index = 0; index < connections.Value().Count(); ++index) {
        auto connection = connections.Value().Element(index);
        auto toPin = connection ? connection.Value().ReadText("toPin")
                                : Result<StringView>::Failure(connection.Error());
        if (!toPin) {
            outOfMemory_ = outOfMemory_ || toPin.Error() == ErrorCode::OutOfMemory;
            Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(),
                   StringView());
            return FailOutputs(node);
        }

        bool matched = false;
        for (const nodegraph::PinDescriptor& output : Pins(node)) {
            matched = matched || (output.direction == nodegraph::PinDirection::Output &&
                                  output.displayName == toPin.Value());
        }

        if (!matched) {
            Report(PlumeCompileMessageCode::InvalidComponent, graphNode.id, Name(), toPin.Value());
            return FailOutputs(node);
        }
    }

    for (const nodegraph::PinDescriptor& output : Pins(node)) {
        if (output.direction != nodegraph::PinDirection::Output) {
            continue;
        }

        const PlumePinTypeRef outputType = PlumePinTypeOf(output.type);
        Array<PlumeIrType> types(allocator_);
        if (!ComponentTypes(outputType.type, types)) {
            ReportType(PlumeCompileMessageCode::UnsupportedType, graphNode.id, output.key,
                       outputType.type);
            AddOutput(node, output.key, ErrorValue());
            continue;
        }

        // 연결 없는 출력 성분은 0이다.
        Array<PlumeIrValue> components(allocator_);
        for (const PlumeIrType type : types) {
            if (!components.TryPushBack(ConstantOf(type, 0))) {
                outOfMemory_ = true;
                return true;
            }
        }

        // 연결의 toPin은 출력 목록 이름(표시 이름)이다. 입력과 같은 이름인 출력은 키가
        // "<이름>#Out"이라 키와 다르다(PUD115).
        const StringView outputText = output.displayName;
        Array<uint32> fromParts(allocator_);
        Array<uint32> toParts(allocator_);
        bool failed = false;
        for (usize index = 0; index < connections.Value().Count() && !failed; ++index) {
            auto connection = connections.Value().Element(index);
            auto toPin = connection ? connection.Value().ReadText("toPin")
                                    : Result<StringView>::Failure(connection.Error());
            if (!toPin) {
                outOfMemory_ = outOfMemory_ || toPin.Error() == ErrorCode::OutOfMemory;
                Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, output.key,
                       StringView());
                failed = true;
                continue;
            }

            if (toPin.Value() != outputText) {
                continue;
            }

            auto fromPin = connection.Value().ReadText("fromPin");
            auto fromComponent = connection.Value().ReadText("fromComponent");
            auto toComponent = connection.Value().ReadText("toComponent");
            auto fromName = fromPin ? request_.registry.Names().TryFind(fromPin.Value())
                                    : Result<Name>::Failure(fromPin.Error());
            const nodegraph::PinDescriptor* input =
                fromName ? FindPin(node, fromName.Value()) : nullptr;
            if (!fromComponent || !toComponent || input == nullptr ||
                input->direction != nodegraph::PinDirection::Input) {
                Report(PlumeCompileMessageCode::InvalidComponent, graphNode.id, output.key,
                       fromPin ? fromPin.Value() : StringView());
                failed = true;
                continue;
            }

            const PlumePinTypeRef inputType = PlumePinTypeOf(input->type);
            const uint32 value = InputValue(node, input->key, inputType);
            if (values_[value].IsError()) {
                failed = true;
                continue;
            }

            const Span<const PlumeIrValue> source = Components(value);
            if (fromComponent.Value().IsEmpty() && toComponent.Value().IsEmpty()) {
                // 핀 전체(성분 수가 같아야 한다).
                if (source.Size() != components.Size()) {
                    Report(PlumeCompileMessageCode::InvalidComponent, graphNode.id, output.key,
                           fromPin.Value());
                    failed = true;
                    continue;
                }

                for (usize part = 0; part < source.Size(); ++part) {
                    components[part] = ConvertComponent(source[part], types[part]);
                }

                continue;
            }

            // 성분 경로(스칼라 하나·struct 필드·한쪽이 값 전체 — PUD407): 두 경로의 성분 수가
            // 같아야 하고 차례대로 옮긴다. subject는 풀지 못한 쪽 경로다.
            auto from = NodeComponentPath(inputType.type, fromComponent.Value(), fromParts);
            auto to = from && from.Value()
                          ? NodeComponentPath(outputType.type, toComponent.Value(), toParts)
                          : Result<bool>::Success(false);
            if (!from || !to) {
                outOfMemory_ = true;
                return true;
            }

            // 근원 쪽(풀지 못함·값 성분 범위 밖)이 먼저 subject다.
            bool fromFits = from.Value();
            for (usize part = 0; fromFits && part < fromParts.Size(); ++part) {
                fromFits = fromParts[part] < source.Size();
            }

            bool fits = fromFits && to.Value() && fromParts.Size() == toParts.Size();
            for (usize part = 0; fits && part < toParts.Size(); ++part) {
                fits = toParts[part] < components.Size();
            }

            if (!fits) {
                Report(PlumeCompileMessageCode::InvalidComponent, graphNode.id, output.key,
                       fromFits ? toComponent.Value() : fromComponent.Value());
                failed = true;
                continue;
            }

            for (usize part = 0; part < fromParts.Size(); ++part) {
                components[toParts[part]] =
                    ConvertComponent(source[fromParts[part]], types[toParts[part]]);
            }
        }

        AddOutput(node, output.key,
                  failed ? ErrorValue() : MakeValue(outputType.type, components.View()));
    }

    return true;
}

bool PlumeScriptTranslator::LowerAutoConvert(uint32 node) noexcept {
    if (!Require(node, inPin_)) {
        return false;
    }

    const Guid id = GraphNodeOf(node).id;
    // 입력 타입은 근원 출력 핀, 출력 타입은 소비 입력 핀 타입이다.
    PlumeTypeId inputType;
    const FrontSource source = ResolveSource(node, inPin_);
    if (source.kind == FrontSource::Kind::Error) {
        // 근원 결함은 이미 메시지를 남겼다.
        AddOutput(node, outPin_, ErrorValue());
        return true;
    }

    if (source.kind == FrontSource::Kind::Node) {
        const uint32 value = FindOutput(source.node, source.pin);
        if (value != FrontNone && values_[value].IsError()) {
            AddOutput(node, outPin_, ErrorValue());
            return true;
        }

        inputType = LinkedType(node, inPin_);
    }

    PlumeTypeId outputType;
    Array<nodegraph::GraphEdge> edges(allocator_);
    if (auto collected = ViewOf(node).CollectEdgesFrom(GraphOf(node), id, outPin_, edges);
        !collected) {
        outOfMemory_ = outOfMemory_ || collected.Error() == ErrorCode::OutOfMemory;
    } else if (!edges.IsEmpty()) {
        const int32 consumer = NodeIndex(nodes_[node].frame, edges[0].toNode);
        const nodegraph::PinDescriptor* pin =
            consumer >= 0 ? FindPin(static_cast<uint32>(consumer), edges[0].toPin) : nullptr;
        if (pin != nullptr) {
            outputType = PlumePinTypeOf(pin->type).type;
        }
    }

    if (outputType == PlumeTypes::GenericNumeric) {
        outputType = inputType;
    }

    if (!inputType.IsValid() || !outputType.IsValid()) {
        Report(PlumeCompileMessageCode::UnresolvedConversion, id, Name(), StringView());
        AddOutput(node, outPin_, ErrorValue());
        return true;
    }

    const uint32 value = InputValue(node, inPin_, PlumePinTypeRef{});
    Array<PlumeIrType> types(allocator_);
    if (values_[value].IsError() || !ComponentTypes(outputType, types)) {
        if (!values_[value].IsError()) {
            ReportType(PlumeCompileMessageCode::UnsupportedType, id, outPin_, outputType);
        }

        AddOutput(node, outPin_, ErrorValue());
        return true;
    }

    // 입력 성분을 차례로 옮기고 남는 출력 성분은 0이다.
    const Span<const PlumeIrValue> parts = Components(value);
    Array<PlumeIrValue> components(allocator_);
    for (usize index = 0; index < types.Size(); ++index) {
        const PlumeIrValue part = index < parts.Size()
                                      ? ConvertComponent(parts[index], types[index])
                                      : ConstantOf(types[index], 0);
        if (!components.TryPushBack(part)) {
            outOfMemory_ = true;
            return true;
        }
    }

    AddOutput(node, outPin_, MakeValue(outputType, components.View()));
    return true;
}

} // namespace rocks::plume_compiler_detail
