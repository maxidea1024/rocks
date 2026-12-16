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
constexpr StringView DefaultPinExecIndexName = "Engine.ExecIndex";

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
    // 모드는 MapGet이 있는 그래프의 표다(규칙 4 — 변수 항목이 없으면 Value). 원본을 고치지 않으므로
    // Custom이 아닌 모드의 연결은 막는다(UE ValidateDefaultPins는 Custom으로 바꾼다).
    const PlumeCompileVariable* variable = FindVariable(nodes_[node].frame, key, type.type);
    if (variable == nullptr || variable->mode != PlumeDefaultMode::Custom) {
        Report(PlumeCompileMessageCode::DefaultPinLinkNotCustom, id, defaultPin, keyText);
        return FrontDefaultUse::Failed;
    }

    if (!DefaultMapSourceValid(node, defaultPin)) {
        Report(PlumeCompileMessageCode::InvalidDefaultPinMapSource, id, defaultPin, keyText);
        return FrontDefaultUse::Failed;
    }

    // static 읽기는 연결 값을 static 기본값으로 쓴다(ReadStaticParameter).
    if (type.isStatic) {
        return FrontDefaultUse::Needed;
    }

    // 아래는 LowerMapGet 읽기 차례 그대로다: 맵 오류, 컴파일 상수(별칭 전 이름), 다른 틀 표가 푸는
    // 이름(ModeSupported가 막는다), 속성(PUD108 — d1b까지 ModeSupported가 막는다).
    if (mapFailed || CompileConstantType(node, keyText, false) == type.type ||
        DefaultsFrame(node, key) != nodes_[node].frame) {
        return FrontDefaultUse::Unused;
    }

    const Name name = AliasName(node, key, id, key);
    if (name.IsNone()) {
        return FrontDefaultUse::Unused;
    }

    // 읽기 규칙 1·2(사슬 쓰기·떨어진 값 기록), 3(실행 행 번호), 6(남김 mask)은 기본값을 보지 않는다
    // — 실행 데이터가 가리는 정상 사용이라 알리지 않는다.
    NameLease nameLease;
    const StringView text = NameText(name, nameLease);
    uint32 existing = FrontNone;
    if (LatestWrite(head, name, existing) || FindImplicit(name, existing) ||
        text == DefaultPinExecIndexName || name == dataInstanceAlive_) {
        return FrontDefaultUse::Unused;
    }

    // 속성: 생성 단계는 ModeSupported가 막는다(PUD108 — d1b). 갱신 단계 값은 데이터셋 입력이고,
    // 데이터셋에 없어 미루는 속성만 연결 값이 모으기 번역의 자리 값이다(ReadMissing — PU4f1b. 생성
    // 기본값은 PU4f1b 순회).
    if (text.StartsWith(DefaultPinParticlesPrefix, StringComparison::CaseSensitive) ||
        (instance_ && IsInstanceName(text))) {
        return !spawn_ && FindAttribute(name) == nullptr && DefersMissing(text)
                   ? FrontDefaultUse::Needed
                   : FrontDefaultUse::Unused;
    }

    // 4. 외부 상수는 늘 기본값을 보지 않는다(규칙 7 — DefaultPinLinkIgnored).
    if (IsExternalName(text)) {
        return FrontDefaultUse::Ignored;
    }

    return FrontDefaultUse::Needed;
}

bool PlumeScriptTranslator::DefaultMapSourceValid(uint32 node, Name defaultPin) noexcept {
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

void PlumeScriptTranslator::PopDefaultSite(uint32 node) noexcept {
    if (!nodes_[node].defaultSitePushed) {
        return;
    }

    // 자리는 쌓인 차례로 내린다(안쪽 MapGet의 기본값 그래프가 먼저 끝난다).
    if (!defaultSites_.IsEmpty() && defaultSites_.Last().node == node) {
        static_cast<void>(defaultSites_.TryPopBack());
    }

    nodes_[node].defaultSitePushed = false;
}

} // namespace rocks::plume_compiler_detail
