#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Move.h>

#include "ExchangeRigAssembly.h"
#include "ExchangeRigNodeTraits.h"

// 반복의 출력을 몸통 밖에서 읽는 값이다(Docs/Design/UnrealExchange 28.7절). UE의 출력은 반복이 끝난
// 뒤에도 메모리에 남고, 끝내면서 바뀌는 것도 있다. 그 값을 숨은 변수에 담아 둔다.
//
//               | 정상으로 끝나면 | Break로 끝나면        | 한 번도 돌지 않으면
//   For Loop    | Index = Count   | 멈춘 번호             | Index = 0
//   For Each    | Index = 길이    | 다음 번호와 다음 원소 | Index = 0, Element는 앞 값
//   Pose Loop   | Index = 길이    | 멈춘 번호와 항목      | Index = 0
//               | 항목은 기본값   |                       | 항목은 기본값
//
// 몸통의 첫머리에서 "이 바퀴가 정상으로 끝나면 남을 값"을 적고, Break 앞에서 고친다. 반복까지 가지
// 않은 프레임에는 앞 프레임의 값이 남는다.
namespace rocks::exchange_detail {

namespace exchange_rig_loop_results {

constexpr StringView IndexPin = "Index";
constexpr StringView RatioPin = "Ratio";
constexpr StringView ElementPin = "Element";
constexpr StringView ArrayPin = "Array";

// Pose Loop가 항목마다 내는 핀이다.
constexpr StringView PoseParts[] = {"Item", "GlobalTransform", "LocalTransform", "CurveValue"};

bool IsPosePart(StringView type, StringView pin) noexcept {
    bool isFound = false;
    for (const StringView part : PoseParts) {
        isFound = isFound || part == pin;
    }

    return isFound && type == "RigUnit_PoseLoop";
}

} // namespace exchange_rig_loop_results

bool ExchangeRigAssembly::IsLoopResult(const ExchangeRigPinPlace& place) const noexcept {
    using namespace exchange_rig_loop_results;

    const StringView name = source_.Pins()[place.pin].name;
    const ExchangeRigSourceNode& node = source_.Nodes()[place.node];
    return ((name == IndexPin || name == RatioPin || name == ElementPin) &&
            IsExchangeRigLoop(node)) ||
           IsPosePart(ExchangeRigTypeName(node), name);
}

Result<uint32> ExchangeRigAssembly::ReadLoopResult(uint32 pin, uint32 node) noexcept {
    if (const uint32* const found = loopResults_.Find(pin)) {
        return Result<uint32>::Success(uint32(*found));
    }

    const ExchangeRigOwner owner = draft_.Owner();
    const uint32 current = node_;
    const uint32 reader = reader_;
    Begin(node);
    auto made = MakeLoopResult(pin);
    node_ = current;
    reader_ = reader;
    draft_.SetOwner(owner);
    if (made) {
        if (auto kept = loopResults_.Insert(pin, made.Value()); !kept) {
            return Result<uint32>::Failure(kept.Error());
        }
    }

    return made;
}

Result<uint32> ExchangeRigAssembly::MakeLoopResult(uint32 pin) noexcept {
    using namespace exchange_rig_loop_results;
    using Made = Result<uint32>;

    ExchangeRigTypeRef type;
    Array<ExchangeRigTypeRef> cells(allocator_);
    const bool isTyped = ExchangeRigTypeRef::Read(source_.Pins()[pin].json, type);
    const uint32 value = outputs_[pin];
    if (entries_[node_].node == ExchangeRigNone || !isTyped || value == ExchangeRigNone) {
        return expressions_.Lost(type, StringView());
    }

    const auto isKnown = types_.CellTypes(type, cells);
    if (!isKnown) {
        return Made::Failure(isKnown.Error());
    }

    const ExchangeRigPort entry = entries_[node_];
    const auto body = draft_.Port(entry.node, "Body");
    if (!body) {
        return Made::Failure(body.Error());
    }

    const bool isEach = ExchangeRigTypeName(Node()) == "RigVMDispatch_ArrayIterator";
    const StringView name = source_.Pins()[pin].name;
    const bool isIndex = name == IndexPin;
    const bool isElement = name == ElementPin;
    const bool isPosePart = IsPosePart(ExchangeRigTypeName(Node()), name);

    // 이 반복을 멈추는 노드들이다.
    Array<uint32> breaks(allocator_);
    for (uint32 node = 0; node < source_.Nodes().Size(); ++node) {
        if (ExchangeRigTypeName(source_.Nodes()[node]) == "RigVMFunction_BreakFromLoop" &&
            order_.Loop(node) == node_ && entries_[node].node != ExchangeRigNone) {
            if (auto kept = breaks.TryPushBack(node); !kept) {
                return Made::Failure(kept.Error());
            }
        }
    }

    const bool changesAtBreak = isEach ? isElement : isIndex || isPosePart;
    const bool needsNext = isIndex || (isElement && !breaks.IsEmpty());
    auto next = needsNext ? AddNextIndex({"int32", StringView(), false}) : Made::Success(uint32(0));
    if (!next) {
        return next;
    }

    Array<uint32> getters(allocator_);
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        const auto variable = AddHidden(name, cells[cell]);
        auto part = variable ? expressions_.Cell(value, cell) : Made::Failure(variable.Error());
        if (!part) {
            return part;
        }

        const uint32 kept = isIndex ? next.Value() : (isPosePart ? ExchangeRigNone : part.Value());
        auto done = isElement
                        ? Result<void>::Success()
                        : WriteHidden(variable.Value(), cells[cell], ExchangeRigNone, entry, true);
        done = done ? WriteHidden(variable.Value(), cells[cell], kept, body.Value(), false)
                    : Move(done);
        if (done && changesAtBreak && !breaks.IsEmpty()) {
            const auto last = isElement
                                  ? AddNextElement(cell, next.Value(), part.Value(), cells[cell])
                                  : Made::Success(uint32(part.Value()));
            done = last ? Result<void>::Success() : Result<void>::Failure(last.Error());
            for (const uint32 node : breaks) {
                done = done ? WriteHidden(variable.Value(), cells[cell], last.Value(),
                                          entries_[node], true)
                            : Move(done);
            }
        }

        auto getter =
            done ? ReadHidden(variable.Value(), cells[cell]) : Made::Failure(done.Error());
        if (!getter) {
            return getter;
        }

        if (auto added = getters.TryPushBack(getter.Value()); !added) {
            return Made::Failure(added.Error());
        }
    }

    return expressions_.Compose(type, getters.View());
}

Result<ExchangeRigPort> ExchangeRigAssembly::AddNumber(RigValueType type, double number) noexcept {
    auto constant = expressions_.AddConstantNode(RigPinTypeOf(type, false));
    if (!constant) {
        return constant;
    }

    ControlRigValue value(allocator_);
    auto done = value.numbers.TryPushBack(number);
    done = done ? draft_.SetValue(constant.Value(), value) : Move(done);
    return done ? draft_.Port(constant.Value().node, "Result")
                : Result<ExchangeRigPort>::Failure(done.Error());
}

Result<uint32> ExchangeRigAssembly::AddNextIndex(const ExchangeRigTypeRef& type) noexcept {
    const auto one = AddNumber(RigValueType::Int, 1.0);
    const auto sum = one ? Add("Rig.Math.Add") : Result<uint32>::Failure(one.Error());
    const auto right =
        sum ? draft_.Port(sum.Value(), "B") : Result<ExchangeRigPort>::Failure(sum.Error());
    if (!right) {
        return Result<uint32>::Failure(right.Error());
    }

    auto done = draft_.Connect(entries_[node_].node, "Index", sum.Value(), "A");
    done = done ? draft_.Connect(one.Value(), right.Value()) : Move(done);
    return done ? Value(sum.Value(), "Result", type) : Result<uint32>::Failure(done.Error());
}

Result<uint32> ExchangeRigAssembly::AddNextElement(uint32 cell, uint32 nextIndex, uint32 element,
                                                   const ExchangeRigTypeRef& type) noexcept {
    using namespace exchange_rig_loop_results;

    // Next < 길이 ? Array[Next] : Element
    const auto length = Add("Rig.Array.Length");
    const auto isInside = length ? Add("Rig.Logic.Less") : Result<uint32>::Failure(length.Error());
    const auto item =
        isInside ? Add("Rig.Array.GetAtIndex") : Result<uint32>::Failure(isInside.Error());
    auto chosen = item ? Add(ControlRigIfNodeKey) : Result<uint32>::Failure(item.Error());
    if (!chosen) {
        return chosen;
    }

    const auto place = [&](uint32 expression, uint32 made, StringView port) noexcept {
        const auto target = draft_.Port(made, port);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        Placement placement;
        placement.node = node_;
        placement.expression = expression;
        placement.target = target.Value();
        return placements_.TryPushBack(placement);
    };
    auto itemValue = Value(item.Value(), "Result", type);
    if (!itemValue) {
        return itemValue;
    }

    auto done = Input(ArrayPin, length.Value(), "Values");
    done = done ? Input(ArrayPin, item.Value(), "Values", cell) : Move(done);
    done = done ? place(nextIndex, item.Value(), "Index") : Move(done);
    done = done ? place(nextIndex, isInside.Value(), "A") : Move(done);
    done = done ? draft_.Connect(length.Value(), "Length", isInside.Value(), "B") : Move(done);
    done =
        done ? draft_.Connect(isInside.Value(), "Result", chosen.Value(), "Condition") : Move(done);
    done = done ? place(itemValue.Value(), chosen.Value(), "True") : Move(done);
    done = done ? place(element, chosen.Value(), "False") : Move(done);
    return done ? Value(chosen.Value(), "Result", type) : Result<uint32>::Failure(done.Error());
}

} // namespace rocks::exchange_detail
