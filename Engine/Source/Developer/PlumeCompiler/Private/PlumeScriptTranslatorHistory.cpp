#include "PlumeScriptTranslator.h"

#include <Plume/PlumeCommonAttributes.h>
#include <Plume/PlumeEngineConstants.h>
#include <PlumeSchema/PlumePinType.h>

// 단계 스크립트 번역기의 맵 히스토리 걷기다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.17-InitializeParticle.ko.md PU4f2d1b — UE BuildParameterMapHistory·HandleVariableRead·
// HandleVariableWrite·HandleExternalVariableRead). 마지막 모으기 번역이 낮추기를 마친 뒤 단계
// 그래프를 UE 순회 차례로 한 번 걸어 history_를 채운다. 마지막 번역이 그 표로 호출 입구를 평가한다.
namespace rocks::plume_compiler_detail {

bool PlumeScriptTranslator::SetHistory(const FrontEntryTable& history) noexcept {
    return history_.CopyFrom(history);
}

void PlumeScriptTranslator::RunStack(usize floor) noexcept {
    while (stack_.Size() > floor && !outOfMemory_) {
        const uint32 node = stack_.Last();
        pendingNode_ = FrontNone;
        lowering_ = node;
        if (LowerNode(node) || pendingNode_ == FrontNone) {
            nodes_[node].state = FrontNodeState::Done;
            static_cast<void>(stack_.TryPopBack());
            continue;
        }

        nodes_[pendingNode_].state = FrontNodeState::Visiting;
        if (!stack_.TryPushBack(pendingNode_)) {
            outOfMemory_ = true;
        }
    }
}

bool PlumeScriptTranslator::EnsureLowered(uint32 node) noexcept {
    if (nodes_[node].state != FrontNodeState::Unvisited) {
        return true;
    }

    // 모으기 번역이 낮추지 않은 노드다(쓰이지 않은 기본값 그래프 안 — UE 히스토리는 따라간다). 연
    // 틀·고른 경우를 알려면 낮춰야 한다(모으기 번역의 IR·메시지는 버린다).
    const usize floor = stack_.Size();
    nodes_[node].state = FrontNodeState::Visiting;
    if (!stack_.TryPushBack(node)) {
        outOfMemory_ = true;
        return false;
    }

    RunStack(floor);
    lowering_ = FrontNone;
    return !outOfMemory_;
}

bool PlumeScriptTranslator::Walked(uint32 node) const noexcept {
    return node < walked_.Size() && walked_[node] != 0;
}

bool PlumeScriptTranslator::MarkWalked(uint32 node) noexcept {
    // 걷는 동안 그 자리 낮추기가 틀을 열어 노드 표가 늘 수 있다.
    if (walked_.Size() < nodes_.Size() && !walked_.TryResize(nodes_.Size())) {
        outOfMemory_ = true;
        return false;
    }

    walked_[node] = 1;
    return true;
}

bool PlumeScriptTranslator::FramePath(uint32 frame, Array<Guid>& out) noexcept {
    // 틀을 연 노드(호출 틀은 호출 노드, 이미터 틀은 EmitterRef 노드)의 Guid다. 단계 틀은 없다.
    out.Clear();
    for (uint32 current = frame; current != FrontNone && frames_[current].parent != FrontNone;
         current = frames_[current].parent) {
        const uint32 opener = frames_[current].caller != FrontNone ? frames_[current].caller
                                                                   : frames_[current].emitterRef;
        if (opener != FrontNone && !out.TryPushBack(GraphNodeOf(opener).id)) {
            outOfMemory_ = true;
            return false;
        }
    }

    // 바깥 틀부터다.
    for (usize left = 0, right = out.Size(); left + 1 < right; ++left, --right) {
        const Guid swapped = out[left];
        out[left] = out[right - 1];
        out[right - 1] = swapped;
    }

    return true;
}

bool PlumeScriptTranslator::WalkHistory() noexcept {
    if (frames_.IsEmpty() || frames_[0].output == FrontNone) {
        return true;
    }

    Array<FrontWalkStep> walk(allocator_);
    FrontWalkStep root;
    root.node = frames_[0].output;
    if (!MarkWalked(root.node) || !walk.TryPushBack(root)) {
        outOfMemory_ = true;
        return false;
    }

    while (!walk.IsEmpty() && !outOfMemory_) {
        uint32 next = FrontNone;
        if (!WalkStep(walk.Last(), next)) {
            return false;
        }

        if (next == FrontNone) {
            static_cast<void>(walk.TryPopBack());
            continue;
        }

        // 노드는 틀마다 한 번 방문한다(전역 노드 번호가 틀마다 따로다). 비활성 노드는 낮추지 않는다
        // (값이 없다 — 입력만 걷는다).
        FrontWalkStep step;
        step.node = next;
        if ((!NodeDisabled(next) && !EnsureLowered(next)) || !MarkWalked(next) ||
            !walk.TryPushBack(step)) {
            outOfMemory_ = true;
            return false;
        }
    }

    if (outOfMemory_) {
        return false;
    }

    history_.MarkComplete();
    return true;
}

bool PlumeScriptTranslator::WalkStep(FrontWalkStep& step, uint32& next) noexcept {
    next = FrontNone;
    PlumeNodeKind kind = PlumeNodeKind::Input;
    const bool known = !IsReroute(step.node) && KindOf(step.node, kind);
    const bool disabled = NodeDisabled(step.node);
    if (known && kind == PlumeNodeKind::MapGet) {
        // 비활성 MapGet은 Source만 걷고 등록하지 않는다(UE MapGet 히스토리 — 입력 0 방문 뒤 우회).
        if (disabled) {
            if (step.step == 0) {
                step.step = 1;
                const FrontSource source = ResolveSource(step.node, sourcePin_, false);
                if (source.kind == FrontSource::Kind::Node && !Walked(source.node)) {
                    next = source.node;
                }
            }

            return !outOfMemory_;
        }

        return WalkMapGet(step, next);
    }

    // 함수 호출 꼴(호출·Assignment·코드 노드)은 맵 입력 핀이 있는데 연결되지 않았으면 입력도 걷지
    // 않는다(UE 함수 호출 히스토리 — 코드 노드는 함수 호출을 물려받는다. 비활성이어도 같다).
    const bool callLike =
        known && (kind == PlumeNodeKind::Call || kind == PlumeNodeKind::Assignment ||
                  kind == PlumeNodeKind::CustomCode);
    if (callLike && step.step == 0) {
        // 맵 핀은 이름이 아니라 형으로 찾는다(코드 노드의 맵 핀 이름은 자유다 — UE
        // FindParameterMapPinIndex는 첫 맵 형 입력).
        for (const nodegraph::PinDescriptor& pin : Pins(step.node)) {
            if (pin.direction == nodegraph::PinDirection::Input &&
                PlumePinTypeOf(pin.type).type == PlumeTypes::ParameterMap) {
                if (ResolveSource(step.node, pin.key, false).kind != FrontSource::Kind::Node) {
                    return !outOfMemory_;
                }

                break;
            }
        }
    }

    bool finished = false;
    if (!WalkInputs(step, next, finished)) {
        return false;
    }

    if (!finished) {
        return true;
    }

    // 비활성 노드는 입력을 걸은 뒤 맵을 우회한다(UE RouteParameterMapAroundMe — 등록 없음).
    if (!known || disabled) {
        return true;
    }

    switch (kind) {
    case PlumeNodeKind::MapSet:
        return WalkMapSet(step.node);
    case PlumeNodeKind::Call:
    case PlumeNodeKind::EmitterRef:
        return WalkCallee(step, kind == PlumeNodeKind::Call, next);
    case PlumeNodeKind::CustomCode:
    case PlumeNodeKind::Assignment:
        return WalkTouches(step.node, kind == PlumeNodeKind::CustomCode);
    default:
        break;
    }

    return true;
}

bool PlumeScriptTranslator::WalkPins(uint32 node, Array<Name>& out) noexcept {
    out.Clear();
    PlumeNodeKind kind = PlumeNodeKind::Input;
    const bool known = !IsReroute(node) && KindOf(node, kind);
    const bool switching =
        known && (kind == PlumeNodeKind::StaticSwitch || kind == PlumeNodeKind::UsageSelect ||
                  kind == PlumeNodeKind::TargetSelect);
    if (!switching) {
        for (const nodegraph::PinDescriptor& pin : Pins(node)) {
            if (pin.direction == nodegraph::PinDirection::Input && !out.TryPushBack(pin.key)) {
                outOfMemory_ = true;
                return false;
            }
        }

        return true;
    }

    // 선택자 핀(핀으로 정하는 StaticSwitch)이 먼저, 그다음 고른 경우만이다(UE StaticSwitch·
    // UsageSelector 히스토리 — 고르지 않은 경우는 따라가지 않는다).
    const nodegraph::PinDescriptor* selector = FindPin(node, selectorPin_);
    if (selector != nullptr && selector->direction == nodegraph::PinDirection::Input &&
        !out.TryPushBack(selectorPin_)) {
        outOfMemory_ = true;
        return false;
    }

    const int32 chosen = nodes_[node].chosenCase;
    Array<Name> caseInputs(allocator_);
    Array<Name> outputs(allocator_);
    if (chosen < 0 || !CasePins(node, caseInputs, outputs)) {
        return !outOfMemory_;
    }

    const usize base = static_cast<usize>(chosen) * outputs.Size();
    for (usize index = 0; index < outputs.Size() && base + index < caseInputs.Size(); ++index) {
        if (!out.TryPushBack(caseInputs[base + index])) {
            outOfMemory_ = true;
            return false;
        }
    }

    return true;
}

bool PlumeScriptTranslator::WalkInputs(FrontWalkStep& step, uint32& next, bool& finished) noexcept {
    finished = false;
    Array<Name> pins(allocator_);
    if (!WalkPins(step.node, pins)) {
        return false;
    }

    while (step.step < pins.Size()) {
        const Name pin = pins[step.step];
        ++step.step;
        const FrontSource source = ResolveSource(step.node, pin, false);
        if (source.kind == FrontSource::Kind::Node && !Walked(source.node)) {
            next = source.node;
            return !outOfMemory_;
        }
    }

    finished = true;
    return !outOfMemory_;
}

bool PlumeScriptTranslator::WalkMapGet(FrontWalkStep& step, uint32& next) noexcept {
    const uint32 node = step.node;
    if (step.step == 0) {
        step.step = 1;
        const FrontSource source = ResolveSource(node, sourcePin_, false);
        if (source.kind == FrontSource::Kind::Node && !Walked(source.node)) {
            next = source.node;
            return !outOfMemory_;
        }
    }

    // Source가 연결되지 않은 MapGet은 등록하지 않는다(UE ParamMapIdx INDEX_NONE).
    if (ResolveSource(node, sourcePin_).kind != FrontSource::Kind::Node) {
        return !outOfMemory_;
    }

    Array<Name> outputs(allocator_);
    Array<PlumePinTypeRef> types(allocator_);
    Array<Name> defaults(allocator_);
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        const bool output = pin.direction == nodegraph::PinDirection::Output;
        if (output &&
            (!outputs.TryPushBack(pin.key) || !types.TryPushBack(PlumePinTypeOf(pin.type)))) {
            outOfMemory_ = true;
            return false;
        }

        if (!output && pin.key != sourcePin_ && !defaults.TryPushBack(pin.key)) {
            outOfMemory_ = true;
            return false;
        }
    }

    while (step.step - 1 < outputs.Size()) {
        const usize index = step.step - 1;
        const Name defaultPin = index < defaults.Size() ? defaults[index] : Name();
        if (!WalkMapGetOutput(step, outputs[index], types[index], defaultPin, next)) {
            return false;
        }

        if (next != FrontNone) {
            return true;
        }

        ++step.step;
        step.defaultVisited = false;
    }

    return true;
}

bool PlumeScriptTranslator::WalkMapGetOutput(FrontWalkStep& step, Name key, PlumePinTypeRef type,
                                             Name defaultPin, uint32& next) noexcept {
    const uint32 node = step.node;
    const Guid id = GraphNodeOf(node).id;
    const Name name = AliasName(node, key, id, key);
    if (name.IsNone()) {
        return !outOfMemory_;
    }

    // 있는 이름: 읽기 하나(쓰기 기록이 없을 때만 앞 쓰기 없는 읽기 — UE PreviousWritePin).
    int32 found = history_.Find(name);
    if (found >= 0 && !step.defaultVisited) {
        FrontEntryVariable& variable = history_.Variable(static_cast<usize>(found));
        UpdateHistoryOriginal(variable, key);
        variable.readFirst = variable.readFirst || variable.writes == 0;
        return true;
    }

    // 새 이름: 기본값 핀 근원을 먼저 방문한다(UE VisitInputPin(InDefaultPin)). 낮추지 않은 기본값
    // 그래프는 이 MapGet의 기본값 자리를 올리고 낮춘다(Begin Defaults 값).
    if (!step.defaultVisited) {
        step.defaultVisited = true;
        const FrontSource source =
            defaultPin.IsNone() ? FrontSource{} : ResolveSource(node, defaultPin);
        if (source.kind == FrontSource::Kind::Node && !Walked(source.node)) {
            if (nodes_[source.node].state == FrontNodeState::Unvisited) {
                const uint32 map =
                    InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
                if (!PushDefaultSite(node, values_[map].IsError() ? FrontNone : values_[map].map) ||
                    !EnsureLowered(source.node)) {
                    return false;
                }

                PopDefaultSite(node);
            }

            next = source.node;
            return !outOfMemory_;
        }
    }

    // 등록이다(UE AddVariable — 새 이름이면 첫 접촉 핀을 담고, 기본값 그래프가 먼저 등록했으면 쓰기
    // 기록 하나). 이 읽기는 앞 쓰기 없는 읽기다(AddWriteHistory 거짓).
    found = history_.Find(name);
    if (found < 0) {
        FrontEntryVariable variable;
        variable.name = name;
        variable.original = key;
        variable.type = type.type;
        variable.isStatic = type.isStatic;
        variable.readFirst = true;
        if (!defaultPin.IsNone() && !HistoryPin(node, key, type, defaultPin, variable)) {
            return false;
        }

        if (!history_.Add(variable)) {
            outOfMemory_ = true;
            return false;
        }
    } else {
        FrontEntryVariable& variable = history_.Variable(static_cast<usize>(found));
        UpdateHistoryOriginal(variable, key);
        variable.readFirst = true;
        if (!defaultPin.IsNone()) {
            ++variable.writes;
        }
    }

    // 그 그래프 표 모드가 Binding(빈 binding 아님)이면 bound 이름도 앞 쓰기 없는 읽기로 등록한다(UE
    // 1821–1846 — 옛 위치 이름은 position, 그 틀 문맥 별칭).
    const uint32 frame = nodes_[node].frame;
    const PlumeCompileVariable* table = FindVariable(frame, key, type.type);
    if (table == nullptr || table->mode != PlumeDefaultMode::Binding || table->binding.IsNone()) {
        return !outOfMemory_;
    }

    const Name bound = AliasNameIn(frame, table->binding, id, key);
    if (bound.IsNone()) {
        return !outOfMemory_;
    }

    found = history_.Find(bound);
    if (found >= 0) {
        FrontEntryVariable& variable = history_.Variable(static_cast<usize>(found));
        UpdateHistoryOriginal(variable, table->binding);
        variable.readFirst = true;
        return true;
    }

    FrontEntryVariable variable;
    variable.name = bound;
    variable.original = table->binding;
    variable.type = BindingReadType(table->binding, type.type);
    variable.readFirst = true;
    if (!history_.Add(variable)) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

bool PlumeScriptTranslator::HistoryPin(uint32 node, Name key, PlumePinTypeRef type, Name defaultPin,
                                       FrontEntryVariable& variable) noexcept {
    // 첫 접촉 핀(UE GetDefaultValuePin — 쓰기 기록 [0]이 MapGet 입력 핀)이다.
    Array<Guid> path(allocator_);
    if (!FramePath(nodes_[node].frame, path) ||
        !history_.AppendPath(path.View(), variable.pathOffset)) {
        outOfMemory_ = true;
        return false;
    }

    variable.hasPin = true;
    variable.writes = 1;
    variable.pathCount = static_cast<uint32>(path.Size());
    variable.node = GraphNodeOf(node).id;
    variable.output = key;
    variable.pinLinked = ResolveSource(node, defaultPin).kind != FrontSource::Kind::Default;
    variable.hidden = DefaultPinHidden(key, FindVariable(nodes_[node].frame, key, type.type));
    Span<const uint8> stored;
    bool valid = true;
    if (FindStoredValue(node, defaultPin, stored, valid) && valid) {
        if (!history_.AppendStored(stored, variable.storedOffset)) {
            outOfMemory_ = true;
            return false;
        }

        variable.hasStored = true;
        variable.storedSize = static_cast<uint32>(stored.Size());
    }

    return !outOfMemory_;
}

void PlumeScriptTranslator::UpdateHistoryOriginal(FrontEntryVariable& variable,
                                                  Name original) const noexcept {
    // UE ConditionalUpdateAliasedVariable: 모듈 별칭이 아닌 별칭 전 이름은 처음 만난 Module.
    // 이름으로 바뀐다.
    if (variable.original != original && !IsModuleInputName(variable.original) &&
        IsModuleInputName(original)) {
        variable.original = original;
    }
}

bool PlumeScriptTranslator::WalkMapSet(uint32 node) noexcept {
    // Source가 연결되지 않은 MapSet은 등록하지 않는다(입력 근원은 이미 방문했다).
    if (ResolveSource(node, sourcePin_).kind != FrontSource::Kind::Node) {
        return !outOfMemory_;
    }

    const Guid id = GraphNodeOf(node).id;
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction != nodegraph::PinDirection::Input || pin.key == sourcePin_) {
            continue;
        }

        const Name name = AliasName(node, pin.key, id, pin.key);
        if (name.IsNone()) {
            continue;
        }

        const PlumePinTypeRef type = PlumePinTypeOf(pin.type);
        if (!HistoryWrite(name, pin.key, type)) {
            return false;
        }
    }

    return !outOfMemory_;
}

bool PlumeScriptTranslator::HistoryWrite(Name name, Name original, PlumePinTypeRef type) noexcept {
    // UE HandleVariableWrite: 쓰기 핀은 MapGet 입력이 아니라 첫 접촉 핀이 아니다.
    const int32 found = history_.Find(name);
    if (found >= 0) {
        FrontEntryVariable& variable = history_.Variable(static_cast<usize>(found));
        UpdateHistoryOriginal(variable, original);
        ++variable.writes;
        return true;
    }

    FrontEntryVariable variable;
    variable.name = name;
    variable.original = original;
    variable.type = type.type;
    variable.isStatic = type.isStatic;
    variable.writes = 1;
    if (!history_.Add(variable)) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

bool PlumeScriptTranslator::WalkCallee(FrontWalkStep& step, bool call, uint32& next) noexcept {
    const uint32 node = step.node;
    // defaultVisited는 피호출 출력 노드로 들어갔다는 표지다.
    if (!step.defaultVisited) {
        step.defaultVisited = true;
        const uint32 child = nodes_[node].child;
        if (child == FrontNone || frames_[child].output == FrontNone) {
            return true;
        }

        // 맵 입력이 있는 호출만 구간을 둔다(UE MapNodeVariableMetaData — 입구 평가 대상).
        const bool hasMap = call && ResolveSource(node, sourcePin_).kind == FrontSource::Kind::Node;
        if (hasMap) {
            Array<Guid> path(allocator_);
            FrontEntryRange range;
            usize index = 0;
            range.first = static_cast<uint32>(history_.Size());
            range.last = range.first;
            if (!FramePath(child, path) || !history_.AppendPath(path.View(), range.pathOffset)) {
                outOfMemory_ = true;
                return false;
            }

            range.pathCount = static_cast<uint32>(path.Size());
            if (!history_.AddRange(range, index)) {
                outOfMemory_ = true;
                return false;
            }

            step.range = static_cast<uint32>(index) + 1;
        }

        const uint32 output = frames_[child].output;
        if (!Walked(output)) {
            next = output;
            return true;
        }
    }

    if (step.range != 0) {
        history_.Range(step.range - 1).last = static_cast<uint32>(history_.Size());
        step.range = 0;
    }

    return true;
}

bool PlumeScriptTranslator::WalkTouches(uint32 node, bool code) noexcept {
    // 코드 노드는 맵 입력이 연결되어야 등록한다(UE ParamMapIdx INDEX_NONE이면 낱말을 보지 않는다).
    if (code) {
        bool mapLinked = false;
        for (const nodegraph::PinDescriptor& pin : Pins(node)) {
            mapLinked = mapLinked || (pin.direction == nodegraph::PinDirection::Input &&
                                      PlumePinTypeOf(pin.type).type == PlumeTypes::ParameterMap &&
                                      ResolveSource(node, pin.key).kind == FrontSource::Kind::Node);
        }

        if (!mapLinked) {
            return !outOfMemory_;
        }
    }

    for (const FrontWalkTouch& touch : walkTouches_) {
        if (touch.node != node) {
            continue;
        }

        if (touch.write) {
            if (!HistoryWrite(touch.name, touch.original,
                              PlumePinTypeRef{touch.type, touch.isStatic})) {
                return false;
            }

            continue;
        }

        const int32 found = history_.Find(touch.name);
        if (found >= 0) {
            // 코드 낱말은 있는 이름이면 아무것도 하지 않는다(UE "Do nothing here").
            if (touch.read) {
                FrontEntryVariable& variable = history_.Variable(static_cast<usize>(found));
                UpdateHistoryOriginal(variable, touch.original);
                variable.readFirst = variable.readFirst || variable.writes == 0;
                variable.assignment = true;
            }

            continue;
        }

        FrontEntryVariable variable;
        variable.name = touch.name;
        variable.original = touch.original;
        variable.type = touch.type;
        variable.isStatic = touch.isStatic;
        variable.readFirst = touch.read;
        variable.assignment = touch.read;
        if (!history_.Add(variable)) {
            outOfMemory_ = true;
            return false;
        }
    }

    return true;
}

void PlumeScriptTranslator::NoteCodeTouch(uint32 node, const FrontCodeMapName& name) noexcept {
    if (!collect_ || !name.type.IsValid()) {
        return;
    }

    // 알려진 이름(엔진 상수·흔한 입자 속성 — UE GetKnownConstant)만 등록한다.
    NameLease nameLease;
    NameLease originalLease;
    if (FindPlumeEngineConstant(NameText(name.original, originalLease)) == nullptr &&
        !IsPlumeCommonParticleAttribute(NameText(name.name, nameLease))) {
        return;
    }

    FrontWalkTouch touch;
    touch.node = node;
    touch.name = name.name;
    touch.original = name.original;
    touch.type = name.type;
    touch.isStatic = name.isStatic;
    if (!walkTouches_.TryPushBack(touch)) {
        outOfMemory_ = true;
    }
}

bool PlumeScriptTranslator::NoteAssignmentTouch(uint32 node, Name name, Name original,
                                                PlumePinTypeRef type, bool write) noexcept {
    if (!collect_) {
        return true;
    }

    FrontWalkTouch touch;
    touch.node = node;
    touch.name = name;
    touch.original = original;
    touch.type = type.type;
    touch.isStatic = type.isStatic;
    touch.read = !write;
    touch.write = write;
    if (!walkTouches_.TryPushBack(touch)) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

} // namespace rocks::plume_compiler_detail
