#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigValueTraits.h>
#include <Platform/Memory.h>

// 배열 노드를 번호의 목록으로 적은 단순한 모형과 견준다(Docs/Design/ControlRig 10.6절과 10.11절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_array_node_tests_file {

namespace {

using Type = RigValueType;

// 모형의 배열이다. 원소는 PoolValue의 번호다.
struct List {
    static constexpr uint32 MaxCount = 400;

    void Add(uint32 value) noexcept {
        REQUIRE(count < MaxCount);
        values[count++] = value;
    }

    void Insert(uint32 index, uint32 value) noexcept {
        Add(value);
        for (uint32 place = count - 1; place > index; --place) {
            values[place] = values[place - 1];
        }

        values[index] = value;
    }

    bool Has(uint32 value) const noexcept {
        return Find(value) >= 0;
    }

    int32 Find(uint32 value) const noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (values[index] == value) {
                return static_cast<int32>(index);
            }
        }

        return -1;
    }

    void AddNew(uint32 value) noexcept {
        if (!Has(value)) {
            Add(value);
        }
    }

    uint32 values[MaxCount];
    uint32 count = 0;
};

// 번호마다 다른 값이다. 0번은 타입의 기본값이다.
uint32 PoolSize(Type type) noexcept {
    return type == Type::Bool ? 2 : type == Type::Name || type == Type::Element ? 3 : 40;
}

void PoolNumbers(Type type, uint32 value, double* numbers) noexcept {
    for (uint32 index = 0; index < RigPinDefault::MaxNumbers; ++index) {
        numbers[index] = 0.0;
    }

    if (type == Type::Element) {
        numbers[0] = static_cast<double>(RigElementKind::Bone);
        numbers[1] = value;
        return;
    }

    if (value == 0) {
        const RigPinDefault initial =
            RigPinDefaultAs(RigAnyPin("Value", RigPinDirection::Input), type);
        // 회전과 변환의 기본값은 0이 아니다.
        const uint32 count = RigNodeProbe::NumberCountOf(type);
        if (type == Type::Quaternion) {
            numbers[3] = 1.0;
        } else if (type == Type::Transform) {
            numbers[3] = numbers[7] = numbers[8] = numbers[9] = 1.0;
        } else {
            platform::MemoryCopy(numbers, initial.numbers, count * sizeof(double));
        }

        return;
    }

    // 마지막 성분만 다른 값도 다른 값이다.
    const uint32 count = RigNodeProbe::NumberCountOf(type);
    numbers[0] = count > 1 ? value % 2 : value;
    numbers[count - 1] = value;
}

template <typename T>
bool IsSame(const void* left, const void* right) noexcept {
    return *static_cast<const T*>(left) == *static_cast<const T*>(right);
}

// 노드 하나를 여러 번 돌리며 모형과 견준다.
struct ArrayBench : RigNodeProbe {
    ArrayBench(StringView key, Type any, uint32 valueCount = 0) noexcept
        : RigNodeProbe(key, any, valueCount), type(any) {
    }

    bool Holds(Type valueType, const void* data, uint32 value) noexcept {
        alignas(MaxRigValueAlignment) uint8 expected[MaxRigValueSize];
        double numbers[RigPinDefault::MaxNumbers];
        PoolNumbers(valueType, value, numbers);
        (void)WriteValue(valueType, numbers, expected);
        if (valueType == Type::Name) {
            return IsSame<Name>(data, expected);
        }

        if (valueType == Type::Element) {
            return static_cast<const RigElementRef*>(data)->key ==
                   static_cast<const RigElementRef*>(static_cast<const void*>(expected))->key;
        }

        double found[RigPinDefault::MaxNumbers] = {};
        double wanted[RigPinDefault::MaxNumbers] = {};
        const uint32 count = ReadValue(valueType, data, found);
        (void)ReadValue(valueType, expected, wanted);
        bool isSame = true;
        for (uint32 index = 0; index < count; ++index) {
            isSame = isSame && found[index] == wanted[index];
        }

        return isSame;
    }

    void Write(const RigValueSlot& slot, uint32 value) noexcept {
        double numbers[RigPinDefault::MaxNumbers];
        PoolNumbers(slot.Type(), value, numbers);
        (void)WriteValue(slot.Type(), numbers, slot.Data());
    }

    void Write(const RigValueSlot& slot, const List& list) noexcept {
        CHECK(slot.Resize(list.count));
        double numbers[RigPinDefault::MaxNumbers];
        for (uint32 index = 0; index < list.count; ++index) {
            PoolNumbers(slot.Type(), list.values[index], numbers);
            (void)WriteValue(slot.Type(), numbers, slot.Item(index));
        }
    }

    bool Holds(const RigValueSlot& slot, const List& list) noexcept {
        bool isSame = slot.AsArray().Count() == list.count;
        for (uint32 index = 0; isSame && index < list.count; ++index) {
            isSame = Holds(slot.Type(), slot.AsArray().At(index), list.values[index]);
        }

        return isSame;
    }

    void Integer(uint32 pin, int32 value) noexcept {
        Input(pin).Get<int32>() = value;
    }

    // 오류가 없거나 error 하나뿐인지다.
    bool Runs(uint32 error = NodeCase::NoError) noexcept {
        const RigExecuteResult result = Run();
        return result.isComplete &&
               (error == NodeCase::NoError
                    ? result.failureCount == 0
                    : result.failureCount == 1 &&
                          static_cast<uint32>(result.firstFailure.error) == error);
    }

    Type type;
};

constexpr uint32 OutOfRange = static_cast<uint32>(RigNodeError::IndexOutOfRange);
constexpr uint32 InvalidNumber = static_cast<uint32>(RigNodeError::InvalidValue);

struct ArrayRandom {
    explicit ArrayRandom(uint32 seed) noexcept : stream(seed) {
    }

    int32 Between(int32 low, int32 high) noexcept {
        return stream.NextInt32InRange(low, high);
    }

    uint32 Value(Type type) noexcept {
        return static_cast<uint32>(Between(0, static_cast<int32>(PoolSize(type)) - 1));
    }

    // 짧은 것과 비어 있는 것이 자주 나온다.
    List Values(Type type) noexcept {
        List list;
        const int32 longest = Between(0, 3) == 0 ? 90 : 6;
        for (int32 left = Between(0, longest); left > 0; --left) {
            list.Add(Value(type));
        }

        return list;
    }

    RandomStream stream;
};

constexpr Type AllTypes[] = {Type::Bool,      Type::Int,   Type::Float,   Type::Name,
                             Type::Vec2,      Type::Vec3,  Type::Rotator, Type::Quaternion,
                             Type::Transform, Type::Color, Type::Element, Type::Enum,
                             Type::PoseItem};
static_assert(sizeof(AllTypes) / sizeof(AllTypes[0]) == RigValueTypeCount);

constexpr uint32 Rounds = 60;

void CheckReading(Type type, ArrayRandom& random) noexcept {
    ArrayBench length("Rig.Array.Length", type);
    ArrayBench empty("Rig.Array.IsEmpty", type);
    ArrayBench get("Rig.Array.GetAtIndex", type);
    ArrayBench find("Rig.Array.Find", type);
    ArrayBench slice("Rig.Array.Slice", type);
    ArrayBench reversed("Rig.Array.ReversedCopy", type);
    for (uint32 round = 0; round < Rounds; ++round) {
        const List list = random.Values(type);
        const int32 count = static_cast<int32>(list.count);
        length.Write(length.Input(0), list);
        CHECK(length.Runs() && length.Output(0).Get<int32>() == count);
        empty.Write(empty.Input(0), list);
        CHECK(empty.Runs() && empty.Output(0).Get<bool>() == (count == 0));

        // 음수는 뒤에서 센다. 밖이면 기본값이다.
        const int32 index = random.Between(-count - 2, count + 1);
        const int32 place = index < 0 ? index + count : index;
        const bool isInside = place >= 0 && place < count;
        get.Write(get.Input(0), list);
        get.Integer(1, index);
        CHECK(get.Runs(isInside ? NodeCase::NoError : OutOfRange));
        CHECK(get.Holds(type, get.Output(0).Data(), isInside ? list.values[place] : 0));

        const uint32 wanted = random.Value(type);
        find.Write(find.Input(0), list);
        find.Write(find.Input(1), wanted);
        CHECK(find.Runs() && find.Output(0).Get<int32>() == list.Find(wanted) &&
              find.Output(1).Get<bool>() == list.Has(wanted));

        const int32 taken = random.Between(-1, 8);
        const bool isStart = isInside || index == count;
        List part;
        for (int32 each = 0; isStart && each < taken; ++each) {
            const int32 from = (index == count ? count : place) + each;
            if (from < count) {
                part.Add(list.values[from]);
            }
        }

        slice.Write(slice.Input(0), list);
        slice.Integer(1, index);
        slice.Integer(2, taken);
        CHECK(slice.Runs(isStart ? NodeCase::NoError : OutOfRange));
        CHECK(slice.Holds(slice.Output(0), part));

        List backward;
        for (uint32 each = list.count; each > 0; --each) {
            backward.Add(list.values[each - 1]);
        }

        reversed.Write(reversed.Input(0), list);
        CHECK(reversed.Runs() && reversed.Holds(reversed.Output(0), backward));
        // 받은 배열은 그대로다.
        CHECK(reversed.Holds(reversed.Input(0), list));
    }
}

void CheckSets(Type type, ArrayRandom& random) noexcept {
    ArrayBench join("Rig.Array.Join", type);
    ArrayBench unique("Rig.Array.Unique", type);
    ArrayBench intersection("Rig.Array.Intersection", type);
    ArrayBench exclude("Rig.Array.Exclude", type);
    ArrayBench difference("Rig.Array.Difference", type);
    for (uint32 round = 0; round < Rounds; ++round) {
        const List a = random.Values(type);
        const List b = random.Values(type);
        List joined = a;
        List kept;
        List shared;
        List onlyA;
        for (uint32 index = 0; index < a.count; ++index) {
            kept.AddNew(a.values[index]);
            (b.Has(a.values[index]) ? shared : onlyA).AddNew(a.values[index]);
        }

        List alone = onlyA;
        for (uint32 index = 0; index < b.count; ++index) {
            joined.Add(b.values[index]);
            if (!a.Has(b.values[index])) {
                alone.AddNew(b.values[index]);
            }
        }

        unique.Write(unique.Input(0), a);
        CHECK(unique.Runs() && unique.Holds(unique.Output(0), kept));
        const auto check = [&](ArrayBench& bench, const List& expected) noexcept {
            bench.Write(bench.Input(0), a);
            bench.Write(bench.Input(1), b);
            CHECK(bench.Runs() && bench.Holds(bench.Output(0), expected));
        };
        check(join, joined);
        check(intersection, shared);
        check(exclude, onlyA);
        check(difference, alone);
    }
}

void CheckEditing(Type type, ArrayRandom& random) noexcept {
    ArrayBench set("Rig.Array.SetAtIndex", type);
    ArrayBench add("Rig.Array.Add", type);
    ArrayBench insert("Rig.Array.Insert", type);
    ArrayBench remove("Rig.Array.Remove", type);
    ArrayBench append("Rig.Array.Append", type);
    ArrayBench resize("Rig.Array.SetLength", type);
    ArrayBench fill("Rig.Array.Fill", type);
    ArrayBench clear("Rig.Array.Clear", type);
    ArrayBench reverse("Rig.Array.Reverse", type);
    for (uint32 round = 0; round < Rounds; ++round) {
        const List list = random.Values(type);
        const int32 count = static_cast<int32>(list.count);
        const uint32 value = random.Value(type);
        const int32 index = random.Between(-count - 2, count + 1);
        const int32 place = index < 0 ? index + count : index;
        const bool isInside = place >= 0 && place < count;
        const uint32 error = isInside ? NodeCase::NoError : OutOfRange;

        List changed = list;
        if (isInside) {
            changed.values[place] = value;
        }

        set.Write(set.Output(0), list);
        set.Integer(0, index);
        set.Write(set.Input(1), value);
        CHECK(set.Runs(error) && set.Holds(set.Output(0), changed));

        changed = list;
        changed.Add(value);
        add.Write(add.Output(0), list);
        add.Write(add.Input(0), value);
        CHECK(add.Runs() && add.Holds(add.Output(0), changed) &&
              add.Output(1).Get<int32>() == count);

        changed = list;
        changed.Insert(static_cast<uint32>(math::Clamp(place, 0, count)), value);
        insert.Write(insert.Output(0), list);
        insert.Integer(0, index);
        insert.Write(insert.Input(1), value);
        CHECK(insert.Runs() && insert.Holds(insert.Output(0), changed));

        changed.count = 0;
        for (int32 each = 0; each < count; ++each) {
            if (!isInside || each != place) {
                changed.Add(list.values[each]);
            }
        }

        remove.Write(remove.Output(0), list);
        remove.Integer(0, index);
        CHECK(remove.Runs(error) && remove.Holds(remove.Output(0), changed));

        const List more = random.Values(type);
        changed = list;
        for (uint32 each = 0; each < more.count; ++each) {
            changed.Add(more.values[each]);
        }

        append.Write(append.Output(0), list);
        append.Write(append.Input(0), more);
        CHECK(append.Runs() && append.Holds(append.Output(0), changed));

        // 늘어난 자리는 기본값이다. 줄였다 늘려도 앞의 값이 보이지 않는다.
        const int32 length = random.Between(-1, 12);
        const uint32 lengthError = length < 0 ? InvalidNumber : NodeCase::NoError;
        List sized;
        List filled;
        for (int32 each = 0; each < length; ++each) {
            sized.Add(each < count ? list.values[each] : 0);
            filled.Add(value);
        }

        resize.Write(resize.Output(0), list);
        resize.Integer(0, length);
        CHECK(resize.Runs(lengthError) &&
              resize.Holds(resize.Output(0), length < 0 ? list : sized));
        fill.Write(fill.Output(0), list);
        fill.Integer(0, length);
        fill.Write(fill.Input(1), value);
        CHECK(fill.Runs(lengthError) && fill.Holds(fill.Output(0), length < 0 ? list : filled));

        clear.Write(clear.Output(0), list);
        CHECK(clear.Runs() && clear.Holds(clear.Output(0), List()));

        for (int32 each = 0; each < count; ++each) {
            changed.values[each] = list.values[count - 1 - each];
        }

        changed.count = list.count;
        reverse.Write(reverse.Output(0), list);
        CHECK(reverse.Runs() && reverse.Holds(reverse.Output(0), changed));
    }
}

constexpr StringView ModelNodes[] = {
    "Rig.Array.Make",         "Rig.Array.Length",  "Rig.Array.IsEmpty",
    "Rig.Array.GetAtIndex",   "Rig.Array.Find",    "Rig.Array.Slice",
    "Rig.Array.ReversedCopy", "Rig.Array.Join",    "Rig.Array.Unique",
    "Rig.Array.Intersection", "Rig.Array.Exclude", "Rig.Array.Difference",
    "Rig.Array.SetAtIndex",   "Rig.Array.Add",     "Rig.Array.Insert",
    "Rig.Array.Remove",       "Rig.Array.Append",  "Rig.Array.SetLength",
    "Rig.Array.Fill",         "Rig.Array.Clear",   "Rig.Array.Reverse",
};

} // namespace

} // namespace rig_array_node_tests_file

namespace rocks::rig_test {

Span<const StringView> ArrayModelNodes() noexcept {
    return rig_array_node_tests_file::ModelNodes;
}

} // namespace rocks::rig_test

namespace rig_array_node_tests_file {

TEST(RigArrayNodes_ReadingFollowsTheModel) {
    ArrayRandom random(31);
    for (const Type type : AllTypes) {
        CheckReading(type, random);
    }
}

TEST(RigArrayNodes_SetsFollowTheModel) {
    ArrayRandom random(32);
    for (const Type type : AllTypes) {
        CheckSets(type, random);
    }
}

TEST(RigArrayNodes_EditingFollowsTheModel) {
    ArrayRandom random(33);
    for (const Type type : AllTypes) {
        CheckEditing(type, random);
    }
}

TEST(RigArrayNodes_MakeKeepsTheOrderOfThePins) {
    ArrayRandom random(34);
    const uint32 counts[] = {1, 2, 64};
    for (const Type type : AllTypes) {
        for (const uint32 count : counts) {
            ArrayBench make("Rig.Array.Make", type, count);
            REQUIRE(make.inputs.Size() == count);
            List list;
            for (uint32 index = 0; index < count; ++index) {
                list.Add(random.Value(type));
                make.Write(make.Input(index), list.values[index]);
            }

            CHECK(make.Runs() && make.Holds(make.Output(0), list));
        }
    }
}

// 64개가 넘어도 같은 규칙이다. -0은 0과 같고 NaN은 무엇과도 같지 않다.
TEST(RigArrayNodes_ZeroSignsAreEqualAndNotNumbersAreNot) {
    RigNodeProbe unique("Rig.Array.Unique", Type::Float);
    RigNodeProbe intersection("Rig.Array.Intersection", Type::Float);
    RigNodeProbe difference("Rig.Array.Difference", Type::Float);
    RigNodeProbe find("Rig.Array.Find", Type::Float);
    const uint32 counts[] = {4, 64, 65, 200};
    for (const uint32 count : counts) {
        const auto fill = [count](const RigValueSlot& slot, double zero) noexcept {
            CHECK(slot.Resize(count));
            const Span<double> values = slot.Values<double>();
            for (uint32 index = 0; index < count; ++index) {
                values[index] = index % 2 == 0 ? zero : NotNumber;
            }
        };
        fill(unique.Input(0), -0.0);
        unique.Input(0).Values<double>()[2] = 0.0;
        CHECK(unique.Run().failureCount == 0);
        CHECK(unique.Output(0).AsArray().Count() == count / 2 + 1);

        fill(intersection.Input(0), 0.0);
        fill(intersection.Input(1), -0.0);
        CHECK(intersection.Run().failureCount == 0);
        CHECK(intersection.Output(0).AsArray().Count() == 1);

        fill(difference.Input(0), 0.0);
        fill(difference.Input(1), -0.0);
        CHECK(difference.Run().failureCount == 0);
        CHECK(difference.Output(0).AsArray().Count() == count / 2 * 2);

        fill(find.Input(0), 5.0);
        find.Input(1).Get<double>() = NotNumber;
        CHECK(find.Run().failureCount == 0 && !find.Output(1).Get<bool>());
    }
}

// 해시가 겹쳐도 다른 값을 같다고 하지 않고, 많은 값에서도 느려지지 않는다.
TEST(RigArrayNodes_SetsStayExactForManyValues) {
    constexpr uint32 Count = 60000;
    RigNodeProbe unique("Rig.Array.Unique", Type::Int);
    CHECK(unique.Input(0).Resize(Count));
    const Span<int32> values = unique.Input(0).Values<int32>();
    for (uint32 index = 0; index < Count; ++index) {
        values[index] = static_cast<int32>(index / 2 * 65536);
    }

    CHECK(unique.Run().failureCount == 0);
    REQUIRE(unique.Output(0).AsArray().Count() == Count / 2);
    bool isSame = true;
    for (uint32 index = 0; index < Count / 2; ++index) {
        isSame =
            isSame && unique.Output(0).Values<int32>()[index] == static_cast<int32>(index * 65536);
    }

    CHECK(isSame);
}

// 길이의 한도를 넘으면 배열은 그대로다.
TEST(RigArrayNodes_StopAtTheLongestArray) {
    RigNodeProbe append("Rig.Array.Append", Type::Bool);
    CHECK(append.Output(0).Resize(RigArray::MaxCount - 1) && append.Input(0).Resize(2));
    const RigExecuteResult appended = append.Run();
    CHECK(appended.failureCount == 1 && appended.firstFailure.error == RigNodeError::LimitExceeded);
    CHECK(append.Output(0).AsArray().Count() == RigArray::MaxCount - 1);

    RigNodeProbe add("Rig.Array.Add", Type::Bool);
    CHECK(add.Output(0).Resize(RigArray::MaxCount));
    CHECK(add.Run().firstFailure.error == RigNodeError::LimitExceeded);
    CHECK(add.Output(1).Get<int32>() == -1);

    // 겹친 것을 뺀 결과가 한도 안이면 된다.
    RigNodeProbe difference("Rig.Array.Difference", Type::Bool);
    CHECK(difference.Input(0).Resize(RigArray::MaxCount) &&
          difference.Input(1).Resize(RigArray::MaxCount));
    difference.Input(1).Values<bool>()[7] = true;
    CHECK(difference.Run().failureCount == 0);
    CHECK(difference.Output(0).AsArray().Count() == 1 && difference.Output(0).Values<bool>()[0]);
}

// 긴 배열을 다루면 명령의 한도에 걸린다.
TEST(RigArrayNodes_LongArraysSpendInstructions) {
    const StringView keys[] = {"Rig.Array.Find",   "Rig.Array.ReversedCopy", "Rig.Array.Join",
                               "Rig.Array.Unique", "Rig.Array.Difference",   "Rig.Math.Sum",
                               "Rig.Array.Slice"};
    for (const StringView key : keys) {
        RigNodeProbe probe(key, Type::Vec3);
        const RigValueSlot values = probe.Input(0);
        CHECK(values.Resize(1000));
        for (Vec3d& value : values.Values<Vec3d>()) {
            value = Vec3d(1.0, 2.0, 3.0);
        }

        if (key == "Rig.Array.Slice") {
            probe.Input(2).Get<int32>() = 1000;
        }

        const uint32 event = probe.program.FindEvent(RigEvent::Forward);
        RigExecuteInput input;
        input.maxInstructions = 100;
        CHECK(!probe.runner.Execute(event, input).isComplete);
        input.maxInstructions = 5000;
        CHECK(probe.runner.Execute(event, input).isComplete);
    }
}

// 한도를 넘는 길이는 rig를 멈추지 않고 그 노드만 실패한다.
TEST(RigArrayNodes_TooLongLengthsDoNotStopTheRig) {
    for (const StringView key : {"Rig.Array.SetLength", "Rig.Array.Fill"}) {
        for (const int32 length :
             {static_cast<int32>(RigArray::MaxCount) + 1, 100000000, Highest}) {
            RigNodeProbe probe(key, Type::Float);
            CHECK(probe.Output(0).Resize(3));
            probe.Input(0).Get<int32>() = length;
            const RigExecuteResult result = probe.Run();
            CHECK(result.isComplete && result.failureCount == 1 &&
                  result.firstFailure.error == RigNodeError::LimitExceeded);
            CHECK(probe.Output(0).AsArray().Count() == 3);
        }
    }
}

// 고치는 노드와 배열을 받는 셈도 다룬 만큼을 센다. 반복 안의 긴 배열이 편집기를 멈추지 않는다.
TEST(RigArrayNodes_EditsAndSumsSpendInstructions) {
    const struct {
        StringView key;
        Type type;
    } cases[] = {
        {"Rig.Array.Insert", Type::Vec3},
        {"Rig.Array.Remove", Type::Vec3},
        {"Rig.Array.Reverse", Type::Vec3},
        {"Rig.Array.Append", Type::Vec3},
        {"Rig.Array.Intersection", Type::Vec3},
        {"Rig.Array.Exclude", Type::Vec3},
        {"Rig.Logic.AnyTrue", Type::Bool},
        {"Rig.Logic.AllTrue", Type::Bool},
        {"Rig.Math.Average", Type::Vec3},
        {"Rig.Math.BoundsOfPoints", Type::Vec3},
        {"Rig.Math.AccumulateTransforms", Type::Transform},
    };
    for (const auto& each : cases) {
        const RegisteredRigNode* const node = EngineRigNodes().Find(each.key);
        CHECK(node != nullptr);
        if (node == nullptr) {
            fprintf(stderr, "  missing: %.*s\n", static_cast<int>(each.key.ByteCount()),
                    each.key.Data());
            continue;
        }

        RigNodeProbe probe(each.key, each.type);
        for (uint32 pin = 0; pin < probe.inputs.Size(); ++pin) {
            CHECK(!probe.Input(pin).IsArray() || probe.Input(pin).Type() == Type::Int ||
                  probe.Input(pin).Resize(1000));
        }

        if (node->type.kind == RigNodeKind::Execution) {
            CHECK(probe.Output(0).Resize(1000));
        } else if (each.key == "Rig.Logic.AllTrue") {
            for (bool& value : probe.Input(0).Values<bool>()) {
                value = true;
            }
        }

        probe.input.maxInstructions = 100;
        CHECK(!probe.Run().isComplete);
        probe.input.maxInstructions = 20000;
        CHECK(probe.Run().isComplete);
    }
}

// 요소가 같은지는 키로만 본다. 기억한 번호가 달라도 같은 요소다.
TEST(RigArrayNodes_ElementsIgnoreTheRememberedPlace) {
    RigNodeProbe probe("Rig.Array.Unique", Type::Element);
    CHECK(probe.Input(0).Resize(3));
    const Span<RigElementRef> items = probe.Input(0).Values<RigElementRef>();
    const RigElementKey key{RigElementKind::Bone, probe.Text("hand")};
    items[0] = RigElementRef{key, 4};
    items[1] = RigElementRef{key, 9};
    items[2] = RigElementRef{{RigElementKind::Control, key.name}, 4};
    CHECK(probe.Run().failureCount == 0 && probe.Output(0).AsArray().Count() == 2);
}

// 할당이 어디서 실패해도 오류를 알리고, 고치던 배열은 앞의 값 그대로다.
TEST(RigArrayNodes_FailedAllocationsLeaveTheArray) {
    const StringView keys[] = {"Rig.Array.Unique",       "Rig.Array.Exclude",  "Rig.Array.Join",
                               "Rig.Array.ReversedCopy", "Rig.Array.Add",      "Rig.Array.Insert",
                               "Rig.Array.Append",       "Rig.Array.SetLength"};
    for (const StringView key : keys) {
        for (uint64 attempt = 1;; ++attempt) {
            RigNodeProbe probe(key, Type::Float);
            const bool isEdit = EngineRigNodes().Find(key)->type.kind == RigNodeKind::Execution;
            const RigValueSlot changed = isEdit ? probe.Output(0) : probe.Input(0);
            CHECK(changed.Resize(8));
            for (uint32 index = 0; index < 8; ++index) {
                changed.Values<double>()[index] = index + 1.0;
            }

            for (uint32 pin = 0; pin < probe.inputs.Size(); ++pin) {
                if (probe.Input(pin).IsArray() && (isEdit || pin != 0)) {
                    CHECK(probe.Input(pin).Resize(40));
                } else if (probe.Input(pin).Type() == Type::Int) {
                    probe.Input(pin).Get<int32>() = 90;
                }
            }

            probe.counting.FailOnAttempt(attempt);
            const RigExecuteResult result = probe.Run();
            probe.counting.DisableFailure();
            if (result.failureCount == 0) {
                CHECK(attempt > 1);
                break;
            }

            CHECK(result.isComplete && result.firstFailure.error == RigNodeError::OutOfMemory);
            bool isKept = changed.AsArray().Count() == 8;
            for (uint32 index = 0; isKept && index < 8; ++index) {
                isKept = changed.Values<double>()[index] == index + 1.0;
            }

            CHECK(isKept);
            CHECK(probe.Run().failureCount == 0);
        }
    }
}

// 자리가 잡힌 뒤에는 할당하지 않는다.
TEST(RigArrayNodes_SettleWithoutAllocations) {
    for (const StringView key : ModelNodes) {
        RigNodeProbe probe(key, Type::Vec3);
        for (uint32 pin = 0; pin < probe.inputs.Size(); ++pin) {
            CHECK(!probe.Input(pin).IsArray() || probe.Input(pin).Resize(20));
        }

        uint64 before = 0;
        for (uint32 run = 0; run < 2; ++run) {
            for (uint32 pin = 0; pin < probe.outputs.Size(); ++pin) {
                CHECK(!probe.Output(pin).IsArray() || probe.Output(pin).Resize(64));
            }

            before = probe.counting.Attempts();
            (void)probe.Run();
        }

        CHECK(probe.counting.Attempts() == before);
    }
}

} // namespace rig_array_node_tests_file
