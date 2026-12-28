#include "BuiltInRigNodes.h"
#include "RigArrayOperation.h"
#include "RigNodeTable.h"

#include <ControlRig/RigExecutionContext.h>
#include <Core/Math/MathUtility.h>

// 변수의 배열을 제자리에서 고치는 노드다(Docs/Design/ControlRig 10.6절).
namespace rocks::rig_nodes {

namespace array_edit_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin EditedPin = RigArrayPin(RigAnyPin("Values", RigPinDirection::InOut));
constexpr RigNodePin IndexPin = RigInputPin("Index", Type::Int);
constexpr RigNodePin LengthPin = RigInputPin("Length", Type::Int);

constexpr RigNodePin SetPins[] = {RigExecuteInputPin(), EditedPin, IndexPin, AnyInputPin("Value"),
                                  RigExecuteOutputPin()};
constexpr RigNodePin AddPins[] = {RigExecuteInputPin(), EditedPin, AnyInputPin("Value"),
                                  RigOutputPin("Index", Type::Int), RigExecuteOutputPin()};
constexpr RigNodePin RemovePins[] = {RigExecuteInputPin(), EditedPin, IndexPin,
                                     RigExecuteOutputPin()};
constexpr RigNodePin AppendPins[] = {RigExecuteInputPin(), EditedPin,
                                     RigArrayPin(AnyInputPin("Items")), RigExecuteOutputPin()};
constexpr RigNodePin LengthPins[] = {RigExecuteInputPin(), EditedPin, LengthPin,
                                     RigExecuteOutputPin()};
constexpr RigNodePin FillPins[] = {RigExecuteInputPin(), EditedPin, LengthPin, AnyInputPin("Value"),
                                   RigExecuteOutputPin()};
constexpr RigNodePin EditPins[] = {RigExecuteInputPin(), EditedPin, RigExecuteOutputPin()};

uint32 CountOf(const RigValueSlot& values) noexcept {
    return values.AsArray().Count();
}

// index에 자리 하나를 만들고 value를 넣는다.
bool InsertValue(RigNodeContext& context, const RigValueSlot& values, uint32 index,
                 const RigValueView& value) noexcept {
    const uint32 count = CountOf(values);
    if (!SpendItems(context, values.Type(), count - index) || !context.Resize(values, count + 1)) {
        return false;
    }

    if (index != count) {
        MoveItems(values.Type(), values.Item(index + 1), values.Item(index), count - index);
    }

    MoveItems(values.Type(), values.Item(index), value.Data(), 1);
    return true;
}

void ExecuteSet(RigExecutionContext& context, const void*, Inputs inputs,
                Outputs outputs) noexcept {
    uint32 index = 0;
    if (ResolveIndex(context, inputs[0].Get<int32>(), CountOf(outputs[0]), index)) {
        MoveItems(outputs[0].Type(), outputs[0].Item(index), inputs[1].Data(), 1);
    }
}

void ExecuteAdd(RigExecutionContext& context, const void*, Inputs inputs,
                Outputs outputs) noexcept {
    const uint32 count = CountOf(outputs[0]);
    const bool isAdded = InsertValue(context, outputs[0], count, inputs[0]);
    outputs[1].Get<int32>() = isAdded ? static_cast<int32>(count) : -1;
}

void ExecuteInsert(RigExecutionContext& context, const void*, Inputs inputs,
                   Outputs outputs) noexcept {
    const int64 count = CountOf(outputs[0]);
    const int64 index = inputs[0].Get<int32>();
    const int64 wanted = math::Clamp(index < 0 ? index + count : index, int64{0}, count);
    (void)InsertValue(context, outputs[0], static_cast<uint32>(wanted), inputs[1]);
}

void ExecuteRemove(RigExecutionContext& context, const void*, Inputs inputs,
                   Outputs outputs) noexcept {
    const uint32 count = CountOf(outputs[0]);
    uint32 index = 0;
    if (!ResolveIndex(context, inputs[0].Get<int32>(), count, index) ||
        !SpendItems(context, outputs[0].Type(), count - index)) {
        return;
    }

    if (index + 1 != count) {
        MoveItems(outputs[0].Type(), outputs[0].Item(index), outputs[0].Item(index + 1),
                  count - index - 1);
    }

    (void)context.Resize(outputs[0], count - 1);
}

void ExecuteAppend(RigExecutionContext& context, const void*, Inputs inputs,
                   Outputs outputs) noexcept {
    const RigArray& items = inputs[0].AsArray();
    const uint32 count = CountOf(outputs[0]);
    const uint32 added = items.Count();
    if (SpendItems(context, items.Type(), added) && context.Resize(outputs[0], count + added)) {
        MoveItems(outputs[0], count, items, 0, added);
    }
}

// 음수의 길이는 뜻이 없다. 배열의 한도를 넘는 길이는 명령으로 세기 전에 거른다. 그러지 않으면 오류
// 대신 rig의 실행이 멈춘다.
bool ReadLength(RigNodeContext& context, const RigValueView& value, uint32& out) noexcept {
    const int32 length = value.Get<int32>();
    if (length < 0) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    if (static_cast<uint32>(length) > RigArray::MaxCount) {
        context.Fail(RigNodeError::LimitExceeded);
        return false;
    }

    out = static_cast<uint32>(length);
    return true;
}

void ExecuteSetLength(RigExecutionContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    const uint32 count = CountOf(outputs[0]);
    uint32 length = 0;
    if (ReadLength(context, inputs[0], length) &&
        SpendItems(context, outputs[0].Type(), length > count ? length - count : 0)) {
        (void)context.Resize(outputs[0], length);
    }
}

void ExecuteFill(RigExecutionContext& context, const void*, Inputs inputs,
                 Outputs outputs) noexcept {
    uint32 length = 0;
    if (!ReadLength(context, inputs[0], length) || !context.Spend(length) ||
        !context.Resize(outputs[0], length)) {
        return;
    }

    for (uint32 index = 0; index < length; ++index) {
        MoveItems(outputs[0].Type(), outputs[0].Item(index), inputs[1].Data(), 1);
    }
}

void ExecuteClear(RigExecutionContext&, const void*, Inputs, Outputs outputs) noexcept {
    outputs[0].Clear();
}

void ExecuteReverse(RigExecutionContext& context, const void*, Inputs, Outputs outputs) noexcept {
    if (context.Spend(CountOf(outputs[0]))) {
        ReverseItems(outputs[0], outputs[0].AsArray());
    }
}

constexpr RigNodeType Edit(StringView key, StringView displayName, Span<const RigNodePin> pins,
                           RigExecuteFn execute, StringView keywords, StringView tooltip) noexcept {
    RigNodeType type = ExecutionNode(key, displayName, "Array", pins, execute, keywords, tooltip);
    type.anyTypes = ArrayTypes;
    return type;
}

constexpr RigNodeType Nodes[] = {
    Edit("Rig.Array.SetAtIndex", "Set At Index", SetPins, &ExecuteSet, "Item Element Write []",
         "Replaces one item. A negative index counts from the end. Does nothing when the index is "
         "outside of the array."),
    Edit("Rig.Array.Add", "Add To Array", AddPins, &ExecuteAdd, "Push Append Item",
         "Adds one item to the end and returns its index."),
    Edit("Rig.Array.Insert", "Insert Into Array", SetPins, &ExecuteInsert, "Item Add",
         "Puts one item in front of the item at the index. A negative index counts from the end, "
         "so -1 is in front of the last item. An index outside of the array uses the nearest end."),
    Edit("Rig.Array.Remove", "Remove From Array", RemovePins, &ExecuteRemove, "Delete Item Erase",
         "Removes the item at the index. A negative index counts from the end."),
    Edit("Rig.Array.Append", "Append", AppendPins, &ExecuteAppend, "Join Concat Add All",
         "Adds every item of Items to the end."),
    Edit("Rig.Array.SetLength", "Set Array Length", LengthPins, &ExecuteSetLength,
         "Num Resize Size",
         "Makes the array longer or shorter. New items have the default value of the type."),
    Edit("Rig.Array.Fill", "Fill Array", FillPins, &ExecuteFill, "Init Reset Set All",
         "Makes the array Length items long and sets every item to the value."),
    Edit("Rig.Array.Clear", "Clear Array", EditPins, &ExecuteClear, "Reset Empty Remove All",
         "Removes every item."),
    Edit("Rig.Array.Reverse", "Reverse Array", EditPins, &ExecuteReverse, "Flip",
         "Puts the items in the opposite order."),
};

} // namespace

} // namespace array_edit_rig_nodes_file

Span<const RigNodeType> ArrayEditNodes() noexcept {
    return array_edit_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
