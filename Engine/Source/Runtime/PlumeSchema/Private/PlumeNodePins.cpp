#include "PlumeNodePins.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Meta/GeneratedType.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallPinKey.h>
#include <PlumeSchema/PlumeConvertNodeProperties.generated.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeEventNodeProperties.generated.h>
#include <PlumeSchema/PlumeGraphPin.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputUsage.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>
#include <PlumeSchema/PlumeOutputTagNodeProperties.generated.h>
#include <PlumeSchema/PlumePinListProperties.generated.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeSchema/PlumeAssignmentNodeProperties.generated.h>

// 목록 핀 노드의 동적 핀 함수와 공용 도우미다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
// 6.11.3절).
namespace rocks::plume_schema_pins {

namespace {

ErrorCode PinReadError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory : ErrorCode::InvalidArgument;
}

// 매개변수 맵 핀을 더한다(표시 이름 = 키, 값 편집 없음 — 고정 맵 핀과 같다).
Result<void> AddMapPin(const nodegraph::DynamicPinsInput& input, nodegraph::PinList& out,
                       nodegraph::PinDirection direction, StringView name) noexcept {
    return AddPin(input, out, direction, name, PlumePinType(PlumeTypes::ParameterMap, false), name,
                  nodegraph::PinValuePolicy::Hidden);
}

bool UsesOutputList(int64 role) noexcept {
    return role == static_cast<int64>(PlumeScriptRole::Function) ||
           role == static_cast<int64>(PlumeScriptRole::DynamicInput);
}

// 단독 스크립트(함수·모듈·동적 입력 — UE IsStandaloneScript) 역할인지다.
bool IsStandaloneRole(int64 role) noexcept {
    return UsesOutputList(role) || role == static_cast<int64>(PlumeScriptRole::Module);
}

// 그래프의 출력 노드가 단독 스크립트 역할인지다. 출력 노드가 없으면 거짓이다.
Result<bool> GraphIsStandalone(const nodegraph::DynamicPinsInput& input) noexcept {
    auto outputType = input.names.TryFind(PlumeNodeTypeName(PlumeNodeKind::Output));
    if (!outputType) {
        // 출력 종류 이름이 pool에 없으면 출력 노드도 없다.
        return Result<bool>::Success(false);
    }

    SystemAllocator scratch;
    for (const nodegraph::GraphNode& node : input.graph.nodes) {
        if (node.type != outputType.Value()) {
            continue;
        }

        auto reader =
            nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(),
                                                GeneratedType<PlumeOutputNodeProperties>::Schema());
        if (!reader) {
            return Result<bool>::Failure(PinReadError(reader.Error()));
        }

        auto role = reader.Value().ReadInteger("role", static_cast<int64>(PlumeScriptRole::Module));
        if (!role) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<bool>::Success(IsStandaloneRole(role.Value()));
    }

    return Result<bool>::Success(false);
}

// 입력 노드가 UE "Default" 입력 핀을 갖는지다: 선택(required 아님)·노출·Parameter 사용이고, 객체·
// 포트 타입이 아니고, 단독 스크립트 그래프다.
Result<bool> InputHasDefaultPin(const nodegraph::DynamicPinsInput& input,
                                nodegraph::NodePropertyReader& reader,
                                nodegraph::PinTypeId type) noexcept {
    auto required = reader.ReadBool("required", true);
    auto exposed = reader.ReadBool("exposed", true);
    auto usage = reader.ReadInteger("usage", static_cast<int64>(PlumeInputUsage::Parameter));
    if (!required || !exposed || !usage) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(PlumePinTypeOf(type).type);
    const bool reference = layout == nullptr || layout->typeClass == PlumeTypeClass::Object ||
                           layout->typeClass == PlumeTypeClass::DataPort;
    if (required.Value() || !exposed.Value() || reference ||
        usage.Value() != static_cast<int64>(PlumeInputUsage::Parameter)) {
        return Result<bool>::Success(false);
    }

    return GraphIsStandalone(input);
}

} // namespace

Result<nodegraph::NodePropertyReader> OpenNodeProperties(const nodegraph::DynamicPinsInput& input,
                                                         Allocator& scratch,
                                                         const TypeSchema& schema) noexcept {
    auto reader =
        nodegraph::NodePropertyReader::Open(scratch, input.node.properties.bytes.View(), schema);
    if (!reader) {
        return Result<nodegraph::NodePropertyReader>::Failure(PinReadError(reader.Error()));
    }

    return reader;
}

Result<nodegraph::PinTypeId> ResolvePinType(StringView typeName, bool isStatic) noexcept {
    if (typeName.IsEmpty()) {
        return Result<nodegraph::PinTypeId>::Failure(ErrorCode::InvalidArgument);
    }

    // wildcard는 고정 핀(Graph.Reroute·Plume.AutoConvert)만 쓴다. 목록 핀은 구체 타입이다.
    auto type = PlumeTypeRegistry::Find(typeName);
    if (!type || type.Value() == PlumeTypes::Wildcard ||
        (isStatic && !PlumeCanBeStatic(type.Value()))) {
        return Result<nodegraph::PinTypeId>::Failure(ErrorCode::InvalidArgument);
    }

    const nodegraph::PinTypeId pin = PlumePinType(type.Value(), isStatic);
    if (pin == 0) {
        return Result<nodegraph::PinTypeId>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<nodegraph::PinTypeId>::Success(pin);
}

Result<void> AddPin(const nodegraph::DynamicPinsInput& input, nodegraph::PinList& out,
                    nodegraph::PinDirection direction, StringView keyText,
                    nodegraph::PinTypeId type, StringView displayName,
                    nodegraph::PinValuePolicy policy) noexcept {
    if (keyText.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto key = input.names.TryIntern(keyText);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    nodegraph::PinDescriptor pin = direction == nodegraph::PinDirection::Input
                                       ? nodegraph::InputPin(key.Value(), type, displayName)
                                       : nodegraph::OutputPin(key.Value(), type, displayName);
    // 매개변수 맵 핀은 어디서 오든 값 편집이 없다(6.11.3절).
    pin.valuePolicy = type == PlumePinType(PlumeTypes::ParameterMap, false)
                          ? nodegraph::PinValuePolicy::Hidden
                          : policy;
    return out.Add(pin);
}

Result<void> AddListPins(const nodegraph::DynamicPinsInput& input,
                         nodegraph::NodePropertyReader& reader, StringView field,
                         nodegraph::PinDirection direction, nodegraph::PinList& out) noexcept {
    auto pins = reader.OpenStructArray(field, GeneratedType<PlumeGraphPin>::Schema());
    if (!pins) {
        return Result<void>::Failure(PinReadError(pins.Error()));
    }

    for (usize index = 0; index < pins.Value().Count(); ++index) {
        auto element = pins.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(PinReadError(element.Error()));
        }

        auto name = element.Value().ReadText("name");
        auto typeName = element.Value().ReadText("type");
        auto isStatic = element.Value().ReadBool("isStatic", false);
        if (!name || !typeName || !isStatic) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto type = ResolvePinType(typeName.Value(), isStatic.Value());
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (auto added = AddPin(input, out, direction, name.Value(), type.Value(), name.Value());
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddCaseInputPins(const nodegraph::DynamicPinsInput& input,
                              nodegraph::NodePropertyReader& reader, StringView field,
                              Span<const StringView> cases, nodegraph::PinList& out) noexcept {
    auto pins = reader.OpenStructArray(field, GeneratedType<PlumeGraphPin>::Schema());
    if (!pins) {
        return Result<void>::Failure(PinReadError(pins.Error()));
    }

    SystemAllocator scratch;
    String key(scratch);
    for (const StringView caseName : cases) {
        for (usize index = 0; index < pins.Value().Count(); ++index) {
            auto element = pins.Value().Element(index);
            if (!element) {
                return Result<void>::Failure(PinReadError(element.Error()));
            }

            auto name = element.Value().ReadText("name");
            auto typeName = element.Value().ReadText("type");
            auto isStatic = element.Value().ReadBool("isStatic", false);
            if (!name || !typeName || !isStatic || name.Value().IsEmpty()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto type = ResolvePinType(typeName.Value(), isStatic.Value());
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            key.Clear();
            if (auto built = key.TryAppend(name.Value()); !built) {
                return built;
            }

            if (auto built = key.TryAppend(PlumeCasePinInfix); !built) {
                return built;
            }

            if (auto built = key.TryAppend(caseName); !built) {
                return built;
            }

            if (auto added = AddPin(input, out, nodegraph::PinDirection::Input, key.View(),
                                    type.Value(), StringView());
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AddCasePins(const nodegraph::DynamicPinsInput& input,
                         nodegraph::NodePropertyReader& reader, StringView field,
                         Span<const StringView> cases, nodegraph::PinList& out) noexcept {
    if (auto inputs = AddCaseInputPins(input, reader, field, cases, out); !inputs) {
        return inputs;
    }

    return AddListPins(input, reader, field, nodegraph::PinDirection::Output, out);
}

Result<void> InputNodePins(const nodegraph::DynamicPinsInput& input,
                           nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumeInputNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto name = reader.Value().ReadText("name");
    auto typeName = reader.Value().ReadText("type");
    auto isStatic = reader.Value().ReadBool("isStatic", false);
    if (!name || !typeName || !isStatic) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이름·타입을 아직 정하지 않은 노드는 핀이 없다.
    if (name.Value().IsEmpty() && typeName.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    auto type = ResolvePinType(typeName.Value(), isStatic.Value());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (name.Value().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 함수·모듈·동적 입력 그래프의 선택 매개변수는 기본값 입력 핀을 하나 더 가진다(UE
    // UNiagaraNodeInput::AllocateDefaultPins "Default" — 출력 핀 앞).
    auto withDefault = InputHasDefaultPin(input, reader.Value(), type.Value());
    if (!withDefault) {
        return Result<void>::Failure(withDefault.Error());
    }

    if (withDefault.Value()) {
        if (auto added = AddPin(input, out, nodegraph::PinDirection::Input, InputNodeDefaultPinName,
                                type.Value(), InputNodeDefaultPinName);
            !added) {
            return added;
        }
    }

    return AddPin(input, out, nodegraph::PinDirection::Output, InputNodeOutputPinName, type.Value(),
                  name.Value());
}

Result<void> OutputNodePins(const nodegraph::DynamicPinsInput& input,
                            nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumeOutputNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto role = reader.Value().ReadInteger("role", static_cast<int64>(PlumeScriptRole::Module));
    if (!role) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 단계 스크립트·모듈은 매개변수 맵 하나, 함수·동적 입력은 출력 목록이 입력 핀이다.
    if (!UsesOutputList(role.Value())) {
        return AddMapPin(input, out, nodegraph::PinDirection::Input, SourcePinName);
    }

    return AddListPins(input, reader.Value(), "outputs", nodegraph::PinDirection::Input, out);
}

Result<void> MapGetNodePins(const nodegraph::DynamicPinsInput& input,
                            nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumePinListProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (auto outputs =
            AddListPins(input, reader.Value(), "outputs", nodegraph::PinDirection::Output, out);
        !outputs) {
        return outputs;
    }

    // 출력마다 연결할 수 없는 읽기 전용 기본값 입력(UE CreateDefaultPin)이다.
    String key(scratch);
    const usize outputCount = out.Size();
    for (usize index = 0; index < outputCount; ++index) {
        const nodegraph::PinDescriptor pin = out.View()[index];
        if (pin.direction != nodegraph::PinDirection::Output) {
            continue;
        }

        key.Clear();
        if (auto built = key.TryAppend(pin.displayName); !built) {
            return built;
        }

        if (auto built = key.TryAppend(DefaultPinSuffix); !built) {
            return built;
        }

        if (auto added = AddPin(input, out, nodegraph::PinDirection::Input, key.View(), pin.type,
                                StringView(), nodegraph::PinValuePolicy::ReadOnly);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PinListInputPins(const nodegraph::DynamicPinsInput& input,
                              nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumePinListProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    return AddListPins(input, reader.Value(), "inputs", nodegraph::PinDirection::Input, out);
}

namespace {

// 호출·Convert 출력 핀을 더한다. 키는 `PlumeCallOutputPinKeyFor`(입력에 같은 이름이 있으면
// "<이름>#Out")이고 표시 이름은 목록 이름이다(6.11.3절 핀 세부, PUD100·PUD115). 입력 핀을 먼저
// 더한 `out`을 받는다.
Result<void> SharedOutputPinsAdd(const nodegraph::DynamicPinsInput& input,
                                 nodegraph::NodePropertyReader& reader,
                                 nodegraph::PinList& out) noexcept {
    auto pins = reader.OpenStructArray("outputs", GeneratedType<PlumeGraphPin>::Schema());
    if (!pins) {
        return Result<void>::Failure(PinReadError(pins.Error()));
    }

    for (usize index = 0; index < pins.Value().Count(); ++index) {
        auto element = pins.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(PinReadError(element.Error()));
        }

        auto name = element.Value().ReadText("name");
        auto typeName = element.Value().ReadText("type");
        auto isStatic = element.Value().ReadBool("isStatic", false);
        if (!name || !typeName || !isStatic || name.Value().IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto type = ResolvePinType(typeName.Value(), isStatic.Value());
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        auto interned = input.names.TryIntern(name.Value());
        if (!interned) {
            return Result<void>::Failure(interned.Error());
        }

        const nodegraph::PinDescriptor* same = out.Find(interned.Value());
        const bool shared = same != nullptr && same->direction == nodegraph::PinDirection::Input;
        auto key = PlumeCallOutputPinKeyFor(input.names, interned.Value(), shared);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        auto keyText = input.names.Acquire(key.Value());
        if (!keyText) {
            return Result<void>::Failure(keyText.Error());
        }

        if (auto added = AddPin(input, out, nodegraph::PinDirection::Output, keyText.Value().View(),
                                type.Value(), name.Value());
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CallNodePins(const nodegraph::DynamicPinsInput& input,
                          nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumeCallNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (auto inputs =
            AddListPins(input, reader.Value(), "inputs", nodegraph::PinDirection::Input, out);
        !inputs) {
        return inputs;
    }

    return SharedOutputPinsAdd(input, reader.Value(), out);
}

Result<void> AssignmentNodePins(const nodegraph::DynamicPinsInput& input,
                                nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumeAssignmentNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    return AddListPins(input, reader.Value(), "targets", nodegraph::PinDirection::Input, out);
}

Result<void> CustomCodeNodePins(const nodegraph::DynamicPinsInput& input,
                                nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumeCustomCodeNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (auto inputs =
            AddListPins(input, reader.Value(), "inputs", nodegraph::PinDirection::Input, out);
        !inputs) {
        return inputs;
    }

    return AddListPins(input, reader.Value(), "outputs", nodegraph::PinDirection::Output, out);
}

Result<void> ConvertNodePins(const nodegraph::DynamicPinsInput& input,
                             nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumeConvertNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (auto inputs =
            AddListPins(input, reader.Value(), "inputs", nodegraph::PinDirection::Input, out);
        !inputs) {
        return inputs;
    }

    // UE Convert는 입력과 출력이 같은 이름일 수 있다(`Vector3f` → `Vector3f` — PUD115).
    return SharedOutputPinsAdd(input, reader.Value(), out);
}

Result<void> OutputTagNodePins(const nodegraph::DynamicPinsInput& input,
                               nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumeOutputTagNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    return AddListPins(input, reader.Value(), "inputs", nodegraph::PinDirection::Input, out);
}

Result<void> ReadEventNodePins(const nodegraph::DynamicPinsInput& input,
                               nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumeEventNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    return AddListPins(input, reader.Value(), "variables", nodegraph::PinDirection::Output, out);
}

Result<void> WriteEventNodePins(const nodegraph::DynamicPinsInput& input,
                                nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumeEventNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    return AddListPins(input, reader.Value(), "variables", nodegraph::PinDirection::Input, out);
}

} // namespace rocks::plume_schema_pins
