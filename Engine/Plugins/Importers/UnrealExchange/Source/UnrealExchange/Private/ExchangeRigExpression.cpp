#include "ExchangeRigExpression.h"

#include <ControlRig/RigComponentPath.h>
#include <ControlRig/RigPinCountProperties.generated.h>
#include <ControlRig/RigPinDefault.h>
#include <ControlRig/RigValueComponent.h>
#include <ControlRigTools/ControlRigEnum.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <ControlRigTools/ControlRigPinTypeTable.h>
#include <ControlRigTools/ControlRigTypeRecord.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>

#include "ExchangeJsonRead.h"

namespace rocks::exchange_detail {

namespace exchange_rig_expression {

using Kind = ExchangeRigExpressionKind;
using Leaf = ExchangeRigLeaf;

constexpr StringView ConstantInput = "Value";
constexpr StringView ConstantOutput = "Result";
constexpr StringView MakeArrayKey = "Rig.Array.Make";
constexpr StringView JoinArraysKey = "Rig.Array.Join";
constexpr StringView GetAtIndexKey = "Rig.Array.GetAtIndex";
constexpr StringView MakeItemKey = "Rig.MakeItem";
constexpr StringView BreakItemKey = "Rig.BreakItem";
constexpr StringView EnumToIntKey = "Rig.Math.EnumToInt";

constexpr StringView NoSuchValue = "Rocks rigs have no value of this type";
constexpr StringView NoSuchPart = "a connection reads a part that the value does not have";
constexpr StringView OtherType = "a connected value has a type that the Rocks node does not take";
constexpr StringView ConnectedKind = "the type of an element is connected to its key";

// UE의 칸 이름을 Rocks 성분의 이름으로 바꾼다.
StringView PartName(StringView field) noexcept {
    return field == "Scale3D" ? StringView("Scale")
                              : (field == "Location" ? StringView("Translation") : field);
}

// 성분 핀으로 더 내려갈 수 있는 칸인지다. 변환의 회전은 내려갈 수 없다.
bool HasPartsInside(Leaf leaf) noexcept {
    return leaf == Leaf::Vec3;
}

// component 안의 part의 정적인 이름이다. 없으면 비어 있다. 오류: 할당 실패.
Result<StringView> FindPart(RigValueType type, StringView component, StringView part,
                            Allocator& allocator) noexcept {
    StringBuilder<64> path(allocator);
    auto written =
        component.IsEmpty() ? path.TryAppend(part) : path.TryAppendFormat("{}.{}", component, part);
    if (!written) {
        return Result<StringView>::Failure(written.Error());
    }

    for (const RigComponentPath& item : RigComponentPaths(type)) {
        if (item.path == path.View()) {
            return Result<StringView>::Success(StringView(item.path));
        }
    }

    return Result<StringView>::Success(StringView());
}

nodegraph::PinTypeId PartType(RigValueType type, StringView part) noexcept {
    for (const RigComponentPath& item : RigComponentPaths(type)) {
        RigComponentLayout layout;
        if (item.path == part && FindRigValueComponent(type, item.component, layout)) {
            return RigPinTypeOf(layout.type, false);
        }
    }

    return nodegraph::UnresolvedPinType;
}

// 열거자 name의 값을 적은 자리다. 없으면 없는 값이다.
JsonValue FindEnumeratorValue(JsonValue values, StringView name) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        StringView known;
        if (ReadString(Member(values.At(index), "name"), known) && known == name) {
            return Member(values.At(index), "value");
        }
    }

    return JsonValue();
}

// 열거자 name(목록 from)과 값이 같은 목록 to의 열거자의 이름이다. 그런 것이 없으면 그 값(수)이고,
// name을 모르면 fallback이다.
JsonValue FindSameValue(JsonValue from, StringView name, JsonValue to,
                        JsonValue fallback) noexcept {
    const JsonValue value = FindEnumeratorValue(from, name);
    int32 number = 0;
    if (!ReadInt32(value, number)) {
        return fallback;
    }

    for (usize index = 0; index < to.Size(); ++index) {
        int32 known = 0;
        if (ReadInt32(Member(to.At(index), "value"), known) && known == number) {
            return Member(to.At(index), "name");
        }
    }

    return value;
}

bool ReadIndex(StringView text, uint32& out) noexcept {
    constexpr uint32 Limit = 1000000;
    uint32 value = 0;
    for (const char digit : text) {
        if (digit < '0' || digit > '9' || value > Limit) {
            return false;
        }

        value = value * 10 + static_cast<uint32>(digit - '0');
    }

    out = value;
    return !text.IsEmpty();
}

} // namespace exchange_rig_expression

// --- 만들기 ---

Result<uint32> ExchangeRigExpressions::Add(const ExchangeRigExpression& item) noexcept {
    const uint32 index = static_cast<uint32>(items_.Size());
    auto added = items_.TryPushBack(item);
    return added ? Result<uint32>::Success(uint32(index)) : Result<uint32>::Failure(added.Error());
}

Result<uint32> ExchangeRigExpressions::AddGroup(ExchangeRigExpressionKind kind,
                                                const ExchangeRigTypeRef& type,
                                                Span<const uint32> children) noexcept {
    ExchangeRigExpression item;
    item.kind = kind;
    item.type = type;
    item.first = static_cast<uint32>(children_.Size());
    item.count = static_cast<uint32>(children.Size());
    auto added = children_.TryAppend(children);
    return added ? Add(item) : Result<uint32>::Failure(added.Error());
}

Result<uint32> ExchangeRigExpressions::Lost(const ExchangeRigTypeRef& type,
                                            StringView reason) noexcept {
    ExchangeRigExpression item;
    item.type = type;
    item.reason = reason;
    return Add(item);
}

Result<uint32> ExchangeRigExpressions::Constant(JsonValue json,
                                                const ExchangeRigTypeRef& type) noexcept {
    ExchangeRigExpression item;
    item.kind = ExchangeRigExpressionKind::Constant;
    item.type = type;
    item.json = json;
    return Add(item);
}

Result<uint32> ExchangeRigExpressions::Output(uint32 node, StringView pin,
                                              const ExchangeRigTypeRef& type,
                                              bool isLive) noexcept {
    const auto port = draft_.Port(node, pin);
    const auto pinType =
        port ? draft_.PinType(port.Value()) : Result<nodegraph::PinTypeId>::Failure(port.Error());
    if (!pinType) {
        return Result<uint32>::Failure(pinType.Error());
    }

    ExchangeRigExpression item;
    item.kind = ExchangeRigExpressionKind::Output;
    item.type = type;
    item.port = port.Value();
    item.portType = pinType.Value();
    item.isLive = isLive;
    if (IsRigAnyPinType(item.portType)) {
        Leaf leaf;
        if (!FindLeaf(type, leaf)) {
            return Lost(type, exchange_rig_expression::NoSuchValue);
        }

        item.portType = leaf.type;
        if (auto kept = portTypes_.TryPushBack(PortType{item.port, item.portType}); !kept) {
            return Result<uint32>::Failure(kept.Error());
        }
    }

    item.pinType = item.portType;
    return Add(item);
}

Result<uint32> ExchangeRigExpressions::Fields(const ExchangeRigTypeRef& type,
                                              Span<const uint32> fields) noexcept {
    return AddGroup(ExchangeRigExpressionKind::Fields, type, fields);
}

Result<uint32> ExchangeRigExpressions::List(const ExchangeRigTypeRef& type,
                                            Span<const uint32> items) noexcept {
    return AddGroup(ExchangeRigExpressionKind::List, type, items);
}

Result<uint32> ExchangeRigExpressions::Retyped(uint32 index,
                                               const ExchangeRigTypeRef& type) noexcept {
    ExchangeRigExpression item = items_[index];
    if (item.kind == ExchangeRigExpressionKind::Constant) {
        Leaf leaf;
        if (!FindLeaf(type, leaf) || leaf.leaf != ExchangeRigLeaf::Enum) {
            // 열거자의 상수는 이름으로 적혀 있어 원래 타입으로만 읽힌다. 수로 놓는 것은 놓을 때
            // 한다.
            return Result<uint32>::Success(uint32(index));
        }

        // 다른 열거형의 상수다. 이름이 아니라 값이 같은 열거자를 찾는다.
        Leaf old;
        StringView name;
        if (FindLeaf(item.type, old) && old.leaf == ExchangeRigLeaf::Enum &&
            item.type.object != type.object && ReadString(item.json, name)) {
            item.json = exchange_rig_expression::FindSameValue(old.enumValues, name,
                                                               leaf.enumValues, item.json);
        }
    }

    item.type = type;
    return Add(item);
}

Result<uint32> ExchangeRigExpressions::Compose(const ExchangeRigTypeRef& type,
                                               Span<const uint32> cells) noexcept {
    usize next = 0;
    return ComposeAt(type, cells, next);
}

Result<uint32> ExchangeRigExpressions::ComposeAt(const ExchangeRigTypeRef& type,
                                                 Span<const uint32> cells, usize& next) noexcept {
    Leaf leaf;
    if (FindLeaf(type, leaf)) {
        return next < cells.Size() ? Result<uint32>::Success(uint32(cells[next++]))
                                   : Lost(type, exchange_rig_expression::NoSuchPart);
    }

    Array<uint32> fields(allocator_);
    ExchangeRigField field;
    for (usize index = 0; types_.FieldAt(type, index, field); ++index) {
        auto made = ComposeAt(field.type, cells, next);
        if (!made) {
            return made;
        }

        if (auto kept = fields.TryPushBack(made.Value()); !kept) {
            return Result<uint32>::Failure(kept.Error());
        }
    }

    return Fields(type, fields.View());
}

// --- 안으로 내려가기 ---

bool ExchangeRigExpressions::FindLeaf(const ExchangeRigTypeRef& type, Leaf& out) const noexcept {
    if (!types_.FindLeaf(type, out.leaf, out.enumValues) ||
        (type.isArray && IsExchangeRigList(out.leaf))) {
        return false;
    }

    out.isArray = type.isArray || IsExchangeRigList(out.leaf);
    out.type = RigPinTypeOf(ExchangeRigValueType(out.leaf), out.isArray);
    return true;
}

template <typename Make>
Result<uint32> ExchangeRigExpressions::Derive(uint32 index, uint32 step, Make&& make) noexcept {
    const uint64 key = (static_cast<uint64>(index) << 32) | step;
    const bool isLive = items_[index].isLive;
    if (const uint32* const found = isLive ? nullptr : derived_.Find(key)) {
        return Result<uint32>::Success(uint32(*found));
    }

    auto made = make();
    if (made && !isLive) {
        if (auto kept = derived_.Insert(key, made.Value()); !kept) {
            return Result<uint32>::Failure(kept.Error());
        }
    }

    return made;
}

Result<uint32> ExchangeRigExpressions::Field(uint32 index, uint32 field) noexcept {
    // 식을 더하면 목록이 옮겨지므로 사본을 쓴다.
    const ExchangeRigExpression item = items_[index];
    ExchangeRigField found;
    if (!types_.FieldAt(item.type, field, found)) {
        return Lost(item.type, exchange_rig_expression::NoSuchPart);
    }

    switch (item.kind) {
    case ExchangeRigExpressionKind::Lost:
        return Lost(found.type, item.reason);
    case ExchangeRigExpressionKind::Output:
        return Derive(index, field * 2,
                      [&]() noexcept -> Result<uint32> { return OutputField(index, found); });
    case ExchangeRigExpressionKind::Fields:
        return Result<uint32>::Success(uint32(children_[item.first + field]));
    case ExchangeRigExpressionKind::Constant:
        if (!item.type.isArray) {
            return Constant(DumpedMember(item.json, found.name), found.type);
        }

        break;
    case ExchangeRigExpressionKind::List:
        break;
    }

    // 구조의 배열에서 칸 하나만 모은 배열이다.
    const usize count = item.kind == ExchangeRigExpressionKind::List
                            ? item.count
                            : (item.json.IsArray() ? item.json.Size() : 0);
    Array<uint32> parts(allocator_);
    for (usize part = 0; part < count; ++part) {
        auto made =
            item.kind == ExchangeRigExpressionKind::List
                ? Field(children_[item.first + part], field)
                : Constant(DumpedMember(item.json.At(part), found.name), found.type.As(false));
        if (!made) {
            return made;
        }

        if (auto kept = parts.TryPushBack(made.Value()); !kept) {
            return Result<uint32>::Failure(kept.Error());
        }
    }

    return List(found.type, parts.View());
}

Result<uint32> ExchangeRigExpressions::OutputField(uint32 index,
                                                   const ExchangeRigField& field) noexcept {
    using namespace exchange_rig_expression;

    ExchangeRigExpression item = items_[index];
    Leaf leaf;
    if (!FindLeaf(item.type, leaf) || item.type.isArray) {
        return Lost(field.type, NoSuchPart);
    }

    if (leaf.leaf == ExchangeRigLeaf::ElementList) {
        item.type = field.type;
        return Add(item);
    }

    if (leaf.leaf == ExchangeRigLeaf::Element) {
        if (field.name != "Name") {
            return Lost(field.type, "the type of an element is read from a node");
        }

        const auto split = draft_.Add(BreakItemKey);
        const auto input = split ? draft_.Port(split.Value(), "Item")
                                 : Result<ExchangeRigPort>::Failure(split.Error());
        const auto placed = input ? PlaceOutput(item, leaf, input.Value(), leaf.type)
                                  : Result<bool>::Failure(input.Error());
        return placed ? Output(split.Value(), "Name", field.type, item.isLive)
                      : Result<uint32>::Failure(placed.Error());
    }

    const auto declared = draft_.PinType(item.port);
    if (!declared) {
        return Result<uint32>::Failure(declared.Error());
    }

    const RigValueType whole = RigPinValueType(item.portType);
    const auto part = FindPart(whole, item.component, PartName(field.name), allocator_);
    if (!part) {
        return Result<uint32>::Failure(part.Error());
    }

    if (!part.Value().IsEmpty() && !IsRigAnyPinType(declared.Value())) {
        item.type = field.type;
        item.component = part.Value();
        item.pinType = PartType(whole, part.Value());
        return Add(item);
    }

    // 변환의 회전이나 Any처럼 성분 핀이 없는 것이다. UE의 타입의 값으로 옮긴 뒤 그 성분을 읽는다.
    const auto value = AddConstantNode(leaf.type);
    if (!value) {
        return Result<uint32>::Failure(value.Error());
    }

    const auto placed = PlaceOutput(item, leaf, value.Value(), leaf.type);
    if (!placed) {
        return Result<uint32>::Failure(placed.Error());
    }

    if (!placed.Value()) {
        return Lost(field.type, lostReason_);
    }

    const auto made = Output(value.Value().node, ConstantOutput, item.type, item.isLive);
    return made ? OutputField(made.Value(), field) : Result<uint32>::Failure(made.Error());
}

Result<uint32> ExchangeRigExpressions::Item(uint32 index, uint32 itemIndex) noexcept {
    using namespace exchange_rig_expression;

    const ExchangeRigExpression item = items_[index];
    const ExchangeRigTypeRef element = item.type.As(false);
    if (!item.type.isArray) {
        return Lost(element, NoSuchPart);
    }

    switch (item.kind) {
    case ExchangeRigExpressionKind::Lost:
        return Lost(element, item.reason);
    case ExchangeRigExpressionKind::Constant:
        return Constant(item.json.IsArray() && itemIndex < item.json.Size()
                            ? item.json.At(itemIndex)
                            : JsonValue(),
                        element);
    case ExchangeRigExpressionKind::List:
        return itemIndex < item.count
                   ? Result<uint32>::Success(uint32(children_[item.first + itemIndex]))
                   : Constant(JsonValue(), element);
    case ExchangeRigExpressionKind::Fields: {
        Array<uint32> fields(allocator_);
        for (uint32 field = 0; field < item.count; ++field) {
            auto made = Item(children_[item.first + field], itemIndex);
            if (!made) {
                return made;
            }

            if (auto kept = fields.TryPushBack(made.Value()); !kept) {
                return Result<uint32>::Failure(kept.Error());
            }
        }

        return Fields(element, fields.View());
    }
    case ExchangeRigExpressionKind::Output:
        break;
    }

    return Derive(index, itemIndex * 2 + 1, [&]() noexcept -> Result<uint32> {
        const auto node = draft_.Add(GetAtIndexKey);
        const auto input = node ? draft_.Port(node.Value(), "Index")
                                : Result<ExchangeRigPort>::Failure(node.Error());
        const auto values = input ? draft_.Port(node.Value(), "Values")
                                  : Result<ExchangeRigPort>::Failure(input.Error());
        if (!values) {
            return Result<uint32>::Failure(values.Error());
        }

        ControlRigValue number(allocator_);
        if (auto kept = number.numbers.TryPushBack(static_cast<double>(itemIndex)); !kept) {
            return Result<uint32>::Failure(kept.Error());
        }

        if (auto set = draft_.SetValue(input.Value(), number); !set) {
            return Result<uint32>::Failure(set.Error());
        }

        const auto placed = Place(index, values.Value());
        if (!placed) {
            return Result<uint32>::Failure(placed.Error());
        }

        return placed.Value() ? Output(node.Value(), ConstantOutput, element, item.isLive)
                              : Lost(element, lostReason_);
    });
}

Result<uint32> ExchangeRigExpressions::Descend(uint32 index, StringView path) noexcept {
    auto current = Result<uint32>::Success(uint32(index));
    StringView rest = path;
    while (current && !rest.IsEmpty()) {
        StringView step = rest;
        StringView after;
        if (!rest.Split(".", step, after)) {
            step = rest;
            after = StringView();
        }

        rest = after;
        const ExchangeRigTypeRef type = items_[current.Value()].type;
        uint32 number = 0;
        if (type.isArray && exchange_rig_expression::ReadIndex(step, number)) {
            current = Item(current.Value(), number);
            continue;
        }

        number = 0;
        ExchangeRigField field;
        while (types_.FieldAt(type, number, field) && field.name != step) {
            ++number;
        }

        current = Field(current.Value(), number);
    }

    return current;
}

Result<uint32> ExchangeRigExpressions::Cell(uint32 index, uint32 cell) noexcept {
    const ExchangeRigTypeRef type = items_[index].type;
    Leaf leaf;
    if (FindLeaf(type, leaf)) {
        return Result<uint32>::Success(uint32(index));
    }

    ExchangeRigField field;
    for (uint32 number = 0; types_.FieldAt(type, number, field); ++number) {
        Array<ExchangeRigCell> cells(allocator_);
        const auto known = types_.Flatten(field.type, cells);
        if (!known) {
            return Result<uint32>::Failure(known.Error());
        }

        if (cell < cells.Size()) {
            const auto inner = Field(index, number);
            return inner ? Cell(inner.Value(), cell) : Result<uint32>::Failure(inner.Error());
        }

        cell -= static_cast<uint32>(cells.Size());
    }

    return Lost(type, exchange_rig_expression::NoSuchValue);
}

bool ExchangeRigExpressions::IsConstant(uint32 index) const noexcept {
    const ExchangeRigExpression& item = items_[index];
    if (item.kind != ExchangeRigExpressionKind::Fields &&
        item.kind != ExchangeRigExpressionKind::List) {
        return item.kind == ExchangeRigExpressionKind::Constant;
    }

    for (uint32 child = 0; child < item.count; ++child) {
        if (!IsConstant(children_[item.first + child])) {
            return false;
        }
    }

    return true;
}

Result<uint32> ExchangeRigExpressions::Settle(uint32 index) noexcept {
    const ExchangeRigExpression item = items_[index];
    if (item.kind == ExchangeRigExpressionKind::Output) {
        return item.isLive ? SettleOutput(index) : Result<uint32>::Success(uint32(index));
    }

    if (item.kind != ExchangeRigExpressionKind::Fields &&
        item.kind != ExchangeRigExpressionKind::List) {
        return Result<uint32>::Success(uint32(index));
    }

    Array<uint32> settled(allocator_);
    bool isChanged = false;
    for (uint32 child = 0; child < item.count; ++child) {
        const uint32 part = children_[item.first + child];
        auto made = Settle(part);
        if (!made) {
            return made;
        }

        isChanged = isChanged || made.Value() != part;
        if (auto kept = settled.TryPushBack(made.Value()); !kept) {
            return Result<uint32>::Failure(kept.Error());
        }
    }

    return isChanged ? AddGroup(item.kind, item.type, settled.View())
                     : Result<uint32>::Success(uint32(index));
}

Result<uint32> ExchangeRigExpressions::SettleOutput(uint32 index) noexcept {
    const ExchangeRigExpression item = items_[index];
    Leaf leaf;
    if (!FindLeaf(item.type, leaf)) {
        return Lost(item.type, exchange_rig_expression::NoSuchValue);
    }

    const auto value = AddConstantNode(leaf.type);
    const auto placed = value ? PlaceOutput(item, leaf, value.Value(), leaf.type)
                              : Result<bool>::Failure(value.Error());
    if (!placed) {
        return Result<uint32>::Failure(placed.Error());
    }

    return placed.Value()
               ? Output(value.Value().node, exchange_rig_expression::ConstantOutput, item.type)
               : Lost(item.type, lostReason_);
}

uint32 ExchangeRigExpressions::FindInside(uint32 index, StringView path) const noexcept {
    StringView rest = path;
    while (!rest.IsEmpty()) {
        const ExchangeRigExpression& item = items_[index];
        if (item.kind != ExchangeRigExpressionKind::Fields || item.type.isArray) {
            return ExchangeRigNone;
        }

        StringView step = rest;
        StringView after;
        if (!rest.Split(".", step, after)) {
            step = rest;
            after = StringView();
        }

        uint32 number = 0;
        ExchangeRigField field;
        while (types_.FieldAt(item.type, number, field) && field.name != step) {
            ++number;
        }

        if (number >= item.count) {
            return ExchangeRigNone;
        }

        index = children_[item.first + number];
        rest = after;
    }

    return index;
}

bool ExchangeRigExpressions::IsLiveWhole(uint32 index) const noexcept {
    const ExchangeRigExpression& item = items_[index];
    if (item.kind != ExchangeRigExpressionKind::Fields) {
        return item.kind == ExchangeRigExpressionKind::Output && item.isLive &&
               item.component.IsEmpty();
    }

    for (uint32 child = 0; child < item.count; ++child) {
        if (!IsLiveWhole(children_[item.first + child])) {
            return false;
        }
    }

    return item.count != 0;
}

// --- 상수 모으기 ---

Result<void> ExchangeRigExpressions::AddDefault(RigValueType type, ControlRigValue& out) noexcept {
    if (type == RigValueType::PoseItem) {
        return Result<void>::Success();
    }

    const bool hasName = type == RigValueType::Name || type == RigValueType::Element;
    const RigPinDefault value = RigPinDefault::Of(type);
    auto added = out.numbers.TryAppend(
        Span<const double>(value.numbers, RigValueLayoutOf(type).numberCount - (hasName ? 1 : 0)));
    return added && hasName ? out.names.TryPushBack(Name()) : Move(added);
}

Result<void> ExchangeRigExpressions::GatherJson(JsonValue json, const Leaf& leaf,
                                                ControlRigValue& out) noexcept {
    ExchangeRigCell cell(allocator_);
    cell.leaf = leaf.leaf;
    cell.enumValues = leaf.enumValues;
    ControlRigValue read(allocator_);
    const auto isExact = values_.Read(json, cell, read);
    if (!isExact) {
        return Result<void>::Failure(isExact.Error());
    }

    isInexact_ = isInexact_ || !isExact.Value();
    hasOldName_ = hasOldName_ || values_.HasOldName();
    if (read.numbers.IsEmpty() && read.names.IsEmpty()) {
        return AddDefault(ExchangeRigValueType(leaf.leaf), out);
    }

    auto added = out.numbers.TryAppend(read.numbers.View());
    return added ? out.names.TryAppend(read.names.View()) : Move(added);
}

Result<void> ExchangeRigExpressions::Gather(uint32 index, const Leaf& leaf,
                                            ControlRigValue& out) noexcept {
    const ExchangeRigExpression& item = items_[index];
    if (item.kind == ExchangeRigExpressionKind::Fields) {
        return GatherFields(index, leaf, out);
    }

    if (item.kind == ExchangeRigExpressionKind::List) {
        Leaf element = leaf;
        element.isArray = false;
        for (uint32 child = 0; child < item.count; ++child) {
            if (auto added = Gather(children_[item.first + child], element, out); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    if (item.kind != ExchangeRigExpressionKind::Constant) {
        return leaf.isArray ? Result<void>::Success()
                            : AddDefault(ExchangeRigValueType(leaf.leaf), out);
    }

    if (!leaf.isArray) {
        return GatherJson(item.json, leaf, out);
    }

    if (leaf.leaf == ExchangeRigLeaf::Pose || leaf.leaf == ExchangeRigLeaf::Spline) {
        // 저장된 값은 언제나 비어 있다.
        return Result<void>::Success();
    }

    Leaf element = leaf;
    element.isArray = false;
    JsonValue items = item.json;
    if (leaf.leaf == ExchangeRigLeaf::ElementList) {
        element.leaf = ExchangeRigLeaf::Element;
        items = Member(items, "Keys");
    }

    if (!items.IsValid()) {
        return Result<void>::Success();
    }

    if (!items.IsArray() || items.Size() > RigArray::MaxCount) {
        isInexact_ = true;
        return Result<void>::Success();
    }

    for (usize child = 0; child < items.Size(); ++child) {
        if (auto added = GatherJson(items.At(child), element, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigExpressions::GatherFields(uint32 index, const Leaf& leaf,
                                                  ControlRigValue& out) noexcept {
    const ExchangeRigExpression& item = items_[index];
    if (leaf.leaf == ExchangeRigLeaf::ElementList) {
        Leaf keys = leaf;
        keys.leaf = ExchangeRigLeaf::Element;
        return Gather(children_[item.first], keys, out);
    }

    if (leaf.leaf == ExchangeRigLeaf::Element) {
        // 이어진 것이 있으면 PlaceElement가 노드로 만든다.
        JsonValue kind = items_[children_[item.first]].json;
        StringView kindText;
        RigElementKey key;
        ControlRigValue name(allocator_);
        Leaf nameLeaf;
        (void)FindLeaf(items_[children_[item.first + 1]].type, nameLeaf);
        if (auto added = Gather(children_[item.first + 1], nameLeaf, name); !added) {
            return added;
        }

        const bool isKnown = ReadString(kind, kindText) && FindExchangeRigKind(kindText, key.kind);
        key.name = isKnown && !name.names.IsEmpty() ? name.names[0] : Name();
        isInexact_ = isInexact_ || (!isKnown && kind.IsValid() && kindText != "None");
        auto added = out.numbers.TryPushBack(static_cast<double>(key.kind));
        return added ? out.names.TryPushBack(values_.Elements().Find(key)) : Move(added);
    }

    if (leaf.leaf == ExchangeRigLeaf::Quaternion && !IsConstant(index)) {
        // 일부만 상수인 사원수는 단위 길이가 아니다. 상수도 성분으로 잇는다(ConnectParts).
        return AddDefault(RigValueType::Quaternion, out);
    }

    const usize first = out.numbers.Size();
    for (uint32 child = 0; child < item.count; ++child) {
        const uint32 part = children_[item.first + child];
        Leaf partLeaf;
        if (!FindLeaf(items_[part].type, partLeaf)) {
            return AddDefault(ExchangeRigValueType(leaf.leaf), out);
        }

        const usize start = out.numbers.Size();
        if (auto added = Gather(part, partLeaf, out); !added) {
            return added;
        }

        if (partLeaf.leaf == ExchangeRigLeaf::Rotator) {
            // EulerTransform의 회전이다.
            const Quatd turn =
                Rotator<double>(out.numbers[start], out.numbers[start + 1], out.numbers[start + 2])
                    .ToQuaternion();
            out.numbers[start] = turn.x;
            out.numbers[start + 1] = turn.y;
            out.numbers[start + 2] = turn.z;
            if (auto added = out.numbers.TryPushBack(turn.w); !added) {
                return added;
            }
        }
    }

    if (leaf.leaf == ExchangeRigLeaf::Quaternion) {
        const auto unit = Quatd(out.numbers[first], out.numbers[first + 1], out.numbers[first + 2],
                                out.numbers[first + 3])
                              .TryNormalize();
        const Quatd turn = unit ? unit.Value() : Quatd::Identity();
        isInexact_ = isInexact_ || !unit;
        out.numbers[first] = turn.x;
        out.numbers[first + 1] = turn.y;
        out.numbers[first + 2] = turn.z;
        out.numbers[first + 3] = turn.w;
    }

    return Result<void>::Success();
}

// --- 놓기 ---

Result<ExchangeRigPort>
ExchangeRigExpressions::AddConstantNode(nodegraph::PinTypeId type) noexcept {
    using Port = Result<ExchangeRigPort>;
    const auto properties = WriteControlRigConstant(draft_.Catalog().PinTypes(), type, allocator_);
    const auto node = properties ? draft_.Add(ControlRigConstantNodeKey, properties.Value().View())
                                 : Result<uint32>::Failure(properties.Error());
    return node ? draft_.Port(node.Value(), exchange_rig_expression::ConstantInput)
                : Port::Failure(node.Error());
}

Result<bool> ExchangeRigExpressions::Place(uint32 index, const ExchangeRigPort& port) noexcept {
    lostReason_ = StringView();
    const auto portType = draft_.PinType(port);
    if (!portType) {
        return Result<bool>::Failure(portType.Error());
    }

    const ExchangeRigExpression item = items_[index];
    Leaf leaf;
    if (!FindLeaf(item.type, leaf)) {
        lostReason_ = exchange_rig_expression::NoSuchValue;
        return Result<bool>::Success(false);
    }

    if (IsConstant(index)) {
        return PlaceConstant(index, leaf, port, portType.Value());
    }

    switch (item.kind) {
    case ExchangeRigExpressionKind::Output:
        return PlaceOutput(item, leaf, port, portType.Value());
    case ExchangeRigExpressionKind::Fields:
        return PlaceFields(index, leaf, port, portType.Value());
    case ExchangeRigExpressionKind::List:
        return PlaceList(index, leaf, port, portType.Value());
    case ExchangeRigExpressionKind::Lost:
    case ExchangeRigExpressionKind::Constant:
        break;
    }

    return PlaceLost(item.reason, leaf, port, portType.Value());
}

Result<bool> ExchangeRigExpressions::PlaceLost(StringView reason, const Leaf& leaf,
                                               const ExchangeRigPort& port,
                                               nodegraph::PinTypeId portType) noexcept {
    if (IsRigAnyPinType(portType)) {
        // Any는 이어진 것이 있어야 타입이 정해진다.
        const auto value = AddConstantNode(leaf.type);
        const auto result =
            value ? draft_.Port(value.Value().node, exchange_rig_expression::ConstantOutput)
                  : Result<ExchangeRigPort>::Failure(value.Error());
        if (!result) {
            return Result<bool>::Failure(result.Error());
        }

        if (auto connected = draft_.Connect(result.Value(), port); !connected) {
            return Result<bool>::Failure(connected.Error());
        }
    }

    lostReason_ = reason;
    return Result<bool>::Success(false);
}

Result<bool> ExchangeRigExpressions::PlaceConstant(uint32 index, const Leaf& leaf,
                                                   const ExchangeRigPort& port,
                                                   nodegraph::PinTypeId portType) noexcept {
    const auto isNumber = [](nodegraph::PinTypeId type) noexcept {
        const RigValueType value = RigPinValueType(type);
        return value == RigValueType::Bool || value == RigValueType::Int ||
               value == RigValueType::Float;
    };
    const bool isEnumerator =
        IsRigEnumPinType(portType) &&
        leaf.type == RigPinTypeOf(RigValueType::Int, IsRigArrayPinType(portType));
    const bool isSame =
        portType == leaf.type || isEnumerator ||
        (CanConnectRigPinTypes(leaf.type, portType) && isNumber(leaf.type) && isNumber(portType));
    if (!isSame) {
        return IsRigAnyPinType(portType) || CanConnectRigPinTypes(leaf.type, portType)
                   ? PlaceThroughNode(index, leaf, port, portType)
                   : PlaceLost(exchange_rig_expression::OtherType, leaf, port, portType);
    }

    ControlRigValue value(allocator_);
    if (auto gathered = Gather(index, leaf, value); !gathered) {
        return Result<bool>::Failure(gathered.Error());
    }

    auto set = draft_.SetValue(port, value);
    return set ? Result<bool>::Success(true) : Result<bool>::Failure(set.Error());
}

Result<bool> ExchangeRigExpressions::PlaceThroughNode(uint32 index, const Leaf& leaf,
                                                      const ExchangeRigPort& port,
                                                      nodegraph::PinTypeId portType) noexcept {
    const auto value = AddConstantNode(leaf.type);
    if (!value) {
        return Result<bool>::Failure(value.Error());
    }

    auto placed = Place(index, value.Value());
    if (!placed) {
        return placed;
    }

    const StringView reason = lostReason_;
    const auto result = draft_.Port(value.Value().node, exchange_rig_expression::ConstantOutput);
    if (!result) {
        return Result<bool>::Failure(result.Error());
    }

    ExchangeRigExpression made;
    made.kind = ExchangeRigExpressionKind::Output;
    made.type = items_[index].type;
    made.port = result.Value();
    made.portType = leaf.type;
    made.pinType = leaf.type;
    auto connected = PlaceOutput(made, leaf, port, portType);
    if (connected && !placed.Value()) {
        lostReason_ = reason;
        return Result<bool>::Success(false);
    }

    return connected;
}

Result<bool> ExchangeRigExpressions::PlaceOutput(const ExchangeRigExpression& item,
                                                 const Leaf& leaf, const ExchangeRigPort& port,
                                                 nodegraph::PinTypeId portType) noexcept {
    const auto source = item.component.IsEmpty()
                            ? Result<ExchangeRigPort>::Success(ExchangeRigPort(item.port))
                            : draft_.Part(item.port, item.component);
    if (!source) {
        return Result<bool>::Failure(source.Error());
    }

    const bool isAny = IsRigAnyPinType(portType);
    if (IsRigEnumPinType(portType) && item.pinType == RigPinTypeOf(RigValueType::Int, false)) {
        return PlaceEnumerator(source.Value(), leaf, port, portType);
    }

    if (IsRigEnumPinType(item.pinType) && !IsRigArrayPinType(item.pinType) &&
        item.pinType != portType) {
        return PlaceNumber(source.Value(), item, leaf, port, portType);
    }

    const nodegraph::PinTypeId wanted = isAny ? leaf.type : portType;
    if (item.pinType != wanted && !CanConnectRigPinTypes(item.pinType, wanted)) {
        return PlaceLost(exchange_rig_expression::OtherType, leaf, port, portType);
    }

    ExchangeRigPort from = source.Value();
    if (isAny && item.pinType != wanted) {
        // Any는 저절로 바꾸지 않고 이어진 타입을 그대로 받는다.
        const auto value = AddConstantNode(wanted);
        const auto result =
            value ? draft_.Port(value.Value().node, exchange_rig_expression::ConstantOutput)
                  : Result<ExchangeRigPort>::Failure(value.Error());
        if (!result) {
            return Result<bool>::Failure(result.Error());
        }

        if (auto connected = draft_.Connect(from, value.Value()); !connected) {
            return Result<bool>::Failure(connected.Error());
        }

        from = result.Value();
    }

    auto connected = draft_.Connect(from, port);
    return connected ? Result<bool>::Success(true) : Result<bool>::Failure(connected.Error());
}

Result<bool> ExchangeRigExpressions::PlaceNumber(const ExchangeRigPort& from,
                                                 const ExchangeRigExpression& item,
                                                 const Leaf& leaf, const ExchangeRigPort& port,
                                                 nodegraph::PinTypeId portType) noexcept {
    const auto node = draft_.Add(exchange_rig_expression::EnumToIntKey);
    const auto input =
        node ? draft_.Port(node.Value(), "Value") : Result<ExchangeRigPort>::Failure(node.Error());
    const auto connected =
        input ? draft_.Connect(from, input.Value()) : Result<void>::Failure(input.Error());
    const auto result = connected ? draft_.Port(node.Value(), "Result")
                                  : Result<ExchangeRigPort>::Failure(connected.Error());
    if (!result) {
        return Result<bool>::Failure(result.Error());
    }

    ExchangeRigExpression number = item;
    number.port = result.Value();
    number.component = StringView();
    number.portType = RigPinTypeOf(RigValueType::Int, false);
    number.pinType = number.portType;
    return PlaceOutput(number, leaf, port, portType);
}

Result<ExchangeRigPort> ExchangeRigExpressions::AddPick(const ExchangeRigPort& index,
                                                        nodegraph::PinTypeId type,
                                                        Span<const double> values) noexcept {
    using Port = Result<ExchangeRigPort>;
    nodegraph::NodePropertyWriter properties(allocator_,
                                             GeneratedType<RigPinCountProperties>::Schema());
    if (auto written = properties.WriteInteger("count", static_cast<int64>(values.Size()));
        !written) {
        return Port::Failure(written.Error());
    }

    const auto bytes = properties.Finish();
    const auto pick = bytes ? draft_.Add(ControlRigSelectNodeKey, bytes.Value().View())
                            : Result<uint32>::Failure(bytes.Error());
    const auto input = pick ? draft_.Port(pick.Value(), "Index") : Port::Failure(pick.Error());
    auto done = input ? draft_.Connect(index, input.Value()) : Result<void>::Failure(input.Error());
    StringBuilder<16> name(allocator_);
    for (usize item = 0; item < values.Size() && done; ++item) {
        const auto value = AddConstantNode(type);
        ControlRigValue number(allocator_);
        done =
            value ? number.numbers.TryPushBack(values[item]) : Result<void>::Failure(value.Error());
        done = done ? draft_.SetValue(value.Value(), number) : Move(done);
        name.Clear();
        done = done ? name.TryAppendFormat("Value{}", item) : Move(done);
        done = done ? draft_.Connect(value.Value().node, exchange_rig_expression::ConstantOutput,
                                     pick.Value(), name.View())
                    : Move(done);
    }

    return done ? draft_.Port(pick.Value(), "Result") : Port::Failure(done.Error());
}

Result<uint32> ExchangeRigExpressions::Mapped(uint32 index, nodegraph::PinTypeId type,
                                              Span<const double> values) noexcept {
    // 식을 놓을 수 있는 정수의 자리다.
    const auto number = AddConstantNode(RigPinTypeOf(RigValueType::Int, false));
    const auto placed =
        number ? Place(index, number.Value()) : Result<bool>::Failure(number.Error());
    const auto from =
        placed ? draft_.Port(number.Value().node, exchange_rig_expression::ConstantOutput)
               : Result<ExchangeRigPort>::Failure(placed.Error());
    const auto made =
        from ? AddPick(from.Value(), type, values) : Result<ExchangeRigPort>::Failure(from.Error());
    if (!made) {
        return Result<uint32>::Failure(made.Error());
    }

    ExchangeRigExpression item;
    item.type = {"int32", StringView(), false};
    if (!placed.Value()) {
        item.reason = lostReason_;
        return Add(item);
    }

    item.kind = ExchangeRigExpressionKind::Output;
    item.port = made.Value();
    item.portType = type;
    item.pinType = type;
    item.isLive = items_[index].isLive;
    auto kept = portTypes_.TryPushBack(PortType{item.port, type});
    return kept ? Add(item) : Result<uint32>::Failure(kept.Error());
}

Result<bool> ExchangeRigExpressions::PlaceEnumerator(const ExchangeRigPort& from, const Leaf& leaf,
                                                     const ExchangeRigPort& port,
                                                     nodegraph::PinTypeId portType) noexcept {
    const ControlRigEnum* const known = draft_.Catalog().PinTypes().Enum(portType);
    int64 last = -1;
    for (usize entry = 0; known != nullptr && entry < known->entries.Size(); ++entry) {
        last = known->entries[entry].value > last ? known->entries[entry].value : last;
    }

    if (last < 0 || last >= static_cast<int64>(MaxListPins)) {
        return PlaceLost(exchange_rig_expression::OtherType, leaf, port, portType);
    }

    Array<double> values(allocator_);
    for (int64 value = 0; value <= last; ++value) {
        if (auto kept = values.TryPushBack(static_cast<double>(value)); !kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    const auto made = AddPick(from, portType, values.View());
    const auto connected =
        made ? draft_.Connect(made.Value(), port) : Result<void>::Failure(made.Error());
    return connected ? Result<bool>::Success(true) : Result<bool>::Failure(connected.Error());
}

Result<bool> ExchangeRigExpressions::PlaceFields(uint32 index, const Leaf& leaf,
                                                 const ExchangeRigPort& port,
                                                 nodegraph::PinTypeId portType) noexcept {
    if (leaf.leaf == ExchangeRigLeaf::ElementList) {
        return Place(children_[items_[index].first], port);
    }

    if (leaf.leaf == ExchangeRigLeaf::Element) {
        return PlaceElement(index, port);
    }

    if (portType != leaf.type) {
        return PlaceThroughNode(index, leaf, port, portType);
    }

    ControlRigValue value(allocator_);
    if (auto gathered = Gather(index, leaf, value); !gathered) {
        return Result<bool>::Failure(gathered.Error());
    }

    if (auto set = draft_.SetValue(port, value); !set) {
        return Result<bool>::Failure(set.Error());
    }

    return ConnectParts(index, port);
}

Result<bool> ExchangeRigExpressions::ConnectParts(uint32 index,
                                                  const ExchangeRigPort& port) noexcept {
    const ExchangeRigExpression item = items_[index];
    Leaf leaf;
    (void)FindLeaf(item.type, leaf);
    StringView lost;
    bool isPlaced = true;
    for (uint32 child = 0; child < item.count; ++child) {
        const uint32 part = children_[item.first + child];
        ExchangeRigField field;
        (void)types_.FieldAt(item.type, child, field);
        const bool isConstant = IsConstant(part);
        if (isConstant && leaf.leaf != ExchangeRigLeaf::Quaternion) {
            continue;
        }

        const auto target = draft_.Part(port, exchange_rig_expression::PartName(field.name));
        if (!target) {
            return Result<bool>::Failure(target.Error());
        }

        Leaf partLeaf;
        if (!FindLeaf(items_[part].type, partLeaf)) {
            continue;
        }

        auto placed = Result<bool>::Success(true);
        if (items_[part].kind == ExchangeRigExpressionKind::Fields &&
            exchange_rig_expression::HasPartsInside(partLeaf.leaf)) {
            placed = ConnectParts(part, target.Value());
        } else {
            const auto targetType = draft_.PinType(target.Value());
            if (!targetType) {
                return Result<bool>::Failure(targetType.Error());
            }

            // 성분 핀에는 값을 적을 수 없다.
            const bool needsNode =
                isConstant || items_[part].kind == ExchangeRigExpressionKind::Fields;
            placed = needsNode
                         ? PlaceThroughNode(part, partLeaf, target.Value(), targetType.Value())
                         : Place(part, target.Value());
        }

        if (!placed) {
            return placed;
        }

        if (!placed.Value()) {
            isPlaced = false;
            lost = lost.IsEmpty() ? lostReason_ : lost;
        }
    }

    lostReason_ = lost;
    return Result<bool>::Success(isPlaced);
}

Result<bool> ExchangeRigExpressions::PlaceElement(uint32 index,
                                                  const ExchangeRigPort& port) noexcept {
    using namespace exchange_rig_expression;

    const ExchangeRigExpression item = items_[index];
    const uint32 kindPart = children_[item.first];
    const uint32 namePart = children_[item.first + 1];
    const auto portType = draft_.PinType(port);
    if (!portType) {
        return Result<bool>::Failure(portType.Error());
    }

    Leaf leaf;
    (void)FindLeaf(item.type, leaf);
    StringView text;
    RigElementKind kind = RigElementKind::Bone;
    if (!IsConstant(kindPart) || !ReadString(items_[kindPart].json, text) ||
        !FindExchangeRigKind(text, kind)) {
        return PlaceLost(items_[kindPart].kind == ExchangeRigExpressionKind::Lost
                             ? items_[kindPart].reason
                             : ConnectedKind,
                         leaf, port, portType.Value());
    }

    const auto node = draft_.Add(MakeItemKey);
    const auto kindPort =
        node ? draft_.Port(node.Value(), "Kind") : Result<ExchangeRigPort>::Failure(node.Error());
    const auto namePort = kindPort ? draft_.Port(node.Value(), "Name")
                                   : Result<ExchangeRigPort>::Failure(kindPort.Error());
    const auto result = namePort ? draft_.Port(node.Value(), "Item")
                                 : Result<ExchangeRigPort>::Failure(namePort.Error());
    if (!result) {
        return Result<bool>::Failure(result.Error());
    }

    ControlRigValue number(allocator_);
    if (auto kept = number.numbers.TryPushBack(static_cast<double>(kind)); !kept) {
        return Result<bool>::Failure(kept.Error());
    }

    if (auto set = draft_.SetValue(kindPort.Value(), number); !set) {
        return Result<bool>::Failure(set.Error());
    }

    auto placed = Place(namePart, namePort.Value());
    if (!placed) {
        return placed;
    }

    auto connected = draft_.Connect(result.Value(), port);
    return connected ? Result<bool>::Success(placed.Value())
                     : Result<bool>::Failure(connected.Error());
}

Result<bool> ExchangeRigExpressions::PlaceList(uint32 index, const Leaf& leaf,
                                               const ExchangeRigPort& port,
                                               nodegraph::PinTypeId portType) noexcept {
    using namespace exchange_rig_expression;

    const ExchangeRigExpression item = items_[index];
    StringView lost;
    bool isPlaced = true;
    // 앞의 묶음들을 이은 배열이다.
    ExchangeRigPort joined;
    StringBuilder<32> name(allocator_);
    for (uint32 first = 0; first < item.count; first += MaxListPins) {
        const uint32 rest = item.count - first;
        const uint32 count = rest < MaxListPins ? rest : static_cast<uint32>(MaxListPins);
        nodegraph::NodePropertyWriter properties(allocator_,
                                                 GeneratedType<RigPinCountProperties>::Schema());
        if (auto written = properties.WriteInteger("count", count); !written) {
            return Result<bool>::Failure(written.Error());
        }

        const auto bytes = properties.Finish();
        const auto node = bytes ? draft_.Add(MakeArrayKey, bytes.Value().View())
                                : Result<uint32>::Failure(bytes.Error());
        if (!node) {
            return Result<bool>::Failure(node.Error());
        }

        for (uint32 child = 0; child < count; ++child) {
            name.Clear();
            if (auto written = name.TryAppendFormat("Value{}", child); !written) {
                return Result<bool>::Failure(written.Error());
            }

            const auto target = draft_.Port(node.Value(), name.View());
            auto placed = target ? Place(children_[item.first + first + child], target.Value())
                                 : Result<bool>::Failure(target.Error());
            if (!placed) {
                return placed;
            }

            if (!placed.Value()) {
                isPlaced = false;
                lost = lost.IsEmpty() ? lostReason_ : lost;
            }
        }

        auto made = draft_.Port(node.Value(), "Results");
        if (made && first != 0) {
            const auto join = draft_.Add(JoinArraysKey);
            const auto left = join ? draft_.Port(join.Value(), "A")
                                   : Result<ExchangeRigPort>::Failure(join.Error());
            const auto right = left ? draft_.Port(join.Value(), "B")
                                    : Result<ExchangeRigPort>::Failure(left.Error());
            if (!right) {
                return Result<bool>::Failure(right.Error());
            }

            auto connected = draft_.Connect(joined, left.Value());
            connected = connected ? draft_.Connect(made.Value(), right.Value()) : Move(connected);
            if (!connected) {
                return Result<bool>::Failure(connected.Error());
            }

            made = draft_.Port(join.Value(), "Results");
        }

        if (!made) {
            return Result<bool>::Failure(made.Error());
        }

        joined = made.Value();
    }

    ExchangeRigExpression made;
    made.kind = ExchangeRigExpressionKind::Output;
    made.type = item.type;
    made.port = joined;
    made.portType = leaf.type;
    made.pinType = leaf.type;
    auto connected = PlaceOutput(made, leaf, port, portType);
    if (connected && !isPlaced) {
        lostReason_ = lost;
        return Result<bool>::Success(false);
    }

    return connected;
}

nodegraph::PinTypeId
ExchangeRigExpressions::OutputType(const ExchangeRigPort& port) const noexcept {
    const auto type = draft_.PinType(port);
    if (!type || !IsRigAnyPinType(type.Value())) {
        return type ? type.Value() : nodegraph::UnresolvedPinType;
    }

    for (const PortType& known : portTypes_) {
        if (known.port.node == port.node && known.port.pin == port.pin) {
            return known.type;
        }
    }

    return nodegraph::UnresolvedPinType;
}

} // namespace rocks::exchange_detail
