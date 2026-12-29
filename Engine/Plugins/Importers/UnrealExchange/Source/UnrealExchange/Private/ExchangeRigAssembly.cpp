#include "ExchangeRigAssembly.h"

#include <ControlRig/RigArray.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigNodeTraits.h"
#include "ExchangeRigSharedValues.h"

namespace rocks::exchange_detail {

namespace exchange_rig_assembly {

// 연결을 따라가는 깊이와 한 번의 시도에서 따라가는 횟수의 한도다. UE의 연결에는 고리가 없고, 핀마다
// 한 번만 읽으므로 깨진 문서만 넘는다.
constexpr uint32 MaxDepth = 256;
constexpr uint32 MaxFollows = 1048576;

constexpr StringView EnterPin = "Execute";
constexpr StringView NextPin = "Then";
constexpr StringView NoSuchPart = "a connection reads a part that the value does not have";
constexpr StringView TooDeep = "its connections form a cycle or are too deep";
constexpr StringView NoSuchOutput = "it reads an output that the Rocks nodes do not have";

// 노드가 되지 않고 식으로 풀리는 노드다.
struct Alias {
    StringView type;
    StringView output;
    // output과 같으면 입출력 핀 하나다. 값을 복사하지 않는다.
    StringView input;
    bool isCast = false;
};

constexpr Alias Aliases[] = {
    {"RigVMDispatch_Constant", "Value", "Value"},
    {"RigVMDispatch_ArrayClone", "Clone", "Array"},
    {"RigVMDispatch_MakeStruct", "Struct", "Elements"},
    {"RigVMDispatch_BreakStruct", "Elements", "Struct"},
    {"RigVMDispatch_CastEnumToInt", "Result", "Value", true},
    {"RigVMDispatch_CastIntToEnum", "Result", "Value", true},
    {"RigVMFunction_AnimEasingType", "Type", "Type"},
    {"RigVMFunction_AnimRichCurve", "Curve", "Curve"},
    {"RigVMFunction_MathQuaternionRotationOrder", "RotationOrder", "RotationOrder"},
};

// inner가 outer의 안쪽 자리인지다. 같은 자리면 거짓이다.
bool IsInside(StringView inner, StringView outer) noexcept {
    return outer.IsEmpty() ? !inner.IsEmpty()
                           : (inner.ByteCount() > outer.ByteCount() && inner.StartsWith(outer) &&
                              inner.SliceBytes(outer.ByteCount(), 1) == ".");
}

StringView RestOf(StringView inner, StringView outer) noexcept {
    const usize first = outer.IsEmpty() ? 0 : outer.ByteCount() + 1;
    return inner.SliceBytes(first, inner.ByteCount() - first);
}

// 배열의 번호다. 번호가 아니면 ExchangeRigNone이다.
uint32 ReadIndex(StringView text) noexcept {
    constexpr uint32 Limit = 10000000;
    uint32 value = 0;
    for (const char digit : text) {
        if (digit < '0' || digit > '9' || value > Limit) {
            return ExchangeRigNone;
        }

        value = value * 10 + static_cast<uint32>(digit - '0');
    }

    return text.IsEmpty() ? ExchangeRigNone : value;
}

} // namespace exchange_rig_assembly

// --- 규칙이 쓰는 것 ---

Result<void> ExchangeRigAssembly::Prepare() noexcept {
    for (uint32 node = 0; node < source_.Nodes().Size(); ++node) {
        auto added = entries_.TryPushBack(ExchangeRigPort{});
        for (uint32 pin = 0; pin < source_.Nodes()[node].pinCount && added; ++pin) {
            added = pinNodes_.TryPushBack(node);
            added = added ? readerCounts_.TryPushBack(0) : Move(added);
            added = added ? inputs_.TryPushBack(ExchangeRigNone) : Move(added);
            added = added ? outputs_.TryPushBack(ExchangeRigNone) : Move(added);
            added = added ? sharesInput_.TryPushBack(false) : Move(added);
        }

        if (!added) {
            return added;
        }
    }

    for (const ExchangeRigSourceGraph& graph : source_.Graphs()) {
        for (uint32 link = graph.firstLink; link < graph.firstLink + graph.linkCount; ++link) {
            const ExchangeRigPinPlace& from = source_.Link(link).from;
            ++readerCounts_[from.pin];
            if (auto added = isFollowing_.TryPushBack(false); !added) {
                return added;
            }

            if (!source_.Pins()[from.pin].isExecute) {
                continue;
            }

            const auto inserted = executeLinks_.Insert(
                ExitKey(from.pin, exchange_rig_assembly::ReadIndex(from.path)), link);
            if (!inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }
    }

    return Result<void>::Success();
}

void ExchangeRigAssembly::Begin(uint32 node) noexcept {
    node_ = node;
    reader_ = node;
    SetOwner(node);
}

void ExchangeRigAssembly::SetOwner(uint32 node) noexcept {
    const ExchangeRigSourceNode& source = source_.Nodes()[node];
    draft_.SetOwner({node, source_.Graphs()[source.graph].path, source.name,
                     source.position + offsets_[source.graph]});
}

uint32 ExchangeRigAssembly::FindPin(StringView name) const noexcept {
    const ExchangeRigSourcePin* const pin = source_.FindPin(Node(), name);
    return pin != nullptr ? static_cast<uint32>(pin - source_.Pins().Data()) : ExchangeRigNone;
}

uint32 ExchangeRigAssembly::FindExecutePin(bool isOutput) const noexcept {
    const ExchangeRigPinDirection wanted =
        isOutput ? ExchangeRigPinDirection::Output : ExchangeRigPinDirection::Input;
    const ExchangeRigSourceNode& node = Node();
    for (uint32 pin = node.firstPin; pin < node.firstPin + node.pinCount; ++pin) {
        const ExchangeRigSourcePin& source = source_.Pins()[pin];
        if (source.isExecute &&
            (source.direction == wanted || source.direction == ExchangeRigPinDirection::IO) &&
            !(isOutput && source.name == ExchangeRigCompletedPin)) {
            return pin;
        }
    }

    return ExchangeRigNone;
}

bool ExchangeRigAssembly::IsExpression() const noexcept {
    const StringView type = ExchangeRigTypeName(Node());
    for (const exchange_rig_assembly::Alias& alias : exchange_rig_assembly::Aliases) {
        if (alias.type == type) {
            return true;
        }
    }

    return false;
}

Result<void> ExchangeRigAssembly::LinkedExits(uint32 pin, Array<uint32>& out) const noexcept {
    for (const ExchangeRigSourceLink& link : source_.LinksOf(source_.Graphs()[Node().graph])) {
        const uint32 item = exchange_rig_assembly::ReadIndex(link.from.path);
        if (link.from.pin == pin && item != ExchangeRigNone) {
            if (auto added = out.TryPushBack(item); !added) {
                return added;
            }
        }
    }

    algo::Sort(out.View(), [](uint32 left, uint32 right) noexcept { return left < right; });
    return Result<void>::Success();
}

Result<bool> ExchangeRigAssembly::CellsOf(StringView pin,
                                          Array<ExchangeRigTypeRef>& cells) noexcept {
    ExchangeRigTypeRef type;
    const uint32 found = FindPin(pin);
    auto isKnown = Result<bool>::Success(false);
    if (found != ExchangeRigNone && ExchangeRigTypeRef::Read(source_.Pins()[found].json, type)) {
        isKnown = types_.CellTypes(type, cells);
    }

    if (isKnown && !isKnown.Value()) {
        if (auto failed = Fail(ExchangeRigNodeProblem::Type,
                               "Rocks rigs have no value of the type of its pins");
            !failed) {
            return Result<bool>::Failure(failed.Error());
        }
    }

    return isKnown;
}

Result<void> ExchangeRigAssembly::Enter(uint32 made) noexcept {
    const auto port = draft_.Port(made, exchange_rig_assembly::EnterPin);
    if (!port) {
        return Result<void>::Failure(port.Error());
    }

    entries_[node_] = port.Value();
    return Result<void>::Success();
}

Result<void> ExchangeRigAssembly::Exit(uint32 pin, uint32 item, uint32 made,
                                       StringView port) noexcept {
    const auto exit = draft_.Port(made, port);
    if (!exit) {
        return Result<void>::Failure(exit.Error());
    }

    if (pin == ExchangeRigNone) {
        return Result<void>::Success();
    }

    const auto inserted = exits_.Insert(ExitKey(pin, item), exit.Value());
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

Result<void> ExchangeRigAssembly::Chain(Span<const uint32> made) noexcept {
    using namespace exchange_rig_assembly;

    auto done = Enter(made[0]);
    for (usize index = 1; index < made.Size() && done; ++index) {
        done = draft_.Connect(made[index - 1], NextPin, made[index], EnterPin);
    }

    return done ? Exit(FindExecutePin(true), ExchangeRigNone, made[made.Size() - 1], NextPin)
                : Move(done);
}

Result<void> ExchangeRigAssembly::ExtendChain(Span<const uint32> made) noexcept {
    using namespace exchange_rig_assembly;

    if (entries_[node_].node == ExchangeRigNone) {
        return Chain(made);
    }

    ExchangeRigPort* const exit = exits_.Find(ExitKey(FindExecutePin(true), ExchangeRigNone));
    const auto entry = draft_.Port(made[0], EnterPin);
    const auto last = entry ? draft_.Port(made[made.Size() - 1], NextPin)
                            : Result<ExchangeRigPort>::Failure(entry.Error());
    if (!last || exit == nullptr) {
        // 나가는 줄이 없으면 이을 자리도 없다.
        return last ? Result<void>::Success() : Result<void>::Failure(last.Error());
    }

    auto done = draft_.Connect(*exit, entry.Value());
    for (usize index = 1; index < made.Size() && done; ++index) {
        done = draft_.Connect(made[index - 1], NextPin, made[index], EnterPin);
    }

    *exit = last.Value();
    return done;
}

Result<void> ExchangeRigAssembly::Input(StringView pin, uint32 made, StringView port, uint32 cell,
                                        uint32 item) noexcept {
    const uint32 found = FindPin(pin);
    if (found == ExchangeRigNone) {
        return Fail(ExchangeRigNodeProblem::NoMatch, "it does not have the pins of its type");
    }

    const auto target = draft_.Port(made, port);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    Placement placement;
    placement.node = node_;
    placement.pin = found;
    placement.item = item;
    placement.cell = cell;
    placement.target = target.Value();
    return placements_.TryPushBack(placement);
}

Result<void> ExchangeRigAssembly::Output(StringView pin, Span<const uint32> cells) noexcept {
    const uint32 found = FindPin(pin);
    ExchangeRigTypeRef type;
    if (found == ExchangeRigNone || !ExchangeRigTypeRef::Read(source_.Pins()[found].json, type)) {
        return Result<void>::Success();
    }

    const auto value = expressions_.Compose(type, cells);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    outputs_[found] = value.Value();
    return Result<void>::Success();
}

Result<void> ExchangeRigAssembly::WriteBack(StringView pin, Span<const uint32> cells) noexcept {
    if (auto kept = Output(pin, cells); !kept) {
        return kept;
    }

    const uint32 found = FindPin(pin);
    return found == ExchangeRigNone || outputs_[found] == ExchangeRigNone
               ? Fail(ExchangeRigNodeProblem::NoMatch, "it does not have the pins of its type")
               : computed_.TryPushBack(Computed{node_, found, outputs_[found]});
}

// --- 읽기 ---

bool ExchangeRigAssembly::Walk(uint32 pin, StringView path, ExchangeRigTypeRef& type,
                               JsonValue& json) const noexcept {
    const ExchangeRigSourcePin& source = source_.Pins()[pin];
    json = Member(source.json, "value");
    if (!ExchangeRigTypeRef::Read(source.json, type)) {
        return false;
    }

    StringView rest = path;
    while (!rest.IsEmpty()) {
        StringView step = rest;
        StringView after;
        if (!rest.Split(".", step, after)) {
            step = rest;
            after = StringView();
        }

        rest = after;
        if (type.isArray) {
            const uint32 item = exchange_rig_assembly::ReadIndex(step);
            json = json.IsArray() && item < json.Size() ? json.At(item) : JsonValue();
            type = type.As(false);
            if (item == ExchangeRigNone) {
                return false;
            }

            continue;
        }

        ExchangeRigField field;
        usize index = 0;
        while (types_.FieldAt(type, index, field) && field.name != step) {
            ++index;
        }

        if (!types_.FieldAt(type, index, field)) {
            return false;
        }

        json = json.IsObject() ? DumpedMember(json, field.name) : JsonValue();
        type = field.type;
    }

    return true;
}

bool ExchangeRigAssembly::IsPassThrough(uint32 node) const noexcept {
    const ExchangeRigSourceNode& source = source_.Nodes()[node];
    if (source.kind == ExchangeRigNodeKind::Reroute) {
        return true;
    }

    const StringView type = ExchangeRigTypeName(source);
    for (const exchange_rig_assembly::Alias& alias : exchange_rig_assembly::Aliases) {
        if (alias.type == type) {
            return alias.input == alias.output;
        }
    }

    return false;
}

Result<uint32> ExchangeRigAssembly::ReadInput(uint32 pin, StringView path, uint32 depth) noexcept {
    if (IsPassThrough(pinNodes_[pin])) {
        return ReadPlace(pin, path, depth);
    }

    if (inputs_[pin] == ExchangeRigNone) {
        auto whole = ReadPlace(pin, StringView(), depth);
        if (!whole) {
            return whole;
        }

        inputs_[pin] = whole.Value();
    }

    return expressions_.Descend(inputs_[pin], path);
}

Result<uint32> ExchangeRigAssembly::ReadPlace(uint32 pin, StringView path, uint32 depth) noexcept {
    using namespace exchange_rig_assembly;

    ExchangeRigTypeRef type;
    JsonValue json;
    if (!Walk(pin, path, type, json)) {
        return expressions_.Lost(type, NoSuchPart);
    }

    if (depth > MaxDepth || followCount_ >= MaxFollows) {
        return expressions_.Lost(type, TooDeep);
    }

    // 자리나 그것을 담은 자리에 이은 연결을 바깥쪽부터 찾는다.
    for (usize end = 0;; ++end) {
        if (end == 0 || end == path.ByteCount() || path.SliceBytes(end, 1) == ".") {
            const StringView outer = path.SliceBytes(0, end);
            const Span<const uint32> links = source_.LinksFrom(pin, outer);
            if (!links.IsEmpty() && source_.Link(links[0]).to.path == outer) {
                return Follow(links[0],
                              end == path.ByteCount() ? StringView() : RestOf(path, outer), type,
                              depth);
            }
        }

        if (end == path.ByteCount()) {
            break;
        }
    }

    StringBuilder<96> prefix(allocator_);
    if (auto written =
            path.IsEmpty() ? Result<void>::Success() : prefix.TryAppendFormat("{}.", path);
        !written) {
        return Result<uint32>::Failure(written.Error());
    }

    const Span<const uint32> inner = source_.LinksFrom(pin, prefix.View());
    if (inner.IsEmpty() || !IsInside(source_.Link(inner[0]).to.path, path)) {
        return expressions_.Constant(json, type);
    }

    // 덤프가 값을 적지 못한 배열도 이어진 원소는 있다.
    usize itemCount = json.IsArray() ? json.Size() : 0;
    for (const uint32 link : inner) {
        const StringView place = source_.Link(link).to.path;
        if (!type.isArray || !IsInside(place, path)) {
            break;
        }

        StringView step = RestOf(place, path);
        StringView after;
        (void)step.Split(".", step, after);
        const uint32 item = ReadIndex(step);
        if (item >= RigArray::MaxCount) {
            return expressions_.Lost(type, NoSuchPart);
        }

        itemCount = item >= itemCount ? item + 1 : itemCount;
    }

    return ReadParts(pin, path, type, itemCount, depth);
}

Result<uint32> ExchangeRigAssembly::Follow(uint32 link, StringView path,
                                           const ExchangeRigTypeRef& type, uint32 depth) noexcept {
    if (isFollowing_[link]) {
        return expressions_.Lost(type, exchange_rig_assembly::TooDeep);
    }

    isFollowing_[link] = true;
    ++followCount_;
    auto value = ReadOutput(source_.Link(link).from, depth + 1);
    isFollowing_[link] = false;
    return value ? expressions_.Descend(value.Value(), path) : Move(value);
}

Result<uint32> ExchangeRigAssembly::ReadParts(uint32 pin, StringView path,
                                              const ExchangeRigTypeRef& type, usize itemCount,
                                              uint32 depth) noexcept {
    Array<uint32> parts(allocator_);
    StringBuilder<96> place(allocator_);
    ExchangeRigField field;
    for (usize index = 0; type.isArray ? index < itemCount : types_.FieldAt(type, index, field);
         ++index) {
        place.Clear();
        auto written =
            path.IsEmpty() ? Result<void>::Success() : place.TryAppendFormat("{}.", path);
        if (written) {
            written =
                type.isArray ? place.TryAppendFormat("{}", index) : place.TryAppend(field.name);
        }

        if (!written) {
            return Result<uint32>::Failure(written.Error());
        }

        auto part = ReadPlace(pin, place.View(), depth + 1);
        if (!part) {
            return part;
        }

        if (auto kept = parts.TryPushBack(part.Value()); !kept) {
            return Result<uint32>::Failure(kept.Error());
        }
    }

    return type.isArray ? expressions_.List(type, parts.View())
                        : expressions_.Fields(type, parts.View());
}

uint32 ExchangeRigAssembly::FindAlias(uint32 pin, uint32 node, bool& isCast) const noexcept {
    const ExchangeRigSourceNode& source = source_.Nodes()[node];
    isCast = false;
    if (source.kind == ExchangeRigNodeKind::Reroute) {
        return pin;
    }

    const StringView name = source_.Pins()[pin].name;
    const auto find = [&](StringView input) noexcept -> uint32 {
        const ExchangeRigSourcePin* const found = source_.FindPin(source, input);
        return found != nullptr ? static_cast<uint32>(found - source_.Pins().Data())
                                : ExchangeRigNone;
    };
    if (source.kind == ExchangeRigNodeKind::Enum) {
        return name == "EnumIndex" ? find("EnumValue") : ExchangeRigNone;
    }

    const StringView type = ExchangeRigTypeName(source);
    for (const exchange_rig_assembly::Alias& alias : exchange_rig_assembly::Aliases) {
        if (alias.type == type && alias.output == name) {
            isCast = alias.isCast;
            return find(alias.input);
        }
    }

    return ExchangeRigNone;
}

Result<uint32> ExchangeRigAssembly::ReadCopy(uint32 pin, uint32 node, uint32 input, bool isCast,
                                             uint32 depth) noexcept {
    const ExchangeRigOwner owner = draft_.Owner();
    const uint32 reader = reader_;
    reader_ = node;
    SetOwner(node);

    ExchangeRigTypeRef type;
    const bool isKnown = ExchangeRigTypeRef::Read(source_.Pins()[pin].json, type);
    auto value = ReadInput(input, StringView(), depth);
    value = value && isCast && isKnown ? expressions_.Retyped(value.Value(), type) : Move(value);
    value = value ? expressions_.Settle(value.Value()) : Move(value);
    reader_ = reader;
    draft_.SetOwner(owner);
    if (value) {
        outputs_[pin] = value.Value();
    }

    return value;
}

Result<uint32> ExchangeRigAssembly::ReadOutput(const ExchangeRigPinPlace& place,
                                               uint32 depth) noexcept {
    if (sharesInput_[place.pin]) {
        return ReadInput(place.pin, place.path, depth);
    }

    if (IsLoopResult(place)) {
        const auto isInside = order_.IsUsedInLoop(reader_, place.node);
        if (!isInside) {
            return Result<uint32>::Failure(isInside.Error());
        }

        if (!isInside.Value()) {
            auto value = ReadLoopResult(place.pin, place.node);
            return value ? expressions_.Descend(value.Value(), place.path) : Move(value);
        }
    }

    if (outputs_[place.pin] != ExchangeRigNone) {
        return expressions_.Descend(outputs_[place.pin], place.path);
    }

    if (givenPins_.Contains(place.pin)) {
        auto value = ReadGiven(place.pin);
        return value ? expressions_.Descend(value.Value(), place.path) : Move(value);
    }

    bool isCast = false;
    const uint32 alias = FindAlias(place.pin, place.node, isCast);
    if (alias != ExchangeRigNone && IsPassThrough(place.node)) {
        return ReadInput(alias, place.path, depth);
    }

    if (alias != ExchangeRigNone) {
        auto value = ReadCopy(place.pin, place.node, alias, isCast, depth);
        return value ? expressions_.Descend(value.Value(), place.path) : Move(value);
    }

    // 옮기지 못한 노드의 입출력 핀은 들어온 값을 그대로 낸다.
    if (source_.Pins()[place.pin].direction == ExchangeRigPinDirection::IO) {
        return ReadInput(place.pin, place.path, depth);
    }

    ExchangeRigTypeRef type;
    JsonValue json;
    (void)Walk(place.pin, place.path, type, json);
    return expressions_.Lost(
        type, failures_.Contains(place.node) ? StringView() : exchange_rig_assembly::NoSuchOutput);
}

// --- 숨은 변수 ---

Result<bool> ExchangeRigAssembly::ReadsVariable(uint32 pin, Name name) const noexcept {
    Array<uint32> pins(allocator_);
    HashSet<uint32> seen(allocator_);
    const auto visit = [&](const ExchangeRigPinPlace& from) noexcept -> Result<bool> {
        const ExchangeRigSourceNode& node = source_.Nodes()[from.node];
        if (node.kind == ExchangeRigNodeKind::Variable) {
            StringView text;
            (void)ReadString(Member(node.json, "variable"), text);
            const auto read = draft_.Catalog().Names().TryIntern(text);
            return read || read.Error() == ErrorCode::InvalidArgument
                       ? Result<bool>::Success(read && read.Value() == name)
                       : Result<bool>::Failure(read.Error());
        }

        // 실행 노드는 이미 돌았다. 입출력 핀만 이어진 변수를 지금 읽는다.
        const bool isExecuted = order_.Where(from.node) == from.node;
        const uint32 first = isExecuted ? from.pin : node.firstPin;
        const uint32 end = isExecuted ? from.pin + 1 : node.firstPin + node.pinCount;
        for (uint32 input = first; input < end; ++input) {
            const auto added = seen.Add(input);
            auto kept = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
            if (added && added.Value() == InsertOutcome::Inserted) {
                kept = pins.TryPushBack(input);
            }

            if (!kept) {
                return Result<bool>::Failure(kept.Error());
            }
        }

        return Result<bool>::Success(false);
    };

    for (const uint32 link : source_.LinksInto(pin)) {
        ExchangeRigTypeRef type;
        JsonValue json;
        Array<ExchangeRigTypeRef> cells(allocator_);
        const auto isKnown = Walk(pin, source_.Link(link).to.path, type, json)
                                 ? types_.CellTypes(type, cells)
                                 : Result<bool>::Success(false);
        if (!isKnown) {
            return Result<bool>::Failure(isKnown.Error());
        }

        // 칸 하나에 이은 것은 UE도 적는 차례대로 읽는다.
        if (cells.Size() > 1) {
            auto reads = visit(source_.Link(link).from);
            if (!reads || reads.Value()) {
                return reads;
            }
        }
    }

    for (usize next = 0; next < pins.Size(); ++next) {
        const uint32 current = pins[next];
        for (const uint32 link : source_.LinksInto(current)) {
            auto reads = visit(source_.Link(link).from);
            if (!reads || reads.Value()) {
                return reads;
            }
        }
    }

    return Result<bool>::Success(false);
}

Result<Name> ExchangeRigAssembly::AddHidden(StringView pin,
                                            const ExchangeRigTypeRef& type) noexcept {
    return variables_.AddHidden(draft_, draft_.Owner().name, pin, expressions_.PinTypeOf(type));
}

Result<uint32> ExchangeRigAssembly::ReadHidden(Name name, const ExchangeRigTypeRef& type) noexcept {
    const auto made = ExchangeRigVariables::AddNode(draft_, ControlRigGetVariableNodeKey, name,
                                                    expressions_.PinTypeOf(type));
    return made ? Value(made.Value(), "Value", type, true) : Result<uint32>::Failure(made.Error());
}

Result<void> ExchangeRigAssembly::WriteHidden(Name name, const ExchangeRigTypeRef& type,
                                              uint32 value, const ExchangeRigPort& place,
                                              bool isBefore) noexcept {
    Array<uint32> made(allocator_);
    Placement placement;
    placement.node = node_;
    placement.expression = value;
    auto done = Result<void>::Success();
    if (value == ExchangeRigNone) {
        const auto setter = ExchangeRigVariables::AddNode(draft_, ControlRigSetVariableNodeKey,
                                                          name, expressions_.PinTypeOf(type));
        done = setter ? made.TryPushBack(setter.Value()) : Result<void>::Failure(setter.Error());
    } else {
        done = SetVariables(placement, Span<const Name>(&name, 1),
                            Span<const ExchangeRigTypeRef>(&type, 1), false, made);
    }

    return done ? inserts_.TryPushBack(Insert{place, made[0], isBefore}) : Move(done);
}

Result<uint32> ExchangeRigAssembly::Keep(uint32 value, StringView pin,
                                         const ExchangeRigTypeRef& type,
                                         const ExchangeRigPort& place, bool isBefore) noexcept {
    const auto name = AddHidden(pin, type);
    if (!name) {
        return Result<uint32>::Failure(name.Error());
    }

    const auto written = WriteHidden(name.Value(), type, value, place, isBefore);
    return written ? ReadHidden(name.Value(), type) : Result<uint32>::Failure(written.Error());
}

Result<void> ExchangeRigAssembly::SetVariables(Placement value, Span<const Name> names,
                                               Span<const ExchangeRigTypeRef> cells, bool isStaged,
                                               Array<uint32>& out) noexcept {
    Array<uint32> moves(allocator_);
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        const nodegraph::PinTypeId type = expressions_.PinTypeOf(cells[cell]);
        const auto setter =
            ExchangeRigVariables::AddNode(draft_, ControlRigSetVariableNodeKey, names[cell], type);
        uint32 first = setter ? setter.Value() : 0;
        auto done = setter ? Result<void>::Success() : Result<void>::Failure(setter.Error());
        if (done && isStaged) {
            // 임시 변수에 담고 그것을 옮긴다.
            const auto name = AddHidden("Staged", cells[cell]);
            const auto getter = name ? ExchangeRigVariables::AddNode(
                                           draft_, ControlRigGetVariableNodeKey, name.Value(), type)
                                     : Result<uint32>::Failure(name.Error());
            const auto stage =
                getter ? ExchangeRigVariables::AddNode(draft_, ControlRigSetVariableNodeKey,
                                                       name.Value(), type)
                       : Result<uint32>::Failure(getter.Error());
            if (!stage) {
                return Result<void>::Failure(stage.Error());
            }

            done = draft_.Connect(getter.Value(), "Value", first, "Value");
            done = done ? moves.TryPushBack(first) : Move(done);
            first = stage.Value();
        }

        const auto target =
            done ? draft_.Port(first, "Value") : Result<ExchangeRigPort>::Failure(done.Error());
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        value.cell = cell;
        value.target = target.Value();
        done = placements_.TryPushBack(value);
        done = done ? out.TryPushBack(first) : Move(done);
        if (!done) {
            return done;
        }
    }

    return out.TryAppend(moves.View());
}

// --- 마무리 ---

Result<void> ExchangeRigAssembly::Finish() noexcept {
    ExchangeRigSharedValues shared(*this);
    auto done = shared.Apply();
    done = done ? ConnectExecution() : Move(done);
    return done ? ApplyAll() : Move(done);
}

ExchangeRigPort ExchangeRigAssembly::FollowExecution(uint32 link) const noexcept {
    for (uint32 step = 0; step < source_.Nodes().Size(); ++step) {
        const uint32 node = source_.Link(link).to.node;
        if (entries_[node].node != ExchangeRigNone) {
            return entries_[node];
        }

        // 앞뒤를 잇는다. Completed가 있으면 그쪽이고, 갈래가 여럿이면 어디로 갈지 알 수 없다.
        const ExchangeRigSourceNode& source = source_.Nodes()[node];
        uint32 next = ExchangeRigNone;
        uint32 outputCount = 0;
        for (uint32 pin = source.firstPin; pin < source.firstPin + source.pinCount; ++pin) {
            const ExchangeRigSourcePin& candidate = source_.Pins()[pin];
            if (!candidate.isExecute || candidate.direction == ExchangeRigPinDirection::Input) {
                continue;
            }

            if (candidate.name == ExchangeRigCompletedPin) {
                next = pin;
                outputCount = 1;
                break;
            }

            next = pin;
            ++outputCount;
        }

        const uint32* const following =
            outputCount == 1 ? executeLinks_.Find(ExitKey(next, ExchangeRigNone)) : nullptr;
        if (following == nullptr) {
            break;
        }

        link = *following;
    }

    return ExchangeRigPort{};
}

Result<void> ExchangeRigAssembly::ConnectExecution() noexcept {
    for (const ExchangeRigSourceGraph& graph : source_.Graphs()) {
        for (uint32 link = graph.firstLink; link < graph.firstLink + graph.linkCount; ++link) {
            const ExchangeRigPinPlace& from = source_.Link(link).from;
            const ExchangeRigPort* const exit =
                exits_.Find(ExitKey(from.pin, exchange_rig_assembly::ReadIndex(from.path)));
            if (exit == nullptr) {
                continue;
            }

            const ExchangeRigPort entry = FollowExecution(link);
            if (entry.node == ExchangeRigNone) {
                continue;
            }

            if (auto connected = draft_.Connect(*exit, entry); !connected) {
                return connected;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigAssembly::InsertAfter(const ExchangeRigPort& place, uint32 made) noexcept {
    using namespace exchange_rig_assembly;

    ExchangeRigPort exit = place;
    for (uint32 edge = draft_.FindEdge(exit, true); edge != ExchangeRigNone;) {
        const uint32 next = draft_.Edges()[edge].to.node;
        if (!insertedAfter_.Contains(next)) {
            break;
        }

        const auto then = draft_.Port(next, NextPin);
        if (!then) {
            return Result<void>::Failure(then.Error());
        }

        exit = then.Value();
        edge = draft_.FindEdge(exit, true);
    }

    if (const auto kept = insertedAfter_.Add(made); !kept) {
        return Result<void>::Failure(kept.Error());
    }

    const auto entry = draft_.Port(made, EnterPin);
    const auto next = draft_.Port(made, NextPin);
    if (!entry || !next) {
        return Result<void>::Failure(entry ? next.Error() : entry.Error());
    }

    if (const uint32 edge = draft_.FindEdge(exit, true); edge != ExchangeRigNone) {
        draft_.SetEdgeSource(edge, next.Value());
    }

    return draft_.Connect(exit, entry.Value());
}

Result<void> ExchangeRigAssembly::InsertBefore(const ExchangeRigPort& entry, uint32 made) noexcept {
    using namespace exchange_rig_assembly;

    const auto first = draft_.Port(made, EnterPin);
    const auto next = draft_.Port(made, NextPin);
    if (!first || !next) {
        return Result<void>::Failure(first ? next.Error() : first.Error());
    }

    if (const uint32 edge = draft_.FindEdge(entry, false); edge != ExchangeRigNone) {
        const ExchangeRigPort from = draft_.Edges()[edge].from;
        draft_.SetEdgeSource(edge, next.Value());
        return draft_.Connect(from, first.Value());
    }

    return draft_.Connect(next.Value(), entry);
}

Result<void> ExchangeRigAssembly::ApplyAll() noexcept {
    usize insert = 0;
    usize placement = 0;
    auto done = Result<void>::Success();
    while (done && (insert < inserts_.Size() || placement < placements_.Size())) {
        // 하는 동안 목록이 늘 수 있으므로 사본을 쓴다.
        if (insert < inserts_.Size()) {
            const Insert item = inserts_[insert++];
            done = item.isBefore ? InsertBefore(item.place, item.made)
                                 : InsertAfter(item.place, item.made);
        } else {
            const Placement item = placements_[placement++];
            done = Place(item);
        }
    }

    return done;
}

Result<void> ExchangeRigAssembly::Place(const Placement& placement) noexcept {
    reader_ = placement.node;
    draft_.SetOwnerOf(placement.target.node);
    auto value = Result<uint32>::Success(uint32(placement.expression));
    if (placement.expression == ExchangeRigNone && placement.isGiven) {
        value = ReadGiven(placement.pin);
    } else if (placement.expression == ExchangeRigNone &&
               placement.reading.formula != ExchangeRigNoFormula) {
        const auto portType = draft_.PinType(placement.target);
        if (!portType) {
            return Result<void>::Failure(portType.Error());
        }

        ExchangeRigTypeRef type;
        (void)FindTypeOf(portType.Value(), type);
        value = ReadFormula(placement.reading, type, portType.Value());
    } else if (placement.expression == ExchangeRigNone) {
        StringBuilder<16> path(allocator_);
        if (placement.item != ExchangeRigNone) {
            if (auto written = path.TryAppendFormat("{}", placement.item); !written) {
                return written;
            }
        }

        value = ReadInput(placement.pin, path.View(), 0);
    }

    value = value ? expressions_.Cell(value.Value(), placement.cell) : Move(value);

    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const auto placed = expressions_.Place(value.Value(), placement.target);
    if (!placed) {
        return Result<void>::Failure(placed.Error());
    }

    if (!placed.Value() && !expressions_.LostReason().IsEmpty()) {
        return failures_.Add(placement.node, ExchangeRigNodeProblem::Type,
                             expressions_.LostReason());
    }

    if (expressions_.TakeInexact()) {
        if (auto kept = inexact_.TryPushBack(placement.node); !kept) {
            return kept;
        }
    }

    return expressions_.TakeOldName() ? oldNames_.TryPushBack(placement.node)
                                      : Result<void>::Success();
}

uint32 ExchangeRigAssembly::FindEventEdge(uint32 event) const noexcept {
    const ExchangeRigSourceNode& source = source_.Nodes()[event];
    for (uint32 pin = source.firstPin; pin < source.firstPin + source.pinCount; ++pin) {
        if (const ExchangeRigPort* const exit = exits_.Find(ExitKey(pin, ExchangeRigNone))) {
            return draft_.FindEdge(*exit, true);
        }
    }

    return ExchangeRigNone;
}

} // namespace rocks::exchange_detail
