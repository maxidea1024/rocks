#include "PlumeScriptTranslator.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeEventNodeProperties.generated.h>
#include <PlumeSchema/PlumeGraphPin.generated.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeVm/PlumeVmProgram.h>

// 단계 스크립트 번역기의 이벤트 노드(Plume.WriteEvent·Plume.ReadEvent)다(Docs/Design/Plume/
// 08-Simulation/08.21-Pu5gEvents.ko.md 8.21.3절 — UE NiagaraHlslTranslator ReadDataSet·
// WriteDataSet, 데이터셋 1부터가 이벤트).
namespace rocks::plume_compiler_detail {

namespace {

// 이벤트 데이터셋 번호의 시작이다(0은 입자 데이터셋).
constexpr usize EventFirstDataSet = 1;
// 성분 종류 셋(float·int32·half)이다(PlumeVmDataSetLayout 칸 차례).
constexpr usize EventComponentKinds = 3;

} // namespace

bool PlumeScriptTranslator::ReadEventNode(uint32 node, nodegraph::PinDirection direction,
                                          String& eventType,
                                          Array<PlumeScriptAttribute>& variables) noexcept {
    const nodegraph::GraphNode& graphNode = GraphNodeOf(node);
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, graphNode.properties.bytes.View(),
                                            GeneratedType<PlumeEventNodeProperties>::Schema());
    auto type =
        reader ? reader.Value().ReadText("eventType") : Result<StringView>::Failure(reader.Error());
    auto list =
        reader ? reader.Value().OpenStructArray("variables", GeneratedType<PlumeGraphPin>::Schema())
               : Result<nodegraph::NodePropertyList>::Failure(reader.Error());
    if (!type || !list) {
        outOfMemory_ = outOfMemory_ || (!type && type.Error() == ErrorCode::OutOfMemory) ||
                       (!list && list.Error() == ErrorCode::OutOfMemory);
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(), StringView());
        return false;
    }

    if (!eventType.TryAppend(type.Value())) {
        outOfMemory_ = true;
        return false;
    }

    // payload 핀은 고정 핀(Source·Dest, 입력이면 Condition) 밖의 같은 방향 핀이다(AddListPins —
    // variables 차례). 이름이 비거나 겹치거나 고정 핀 이름이면 핀 목록과 어긋난다. payload는
    // 하나 이상이다(빈 이벤트는 데이터셋 열이 없어 실행에서 행을 셀 수 없다 — 8.21.3절).
    Array<const nodegraph::PinDescriptor*> pins(allocator_);
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        const bool fixed =
            pin.key == sourcePin_ || pin.key == destPin_ ||
            (direction == nodegraph::PinDirection::Input && pin.key == conditionPin_);
        if (pin.direction == direction && !fixed && !pins.TryPushBack(&pin)) {
            outOfMemory_ = true;
            return false;
        }
    }

    bool valid =
        !eventType.IsEmpty() && list.Value().Count() > 0 && pins.Size() == list.Value().Count();
    for (usize index = 0; valid && index < list.Value().Count(); ++index) {
        auto element = list.Value().Element(index);
        auto name = element ? element.Value().ReadText("name")
                            : Result<StringView>::Failure(element.Error());
        if (!name) {
            outOfMemory_ = outOfMemory_ || name.Error() == ErrorCode::OutOfMemory;
            valid = false;
            break;
        }

        NameLease lease;
        valid = !name.Value().IsEmpty() && NameText(pins[index]->key, lease) == name.Value();
        for (usize earlier = 0; valid && earlier < index; ++earlier) {
            valid = pins[earlier]->key != pins[index]->key;
        }
    }

    if (!valid) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(),
               eventType.View());
        return false;
    }

    // payload는 데이터셋 열이 될 수 있는 타입만이다(5.8절 — static·포트·객체 불가).
    bool typed = true;
    for (const nodegraph::PinDescriptor* pin : pins) {
        const PlumePinTypeRef pinType = PlumePinTypeOf(pin->type);
        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(pinType.type);
        if (pinType.isStatic || layout == nullptr || !layout->IsDataSetType()) {
            ReportType(PlumeCompileMessageCode::UnsupportedType, graphNode.id, pin->key,
                       pinType.type);
            typed = false;
            continue;
        }

        if (!variables.TryPushBack(PlumeScriptAttribute{pin->key, pinType.type})) {
            outOfMemory_ = true;
            return false;
        }
    }

    return typed;
}

bool PlumeScriptTranslator::EventLayout(Span<const PlumeScriptAttribute> variables,
                                        PlumeDataSetLayout& layout) noexcept {
    for (const PlumeScriptAttribute& variable : variables) {
        NameLease lease;
        auto added = layout.AddVariable(NameText(variable.name, lease), variable.type);
        if (!added) {
            // 이름·타입은 ReadEventNode가 확인했다 — 남는 실패는 할당 실패뿐이다.
            outOfMemory_ = true;
            return false;
        }
    }

    return true;
}

bool PlumeScriptTranslator::LowerWriteEvent(uint32 node) noexcept {
    // 핀을 모으지 못했으면(payload 핀 목록이 속성과 어긋남 — Pins가 InvalidNodeProperties를 알렸다)
    // 입력을 요구하지 못했으므로 맵도 읽지 않는다(읽으면 낮추지 않은 노드라 GraphCycle이 덧붙는다).
    if (Pins(node).IsEmpty()) {
        AddOutput(node, destPin_, ErrorValue());
        return true;
    }

    if (!RequireInputs(node)) {
        return false;
    }

    const Guid id = GraphNodeOf(node).id;
    const uint32 map =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    // 맵은 그대로 넘긴다(쓰기는 스크립트 끝 효과다 — UE WriteDataSet).
    AddOutput(node, destPin_, map);
    String eventType(allocator_);
    Array<PlumeScriptAttribute> variables(allocator_);
    if (!ReadEventNode(node, nodegraph::PinDirection::Input, eventType, variables)) {
        return true;
    }

    // 입자 생성·갱신(보간 생성 link 입력 포함)만 이벤트를 쓴다(UE 처리기·GPU 쓰기 오류를 넓힘 —
    // PUD155, 시뮬레이션 단계는 GPU라 같다).
    if (instance_ || event_ || stage_) {
        Report(PlumeCompileMessageCode::InvalidEventUse, id, Name(), eventType.View());
        return true;
    }

    auto name = request_.registry.Names().TryIntern(eventType.View());
    if (!name) {
        outOfMemory_ = true;
        return true;
    }

    for (const Name earlier : eventWriteNames_) {
        if (earlier == name.Value()) {
            Report(PlumeCompileMessageCode::DuplicateEventWrite, id, Name(), eventType.View());
            return true;
        }
    }

    if (!eventWriteNames_.TryPushBack(name.Value())) {
        outOfMemory_ = true;
        return true;
    }

    const usize dataSet = eventsWritten_.Size() + EventFirstDataSet;
    if (dataSet >= PlumeVmMaxDataSets) {
        Report(PlumeCompileMessageCode::ScriptTooLarge, id, Name(), eventType.View());
        return true;
    }

    const uint32 condition =
        InputValue(node, conditionPin_, PlumePinTypeRef{PlumeTypes::Bool, false});
    const usize firstValue = eventValues_.Size();
    bool failed = values_[condition].IsError();
    for (const PlumeScriptAttribute& variable : variables) {
        const uint32 value = InputValue(node, variable.name, PlumePinTypeRef{variable.type, false});
        failed = failed || values_[value].IsError();
        if (!eventValues_.TryPushBack(value)) {
            outOfMemory_ = true;
            return true;
        }
    }

    // 값 결함은 이미 알렸다(스크립트가 실패한다 — 효과를 남기지 않는다).
    if (failed) {
        return true;
    }

    PlumeDataSetLayout layout;
    if (!EventLayout(variables.View(), layout)) {
        return true;
    }

    const uint32 counts[] = {layout.FloatComponentCount(), layout.Int32ComponentCount(),
                             layout.HalfComponentCount()};
    PlumeVmDataSetLayout declared;
    for (usize kind = 0; kind < EventComponentKinds; ++kind) {
        if (counts[kind] > NumericLimits<uint16>::Max()) {
            Report(PlumeCompileMessageCode::ScriptTooLarge, id, Name(), eventType.View());
            return true;
        }

        declared.outputs[kind] = static_cast<uint16>(counts[kind]);
    }

    if (builder_.AddDataSet(declared) != dataSet) {
        // 이벤트 데이터셋만 차례로 더하므로 어긋나면 번역기 결함이다.
        Report(PlumeCompileMessageCode::InternalError, id, Name(), eventType.View());
        return true;
    }

    PlumeCompiledScriptEvent event(allocator_);
    event.name = name.Value();
    event.node = id;
    event.dataSet = static_cast<uint16>(dataSet);
    const FrontEventWrite write{static_cast<uint32>(eventsWritten_.Size()), condition,
                                static_cast<uint32>(firstValue),
                                static_cast<uint32>(variables.Size())};
    event.variables = Move(variables);
    if (!eventsWritten_.TryPushBack(Move(event)) || !eventWrites_.TryPushBack(write)) {
        outOfMemory_ = true;
    }

    return true;
}

void PlumeScriptTranslator::CommitEvents() noexcept {
    for (const FrontEventWrite& write : eventWrites_) {
        const PlumeCompiledScriptEvent& event = eventsWritten_[write.event];
        PlumeDataSetLayout layout;
        if (!EventLayout(event.variables.View(), layout)) {
            return;
        }

        // 조건이 참인 행만 남긴다(DataInstance.Alive로 막지 않는다 — 같은 프레임에 죽는 입자도
        // 이벤트를 낸다, UE).
        const PlumeIrValue condition = Components(write.condition)[0];
        builder_.AcquireIndex(event.dataSet, condition);
        for (uint32 index = 0; index < write.valueCount; ++index) {
            const uint32 value = eventValues_[write.firstValue + index];
            const PlumeDataSetVariable placement = layout.Variable(static_cast<int32>(index));
            const PlumeTypeLayout* typeLayout = PlumeTypeRegistry::Layout(placement.type);
            const Span<const PlumeIrValue> components = Components(value);
            usize component = 0;
            for (usize offset = 0; offset < typeLayout->floatOffsets.Size(); ++offset) {
                builder_.Output(event.dataSet, PlumeVmComponentKind::Float,
                                static_cast<uint16>(placement.floatStart + offset),
                                components[component++]);
            }

            for (usize offset = 0; offset < typeLayout->int32Offsets.Size(); ++offset) {
                builder_.Output(event.dataSet, PlumeVmComponentKind::Int32,
                                static_cast<uint16>(placement.int32Start + offset),
                                components[component++]);
            }

            for (usize offset = 0; offset < typeLayout->halfOffsets.Size(); ++offset) {
                builder_.Output(event.dataSet, PlumeVmComponentKind::Half,
                                static_cast<uint16>(placement.halfStart + offset),
                                components[component++]);
            }
        }
    }
}

bool PlumeScriptTranslator::LowerReadEvent(uint32 node) noexcept {
    // 핀을 모으지 못했으면(payload 핀 목록이 속성과 어긋남 — Pins가 InvalidNodeProperties를 알렸다)
    // 입력을 요구하지 못했으므로 맵도 읽지 않는다(읽으면 낮추지 않은 노드라 GraphCycle이 덧붙는다).
    // 처리기의 첫 ReadEvent 자리는 차지한다.
    if (Pins(node).IsEmpty()) {
        if (event_ && readEventNode_ == FrontNone) {
            readEventNode_ = node;
        }

        AddOutput(node, destPin_, ErrorValue());
        return true;
    }

    if (!RequireInputs(node)) {
        return false;
    }

    const Guid id = GraphNodeOf(node).id;
    const uint32 map =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    AddOutput(node, destPin_, map);
    String eventType(allocator_);
    Array<PlumeScriptAttribute> variables(allocator_);
    bool produced = false;
    bool disabledSource = false;
    // 처리기의 첫 ReadEvent는 속성이 틀려도 그 자리를 차지한다(두 번째 노드는 늘
    // DuplicateEventRead).
    const bool first = event_ && readEventNode_ == FrontNone;
    if (!ReadEventNode(node, nodegraph::PinDirection::Output, eventType, variables)) {
        readEventNode_ = first ? node : readEventNode_;
    } else {
        NameLease lease;
        if (!event_) {
            // 처리기 밖 읽기다(PUD155).
            Report(PlumeCompileMessageCode::InvalidEventUse, id, Name(), eventType.View());
        } else if (readEventNode_ != FrontNone) {
            // 처리기는 ReadEvent 노드 하나만 가진다(UE "Only one Event Read node per Event
            // handler" — 다른 이벤트를 읽는 노드도 막는다, PUD155).
            Report(PlumeCompileMessageCode::DuplicateEventRead, id, Name(), eventType.View());
        } else if (request_.eventSourceDisabled) {
            // 비활성 원천: 이름·layout 검사를 건너뛴다(시스템 합성이 EventSourceDisabled Warning을
            // 낸다 — 08.21.2절).
            readEventNode_ = node;
            disabledSource = true;
        } else if (eventType.View() != NameText(request_.eventName, lease)) {
            readEventNode_ = node;
            Report(PlumeCompileMessageCode::EventNotFound, id, Name(), eventType.View());
        } else {
            readEventNode_ = node;
            produced = true;
        }
    }

    // 비활성 원천의 처리기는 돌지 않는다(이벤트 수 0). payload는 0 상수이고 데이터셋은 없다.
    if (disabledSource) {
        for (const PlumeScriptAttribute& variable : variables) {
            AddOutput(node, variable.name,
                      ZeroValue(PlumePinTypeRef{variable.type, false}, id, variable.name));
        }

        return true;
    }

    PlumeDataSetLayout layout;
    produced = produced && EventLayout(variables.View(), layout);
    PlumeVmDataSetLayout declared;
    if (produced) {
        const uint32 counts[] = {layout.FloatComponentCount(), layout.Int32ComponentCount(),
                                 layout.HalfComponentCount()};
        for (usize kind = 0; produced && kind < EventComponentKinds; ++kind) {
            if (counts[kind] > NumericLimits<uint16>::Max()) {
                Report(PlumeCompileMessageCode::ScriptTooLarge, id, Name(), eventType.View());
                produced = false;
            } else {
                declared.inputs[kind] = static_cast<uint16>(counts[kind]);
            }
        }
    }

    // 읽지 못하면 payload 출력은 오류 값이다(뒤 노드가 같은 결함을 다시 알리지 않는다).
    if (!produced) {
        for (const nodegraph::PinDescriptor& pin : Pins(node)) {
            if (pin.direction == nodegraph::PinDirection::Output && pin.key != destPin_) {
                AddOutput(node, pin.key, ErrorValue());
            }
        }

        return true;
    }

    // 처리기는 다른 데이터셋을 선언하지 않으므로 이 번호가 1이다(실행하는 모든 행이 같은 이벤트
    // 행 — noadvance).
    const uint16 dataSet = builder_.AddDataSet(declared);
    if (dataSet != EventFirstDataSet) {
        Report(PlumeCompileMessageCode::InternalError, id, Name(), eventType.View());
        for (const nodegraph::PinDescriptor& pin : Pins(node)) {
            if (pin.direction == nodegraph::PinDirection::Output && pin.key != destPin_) {
                AddOutput(node, pin.key, ErrorValue());
            }
        }

        return true;
    }

    Array<PlumeIrType> types(allocator_);
    Array<PlumeIrValue> components(allocator_);
    for (usize index = 0; index < variables.Size(); ++index) {
        const PlumeScriptAttribute& variable = variables[index];
        const PlumeDataSetVariable placement = layout.Variable(static_cast<int32>(index));
        const PlumeTypeLayout* typeLayout = PlumeTypeRegistry::Layout(variable.type);
        types.Clear();
        components.Clear();
        if (!ComponentTypes(variable.type, types)) {
            AddOutput(node, variable.name, ErrorValue());
            continue;
        }

        bool ok = true;
        usize component = 0;
        for (usize offset = 0; offset < typeLayout->floatOffsets.Size(); ++offset, ++component) {
            ok = ok && components.TryPushBack(builder_.Input(
                           dataSet, PlumeVmComponentKind::Float,
                           static_cast<uint16>(placement.floatStart + offset), true));
        }

        for (usize offset = 0; offset < typeLayout->int32Offsets.Size(); ++offset, ++component) {
            const uint16 column = static_cast<uint16>(placement.int32Start + offset);
            ok =
                ok && components.TryPushBack(
                          types[component] == PlumeIrType::Bool
                              ? builder_.InputBool(dataSet, column, true)
                              : builder_.Input(dataSet, PlumeVmComponentKind::Int32, column, true));
        }

        for (usize offset = 0; offset < typeLayout->halfOffsets.Size(); ++offset, ++component) {
            ok = ok && components.TryPushBack(
                           builder_.Input(dataSet, PlumeVmComponentKind::Half,
                                          static_cast<uint16>(placement.halfStart + offset), true));
        }

        if (!ok) {
            outOfMemory_ = true;
            return true;
        }

        AddOutput(node, variable.name, MakeValue(variable.type, components.View()));
    }

    PlumeCompiledScriptEvent event(allocator_);
    auto name = request_.registry.Names().TryIntern(eventType.View());
    if (!name) {
        outOfMemory_ = true;
        return true;
    }

    event.name = name.Value();
    event.node = id;
    event.dataSet = dataSet;
    event.variables = Move(variables);
    if (!eventsRead_.TryPushBack(Move(event))) {
        outOfMemory_ = true;
    }

    return true;
}

} // namespace rocks::plume_compiler_detail
