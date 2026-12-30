#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputUsage.h>
#include <PlumeSchema/PlumePinType.h>

// 단계 스크립트 번역기의 MapGet 기본값 핀 연결이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.17-InitializeParticle.ko.md PU4f2d1a — UE HandleParameterRead 기본값 핀 길, Begin
// Defaults, ValidateDefaultPins).
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView DefaultPinParticlesPrefix = "Particles.";

} // namespace

bool PlumeScriptTranslator::PrepareDefaults(uint32 node, uint32 map) noexcept {
    const Guid id = GraphNodeOf(node).id;
    const Span<const nodegraph::PinDescriptor> pins = Pins(node);
    const bool mapFailed = values_[map].IsError();
    const uint32 head = mapFailed ? FrontNone : values_[map].map;
    // 출력 k번째의 기본값 입력은 Source 밖 입력 k번째다(MapGet 핀 순서 — 6.11.3절).
    Array<Name> defaults(allocator_);
    for (const nodegraph::PinDescriptor& pin : pins) {
        if (pin.direction == nodegraph::PinDirection::Input && pin.key != sourcePin_ &&
            !defaults.TryPushBack(pin.key)) {
            outOfMemory_ = true;
            return false;
        }
    }

    Array<FrontDefaultUse> uses(allocator_);
    usize outputIndex = 0;
    for (const nodegraph::PinDescriptor& pin : pins) {
        if (pin.direction != nodegraph::PinDirection::Output) {
            continue;
        }

        FrontDefaultUse use = FrontDefaultUse::Unlinked;
        const Name defaultPin = outputIndex < defaults.Size() ? defaults[outputIndex] : Name();
        if (!defaultPin.IsNone()) {
            use = ClassifyDefault(node, pin.key, PlumePinTypeOf(pin.type), defaultPin, head,
                                  mapFailed);
        }

        ++outputIndex;
        if (use == FrontDefaultUse::Ignored) {
            // 이름마다 한 번 알린다(같은 이름 두 읽기도 하나 — 규칙 7).
            bool reported = false;
            for (const Name ignored : ignoredDefaults_) {
                reported = reported || ignored == pin.key;
            }

            if (!reported) {
                if (!ignoredDefaults_.TryPushBack(pin.key)) {
                    outOfMemory_ = true;
                    return false;
                }

                NameLease lease;
                Report(PlumeCompileMessageCode::DefaultPinLinkIgnored, id, defaultPin,
                       NameText(pin.key, lease));
            }
        }

        if (!uses.TryPushBack(use)) {
            outOfMemory_ = true;
            return false;
        }
    }

    nodes_[node].defaultUses = Move(uses);
    nodes_[node].defaultsPrepared = true;
    return true;
}

FrontDefaultUse PlumeScriptTranslator::ClassifyDefault(uint32 node, Name key, PlumePinTypeRef type,
                                                       Name defaultPin, uint32 head,
                                                       bool mapFailed) noexcept {
    const FrontSource source = ResolveSource(node, defaultPin);
    if (source.kind == FrontSource::Kind::Default) {
        return FrontDefaultUse::Unlinked;
    }

    if (source.kind == FrontSource::Kind::Error) {
        // 근원 오류는 ResolveSource가 보고했다.
        return FrontDefaultUse::Failed;
    }

    const Guid id = GraphNodeOf(node).id;
    NameLease keyLease;
    const StringView keyText = NameText(key, keyLease);
    const Name name = AliasName(node, key, id, key);
    NameLease nameLease;
    const StringView text = name.IsNone() ? StringView() : NameText(name, nameLease);
    // 속성인지는 읽기 길과 같은 판정이다(시스템·이미터 단계 인스턴스 이름·Emitter. 접두 포함).
    const bool attribute = !name.IsNone() && ReadsAttribute(text);
    // 모드는 MapGet이 있는 그래프의 표다(규칙 4). Value·Binding 항목은 막는다(UE
    // ValidateDefaultPins는 Custom으로 바꾸지만 컴파일러는 원본을 고치지 않는다). 항목
    // 없음·FailIfPreviouslyNotSet은 UE처럼 컴파일한다 — 속성 이름만 Custom을 요구한다(UE 생성
    // 기본값 순회는 Custom만 연결을 따라간다).
    const PlumeCompileVariable* variable = FindVariable(nodes_[node].frame, key, type.type);
    const bool custom = variable != nullptr && variable->mode == PlumeDefaultMode::Custom;
    const bool unlisted =
        variable == nullptr || variable->mode == PlumeDefaultMode::FailIfPreviouslyNotSet;
    if (!custom && (attribute || !unlisted)) {
        Report(PlumeCompileMessageCode::DefaultPinLinkNotCustom, id, defaultPin, keyText);
        return FrontDefaultUse::Failed;
    }

    // 구체 포트 타입 출력은 포트 분류다(9.8.4절 기본값 분류). Needed면 숫자처럼 맵 근원을 본다.
    if (IsPortType(type.type)) {
        const FrontDefaultUse portUse = ClassifyPortDefault(node, key, name, text, head, mapFailed);
        if (portUse != FrontDefaultUse::Needed) {
            return portUse;
        }

        bool portShared = false;
        if (!DefaultMapSourceValid(node, defaultPin, head, portShared)) {
            Report(portShared ? PlumeCompileMessageCode::BeginDefaultsShared
                              : PlumeCompileMessageCode::InvalidDefaultPinMapSource,
                   id, defaultPin, keyText);
            return FrontDefaultUse::Failed;
        }

        return FrontDefaultUse::Needed;
    }

    // 일반 dataPort 출력은 그래프 결함 검사만 한다: 값은 막힌 포트 마커라 연결을 컴파일하지 않는다
    // (06.12.19절 PUD112).
    if (IsDataPort(type.type)) {
        return FrontDefaultUse::Blocked;
    }

    // 아래는 LowerMapGet 읽기 차례 그대로다: 맵 오류, 컴파일 상수(별칭 전 이름), 별칭 없음, 사슬
    // 쓰기.
    uint32 existing = FrontNone;
    if (mapFailed || CompileConstantType(node, keyText, false) == type.type || name.IsNone() ||
        LatestWrite(head, name, existing)) {
        return FrontDefaultUse::Unused;
    }

    // 다른 틀 표가 푸는 이름(깊이 2 이상 함수의 별칭 없는 이름)은 깊이 1 호출 입구가 첫 접촉 핀으로
    // 정한다(06.12.17 PU4f2d1b). 입구가 정했으면 이 연결은 쓰이지 않는다. 아니면 이 연결을 깊이 1
    // 문맥으로 컴파일해야 하는데 PU17 전이라 막는다(조용히 버리지 않는다 — 항목 유무와 상관없이).
    if (DefaultsFrame(node, key) != nodes_[node].frame) {
        if (FindImplicit(name, existing)) {
            return FrontDefaultUse::Unused;
        }

        Report(PlumeCompileMessageCode::UnsupportedFeature, id, key, keyText);
        return FrontDefaultUse::Failed;
    }

    FrontDefaultUse use = FrontDefaultUse::Needed;
    if (type.isStatic) {
        // static 읽기는 단계 틀 static 값이 먼저다(ReadStaticParameter — 떨어진 값 기록은 보지
        // 않는다).
        bool staticSet = false;
        for (const PlumeStaticValue& value : request_.staticValues) {
            staticSet = staticSet || value.name == name;
        }

        use = CallerOf(node) == FrontNone && staticSet ? FrontDefaultUse::Unused
                                                       : FrontDefaultUse::Needed;
    } else if (FindImplicit(name, existing) || text == TranslatorExecIndexName ||
               name == dataInstanceAlive_) {
        // 읽기 규칙 2(떨어진 값 기록), 3(실행 행 번호), 6(남김 mask)은 기본값을 보지 않는다 — 실행
        // 데이터가 가리는 정상 사용이라 알리지 않는다.
        use = FrontDefaultUse::Unused;
    } else if (attribute) {
        use = AttributeDefaultUse(name, text);
    } else if (IsExternalName(text)) {
        // 4. 외부 상수는 늘 기본값을 보지 않는다(규칙 7 — DefaultPinLinkIgnored).
        use = FrontDefaultUse::Ignored;
    }

    if (use != FrontDefaultUse::Needed) {
        return use;
    }

    // 맵 근원 검사는 연결을 컴파일할 때만 한다(UE InvalidParamMapStartForDefaultPin — 7790–7810).
    bool shared = false;
    if (!DefaultMapSourceValid(node, defaultPin, head, shared)) {
        Report(shared ? PlumeCompileMessageCode::BeginDefaultsShared
                      : PlumeCompileMessageCode::InvalidDefaultPinMapSource,
               id, defaultPin, keyText);
        return FrontDefaultUse::Failed;
    }

    return FrontDefaultUse::Needed;
}

FrontDefaultUse PlumeScriptTranslator::AttributeDefaultUse(Name name,
                                                           StringView text) const noexcept {
    // 시스템·이미터 단계의 입자 이름은 ReadParameter가 InvalidReadNamespace로 막는다.
    if (instance_ && text.StartsWith(DefaultPinParticlesPrefix, StringComparison::CaseSensitive)) {
        return FrontDefaultUse::Unused;
    }

    // 인스턴스 이름이 layout에 없으면 마지막 번역은 uniform으로 읽는다(ReadExternal — 기본값을 보지
    // 않는다, 규칙 7).
    if (instance_ && !collect_ && FindAttribute(name) == nullptr) {
        return FrontDefaultUse::Ignored;
    }

    // 생성 단계 속성은 연결 값이 속성 기본값이다(PUD108 — 06.12.17 PU4f2d1b). 수식 속성·엔진 배정
    // id는 ModeSupported가 막는다(연결 그래프를 컴파일하지 않는다).
    if (spawn_) {
        return EngineManagedAttribute(text) ? FrontDefaultUse::Unused : FrontDefaultUse::Needed;
    }

    // 갱신 단계 값은 데이터셋 입력이고, 데이터셋에 없어 미루는 속성만 연결 값이 모으기 번역의 자리
    // 값이다(ReadMissing — PU4f1b. 생성 기본값은 PU4f1b 순회).
    return FindAttribute(name) == nullptr && DefersMissing(text) ? FrontDefaultUse::Needed
                                                                 : FrontDefaultUse::Unused;
}

bool PlumeScriptTranslator::DefaultMapSourceValid(uint32 node, Name defaultPin, uint32 head,
                                                  bool& shared) noexcept {
    // 같은 그래프 연결을 위로 따라가며 parameterMap Input을 본다(UE 맵 이력 기본값 핀 순회의
    // InvalidParamMapStartForDefaultPin — Begin Defaults만 뿌리일 수 있다).
    const uint32 frame = nodes_[node].frame;
    const nodegraph::Graph& graph = GraphOf(node);
    const nodegraph::GraphReadView view = ViewOf(node);
    Array<uint32> pending(allocator_);
    Array<uint32> visited(allocator_);
    const FrontSource first = ResolveSource(node, defaultPin);
    if (first.kind != FrontSource::Kind::Node) {
        return true;
    }

    if (!pending.TryPushBack(first.node)) {
        outOfMemory_ = true;
        return true;
    }

    while (!pending.IsEmpty()) {
        const uint32 current = pending.Last();
        static_cast<void>(pending.TryPopBack());
        bool seen = false;
        for (const uint32 index : visited) {
            seen = seen || index == current;
        }

        if (seen) {
            continue;
        }

        if (!visited.TryPushBack(current)) {
            outOfMemory_ = true;
            return true;
        }

        PlumeNodeKind kind = PlumeNodeKind::Input;
        if (!IsReroute(current) && KindOf(current, kind) && kind == PlumeNodeKind::Input) {
            const nodegraph::PinDescriptor* output = FindPin(current, outputPin_);
            if (output == nullptr ||
                PlumePinTypeOf(output->type).type != PlumeTypes::ParameterMap) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                allocator_, GraphNodeOf(current).properties.bytes.View(),
                GeneratedType<PlumeInputNodeProperties>::Schema());
            auto usage = reader ? reader.Value().ReadInteger(
                                      "usage", static_cast<int64>(PlumeInputUsage::Parameter))
                                : Result<int64>::Failure(reader.Error());
            auto nameText = reader ? reader.Value().ReadText("name")
                                   : Result<StringView>::Failure(reader.Error());
            // 속성을 읽지 못한 Input은 그 노드를 낮출 때 보고한다(여기서는 뿌리로 보지 않는다).
            if (!usage || !nameText) {
                outOfMemory_ = outOfMemory_ || (!usage && usage.Error() == ErrorCode::OutOfMemory);
                continue;
            }

            if (static_cast<PlumeInputUsage>(usage.Value()) !=
                    PlumeInputUsage::TranslatorConstant ||
                !EqualsIgnoringAsciiCase(nameText.Value(), TranslatorBeginDefaultsName)) {
                return false;
            }

            // 단계 틀 Begin Defaults 값은 처음 쓴 자리의 맵이다. 맵 머리가 다른 자리는 그 값을 쓸
            // 수 없다(호출 틀 자리 맵은 모두 입구 맵이다).
            FrontNode& begin = nodes_[current];
            if (frames_[frame].caller == FrontNone) {
                if (begin.defaultsClaimed && begin.defaultsHead != head) {
                    shared = true;
                    return false;
                }

                begin.defaultsClaimed = true;
                begin.defaultsHead = head;
            }

            continue;
        }

        for (const nodegraph::GraphEdge& edge : view.EdgesInto(graph, GraphNodeOf(current).id)) {
            const int32 source = NodeIndex(frame, edge.fromNode);
            if (source >= 0 && !pending.TryPushBack(static_cast<uint32>(source))) {
                outOfMemory_ = true;
                return true;
            }
        }
    }

    return true;
}

bool PlumeScriptTranslator::PushDefaultSite(uint32 node, uint32 head) noexcept {
    if (nodes_[node].defaultSitePushed) {
        return true;
    }

    // 호출 틀은 입구 맵이다(Binding 읽는 자리와 같다 — 06.12.17 규칙 6).
    FrontDefaultSite site;
    site.node = node;
    site.frame = nodes_[node].frame;
    site.head = head;
    const uint32 caller = frames_[site.frame].caller;
    if (caller != FrontNone) {
        const uint32 entry =
            InputValue(caller, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
        site.head = values_[entry].IsError() ? FrontNone : values_[entry].map;
    }

    if (!defaultSites_.TryPushBack(site)) {
        outOfMemory_ = true;
        return false;
    }

    nodes_[node].defaultSitePushed = true;
    return true;
}

void PlumeScriptTranslator::PopDefaultSite(uint32 node) noexcept {
    if (!nodes_[node].defaultSitePushed) {
        return;
    }

    // 자리는 쌓인 차례로 내린다(안쪽 MapGet의 기본값 그래프가 먼저 끝난다). 맨 위가 이 자리가
    // 아니면 스케줄러 계약 위반이다(크게 알린다).
    if (defaultSites_.IsEmpty() || defaultSites_.Last().node != node) {
        Report(PlumeCompileMessageCode::InternalError, GraphNodeOf(node).id, Name(), StringView());
    } else {
        static_cast<void>(defaultSites_.TryPopBack());
    }

    nodes_[node].defaultSitePushed = false;
}

} // namespace rocks::plume_compiler_detail
