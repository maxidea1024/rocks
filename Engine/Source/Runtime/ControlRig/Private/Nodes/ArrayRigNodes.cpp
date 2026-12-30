#include "BuiltInRigNodes.h"
#include "RigArrayOperation.h"
#include "RigNodeTable.h"
#include "RigValueEquality.h"
#include "RigValueSet.h"

#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigPinCountProperties.generated.h>
#include <ControlRig/RigPinCountProperties.h>
#include <Core/Math/MathUtility.h>

// 배열에서 값을 얻거나 새 배열을 만드는 노드다(Docs/Design/ControlRig 10.6절). 받은 배열은
// 그대로다.
namespace rocks::rig_nodes {

namespace array_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin ValuesPin = RigArrayPin(AnyInputPin("Values"));
constexpr RigNodePin ResultsPin = RigArrayPin(RigAnyPin("Results", RigPinDirection::Output));

constexpr RigNodePin MakePins[] = {ResultsPin};
constexpr RigNodePin LengthPins[] = {ValuesPin, RigOutputPin("Length", Type::Int)};
constexpr RigNodePin IsEmptyPins[] = {ValuesPin, RigOutputPin("Result", Type::Bool)};
constexpr RigNodePin GetPins[] = {ValuesPin, RigInputPin("Index", Type::Int), AnyResultPin};
constexpr RigNodePin FindPins[] = {ValuesPin, AnyInputPin("Value"),
                                   RigOutputPin("Index", Type::Int),
                                   RigOutputPin("Found", Type::Bool)};
constexpr RigNodePin SlicePins[] = {ValuesPin, RigInputPin("Start", Type::Int),
                                    RigInputPin("Count", Type::Int, 1), ResultsPin};
constexpr RigNodePin CopyPins[] = {ValuesPin, ResultsPin};
constexpr RigNodePin PairPins[] = {RigArrayPin(AnyInputPin("A")), RigArrayPin(AnyInputPin("B")),
                                   ResultsPin};

Result<void> DescribeMakePins(nodegraph::NodePropertyReader& properties,
                              RigNodePinList& pins) noexcept {
    auto count = ReadRigPinCount(properties);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    for (uint32 index = 0; index < count.Value(); ++index) {
        auto key = pins.NumberedKey("Value", index);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        if (auto added = pins.Add(AnyInputPin(key.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void EvaluateMake(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const uint32 count = static_cast<uint32>(inputs.Size());
    if (!SpendItems(context, outputs[0].Type(), count) || !context.Resize(outputs[0], count)) {
        return;
    }

    for (uint32 index = 0; index < count; ++index) {
        MoveItems(outputs[0].Type(), outputs[0].Item(index), inputs[index].Data(), 1);
    }
}

void EvaluateLength(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<int32>() = static_cast<int32>(inputs[0].AsArray().Count());
}

void EvaluateIsEmpty(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<bool>() = inputs[0].AsArray().Count() == 0;
}

void EvaluateGet(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const RigArray& values = inputs[0].AsArray();
    uint32 index = 0;
    if (ResolveIndex(context, inputs[1].Get<int32>(), values.Count(), index)) {
        MoveItems(values.Type(), outputs[0].Data(), values.At(index), 1);
    }
}

void EvaluateFind(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const RigArray& values = inputs[0].AsArray();
    outputs[0].Get<int32>() = -1;
    uint32 index = 0;
    while (index < values.Count() &&
           !AreRigValuesEqual(context, values.Type(), values.At(index), inputs[1].Data())) {
        ++index;
    }

    if (index < values.Count()) {
        outputs[0].Get<int32>() = static_cast<int32>(index);
        outputs[1].Get<bool>() = true;
    }

    (void)context.Spend(index);
}

void EvaluateSlice(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const RigArray& values = inputs[0].AsArray();
    const int32 start = inputs[1].Get<int32>();
    const int32 wanted = math::Max(inputs[2].Get<int32>(), 0);
    uint32 first = values.Count();
    // 끝에서 시작하면 남은 것이 없을 뿐 틀린 번호가 아니다.
    if (start != static_cast<int32>(first) &&
        !ResolveIndex(context, start, values.Count(), first)) {
        return;
    }

    const uint32 count = math::Min(static_cast<uint32>(wanted), values.Count() - first);
    if (SpendItems(context, values.Type(), count) && context.Resize(outputs[0], count)) {
        MoveItems(outputs[0], 0, values, first, count);
    }
}

void EvaluateReversed(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    const RigArray& values = inputs[0].AsArray();
    if (context.Spend(values.Count()) && context.Resize(outputs[0], values.Count())) {
        ReverseItems(outputs[0], values);
    }
}

void EvaluateJoin(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const RigArray& first = inputs[0].AsArray();
    const RigArray& second = inputs[1].AsArray();
    const uint32 count = first.Count() + second.Count();
    if (SpendItems(context, first.Type(), count) && context.Resize(outputs[0], count)) {
        MoveItems(outputs[0], 0, first, 0, first.Count());
        MoveItems(outputs[0], first.Count(), second, 0, second.Count());
    }
}

// 결과의 끝에 값을 하나씩 더한다. 결과는 가장 길 때의 길이로 미리 늘려 둔다.
struct ResultWriter {
    const RigValueSlot& results;
    uint32 count = 0;

    void Add(const RigArray& values, uint32 index) noexcept {
        MoveItems(results, count, values, index, 1);
        ++count;
    }
};

void EvaluateUnique(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const RigArray& values = inputs[0].AsArray();
    if (values.Count() == 0 || !context.Spend(values.Count())) {
        return;
    }

    const Span<uint32> slots = context.Scratch<uint32>(RigValueSet::SlotCount(values.Count()));
    if (slots.IsEmpty() || !context.Resize(outputs[0], values.Count())) {
        return;
    }

    RigValueSet seen(context, values, slots);
    ResultWriter writer{outputs[0]};
    for (uint32 index = 0; index < values.Count(); ++index) {
        if (seen.FindOrAdd(index) == RigValueSet::None) {
            writer.Add(values, index);
        }
    }

    (void)context.Resize(outputs[0], writer.count);
}

// 두 배열의 표를 만들고 한쪽에만 있거나 양쪽에 있는 것을 고른다. 겹친 것은 처음 것만 남긴다.
enum class PairKind : uint8 {
    Both,
    OnlyFirst,
    EitherAlone
};

template <PairKind Kind>
void EvaluatePair(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const RigArray& first = inputs[0].AsArray();
    const RigArray& second = inputs[1].AsArray();
    const uint32 total = first.Count() + second.Count();
    if (total == 0 || !context.Spend(total)) {
        return;
    }

    const uint32 firstSlots = RigValueSet::SlotCount(first.Count());
    const uint32 secondSlots = RigValueSet::SlotCount(second.Count());
    const Span<uint32> slots = context.Scratch<uint32>(firstSlots + secondSlots);
    // 양쪽이 모두 한도에 가까우면 결과는 짧아도 미리 늘린 길이가 한도를 넘는다. 먼저 세고 늘린다.
    if (slots.IsEmpty()) {
        return;
    }

    const auto select = [&](auto&& add) noexcept {
        RigValueSet seen(context, first, slots.Left(firstSlots));
        RigValueSet other(context, second, slots.Slice(firstSlots, secondSlots));
        other.AddAll();
        for (uint32 index = 0; index < first.Count(); ++index) {
            const bool isShared = other.Find(first.At(index)) != RigValueSet::None;
            if (seen.FindOrAdd(index) == RigValueSet::None &&
                isShared == (Kind == PairKind::Both)) {
                add(first, index);
            }
        }

        if constexpr (Kind == PairKind::EitherAlone) {
            // first의 표는 모두 찼다. second에서 처음 나온 것은 표의 번호가 자기 번호다.
            for (uint32 index = 0; index < second.Count(); ++index) {
                const uint32 kept = other.Find(second.At(index));
                if ((kept == index || kept == RigValueSet::None) &&
                    seen.Find(second.At(index)) == RigValueSet::None) {
                    add(second, index);
                }
            }
        }
    };
    uint32 count = 0;
    select([&count](const RigArray&, uint32) noexcept { ++count; });
    if (context.Resize(outputs[0], count)) {
        ResultWriter writer{outputs[0]};
        select([&writer](const RigArray& values, uint32 index) noexcept {
            writer.Add(values, index);
        });
    }
}

constexpr StringView Category = "Array";

constexpr RigNodeType Get(StringView key, StringView displayName, Span<const RigNodePin> pins,
                          RigEvaluateFn evaluate, StringView keywords,
                          StringView tooltip) noexcept {
    return PureAnyNode(key, displayName, Category, pins, ArrayTypes, evaluate, keywords, tooltip);
}

constexpr RigNodeType MakeNode() noexcept {
    RigNodeType type = Get("Rig.Array.Make", "Make Array", MakePins, &EvaluateMake,
                           "Create List New", "Returns an array of the connected values.");
    type.properties = &GeneratedType<RigPinCountProperties>::Schema;
    type.describePins = &DescribeMakePins;
    return type;
}

constexpr RigNodeType Nodes[] = {
    MakeNode(),
    Get("Rig.Array.Length", "Array Length", LengthPins, &EvaluateLength, "Num Count Size",
        "Returns the number of items."),
    Get("Rig.Array.IsEmpty", "Is Array Empty", IsEmptyPins, &EvaluateIsEmpty, "Num Zero",
        "Returns true when the array has no items."),
    Get("Rig.Array.GetAtIndex", "Get At Index", GetPins, &EvaluateGet, "At Item Element []",
        "Returns one item. A negative index counts from the end, so -1 is the last item. Index - 1 "
        "in the first pass of a loop is the last item too."),
    Get("Rig.Array.Find", "Find In Array", FindPins, &EvaluateFind, "Index Of Contains Search",
        "Returns the index of the first item that equals the value. Index is -1 and Found is false "
        "when there is none."),
    Get("Rig.Array.Slice", "Slice", SlicePins, &EvaluateSlice, "Sub Array Part Range",
        "Returns Count items from Start. Items past the end are left out. A negative start counts "
        "from the end."),
    Get("Rig.Array.ReversedCopy", "Reversed Copy", CopyPins, &EvaluateReversed, "Reverse Flip",
        "Returns the items in the opposite order."),
    Get("Rig.Array.Join", "Join Arrays", PairPins, &EvaluateJoin, "Append Concat Merge Union +",
        "Returns the items of A followed by the items of B."),
    Get("Rig.Array.Unique", "Unique", CopyPins, &EvaluateUnique, "Distinct Duplicate Set",
        "Returns the items without repeats, in the order of their first appearance."),
    Get("Rig.Array.Intersection", "Intersection", PairPins, &EvaluatePair<PairKind::Both>,
        "Common Both And Set", "Returns the items of A that are also in B, without repeats."),
    Get("Rig.Array.Exclude", "Exclude", PairPins, &EvaluatePair<PairKind::OnlyFirst>,
        "Subtract Remove Difference Without Set",
        "Returns the items of A that are not in B, without repeats."),
    Get("Rig.Array.Difference", "Difference", PairPins, &EvaluatePair<PairKind::EitherAlone>,
        "Symmetric Xor Set",
        "Returns the items that are in only one of the arrays, without repeats. The items of A "
        "come first. Use Exclude to take B away from A."),
};

} // namespace

} // namespace array_rig_nodes_file

Span<const RigNodeType> ArrayNodes() noexcept {
    return array_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
