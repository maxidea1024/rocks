#include <Core/Diagnostics/Log.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <Plume/PlumePortArgumentDefault.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeTypeEditorDefault.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallPinKey.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumePinNames.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeSchema/PlumePinValue.generated.h>
#include <PlumeSchema/PlumePortCalls.h>

// 포트 함수 호출 노드의 핀 만들기와 판 올림이다(Docs/Design/Plume/09-DataPorts/
// 09.7-Pu8aPortFoundation.ko.md 9.7.4절).
namespace rocks {

namespace plume_port_calls {

namespace {

// 판 올림이 key 겹침을 알리는 로그 범주다(Plume 모듈과 같은 이름).
constexpr LogCategory LogPlumePortCalls{"Plume"};

template <class S>
Result<Array<uint8>> SaveRecord(Allocator& allocator, ObjectRegistry& registry,
                                const S& value) noexcept {
    auto lease = registry.Types().AcquireValueType(GeneratedType<S>::Id(), TypeKind::Struct);
    if (!lease) {
        return Result<Array<uint8>>::Failure(lease.Error());
    }

    return SaveStructRecord(allocator, registry, registry.OwnerAccess(), lease.Value(), &value);
}

Result<void> AppendPin(NamePool& names, Array<PlumeGraphPin>& out, StringView name,
                       StringView type) noexcept {
    auto pinName = names.TryIntern(name);
    if (!pinName) {
        return Result<void>::Failure(pinName.Error());
    }

    auto pinType = names.TryIntern(type);
    if (!pinType) {
        return Result<void>::Failure(pinType.Error());
    }

    PlumeGraphPin pin;
    pin.name = pinName.Value();
    pin.type = pinType.Value();
    return out.TryPushBack(pin);
}

// 서술 인자 타입의 등록 번호다(등록 검사를 지난 서술이라 늘 찾는다 — 못 찾으면 InvalidArgument).
Result<PlumeTypeId> ArgumentType(const PlumePortArgument& argument) noexcept {
    auto type = PlumeTypeRegistry::Find(argument.type);
    if (!type) {
        return Result<PlumeTypeId>::Failure(ErrorCode::InvalidArgument);
    }

    return type;
}

// 서술 기본값 성분을 저장소 값 byte로 쓴다(float 성분 → half 성분 → int32 성분 차례 — 9.7.2절).
Result<void> AppendDefault(ObjectRegistry& registry, NamePool& names,
                           Array<nodegraph::PinValueEntry>& out, const PlumePortArgument& argument,
                           PlumeTypeId type) noexcept {
    // 성분 byte는 컴파일러와 같은 공용 함수가 쓴다(9.7.2절 성분 규칙 — 09.8.5절 검사 11).
    Allocator& allocator = out.GetAllocator();
    PlumePinValue value(allocator);
    if (auto made = PlumePortArgumentDefaultBytes(argument, type, value.value); !made) {
        return made;
    }

    auto pin = names.TryIntern(argument.name);
    if (!pin) {
        return Result<void>::Failure(pin.Error());
    }

    auto record = SaveRecord(allocator, registry, value);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    nodegraph::PinValueEntry entry(allocator);
    entry.pin = pin.Value();
    entry.value.bytes = Move(record.Value());
    return out.TryPushBack(Move(entry));
}

Result<void> MakePins(PlumeTypeId portType, StringView function, ObjectRegistry& registry,
                      PlumePortCallPins& out) noexcept {
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const PlumePortClassDesc* desc = PlumePortRegistry::Find(portType);
    if (desc == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PlumePortFunction* found = PlumePortRegistry::FindFunction(portType, function);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const bool exec =
        HasPlumePortFunctionFlag(found->flags, PlumePortFunctionFlags::RequiresExecPin);
    const StringView mapType = PlumeTypeRegistry::Name(PlumeTypes::ParameterMap);
    if (exec) {
        if (auto added = AppendPin(*names, out.inputs, PlumeSourcePinName, mapType); !added) {
            return added;
        }
    }

    if (auto added =
            AppendPin(*names, out.inputs, desc->memberPinName, PlumeTypeRegistry::Name(portType));
        !added) {
        return added;
    }

    for (const PlumePortArgument& argument : found->inputs) {
        auto type = ArgumentType(argument);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (auto added =
                AppendPin(*names, out.inputs, argument.name, PlumeTypeRegistry::Name(type.Value()));
            !added) {
            return added;
        }

        // 서술 기본값이 없어도 타입 편집기 기본값이 0이 아니면(color·quat·matrix) 저장 값을 쓴다
        // (편집기 핀 값 = 컴파일 값 — 09.19.9절 PUD340).
        if (argument.defaultFloats.IsEmpty() && argument.defaultInts.IsEmpty() &&
            PlumeTypeEditorDefaultIsZero(type.Value())) {
            continue;
        }

        if (auto added = AppendDefault(registry, *names, out.inputDefaults, argument, type.Value());
            !added) {
            return added;
        }
    }

    if (exec) {
        if (auto added = AppendPin(*names, out.outputs, PlumeDestPinName, mapType); !added) {
            return added;
        }
    }

    for (const PlumePortArgument& argument : found->outputs) {
        auto type = ArgumentType(argument);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (auto added = AppendPin(*names, out.outputs, argument.name,
                                   PlumeTypeRegistry::Name(type.Value()));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 판 올림을 기다리는 노드 하나다(결정 단계가 모은다).
struct PendingUpgrade {
    explicit PendingUpgrade(Allocator& allocator, Allocator& objectAllocator) noexcept
        : properties(objectAllocator), renames(allocator) {
    }

    usize graph = 0;
    usize node = 0;
    PlumeTypeId portType;
    const PlumePortFunction* function = nullptr;
    PlumeCallNodeProperties properties;
    Array<PlumePortPinRename> renames;
};

// 옛 핀 key 하나가 새 핀 목록의 어디로 가는가다.
struct PinKeyMove {
    Name from;
    Name to;
    bool live = false;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;
    uint32 lastType = 0;
};

Result<StringView> NameText(NamePool& names, Name name, NameLease& lease) noexcept {
    auto acquired = names.Acquire(name);
    if (!acquired) {
        return Result<StringView>::Failure(acquired.Error());
    }

    lease = Move(acquired.Value());
    return Result<StringView>::Success(lease.View());
}

// renames로 바뀐 이름을 intern해 돌려준다(바뀌지 않으면 name 그대로). 비교는 핀 key와 같은 Name
// 규칙이다.
Result<Name> RenamedName(NamePool& names, Span<const PlumePortPinRename> renames,
                         Name name) noexcept {
    for (const PlumePortPinRename& rename : renames) {
        auto from = names.TryFind(rename.from);
        if (!from) {
            if (from.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Result<Name>::Failure(from.Error());
        }

        if (from.Value() == name) {
            return names.TryIntern(rename.to);
        }
    }

    return Result<Name>::Success(name);
}

Result<uint32> PinTypeOf(NamePool& names, const PlumeGraphPin& pin) noexcept {
    NameLease lease;
    auto text = NameText(names, pin.type, lease);
    if (!text) {
        return Result<uint32>::Failure(text.Error());
    }

    auto type = PlumeTypeRegistry::Find(text.Value());
    return Result<uint32>::Success(type ? PlumePinType(type.Value(), pin.isStatic) : 0u);
}

// 옛 핀(oldPins)의 key가 새 핀(newPins)의 어느 key로 가는지 moves에 더한다. 출력이면 key는
// "#Out" 규칙(PlumeCallOutputPinKey)이다.
Result<void> MapPinKeys(NamePool& names, Span<const PlumePortPinRename> renames,
                        Span<const PlumeGraphPin> oldInputs, Span<const PlumeGraphPin> newInputs,
                        Span<const PlumeGraphPin> oldPins, Span<const PlumeGraphPin> newPins,
                        nodegraph::PinDirection direction, Array<PinKeyMove>& moves) noexcept {
    const bool output = direction == nodegraph::PinDirection::Output;
    for (const PlumeGraphPin& pin : oldPins) {
        PinKeyMove move;
        move.direction = direction;
        auto from = output ? PlumeCallOutputPinKey(names, oldInputs, pin.name)
                           : Result<Name>::Success(pin.name);
        if (!from) {
            return Result<void>::Failure(from.Error());
        }

        move.from = from.Value();
        auto lastType = PinTypeOf(names, pin);
        if (!lastType) {
            return Result<void>::Failure(lastType.Error());
        }

        move.lastType = lastType.Value();
        auto renamed = RenamedName(names, renames, pin.name);
        if (!renamed) {
            return Result<void>::Failure(renamed.Error());
        }

        for (const PlumeGraphPin& candidate : newPins) {
            if (candidate.name != renamed.Value()) {
                continue;
            }

            auto to = output ? PlumeCallOutputPinKey(names, newInputs, candidate.name)
                             : Result<Name>::Success(candidate.name);
            if (!to) {
                return Result<void>::Failure(to.Error());
            }

            move.to = to.Value();
            move.live = true;
            break;
        }

        if (auto pushed = moves.TryPushBack(move); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

const PinKeyMove* FindMove(Span<const PinKeyMove> moves, nodegraph::PinDirection direction,
                           Name key) noexcept {
    for (const PinKeyMove& move : moves) {
        if (move.direction == direction && move.from == key) {
            return &move;
        }
    }

    return nullptr;
}

bool HasEdge(const nodegraph::Graph& graph, Guid node, nodegraph::PinDirection direction,
             Name key) noexcept {
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (direction == nodegraph::PinDirection::Input && edge.toNode == node &&
            edge.toPin == key) {
            return true;
        }

        if (direction == nodegraph::PinDirection::Output && edge.fromNode == node &&
            edge.fromPin == key) {
            return true;
        }
    }

    return false;
}

bool HasDefault(const Array<nodegraph::PinValueEntry>& defaults, Name pin) noexcept {
    for (const nodegraph::PinValueEntry& entry : defaults) {
        if (entry.pin == pin) {
            return true;
        }
    }

    return false;
}

bool HasRetained(const Array<nodegraph::RetainedPin>& retained, Name key) noexcept {
    for (const nodegraph::RetainedPin& pin : retained) {
        if (pin.key == key) {
            return true;
        }
    }

    return false;
}

// 새 핀 목록의 key 하나다.
struct LiveKey {
    Name key;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;
};

// key인 새 핀이다(방향 무관 — NodeGraph GI8은 같은 key의 산 핀과 고아 핀을 막는다).
const LiveKey* FindLive(Span<const LiveKey> live, Name key) noexcept {
    for (const LiveKey& entry : live) {
        if (entry.key == key) {
            return &entry;
        }
    }

    return nullptr;
}

Result<void> CollectLiveKeys(NamePool& names, const PlumePortCallPins& pins,
                             Array<LiveKey>& out) noexcept {
    for (const PlumeGraphPin& pin : pins.inputs) {
        if (auto pushed = out.TryPushBack(LiveKey{pin.name, nodegraph::PinDirection::Input});
            !pushed) {
            return pushed;
        }
    }

    for (const PlumeGraphPin& pin : pins.outputs) {
        auto key = PlumeCallOutputPinKey(names, pins.inputs.View(), pin.name);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        if (auto pushed = out.TryPushBack(LiveKey{key.Value(), nodegraph::PinDirection::Output});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 갱신 결과 key가 겹친다(두 옛 핀이 한 새 key로 가거나, 남겨야 할 옛 핀·고아 핀이 다른 방향의 새
// 핀과 같은 key). 서술 갱신 함수의 잘못이라 노드를 고치지 않고 InvalidArgument다.
Result<void> KeyConflict(NamePool& names, const PlumePortFunction& function, Name key) noexcept {
    NameLease lease;
    auto text = NameText(names, key, lease);
    Log::Error(LogPlumePortCalls,
               "Plume port call upgrade of {Function} leaves two pins with the key {Pin}",
               function.name, text ? text.Value() : StringView());
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> PushValue(Array<nodegraph::PinValueEntry>& out, Name pin,
                       const nodegraph::PropertyRecord& value) noexcept {
    nodegraph::PinValueEntry entry(out.GetAllocator());
    entry.pin = pin;
    if (auto cloned = nodegraph::CloneBytes(value.bytes, entry.value.bytes); !cloned) {
        return cloned;
    }

    return out.TryPushBack(Move(entry));
}

Result<void> PushRetained(Array<nodegraph::RetainedPin>& out, const PinKeyMove& move,
                          const nodegraph::PropertyRecord* value) noexcept {
    nodegraph::RetainedPin pin(out.GetAllocator());
    pin.key = move.from;
    pin.direction = move.direction;
    pin.lastType = move.lastType;
    if (value != nullptr) {
        if (auto cloned = nodegraph::CloneBytes(value->bytes, pin.value.bytes); !cloned) {
            return cloned;
        }
    }

    return out.TryPushBack(Move(pin));
}

// 사본 문서의 노드 하나에 판 올림을 적용한다.
Result<void> ApplyUpgrade(ObjectRegistry& registry, NamePool& names, Allocator& scratch,
                          nodegraph::Graph& graph, PendingUpgrade& pending) noexcept {
    nodegraph::GraphNode& node = graph.nodes[pending.node];
    Allocator& allocator = graph.nodes.GetAllocator();
    PlumePortCallPins pins(scratch);
    if (auto made = MakePins(pending.portType, pending.function->name, registry, pins); !made) {
        return made;
    }

    Array<PinKeyMove> moves(scratch);
    const Span<const PlumePortPinRename> renames = pending.renames.View();
    if (auto mapped = MapPinKeys(names, renames, pending.properties.inputs.View(),
                                 pins.inputs.View(), pending.properties.inputs.View(),
                                 pins.inputs.View(), nodegraph::PinDirection::Input, moves);
        !mapped) {
        return mapped;
    }

    if (auto mapped = MapPinKeys(names, renames, pending.properties.inputs.View(),
                                 pins.inputs.View(), pending.properties.outputs.View(),
                                 pins.outputs.View(), nodegraph::PinDirection::Output, moves);
        !mapped) {
        return mapped;
    }

    Array<LiveKey> live(scratch);
    if (auto collected = CollectLiveKeys(names, pins, live); !collected) {
        return collected;
    }

    // 두 옛 핀이 한 새 key로 가면 간선·값이 겹친다.
    for (usize index = 0; index < moves.Size(); ++index) {
        for (usize other = 0; other < index; ++other) {
            if (moves[index].live && moves[other].live &&
                moves[index].direction == moves[other].direction &&
                moves[index].to == moves[other].to) {
                return KeyConflict(names, *pending.function, moves[index].to);
            }
        }
    }

    // 입력값: 이어지는 핀은 새 key로 옮기고, 사라진 핀의 값은 고아 핀으로 남긴다.
    Array<nodegraph::PinValueEntry> defaults(allocator);
    Array<nodegraph::RetainedPin> retained(allocator);
    for (const nodegraph::PinValueEntry& entry : node.inputDefaults) {
        const PinKeyMove* move = FindMove(moves.View(), nodegraph::PinDirection::Input, entry.pin);
        if (move != nullptr && move->live) {
            if (auto pushed = PushValue(defaults, move->to, entry.value); !pushed) {
                return pushed;
            }

            continue;
        }

        // 옛 핀 목록에 없던 값(문서에만 남은 값)이 새 입력 key와 같으면 그 입력값이다.
        const LiveKey* same = FindLive(live.View(), entry.pin);
        if (move == nullptr && same != nullptr &&
            same->direction == nodegraph::PinDirection::Input) {
            if (!HasDefault(defaults, entry.pin)) {
                if (auto pushed = PushValue(defaults, entry.pin, entry.value); !pushed) {
                    return pushed;
                }
            }

            continue;
        }

        if (same != nullptr) {
            return KeyConflict(names, *pending.function, entry.pin);
        }

        PinKeyMove orphan;
        orphan.from = entry.pin;
        orphan.direction = nodegraph::PinDirection::Input;
        orphan.lastType = move != nullptr ? move->lastType : 0u;
        if (auto pushed = PushRetained(retained, orphan, &entry.value); !pushed) {
            return pushed;
        }
    }

    // 원래 고아 핀: 새 핀 key와 같으면 되살린다(값은 입력값으로), 아니면 그대로 둔다.
    for (const nodegraph::RetainedPin& pin : node.retainedPins) {
        const LiveKey* same = FindLive(live.View(), pin.key);
        if (same != nullptr && same->direction != pin.direction) {
            return KeyConflict(names, *pending.function, pin.key);
        }

        if (same != nullptr) {
            if (pin.direction == nodegraph::PinDirection::Input && !pin.value.bytes.IsEmpty() &&
                !HasDefault(defaults, pin.key)) {
                if (auto pushed = PushValue(defaults, pin.key, pin.value); !pushed) {
                    return pushed;
                }
            }

            continue;
        }

        if (HasRetained(retained, pin.key)) {
            continue;
        }

        nodegraph::RetainedPin kept(allocator);
        if (auto cloned = nodegraph::CloneBytes(pin.value.bytes, kept.value.bytes); !cloned) {
            return cloned;
        }

        kept.key = pin.key;
        kept.direction = pin.direction;
        kept.lastType = pin.lastType;
        if (auto pushed = retained.TryPushBack(Move(kept)); !pushed) {
            return pushed;
        }
    }

    // 사라진 핀 가운데 간선이 남은 것은 고아 핀이 된다(간선은 그 key를 그대로 가리킨다).
    for (const PinKeyMove& move : moves) {
        if (move.live || HasRetained(retained, move.from) ||
            !HasEdge(graph, node.id, move.direction, move.from)) {
            continue;
        }

        if (FindLive(live.View(), move.from) != nullptr) {
            return KeyConflict(names, *pending.function, move.from);
        }

        if (auto pushed = PushRetained(retained, move, nullptr); !pushed) {
            return pushed;
        }
    }

    // 새 서술 기본값: 사용자 값이 없는 입력에만 넣는다.
    for (const nodegraph::PinValueEntry& entry : pins.inputDefaults) {
        if (HasDefault(defaults, entry.pin)) {
            continue;
        }

        if (auto pushed = PushValue(defaults, entry.pin, entry.value); !pushed) {
            return pushed;
        }
    }

    pending.properties.inputs = Move(pins.inputs);
    pending.properties.outputs = Move(pins.outputs);
    pending.properties.functionVersion = pending.function->version;
    auto record = SaveRecord(allocator, registry, pending.properties);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    // 여기부터 할당이 없다(사본 문서에 결과를 넣는다).
    node.properties.bytes = Move(record.Value());
    node.inputDefaults = Move(defaults);
    node.retainedPins = Move(retained);
    for (nodegraph::GraphEdge& edge : graph.edges) {
        if (edge.toNode == node.id) {
            const PinKeyMove* move =
                FindMove(moves.View(), nodegraph::PinDirection::Input, edge.toPin);
            if (move != nullptr && move->live) {
                edge.toPin = move->to;
            }
        }

        if (edge.fromNode == node.id) {
            const PinKeyMove* move =
                FindMove(moves.View(), nodegraph::PinDirection::Output, edge.fromPin);
            if (move != nullptr && move->live) {
                edge.fromPin = move->to;
            }
        }
    }

    return Result<void>::Success();
}

// 노드 속성 전체를 pending.properties로 읽는다(갱신 함수가 specifiers를 고친다).
Result<void> LoadNodeProperties(ObjectRegistry& registry, Allocator& scratch,
                                const nodegraph::GraphNode& node,
                                PendingUpgrade& pending) noexcept {
    auto lease = registry.Types().AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(),
                                                   TypeKind::Struct);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    return LoadStructRecord(scratch, registry, registry.OwnerAccess(), node.properties.bytes.View(),
                            lease.Value(), &pending.properties);
}

// 갱신 함수가 함수 이름을 바꿨으면(renamedTo — 9.13.4절) 새 서술 함수를 찾아 판을 다시 비교하고
// 노드 속성 function을 새 이름으로 고친다. 지금 이름과 같은 renamedTo는 바꾸지 않는다. 새 이름이
// 서술에 없거나 판을 올리지 않으면 서술 갱신 함수의 잘못이라 InvalidArgument다.
Result<const PlumePortFunction*> ApplyRename(NamePool& names, PlumeTypeId portType,
                                             StringView function, uint32 from,
                                             const PlumePortFunction* current, StringView renamedTo,
                                             PendingUpgrade& pending) noexcept {
    if (renamedTo.IsEmpty() || (current != nullptr && renamedTo == current->name)) {
        return Result<const PlumePortFunction*>::Success(current);
    }

    const PlumePortFunction* renamed = PlumePortRegistry::FindFunction(portType, renamedTo);
    if (renamed == nullptr) {
        Log::Error(LogPlumePortCalls,
                   "Plume port call upgrade of {Function} renames it to {Renamed}, which the port "
                   "does not have",
                   function, renamedTo);
        return Result<const PlumePortFunction*>::Failure(ErrorCode::InvalidArgument);
    }

    if (from >= renamed->version) {
        Log::Error(LogPlumePortCalls,
                   "Plume port call upgrade of {Function} renames it to {Renamed} without raising "
                   "its version {Version}",
                   function, renamedTo, from);
        return Result<const PlumePortFunction*>::Failure(ErrorCode::InvalidArgument);
    }

    auto interned = names.TryIntern(renamed->name);
    if (!interned) {
        return Result<const PlumePortFunction*>::Failure(interned.Error());
    }

    pending.properties.function = interned.Value();
    return Result<const PlumePortFunction*>::Success(renamed);
}

// 노드 하나의 판을 보고 결과를 정한다. 올려야 하면 pending을 채운다(upgrade 호출 포함). 포트
// 호출이 아니거나 포트·함수를 찾지 못하면(갱신 함수가 새 이름을 주지 않으면) entry.result를
// 건드리지 않고 거짓을 돌려준다.
Result<bool> DecideNode(ObjectRegistry& registry, NamePool& names, Allocator& scratch,
                        const nodegraph::GraphNode& node, PlumePortUpgradeEntry& entry,
                        PendingUpgrade& pending) noexcept {
    auto reader = nodegraph::NodePropertyReader::Open(
        scratch, node.properties.bytes.View(), GeneratedType<PlumeCallNodeProperties>::Schema());
    if (!reader) {
        return Result<bool>::Failure(reader.Error());
    }

    auto portTypeText = reader.Value().ReadText("portType");
    auto functionText = reader.Value().ReadText("function");
    auto version = reader.Value().ReadInteger("functionVersion", 0);
    if (!portTypeText) {
        return Result<bool>::Failure(portTypeText.Error());
    }

    if (!functionText) {
        return Result<bool>::Failure(functionText.Error());
    }

    if (!version) {
        return Result<bool>::Failure(version.Error());
    }

    if (portTypeText.Value().IsEmpty()) {
        return Result<bool>::Success(false);
    }

    auto portType = PlumeTypeRegistry::Find(portTypeText.Value());
    const PlumePortClassDesc* desc = portType ? PlumePortRegistry::Find(portType.Value()) : nullptr;
    if (desc == nullptr) {
        return Result<bool>::Success(false);
    }

    const PlumePortFunction* function =
        PlumePortRegistry::FindFunction(portType.Value(), functionText.Value());
    const uint32 from = static_cast<uint32>(version.Value());
    if (function != nullptr) {
        entry.node = node.id;
        entry.fromVersion = from;
        entry.toVersion = function->version;
        if (from == function->version) {
            entry.result = PlumePortUpgradeResult::AlreadyCurrent;
            return Result<bool>::Success(true);
        }

        if (from > function->version) {
            entry.result = PlumePortUpgradeResult::Newer;
            return Result<bool>::Success(true);
        }

        entry.result = PlumePortUpgradeResult::NoUpgrade;
    }

    if (desc->upgrade == nullptr) {
        return Result<bool>::Success(function != nullptr);
    }

    if (auto loaded = LoadNodeProperties(registry, scratch, node, pending); !loaded) {
        return Result<bool>::Failure(loaded.Error());
    }

    // 함수를 찾지 못한 노드는 노드 철자 그대로 갱신 함수에 넘긴다(옛 이름 — 9.13.4절).
    const StringView name = function != nullptr ? function->name : functionText.Value();
    PlumePortCallUpgrade edit(scratch, pending.properties.specifiers, names);
    auto upgraded = desc->upgrade(name, from, edit);
    if (!upgraded) {
        return Result<bool>::Failure(upgraded.Error());
    }

    if (!upgraded.Value() || (function == nullptr && edit.renamedTo.IsEmpty())) {
        return Result<bool>::Success(function != nullptr);
    }

    auto target =
        ApplyRename(names, portType.Value(), name, from, function, edit.renamedTo, pending);
    if (!target) {
        return Result<bool>::Failure(target.Error());
    }

    entry.node = node.id;
    entry.fromVersion = from;
    entry.toVersion = target.Value()->version;
    entry.result = PlumePortUpgradeResult::Upgraded;
    pending.portType = portType.Value();
    pending.function = target.Value();
    pending.renames = Move(edit.renames);
    return Result<bool>::Success(true);
}

// source의 호출 노드를 판단해 out에 결과를 쓰고, 올릴 노드가 있으면 work(빈 문서)에 source 사본을
// 만들어 올린 뒤 참이다. 없으면 거짓이고 work는 그대로다.
Result<bool> Upgrade(const nodegraph::GraphDocument& source, ObjectRegistry& registry,
                     Allocator& scratch, Array<PlumePortUpgradeEntry>& out,
                     nodegraph::GraphDocument& work) noexcept {
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<bool>::Failure(ErrorCode::Unsupported);
    }

    auto callType = names->TryFind(PlumeNodeTypeName(PlumeNodeKind::Call));
    if (!callType) {
        // 호출 노드 이름을 intern한 적이 없으면 문서에 호출 노드가 없다.
        return callType.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                       : Result<bool>::Failure(callType.Error());
    }

    Array<PendingUpgrade> pending(scratch);
    for (usize graphIndex = 0; graphIndex < source.graphs.Size(); ++graphIndex) {
        const nodegraph::Graph& graph = source.graphs[graphIndex];
        for (usize nodeIndex = 0; nodeIndex < graph.nodes.Size(); ++nodeIndex) {
            const nodegraph::GraphNode& node = graph.nodes[nodeIndex];
            if (node.type != callType.Value()) {
                continue;
            }

            PlumePortUpgradeEntry entry;
            entry.graph = graph.id;
            PendingUpgrade candidate(scratch, registry.ObjectAllocator());
            candidate.graph = graphIndex;
            candidate.node = nodeIndex;
            auto decided = DecideNode(registry, *names, scratch, node, entry, candidate);
            if (!decided) {
                return Result<bool>::Failure(decided.Error());
            }

            if (!decided.Value()) {
                continue;
            }

            if (auto pushed = out.TryPushBack(entry); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            if (entry.result == PlumePortUpgradeResult::Upgraded) {
                if (auto pushed = pending.TryPushBack(Move(candidate)); !pushed) {
                    return Result<bool>::Failure(pushed.Error());
                }
            }
        }
    }

    if (pending.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    if (auto cloned = nodegraph::CloneGraphDocument(source, work); !cloned) {
        return Result<bool>::Failure(cloned.Error());
    }

    for (PendingUpgrade& upgrade : pending) {
        if (auto applied =
                ApplyUpgrade(registry, *names, scratch, work.graphs[upgrade.graph], upgrade);
            !applied) {
            return Result<bool>::Failure(applied.Error());
        }
    }

    if (auto canonical = nodegraph::CanonicalizeGraphDocument(work, nullptr, *names, scratch);
        !canonical) {
        return Result<bool>::Failure(canonical.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace

} // namespace plume_port_calls

Result<void> PlumeMakePortCallPins(PlumeTypeId portType, StringView function,
                                   ObjectRegistry& registry, PlumePortCallPins& out) noexcept {
    out.inputs.Clear();
    out.outputs.Clear();
    out.inputDefaults.Clear();
    auto made = plume_port_calls::MakePins(portType, function, registry, out);
    if (!made) {
        out.inputs.Clear();
        out.outputs.Clear();
        out.inputDefaults.Clear();
    }

    return made;
}

Result<void> PlumeUpgradePortCalls(nodegraph::GraphDocument& document, ObjectRegistry& registry,
                                   Allocator& scratch, Array<PlumePortUpgradeEntry>& out) noexcept {
    out.Clear();
    nodegraph::GraphDocument work(document.graphs.GetAllocator());
    auto upgraded = plume_port_calls::Upgrade(document, registry, scratch, out, work);
    if (!upgraded) {
        out.Clear();
        return Result<void>::Failure(upgraded.Error());
    }

    if (upgraded.Value()) {
        document = Move(work);
    }

    return Result<void>::Success();
}

Result<bool> PlumeUpgradePortCallsCopy(const nodegraph::GraphDocument& source,
                                       ObjectRegistry& registry, Allocator& scratch,
                                       nodegraph::GraphDocument& out,
                                       Array<PlumePortUpgradeEntry>& entries) noexcept {
    entries.Clear();
    nodegraph::GraphDocument work(out.graphs.GetAllocator());
    auto upgraded = plume_port_calls::Upgrade(source, registry, scratch, entries, work);
    if (!upgraded) {
        entries.Clear();
        return upgraded;
    }

    if (upgraded.Value()) {
        out = Move(work);
    }

    return upgraded;
}

} // namespace rocks
