#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <PlumeSchema/PlumePinType.h>

// 단계 스크립트 번역기의 호출 입구 평가다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.17-InitializeParticle.ko.md 규칙 5·PU4f2d1b — UE NiagaraHlslTranslator 9325–9480: 함수
// 호출에 들어갈 때 그 호출 구간에서 처음 등록된 변수의 기본값을 히스토리 차례로 먼저 정한다). 값은
// 떨어진 값 기록에 남고 읽는 자리가 그 기록을 읽는다(첫 접촉 핀·seed 난수 호출 번호·즉시 상수
// 차례가 UE와 같다).
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView EntryParticlesPrefix = "Particles.";
// 히스토리 표에 호출 구간이 없을 때의 InternalError 주제다.
constexpr StringView EntryMissingRange = "history range missing for call";

} // namespace

bool PlumeScriptTranslator::EvaluateEntry(uint32 node, uint32 child) noexcept {
    if (collect_) {
        return true;
    }

    // 맵 입력이 연결된 호출만 구간이 있다(걷기가 같은 조건으로 구간을 둔다).
    if (!nodes_[node].entryStarted) {
        nodes_[node].entryStarted = true;
        if (ResolveSource(node, sourcePin_).kind != FrontSource::Kind::Node) {
            return !outOfMemory_;
        }

        Array<Guid> path(allocator_);
        if (!FramePath(child, path)) {
            return false;
        }

        nodes_[node].entryRange = history_.FindRange(path.View());
        if (nodes_[node].entryRange >= 0) {
            nodes_[node].entryCursor =
                history_.Range(static_cast<usize>(nodes_[node].entryRange)).first;
        } else if (history_.Complete()) {
            // 끝까지 걸은 표에 맵이 연결된 호출의 구간이 없다: 모으기와 마지막 번역이 다른 틀을
            // 열었다(조용히 입구를 건너뛰지 않는다).
            Report(PlumeCompileMessageCode::InternalError, GraphNodeOf(node).id, sourcePin_,
                   EntryMissingRange);
        }
    }

    if (nodes_[node].entryRange < 0) {
        return true;
    }

    // 입구 맵이 오류면 평가하지 않는다(읽는 자리가 알린다).
    const uint32 entryMap =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    const FrontEntryRange range = history_.Range(static_cast<usize>(nodes_[node].entryRange));
    if (values_[entryMap].IsError()) {
        nodes_[node].entryCursor = range.last;
    }

    while (nodes_[node].entryCursor < range.last && !outOfMemory_) {
        if (!EntryVariable(node, child, entryMap, range)) {
            return false;
        }

        ++nodes_[node].entryCursor;
        nodes_[node].entryUseSet = false;
    }

    return true;
}

bool PlumeScriptTranslator::EntryNeedsValue(const FrontEntryVariable& variable, uint32 child,
                                            uint32 head) noexcept {
    // 규칙 5 거르기(UE 9420–9450): 앞 쓰기 없는 읽기, 비static, 호출 문맥 — 별칭 이름(별칭 전
    // 이름과 다름 — 둘째 마디 Module 포함)은 그 호출이 푸는 이름, 별칭 없는 이름은 맨 위 호출만.
    if (!variable.readFirst || variable.isStatic || variable.assignment ||
        !variable.type.IsValid()) {
        return false;
    }

    // dataPort 변수는 값을 만들지 않는다(UE 입구의 데이터 인터페이스 읽기는 binding 등록 — PU8이
    // 더한다, 06.12.19절 PUD112). 읽는 자리가 막힌 포트 마커를 만든다.
    if (IsDataPort(variable.type)) {
        return false;
    }

    if (variable.name != variable.original) {
        const Name resolved = AliasNameIn(child, variable.original, Guid(), Name());
        if (resolved.IsNone() || resolved != variable.name) {
            return false;
        }
    } else if (frames_[child].depth > TranslatorTopLevelDepth) {
        return false;
    }

    // 사슬 쓰기·떨어진 값 기록이 있으면 이미 정해졌다(UE ParamMapSetVariablesToChunks).
    uint32 existing = FrontNone;
    if (LatestWrite(head, variable.name, existing) || FindImplicit(variable.name, existing)) {
        return false;
    }

    // 차례가 결과를 바꾸지 않는 이름은 평가하지 않는다(값이 같고 읽는 자리가 그대로 읽는다).
    NameLease lease;
    const StringView text = NameText(variable.name, lease);
    NameLease originalLease;
    const StringView original = NameText(variable.original, originalLease);
    if (IsExternalName(text) || text == TranslatorExecIndexName ||
        variable.name == dataInstanceAlive_ ||
        CompileConstantType(frames_[child].output, original, false).IsValid()) {
        return false;
    }

    if (ReadsAttribute(text)) {
        // 갱신 단계 속성은 데이터셋 입력이다. 시스템·이미터 단계의 입자 이름과 uniform으로 읽는
        // 인스턴스 이름, 수식 속성·엔진 배정 id도 기본값을 쓰지 않는다.
        if (!spawn_ || EngineManagedAttribute(text) ||
            (instance_ && (text.StartsWith(EntryParticlesPrefix, StringComparison::CaseSensitive) ||
                           FindAttribute(variable.name) == nullptr))) {
            return false;
        }
    }

    return true;
}

bool PlumeScriptTranslator::EntryVariable(uint32 node, uint32 child, uint32 entryMap,
                                          const FrontEntryRange& range) noexcept {
    const FrontEntryVariable variable = history_.Variable(nodes_[node].entryCursor);
    const uint32 head = values_[entryMap].map;
    if (!EntryNeedsValue(variable, child, head)) {
        return true;
    }

    // 첫 접촉 MapGet이 피호출 틀이면 그 출력을 읽는 자리 규칙 그대로 읽는다(맵은 입구 맵).
    const bool calleePin =
        variable.hasPin &&
        FrontEntryTable::PathsEqual(history_.Path(variable.pathOffset, variable.pathCount),
                                    history_.Path(range.pathOffset, range.pathCount));
    if (!calleePin) {
        EntryReadWithoutNode(node, child, variable, head);
        return true;
    }

    const int32 found = NodeIndex(child, variable.node);
    const nodegraph::PinDescriptor* pin =
        found >= 0 ? FindPin(static_cast<uint32>(found), variable.output) : nullptr;
    if (pin == nullptr) {
        // 모으기 번역과 마지막 번역은 같은 그래프다(크게 알린다).
        Report(PlumeCompileMessageCode::InternalError, GraphNodeOf(node).id, Name(), StringView());
        return true;
    }

    // 메시지는 읽는 자리와 같은 자리(피호출 틀)에 둔다 — 같은 메시지는 하나로 합쳐진다.
    messageFrame_ = child;
    const bool done = EntryMapGetValue(node, static_cast<uint32>(found), *pin, variable, entryMap);
    messageFrame_ = FrontNone;
    return done;
}

bool PlumeScriptTranslator::EntryMapGetValue(uint32 node, uint32 mapGet,
                                             const nodegraph::PinDescriptor& pin,
                                             const FrontEntryVariable& variable,
                                             uint32 entryMap) noexcept {
    const uint32 head = values_[entryMap].map;
    const PlumePinTypeRef type = PlumePinTypeOf(pin.type);
    const Name defaultPin = MapGetDefaultPin(mapGet, variable.output);
    if (!nodes_[node].entryUseSet) {
        nodes_[node].entryUse = defaultPin.IsNone() ? FrontDefaultUse::Unlinked
                                                    : ClassifyDefault(mapGet, variable.output, type,
                                                                      defaultPin, head, false);
        nodes_[node].entryUseSet = true;
    }

    // 연결 기본값 그래프는 그 MapGet의 기본값 자리를 올리고 낮춘다(호출 낮추기가 다시 들어와
    // 이어서 한다).
    const FrontDefaultUse use = nodes_[node].entryUse;
    if (use == FrontDefaultUse::Needed) {
        if (!PushDefaultSite(mapGet, head)) {
            return true;
        }

        if (!Require(mapGet, defaultPin)) {
            return false;
        }

        PopDefaultSite(mapGet);
    }

    // 값은 떨어진 값 기록에 남는다(오류 값은 남지 않는다 — 읽는 자리가 다시 읽어 같은 메시지를
    // 낸다).
    static_cast<void>(
        MapGetOutputValue(mapGet, variable.output, type, defaultPin, use, entryMap, true));
    return true;
}

void PlumeScriptTranslator::EntryReadWithoutNode(uint32 node, uint32 child,
                                                 const FrontEntryVariable& variable,
                                                 uint32 head) noexcept {
    // 첫 접촉 핀이 더 깊은 틀(깊이 1 입구의 별칭 없는 이름)이면 그 핀 저장 값, 핀이 없으면(코드
    // 낱말·bound 이름) 기본값 없음이다. 모드는 피호출 틀 표다. 깊은 틀 핀이 연결되어 있으면 입구는
    // 값을 정하지 않는다(읽는 자리 분류가 UnsupportedFeature를 낸다 — PU17).
    if (variable.hasPin && variable.pinLinked) {
        return;
    }

    const uint32 at = frames_[child].output;
    const Guid id = GraphNodeOf(node).id;
    NameLease lease;
    const StringView text = NameText(variable.name, lease);
    const PlumePinTypeRef type{variable.type, false};
    const PlumeCompileVariable* table = FindVariable(child, variable.original, variable.type);
    const PlumeDefaultMode mode = MapGetMode(table, type, variable.name, text);
    // 생성 단계 속성의 첫 접촉은 기록보다 먼저 남긴다(06.12.20 PUD116 규칙 3 — 핀이 있고 원래
    // 모드가 Binding·FailIfPreviouslyNotSet이면 미룸, 빈 binding도 Binding). 핀 없는 접촉(코드
    // 낱말·bound 이름)은 즉시다. MapGet 노드가 있는 입구는 MapGetOutputValue가 남긴다.
    const PlumeDefaultMode original = table != nullptr ? table->mode : PlumeDefaultMode::Value;
    if (spawn_ && !instance_ && ReadsAttribute(text) &&
        !NoteSpawnTouch(variable.name, head,
                        variable.hasPin &&
                            (original == PlumeDefaultMode::Binding ||
                             original == PlumeDefaultMode::FailIfPreviouslyNotSet))) {
        return;
    }

    recordHidden_ = !variable.hasPin || variable.hidden;
    if (mode == PlumeDefaultMode::Binding) {
        static_cast<void>(
            ReadBound(at, child, *table, variable.name, variable.type, head, id, Name()));
    } else {
        // FailIfPreviouslyNotSet은 진단 없이, 연결 없는 Custom은 Value로 읽는다(UE
        // bIgnoreDefaultSetFirst).
        const Span<const uint8> stored = history_.Stored(variable);
        const uint32 defaultValue =
            variable.hasStored ? BytesValue(type, stored, id, Name()) : FrontNone;
        static_cast<void>(
            ReadParameter(variable.name, variable.type, head, defaultValue, id, Name()));
    }

    recordHidden_ = false;
}

} // namespace rocks::plume_compiler_detail
