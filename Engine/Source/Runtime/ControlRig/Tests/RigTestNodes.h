#pragma once

#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigSettingsReader.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphDocument.generated.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

namespace rocks::rig_test {

// 프로그램의 시험이 쓰는 노드들이다.

inline constexpr RigNodePin AddPins[] = {
    RigInputPin("A", RigValueType::Float),
    RigInputPin("B", RigValueType::Float),
    RigOutputPin("Result", RigValueType::Float),
};

inline void EvaluateAdd(RigNodeContext&, const void*, Span<const RigValueView> inputs,
                        Span<const RigValueSlot> outputs) noexcept {
    outputs[0].Get<double>() = inputs[0].Get<double>() + inputs[1].Get<double>();
}

inline constexpr RigNodePin LessPins[] = {
    RigInputPin("A", RigValueType::Float),
    RigInputPin("B", RigValueType::Float),
    RigOutputPin("Result", RigValueType::Bool),
};

inline void EvaluateLess(RigNodeContext&, const void*, Span<const RigValueView> inputs,
                         Span<const RigValueSlot> outputs) noexcept {
    outputs[0].Get<bool>() = inputs[0].Get<double>() < inputs[1].Get<double>();
}

// 배열 끝에 값을 더한다. 시험은 실행한 차례를 변수 배열에 이것으로 적는다.
inline constexpr RigNodePin AppendPins[] = {
    RigExecuteInputPin(),
    RigArrayPin(RigInOutPin("Values", RigValueType::Float)),
    RigInputPin("Value", RigValueType::Float),
    RigExecuteOutputPin(),
};

inline void ExecuteAppend(RigExecutionContext& context, const void*,
                          Span<const RigValueView> inputs,
                          Span<const RigValueSlot> outputs) noexcept {
    const uint32 count = outputs[0].AsArray().Count();
    if (context.Resize(outputs[0], count + 1)) {
        outputs[0].Values<double>()[count] = inputs[0].Get<double>();
    }
}

inline constexpr RigNodePin ResizePins[] = {
    RigExecuteInputPin(),
    RigArrayPin(RigInOutPin("Values", RigValueType::Float)),
    RigInputPin("Count", RigValueType::Int),
    RigExecuteOutputPin(),
};

inline void ExecuteResize(RigExecutionContext& context, const void*,
                          Span<const RigValueView> inputs,
                          Span<const RigValueSlot> outputs) noexcept {
    (void)context.Resize(outputs[0], static_cast<uint32>(inputs[0].Get<int32>()));
}

// 이어서 실행한 횟수를 낸다.
struct CountState {
    int32 count = 0;
    uint8 filler[60] = {};
};

inline constexpr RigNodePin CountPins[] = {
    RigExecuteInputPin(),
    RigOutputPin("Count", RigValueType::Float),
    RigOutputPin("IsFirst", RigValueType::Bool),
    RigExecuteOutputPin(),
};

inline void ExecuteCount(RigExecutionContext& context, const void*, Span<const RigValueView>,
                         Span<const RigValueSlot> outputs) noexcept {
    CountState& state = context.State<CountState>();
    CHECK(!context.IsFirstRun() || state.count == 0);
    ++state.count;
    outputs[0].Get<double>() = state.count;
    outputs[1].Get<bool>() = context.IsFirstRun();
}

// ExecuteCount와 같지만 상태를 기억으로 쓴다. 기억이 없으면 Count가 -1이다.
inline void ExecuteCacheCount(RigExecutionContext& context, const void*, Span<const RigValueView>,
                              Span<const RigValueSlot> outputs) noexcept {
    CountState* const state = context.Cache<CountState>();
    CHECK(state != nullptr || context.IsFirstRun());
    CHECK(state == nullptr || !context.IsFirstRun() || state->count == 0);
    outputs[0].Get<double>() = state != nullptr ? ++state->count : -1;
    outputs[1].Get<bool>() = context.IsFirstRun();
}

struct HistoryState {
    int32 count = 0;
};

inline constexpr RigNodePin HistoryPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Count", RigValueType::Int),
    RigInputPin("Owner", RigValueType::Int),
    RigOutputPin("Last", RigValueType::Float),
    RigOutputPin("Runs", RigValueType::Float),
    RigExecuteOutputPin(),
};

// Count개를 기억하고 실행할 때마다 하나씩 올린다. Last는 마지막 원소이고, 기억이 없으면 -1이다.
// Runs는 State가 센 것이다.
inline void ExecuteHistory(RigExecutionContext& context, const void*,
                           Span<const RigValueView> inputs,
                           Span<const RigValueSlot> outputs) noexcept {
    const usize count = static_cast<usize>(inputs[0].Get<int32>());
    bool isNew = false;
    const Span<double> values =
        context.History<double>(count, static_cast<uint64>(inputs[1].Get<int32>()), isNew);
    HistoryState* const state = context.Cache<HistoryState>();
    CHECK(values.Size() == count || (values.IsEmpty() && isNew));
    CHECK(isNew || !context.IsFirstRun());
    CHECK(!isNew || state == nullptr || state->count == 0);
    bool isSame = true;
    for (double& value : values) {
        isSame = isSame && value == (isNew ? 0.0 : values[0] - (&value == values.Data() ? 0 : 1));
        ++value;
    }

    CHECK(isSame);
    outputs[0].Get<double>() = values.IsEmpty() ? -1.0 : values[values.Size() - 1];
    outputs[1].Get<double>() = state != nullptr ? ++state->count : 0;
}

inline constexpr RigNodePin PlacePins[] = {
    RigExecuteInputPin(),
    RigInputPin("Item", RigValueType::Element),
    RigInputPin("Place", RigValueType::Vec3),
    RigExecuteOutputPin(),
};

inline void ExecutePlace(RigExecutionContext& context, const void*, Span<const RigValueView> inputs,
                         Span<const RigValueSlot>) noexcept {
    const uint32 bone = context.FindElement(inputs[0], RigElementKind::Bone);
    if (bone != RigHierarchy::NoElement) {
        const Transform3d place(Quatd::Identity(), inputs[1].Get<Vec3d>(), Vec3d::One());
        CHECK(context.Hierarchy().SetTransform(bone, place, RigSpace::Global));
    }
}

inline constexpr RigNodePin ReadPlacePins[] = {
    RigInputPin("Item", RigValueType::Element),
    RigOutputPin("Place", RigValueType::Vec3),
};

inline void EvaluateReadPlace(RigNodeContext& context, const void*, Span<const RigValueView> inputs,
                              Span<const RigValueSlot> outputs) noexcept {
    const uint32 element = context.FindElement(inputs[0]);
    if (element != RigHierarchy::NoElement) {
        outputs[0].Get<Vec3d>() =
            context.Hierarchy().Transform(element, RigSpace::Global).translation;
    }
}

// Error번 오류를 알린다. 음수면 알리지 않는다. 알린 뒤에 7을 쓴다(Writes가 참일 때).
inline constexpr RigNodePin FailPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Error", RigValueType::Int),
    RigInputPin("Writes", RigValueType::Bool),
    RigOutputPin("Result", RigValueType::Float),
    RigExecuteOutputPin(),
};

inline void ExecuteFail(RigExecutionContext& context, const void*, Span<const RigValueView> inputs,
                        Span<const RigValueSlot> outputs) noexcept {
    CHECK(outputs[0].Get<double>() == 0.0);
    if (inputs[0].Get<int32>() >= 0) {
        context.Fail(static_cast<RigNodeError>(inputs[0].Get<int32>()));
    }

    if (inputs[1].Get<bool>()) {
        outputs[0].Get<double>() = 7.0;
    }
}

// 고른 타입의 값을 그대로 낸다.
inline constexpr RigNodePin PassPins[] = {
    RigAnyPin("Value", RigPinDirection::Input),
    RigAnyPin("Result", RigPinDirection::Output),
};

inline constexpr RigValueType PassTypes[] = {
    RigValueType::Bool,      RigValueType::Float, RigValueType::Vec3,
    RigValueType::Transform, RigValueType::Name,
};

inline void EvaluatePass(RigNodeContext&, const void*, Span<const RigValueView> inputs,
                         Span<const RigValueSlot> outputs) noexcept {
    platform::MemoryCopy(outputs[0].Data(), inputs[0].Data(),
                         RigValueLayoutOf(inputs[0].Type()).size);
}

inline constexpr RigNodePin PassArrayPins[] = {
    RigArrayPin(RigAnyPin("Values", RigPinDirection::Input)),
    RigArrayPin(RigAnyPin("Results", RigPinDirection::Output)),
};

inline void EvaluatePassArray(RigNodeContext& context, const void*, Span<const RigValueView> inputs,
                              Span<const RigValueSlot> outputs) noexcept {
    CHECK(outputs[0].AsArray().Count() == 0);
    (void)context.Copy(inputs[0].AsArray(), outputs[0]);
}

// 속성에서 핀과 설정이 나오는 노드다. order가 입력의 수이고, 결과는 입력의 합에 설정의 배열의 합을
// 더한 것이다.
struct SumSettings {
    Span<double> extra;
    Name name;
};

inline Result<void> DescribeSumPins(nodegraph::NodePropertyReader& properties,
                                    RigNodePinList& pins) noexcept {
    auto count = properties.ReadInteger("order", 0);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    for (uint32 index = 0; index < count.Value(); ++index) {
        auto key = pins.NumberedKey("Item", index);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        if (auto added = pins.Add(RigInputPin(key.Value(), RigValueType::Float)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

inline Result<void> ReadSumSettings(RigSettingsReader& reader, SumSettings& out) noexcept {
    auto count = reader.Properties().ReadInteger("order", 0);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (count.Value() < 0 || count.Value() > static_cast<int64>(RigNodePinList::MaxPins)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto name = reader.ReadName("fromPin");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto extra = reader.NewArray<double>(static_cast<usize>(count.Value()));
    if (!extra) {
        return Result<void>::Failure(extra.Error());
    }

    for (double& value : extra.Value()) {
        value = 100.0;
    }

    out.extra = extra.Value();
    out.name = name.Value();
    return Result<void>::Success();
}

inline constexpr RigNodePin SumPins[] = {
    RigOutputPin("Result", RigValueType::Float),
    RigOutputPin("Name", RigValueType::Name),
};

inline void EvaluateSum(RigNodeContext&, const void* settings, Span<const RigValueView> inputs,
                        Span<const RigValueSlot> outputs) noexcept {
    const SumSettings& values = *static_cast<const SumSettings*>(settings);
    double sum = 0.0;
    for (const RigValueView& input : inputs) {
        sum += input.Get<double>();
    }

    for (const double extra : values.extra) {
        sum += extra;
    }

    outputs[0].Get<double>() = sum;
    outputs[1].Get<Name>() = values.name;
}

// 만들기 이벤트에서만 되는 노드다. 이름은 Item의 것이다.
inline constexpr RigNodePin AddBonePins[] = {
    RigExecuteInputPin(),
    RigInputPin("Item", RigValueType::Name),
    RigExecuteOutputPin(),
};

inline void ExecuteAddBone(RigExecutionContext& context, const void*,
                           Span<const RigValueView> inputs, Span<const RigValueSlot>) noexcept {
    if (RigHierarchyBuilder* const builder = context.Builder()) {
        CHECK(builder->AddBone(inputs[0].Get<Name>(), RigHierarchy::NoElement,
                               Transform3d::Identity()));
    }
}

// 결과가 둘이고 읽기만 하는 배열이 있는 노드다. 자리가 겹치는지 보는 시험이 쓴다.
inline constexpr RigNodePin SplitPins[] = {
    RigExecuteInputPin(),
    RigArrayPin(RigInOutPin("Values", RigValueType::Float)),
    RigArrayPin(RigInputPin("More", RigValueType::Float)),
    RigInputPin("Value", RigValueType::Float),
    RigOutputPin("First", RigValueType::Float),
    RigOutputPin("Second", RigValueType::Float),
    RigExecuteOutputPin(),
};

inline void ExecuteSplit(RigExecutionContext&, const void*, Span<const RigValueView>,
                         Span<const RigValueSlot>) noexcept {
}

inline RigNodeType PureNode(StringView key, Span<const RigNodePin> pins,
                            RigEvaluateFn evaluate) noexcept {
    RigNodeType type;
    type.key = key;
    type.pins = pins;
    type.evaluate = evaluate;
    type.displayName = key;
    return type;
}

inline RigNodeType ExecutionNode(StringView key, Span<const RigNodePin> pins,
                                 RigExecuteFn execute) noexcept {
    RigNodeType type = PureNode(key, pins, nullptr);
    type.kind = RigNodeKind::Execution;
    type.execute = execute;
    return type;
}

inline RigNodeType SumNode() noexcept {
    RigNodeType type = PureNode("Test.Sum", SumPins, &EvaluateSum);
    type.properties = &GeneratedType<nodegraph::GraphEdge>::Schema;
    type.describePins = &DescribeSumPins;
    type.settingsSize = sizeof(SumSettings);
    type.settingsAlign = alignof(SumSettings);
    type.readSettings = &ReadRigSettings<SumSettings, &ReadSumSettings>;
    return type;
}

inline void RegisterTestNodes(RigNodeRegistry& nodes) noexcept {
    const auto add = [&nodes](const RigNodeType& type) noexcept {
        CHECK(nodes.Register(type, ModuleLease()));
    };
    add(PureNode("Test.Add", AddPins, &EvaluateAdd));
    add(PureNode("Test.Less", LessPins, &EvaluateLess));
    add(ExecutionNode("Test.Append", AppendPins, &ExecuteAppend));
    add(ExecutionNode("Test.Resize", ResizePins, &ExecuteResize));
    add(ExecutionNode("Test.Place", PlacePins, &ExecutePlace));
    add(PureNode("Test.ReadPlace", ReadPlacePins, &EvaluateReadPlace));
    add(ExecutionNode("Test.Fail", FailPins, &ExecuteFail));
    add(ExecutionNode("Test.AddBone", AddBonePins, &ExecuteAddBone));
    add(ExecutionNode("Test.Split", SplitPins, &ExecuteSplit));
    add(SumNode());
    RigNodeType count = ExecutionNode("Test.Count", CountPins, &ExecuteCount);
    count.stateSize = sizeof(CountState);
    count.stateAlign = alignof(CountState);
    add(count);
    RigNodeType kept = count;
    kept.key = "Test.KeptCount";
    kept.stateUse = RigStateUse::Kept;
    add(kept);
    RigNodeType cache = count;
    cache.key = "Test.CacheCount";
    cache.stateUse = RigStateUse::Cache;
    cache.execute = &ExecuteCacheCount;
    add(cache);
    RigNodeType history = ExecutionNode("Test.History", HistoryPins, &ExecuteHistory);
    history.stateSize = sizeof(HistoryState);
    history.stateAlign = alignof(HistoryState);
    add(history);
    RigNodeType keptHistory = history;
    keptHistory.key = "Test.KeptHistory";
    keptHistory.stateUse = RigStateUse::Kept;
    add(keptHistory);
    RigNodeType cacheHistory = history;
    cacheHistory.key = "Test.CacheHistory";
    cacheHistory.stateUse = RigStateUse::Cache;
    add(cacheHistory);
    RigNodeType pass = PureNode("Test.Pass", PassPins, &EvaluatePass);
    pass.anyTypes = PassTypes;
    add(pass);
    RigNodeType passArray = PureNode("Test.PassArray", PassArrayPins, &EvaluatePassArray);
    passArray.anyTypes = PassTypes;
    add(passArray);
}

} // namespace rocks::rig_test
