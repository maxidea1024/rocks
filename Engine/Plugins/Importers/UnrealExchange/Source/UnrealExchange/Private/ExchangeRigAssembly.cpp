#include "ExchangeRigAssembly.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigNodeTraits.h"
#include "ExchangeRigSharedValues.h"

namespace rocks::exchange_detail {

namespace exchange_rig_assembly {

// 연결을 따라가는 깊이의 한도다. UE의 연결에는 고리가 없다.
constexpr uint32 MaxDepth = 256;

constexpr StringView EnterPin = "Execute";
constexpr StringView NextPin = "Then";
constexpr StringView NoSuchPart = "a connection reads a part that the value does not have";
constexpr StringView TooDeep = "its connections form a cycle or are too deep";

// 노드가 되지 않고 식으로 풀리는 노드다.
struct Alias {
    StringView type;
    StringView output;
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
    for (usize index = 0; index < source_.Pins().Size(); ++index) {
        auto added = outputs_.TryPushBack(ExchangeRigNone);
        added = added ? sharesInput_.TryPushBack(false) : Move(added);
        if (!added) {
            return added;
        }
    }

    for (usize index = 0; index < source_.Nodes().Size(); ++index) {
        if (auto added = entries_.TryPushBack(ExchangeRigPort{}); !added) {
            return added;
        }
    }

    for (const ExchangeRigSourceGraph& graph : source_.Graphs()) {
        for (uint32 link = graph.firstLink; link < graph.firstLink + graph.linkCount; ++link) {
            const ExchangeRigPinPlace& from = source_.Link(link).from;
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

Result<uint32> ExchangeRigAssembly::ReadInput(uint32 pin, StringView path, uint32 depth) noexcept {
    using namespace exchange_rig_assembly;

    ExchangeRigTypeRef type;
    JsonValue json;
    if (!Walk(pin, path, type, json)) {
        return expressions_.Lost(type, NoSuchPart);
    }

    if (depth > MaxDepth) {
        return expressions_.Lost(type, TooDeep);
    }

    bool hasInner = false;
    for (const uint32 index : source_.LinksInto(pin)) {
        const ExchangeRigSourceLink& link = source_.Link(index);
        if (link.to.path == path) {
            return ReadOutput(link.from, depth + 1);
        }

        if (IsInside(path, link.to.path)) {
            auto whole = ReadOutput(link.from, depth + 1);
            return whole ? expressions_.Descend(whole.Value(), RestOf(path, link.to.path))
                         : Move(whole);
        }

        hasInner = hasInner || IsInside(link.to.path, path);
    }

    return hasInner ? ReadParts(pin, path, type, json.IsArray() ? json.Size() : 0, depth)
                    : expressions_.Constant(json, type);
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

        auto part = ReadInput(pin, place.View(), depth + 1);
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

    if (source.kind != ExchangeRigNodeKind::Dispatch) {
        return ExchangeRigNone;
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

bool ExchangeRigAssembly::IsLoopIndexAfter(const ExchangeRigPinPlace& place) const noexcept {
    return source_.Pins()[place.pin].name == "Index" &&
           ExchangeRigTypeName(source_.Nodes()[place.node]) == "RigVMFunction_ForLoopCount" &&
           order_.IsAfterLoop(reader_, place.node);
}

Result<uint32> ExchangeRigAssembly::ReadOutput(const ExchangeRigPinPlace& place,
                                               uint32 depth) noexcept {
    if (sharesInput_[place.pin]) {
        return ReadInput(place.pin, place.path, depth);
    }

    if (IsLoopIndexAfter(place)) {
        // UE의 Index는 반복이 끝나면 Count다.
        const ExchangeRigSourcePin* const count =
            source_.FindPin(source_.Nodes()[place.node], "Count");
        if (count != nullptr) {
            return ReadInput(static_cast<uint32>(count - source_.Pins().Data()), StringView(),
                             depth);
        }
    }

    if (outputs_[place.pin] != ExchangeRigNone) {
        return expressions_.Descend(outputs_[place.pin], place.path);
    }

    ExchangeRigTypeRef type;
    JsonValue json;
    const bool isPlace = Walk(place.pin, place.path, type, json);
    bool isCast = false;
    const uint32 alias = FindAlias(place.pin, place.node, isCast);
    if (alias != ExchangeRigNone) {
        auto value = ReadInput(alias, place.path, depth);
        return value && isCast && isPlace ? expressions_.Retyped(value.Value(), type) : Move(value);
    }

    // 옮기지 못한 노드의 입출력 핀은 들어온 값을 그대로 낸다.
    return source_.Pins()[place.pin].direction == ExchangeRigPinDirection::IO
               ? ReadInput(place.pin, place.path, depth)
               : expressions_.Lost(type, StringView());
}

// --- 마무리 ---

Result<void> ExchangeRigAssembly::Finish() noexcept {
    ExchangeRigSharedValues shared(*this);
    auto done = shared.Apply();
    done = done ? ConnectExecution() : Move(done);
    done = done ? ApplyInserts() : Move(done);
    return done ? ApplyPlacements() : Move(done);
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

Result<void> ExchangeRigAssembly::InsertAfter(const ExchangeRigPort& exit, uint32 made) noexcept {
    using namespace exchange_rig_assembly;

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

Result<void> ExchangeRigAssembly::ApplyInserts() noexcept {
    for (const Insert& insert : inserts_) {
        auto done = insert.isBefore ? InsertBefore(insert.place, insert.made)
                                    : InsertAfter(insert.place, insert.made);
        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigAssembly::ApplyPlacements() noexcept {
    for (const Placement& placement : placements_) {
        if (auto placed = Place(placement); !placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigAssembly::Place(const Placement& placement) noexcept {
    reader_ = placement.node;
    draft_.SetOwnerOf(placement.target.node);
    auto value = Result<uint32>::Success(uint32(placement.expression));
    if (placement.expression == ExchangeRigNone) {
        StringBuilder<16> path(allocator_);
        if (placement.item != ExchangeRigNone) {
            if (auto written = path.TryAppendFormat("{}", placement.item); !written) {
                return written;
            }
        }

        value = ReadInput(placement.pin, path.View(), 0);
        value = value ? expressions_.Cell(value.Value(), placement.cell) : Move(value);
    }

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
