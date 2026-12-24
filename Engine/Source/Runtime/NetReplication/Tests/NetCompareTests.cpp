#include "NetValueTestSupport.h"

#include "../Private/NetCompareReferences.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Object/NetContainers.h>
#include <Object/ValueCopy.h>
#include <TestSupport/NFailAllocator.h>

// 객체의 쓰기 전 값과 쓴 뒤 값을 견주는 시험이다(Docs/Design/GameNetworking 6.19·6.20절).
namespace rocks::net::test {
namespace net_compare_tests_file {

using rocks::test::NFailAllocator;

const FieldNetMeta RangedMeta{
    .hasRange = true, .realMinimum = 0.0, .realMaximum = 1000.0, .precision = 0.5};
const FieldNetMeta CountMeta{.maxCount = 40};
const FieldNetMeta TextMeta{.maxCount = 40, .maxElementBytes = 6};
const FieldNetMeta ShortMeta{.maxCount = 3, .maxElementBytes = 6};

const NetValueShape IntPart{.kind = ValueKind::Int32};
const NetValueShape StringPart{.kind = ValueKind::Utf8String};
const NetValueShape StringAndInt[] = {StringPart, IntPart};

template <class T>
NetValueShape Shape(ValueKind kind, Span<const NetValueShape> children,
                    const FieldNetMeta& net) noexcept {
    return {.id = {3, 0},
            .name = "items",
            .kind = kind,
            .net = &net,
            .container = rocks::detail::ContainerOpsOf<T>(),
            .children = children};
}

Span<const NetValueShape> One(const NetValueShape& shape) noexcept {
    return Span<const NetValueShape>(&shape, 1);
}

// 견주기에 쓰는 문맥이다.
struct Compare {
    explicit Compare(NamePool* names = nullptr) noexcept : references(names) {
    }

    NetCompareReferences references;
    NetValueContext context{.references = &references};
};

bool Same(const NetSchema& schema, const void* left, const void* right,
          NamePool* names = nullptr) noexcept {
    Compare compare(names);
    auto a = schema.QuantizeForCompare(0, left, compare.context);
    auto b = schema.QuantizeForCompare(0, right, compare.context);
    CHECK(a && b);
    return a && b && schema.IsSame(a.Value(), b.Value());
}

bool Lists(const Array<uint32>& positions, uint32 wanted) noexcept {
    for (const uint32 position : positions) {
        if (position == wanted) {
            return true;
        }
    }

    return false;
}

bool Ascending(const Array<uint32>& positions) noexcept {
    for (usize index = 1; index < positions.Size(); ++index) {
        if (positions[index - 1] >= positions[index]) {
            return false;
        }
    }

    return true;
}

// 쓰기 전의 사본과 칸을 쥐었다가 쓴 뒤와 견준다. 받는 쪽이 하는 순서와 같다.
template <class T>
struct Change {
    Change(const NetSchema& target, Allocator& allocator, const T& value,
           NamePool* names = nullptr) noexcept
        : schema(target), compare(names), previous(allocator) {
        CHECK(rocks::detail::ValueCopy<T>::Copy(previous, value, allocator));
        auto made = schema.QuantizeForCompare(0, &value, compare.context);
        if (made) {
            before = Move(made.Value());
        }
    }

    bool Finish(const T& value) noexcept {
        NetComparedValue after;
        auto made = schema.QuantizeForCompare(0, &value, compare.context);
        if (made) {
            after = Move(made.Value());
        }

        const auto found =
            schema.DiffElements(0, before, &previous, after, &value, diff, compare.context);
        CHECK(Ascending(diff.added) && Ascending(diff.changed) && Ascending(diff.removed));
        return static_cast<bool>(found);
    }

    const NetSchema& schema;
    Compare compare;
    T previous;
    NetComparedValue before;
    NetElementDiff diff;
};

TEST(NetCompare_SmallDifferencesAreNotChanges) {
    FieldRig rig({.id = {3, 0}, .name = "charge", .kind = ValueKind::Float64, .net = &RangedMeta});
    REQUIRE(rig.schema);
    const double base = 10.0;
    const double close = 10.1;
    const double next = 10.5;
    CHECK(Same(*rig.schema, &base, &base));
    CHECK(Same(*rig.schema, &base, &close));
    CHECK(!Same(*rig.schema, &base, &next));

    // 잘린 값은 칸이 같아도 객체의 값은 다르다. 세거나 알리지 않는다.
    const double end = 1000.0;
    const double beyond = 1500.0;
    CHECK(Same(*rig.schema, &end, &end));
    CHECK(!Same(*rig.schema, &beyond, &end));
    CHECK(!Same(*rig.schema, &end, &beyond));
    CHECK(rig.schema->ClampedCount(0) == 0);
}

// 번호가 없는 객체도 서로 구별된다. slot의 하위 24 bit가 0이어도 null과 다르다.
TEST(NetCompare_ReferencesCompareByHandle) {
    FieldRig rig({.id = {3, 0}, .name = "target", .kind = ValueKind::WeakObjectReference});
    REQUIRE(rig.schema);
    const ObjectHandle none{};
    const ObjectHandle first{.registry = 1, .slot = 0x0100'0000, .generation = 1};
    const ObjectHandle reused{.registry = 1, .slot = 0x0100'0000, .generation = 2};
    const ObjectHandle second{.registry = 1, .slot = 0x0200'0000, .generation = 1};
    CHECK(Same(*rig.schema, &none, &none));
    CHECK(Same(*rig.schema, &first, &first));
    CHECK(!Same(*rig.schema, &first, &none));
    CHECK(!Same(*rig.schema, &first, &reused));
    CHECK(!Same(*rig.schema, &first, &second));
}

TEST(NetCompare_MovedValuesKeepTheirCells) {
    SystemAllocator system;
    FieldRig rig(Shape<NetArray<int32>>(ValueKind::Array, One(IntPart), CountMeta));
    REQUIRE(rig.schema);
    NetArray<int32> items(system);
    CHECK(items.TryPushBack(4));
    Compare compare;
    auto made = rig.schema->QuantizeForCompare(0, &items, compare.context);
    REQUIRE(made);
    NetComparedValue held = Move(made.Value());
    CHECK(made.Value().IsEmpty() && !held.IsEmpty());
    NetComparedValue other;
    CHECK(other.IsEmpty());
    other = Move(held);
    CHECK(held.IsEmpty());
    auto again = rig.schema->QuantizeForCompare(0, &items, compare.context);
    REQUIRE(again);
    CHECK(rig.schema->IsSame(other, again.Value()));
    other.Reset();
    CHECK(other.IsEmpty() && !other.WasClamped());
}

// 빼면 마지막 원소가 그 자리로 온다. 순서가 바뀐 것은 원소의 변경이 아니다.
TEST(NetCompare_ArrayPositionsFollowTheElements) {
    SystemAllocator system;
    FieldRig rig(Shape<NetArray<int32>>(ValueKind::Array, One(IntPart), CountMeta));
    REQUIRE(rig.schema);
    NetArray<int32> items(system);
    for (int32 value : {5, 9, 1, 4}) {
        CHECK(items.TryPushBack(value));
    }

    Change<NetArray<int32>> change(*rig.schema, system, items);
    CHECK(items.TryRemoveAt(0)); // 4, 9, 1
    CHECK(items.TryPushBack(8)); // 4, 9, 1, 8
    CHECK(items.TryModify(1, [](int32& value) noexcept { value = 90; }));
    REQUIRE(change.Finish(items));
    CHECK(change.diff.removed.Size() == 1 && change.diff.removed[0] == 0);
    CHECK(change.previous[change.diff.removed[0]] == 5);
    CHECK(change.diff.added.Size() == 1 && items[change.diff.added[0]] == 8);
    CHECK(change.diff.changed.Size() == 1 && items[change.diff.changed[0]] == 90);
    CHECK(!change.diff.View().wholeChanged);
}

// 지운 자리가 비어 있어도 지금 컨테이너의 자리로 바로 읽는다. 이전 값의 자리는 사본의 것이다.
TEST(NetCompare_MapPositionsSkipEmptyEntries) {
    SystemAllocator system;
    FieldRig rig(Shape<NetMap<String, int32>>(ValueKind::Map, StringAndInt, TextMeta));
    REQUIRE(rig.schema);
    NetMap<String, int32> items(system);
    const auto put = [&](StringView key, int32 value) noexcept {
        String text(system);
        CHECK(text.TryAssign(key));
        CHECK(items.InsertOrAssign(Move(text), value));
    };
    put("d", 1);
    put("c", 2);
    put("b", 3);
    put("a", 4);
    CHECK(items.Erase(StringView("d")));
    REQUIRE(items.EntryLimit() > items.Count()); // 앞에 빈 자리가 있다

    Change<NetMap<String, int32>> change(*rig.schema, system, items);
    CHECK(items.Erase(StringView("c")));
    put("b", 30);
    put("e", 5);
    REQUIRE(change.Finish(items));
    REQUIRE(change.diff.removed.Size() == 1 && change.diff.added.Size() == 1 &&
            change.diff.changed.Size() == 1);
    const String* removed = change.previous.KeyAt(change.diff.removed[0]);
    const String* added = items.KeyAt(change.diff.added[0]);
    const int32* changed = items.ValueAt(change.diff.changed[0]);
    REQUIRE(removed != nullptr && added != nullptr && changed != nullptr);
    CHECK(removed->View() == "c" && added->View() == "e" && *changed == 30);
}

// 견줄 수 없으면 앞의 원소는 모두 빠지고 지금 원소는 모두 더한 것이다.
TEST(NetCompare_ValuesThatCannotBeComparedAreReplaced) {
    SystemAllocator system;
    FieldRig rig(Shape<NetSet<String>>(ValueKind::Set, One(StringPart), ShortMeta));
    REQUIRE(rig.schema);
    NetSet<String> items(system);
    const auto add = [&](StringView key) noexcept {
        String text(system);
        CHECK(text.TryAssign(key));
        CHECK(items.Add(Move(text)));
    };
    for (StringView key : {StringView("a"), StringView("b"), StringView("c"), StringView("d")}) {
        add(key); // 이쪽 코드가 상한을 넘겼다
    }

    Change<NetSet<String>> change(*rig.schema, system, items);
    CHECK(change.before.IsEmpty());
    CHECK(items.Erase(StringView("a")) && items.Erase(StringView("d")));
    REQUIRE(change.Finish(items));
    CHECK(change.diff.removed.Size() == 4 && change.diff.changed.IsEmpty());
    REQUIRE(change.diff.added.Size() == 2);
    for (const uint32 position : change.diff.added) {
        CHECK(items.KeyAt(position) != nullptr);
    }

    CHECK(rig.schema->RejectedCount(0) == 0);
}

// 이름 키는 글자로 견준다. 표기만 다른 이름은 같은 키이고, 표기가 달라진 것은 그 원소의 변경이다.
TEST(NetCompare_NameKeysFollowTheirText) {
    SystemAllocator system;
    NamePool names(system);
    REQUIRE(names.Initialize());
    const auto named = [&](StringView text) noexcept { return names.TryIntern(text).Value(); };
    const NetValueShape namePart{.kind = ValueKind::Name};
    const NetValueShape parts[] = {namePart, IntPart};
    {
        FieldRig rig(Shape<NetMap<Name, int32>>(ValueKind::Map, parts, CountMeta));
        REQUIRE(rig.schema);
        NetMap<Name, int32> items(system);
        // 넣은 순서와 글자의 순서가 다르다.
        for (const StringView key : {StringView("Moss"), StringView("rock_2"), StringView("Ash")}) {
            CHECK(items.InsertOrAssign(named(key), 1));
        }

        Change<NetMap<Name, int32>> change(*rig.schema, system, items, &names);
        CHECK(!change.before.IsEmpty());
        CHECK(items.Erase(named("Moss")));
        CHECK(items.InsertOrAssign(named("MOSS"), 1)); // 같은 이름이다
        CHECK(items.InsertOrAssign(named("ROCK_2"), 5));
        CHECK(items.InsertOrAssign(named("Birch"), 2));
        REQUIRE(change.Finish(items));
        CHECK((change.diff.removed.IsEmpty() && change.diff.added.Size() == 1 &&
               change.diff.changed.Size() == 2));
        CHECK(*items.KeyAt(change.diff.added[0]) == named("birch"));
        for (const uint32 position : change.diff.changed) {
            CHECK(*items.KeyAt(position) != named("ash"));
        }
    }

    CHECK(names.Shutdown());
}

// 이쪽 코드가 다른 이름 표의 이름을 넣어 두었다. 글자를 읽을 수 없으므로 견주지 못한 값이다.
TEST(NetCompare_NamesOfOtherPoolsCannotBeCompared) {
    SystemAllocator system;
    NamePool names(system);
    NamePool others(system);
    REQUIRE((names.Initialize() && others.Initialize()));
    const Name good = names.TryIntern("Rock").Value();
    const Name foreign = others.TryIntern("Rock").Value();
    const NetValueShape namePart{.kind = ValueKind::Name};
    FieldRig single({.id = {3, 0}, .name = "tag", .kind = ValueKind::Name});
    FieldRig set(Shape<NetSet<Name>>(ValueKind::Set, One(namePart), CountMeta));
    REQUIRE((single.schema && set.schema));
    CHECK(Same(*single.schema, &good, &good, &names));
    Compare compare(&names);
    const Name none;
    CHECK(single.schema->QuantizeForCompare(0, &none, compare.context));
    CHECK(!single.schema->QuantizeForCompare(0, &foreign, compare.context));
    CHECK(single.schema->RejectedCount(0) == 0);
    for (const bool alone : {true, false}) {
        NetSet<Name> items(system);
        CHECK(items.Add(foreign));
        if (!alone) {
            CHECK((items.Add(good) && items.Add(names.TryIntern("Ash").Value())));
        }

        Change<NetSet<Name>> change(*set.schema, system, items, &names);
        CHECK(change.before.IsEmpty());
        CHECK(items.Erase(foreign));
        CHECK(items.Add(names.TryIntern("Moss").Value()));
        REQUIRE(change.Finish(items));
        CHECK((change.diff.removed.Size() == (alone ? 1u : 3u) && change.diff.changed.IsEmpty() &&
               change.diff.added.Size() == items.Count()));
    }

    CHECK((names.Shutdown() && others.Shutdown()));
}

// 견줄 수 없는 수는 자기 자신과도 다르다. 바뀐 것으로 친다.
TEST(NetCompare_OddNumbersAndRotations) {
    FieldRig real({.id = {3, 0}, .name = "speed", .kind = ValueKind::Float32});
    REQUIRE(real.schema);
    const float zero = 0.0F;
    const float negative = -0.0F;
    const float one = 1.0F;
    const float wrong = platform::PlatformMath::QuietNaN<float>();
    const float endless = NumericLimits<float>::Max() * 2.0F;
    CHECK((Same(*real.schema, &zero, &negative) && Same(*real.schema, &one, &one)));
    CHECK((!Same(*real.schema, &wrong, &wrong) && !Same(*real.schema, &endless, &endless)));
    CHECK((!Same(*real.schema, &zero, &wrong) && !Same(*real.schema, &wrong, &zero)));

    using Quat = Quaternion<float>;
    const Quat turn = Quat(0.1F, -0.4F, 0.3F, 0.7F).TryNormalize().Value();
    const Quat opposite(-turn.x, -turn.y, -turn.z, -turn.w); // 같은 회전이다
    const Quat other = Quat(0.4F, 0.1F, 0.3F, 0.7F).TryNormalize().Value();
    const FieldNetMeta full{.quantize = NetQuantizeMode::Full};
    for (const FieldNetMeta* meta : {static_cast<const FieldNetMeta*>(nullptr), &full}) {
        FieldRig rotation({.id = {3, 0},
                           .name = "facing",
                           .kind = ValueKind::Struct,
                           .math = NetMathType::Quat,
                           .net = meta});
        REQUIRE(rotation.schema);
        CHECK((Same(*rotation.schema, &turn, &turn) && !Same(*rotation.schema, &turn, &other)));
        // Full은 성분을 그대로 싣는다. 부호가 뒤집히면 객체의 값도 달라진다.
        CHECK(Same(*rotation.schema, &turn, &opposite) == (meta == nullptr));
    }
}

struct Loose {
    int32 local = 0;
};

// 복제할 멤버가 없는 struct는 언제나 같다. 견주지 못한 것과 다르다.
TEST(NetCompare_StructsWithoutFieldsAreAlwaysTheSame) {
    FieldRig rig({.id = {3, 0}, .name = "loose", .kind = ValueKind::Struct, .type = {20, 9}});
    REQUIRE(rig.schema);
    const Loose left{1};
    const Loose right{2};
    CHECK(Same(*rig.schema, &left, &right));
}

// 상한을 넘겨 잘린 원소가 하나만 있어도 앞의 것을 모두 뺀 것, 지금 것을 모두 더한 것이다.
TEST(NetCompare_OneClampedElementReplacesAll) {
    SystemAllocator system;
    const FieldNetMeta ranged{
        .hasRange = true, .integerMinimum = 0, .integerSpan = 10, .maxCount = 8};
    FieldRig rig(Shape<NetList<int32>>(ValueKind::Array, One(IntPart), ranged));
    REQUIRE(rig.schema);
    NetList<int32> items(system);
    for (const int32 value : {1, 20, 3}) {
        CHECK(items.TryPushBack(value));
    }

    Change<NetList<int32>> change(*rig.schema, system, items);
    CHECK((!change.before.IsEmpty() && change.before.WasClamped()));
    CHECK(items.TrySet(1, 10));
    REQUIRE(change.Finish(items));
    CHECK((change.diff.removed.Size() == 3 && change.diff.added.Size() == 3 &&
           change.diff.changed.IsEmpty()));
}

// NetList의 가운데에 넣으면 순서를 지키려고 뒤의 원소도 새 번호를 받는다. 뒤의 것까지 빼고 더한
// 것이다. 끝에 더하거나 앞을 빼는 것은 나머지를 건드리지 않는다.
TEST(NetCompare_ListInsertionsRenewTheRest) {
    SystemAllocator system;
    FieldRig rig(Shape<NetList<int32>>(ValueKind::Array, One(IntPart), CountMeta));
    REQUIRE(rig.schema);
    NetList<int32> items(system);
    for (const int32 value : {1, 2, 3}) {
        CHECK(items.TryPushBack(value));
    }

    {
        Change<NetList<int32>> change(*rig.schema, system, items);
        CHECK(items.TryRemoveAt(0));
        CHECK(items.TrySet(1, 30));
        CHECK(items.TryPushBack(4)); // 2, 30, 4
        REQUIRE(change.Finish(items));
        CHECK((change.diff.added.Size() == 1 && change.diff.added[0] == 2));
        CHECK((change.diff.changed.Size() == 1 && change.diff.changed[0] == 1));
        CHECK((change.diff.removed.Size() == 1 && change.diff.removed[0] == 0));
    }

    Change<NetList<int32>> change(*rig.schema, system, items);
    CHECK(items.TryInsert(9, 1)); // 2, 9, 30, 4
    REQUIRE(change.Finish(items));
    CHECK((change.diff.changed.IsEmpty() && change.diff.added.Size() == 3 &&
           change.diff.removed.Size() == 2));
    CHECK((change.diff.added[0] == 1 && change.diff.removed[0] == 1));
}

// 아무 연산이나 하고, 찾은 자리를 키마다 하나씩 견준 것과 맞춘다.
TEST(NetCompare_RandomChangesMatchAModel) {
    SystemAllocator system;
    FieldRig mapRig(Shape<NetMap<String, int32>>(ValueKind::Map, StringAndInt, TextMeta));
    FieldRig arrayRig(Shape<NetArray<int32>>(ValueKind::Array, One(IntPart), CountMeta));
    REQUIRE(mapRig.schema && arrayRig.schema);
    uint32 seenAdded = 0;
    uint32 seenChanged = 0;
    uint32 seenRemoved = 0;
    for (uint64 seed = 1; seed <= 8; ++seed) {
        RandomStream random(seed);
        NetMap<String, int32> map(system);
        NetArray<int32> array(system);
        for (uint32 round = 0; round < 150; ++round) {
            Change<NetMap<String, int32>> mapChange(*mapRig.schema, system, map);
            Change<NetArray<int32>> arrayChange(*arrayRig.schema, system, array);
            const uint32 operations = random.NextUInt32() % 6;
            for (uint32 operation = 0; operation < operations; ++operation) {
                const char text[] = {'k', static_cast<char>('a' + random.NextUInt32() % 20)};
                String key(system);
                CHECK(key.TryAssign(StringView(text, 2)));
                if (random.NextUInt32() % 5 < 2) {
                    (void)map.Erase(key.View());
                } else {
                    CHECK(
                        map.InsertOrAssign(Move(key), static_cast<int32>(random.NextUInt32() % 3)));
                }

                const uint32 kind = random.NextUInt32() % 6;
                if (kind < 2 && !array.IsEmpty()) {
                    CHECK(array.TryRemoveAt(random.NextUInt32() % array.Size()));
                } else if (kind == 2 && !array.IsEmpty()) {
                    const auto value = static_cast<int32>(random.NextUInt32() % 3);
                    CHECK(array.TryModify(random.NextUInt32() % array.Size(),
                                          [&](int32& target) noexcept { target = value; }));
                } else if (array.Size() < 40) {
                    CHECK(array.TryPushBack(static_cast<int32>(random.NextUInt32() % 3)));
                }
            }

            REQUIRE(mapChange.Finish(map) && arrayChange.Finish(array));
            usize expected = 0;
            for (usize position = 0; position < map.EntryLimit(); ++position) {
                const String* key = map.KeyAt(position);
                if (key == nullptr) {
                    continue;
                }

                const auto at = static_cast<uint32>(position);
                const int32* old = mapChange.previous.Find(key->View());
                CHECK(Lists(mapChange.diff.added, at) == (old == nullptr));
                CHECK(Lists(mapChange.diff.changed, at) ==
                      (old != nullptr && *old != *map.ValueAt(position)));
                expected += old == nullptr || *old != *map.ValueAt(position) ? 1 : 0;
            }

            CHECK(expected == mapChange.diff.added.Size() + mapChange.diff.changed.Size());
            for (usize position = 0; position < mapChange.previous.EntryLimit(); ++position) {
                const String* key = mapChange.previous.KeyAt(position);
                REQUIRE(key != nullptr); // 사본에는 빈 자리가 없다
                CHECK(Lists(mapChange.diff.removed, static_cast<uint32>(position)) ==
                      !map.Contains(key->View()));
            }

            const auto findId = [](const NetArray<int32>& target, uint32 id) noexcept {
                usize found = 0;
                while (found < target.Size() && target.IdAt(found) != id) {
                    ++found;
                }

                return found;
            };
            for (usize index = 0; index < array.Size(); ++index) {
                const usize old = findId(arrayChange.previous, array.IdAt(index));
                const bool isNew = old == arrayChange.previous.Size();
                const auto at = static_cast<uint32>(index);
                CHECK(Lists(arrayChange.diff.added, at) == isNew);
                CHECK(Lists(arrayChange.diff.changed, at) ==
                      (!isNew && arrayChange.previous[old] != array[index]));
            }

            for (usize index = 0; index < arrayChange.previous.Size(); ++index) {
                CHECK(Lists(arrayChange.diff.removed, static_cast<uint32>(index)) ==
                      (findId(array, arrayChange.previous.IdAt(index)) == array.Size()));
            }

            seenAdded += static_cast<uint32>(mapChange.diff.added.Size());
            seenChanged += static_cast<uint32>(mapChange.diff.changed.Size());
            seenRemoved += static_cast<uint32>(mapChange.diff.removed.Size());
        }
    }

    CHECK(seenAdded > 100 && seenChanged > 100 && seenRemoved > 100);
}

// 어느 할당이 실패해도 새지 않고 오류를 돌려준다. 값은 그대로다.
TEST(NetCompare_AllocationFailuresLeaveNothingBehind) {
    SystemAllocator system;
    SystemAllocator values;
    NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    FieldRig rig(Shape<NetMap<String, int32>>(ValueKind::Map, StringAndInt, TextMeta));
    REQUIRE(rig.schema);
    NetMap<String, int32> items(values);
    const auto put = [&](StringView key, int32 value) noexcept {
        String text(values);
        CHECK(text.TryAssign(key));
        CHECK(items.InsertOrAssign(Move(text), value));
    };
    put("d", 1);
    put("c", 2);
    NetMap<String, int32> previous(values);
    CHECK((rocks::detail::ValueCopy<NetMap<String, int32>>::Copy(previous, items, values)));
    put("a", 3);

    Compare compare;
    uint32 failures = 0;
    bool done = false;
    for (uint32 attempt = 1; !done && attempt < 100; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto run = [&]() noexcept -> Result<void> {
            auto before = rig.schema->QuantizeForCompare(0, &previous, compare.context);
            if (!before) {
                return Result<void>::Failure(before.Error());
            }

            auto after = rig.schema->QuantizeForCompare(0, &items, compare.context);
            if (!after) {
                return Result<void>::Failure(after.Error());
            }

            NetElementDiff diff;
            if (auto found = rig.schema->DiffElements(0, before.Value(), &previous, after.Value(),
                                                      &items, diff, compare.context);
                !found) {
                return found;
            }

            CHECK(diff.added.Size() == 1 && diff.removed.IsEmpty() && diff.changed.IsEmpty());
            return Result<void>::Success();
        };
        const auto result = run();
        done = static_cast<bool>(result);
        if (!done) {
            CHECK(result.Error() == ErrorCode::OutOfMemory);
            ++failures;
        }
    }

    failing.DisableFailure();
    CHECK(done && failures > 8);
    CHECK(rig.schema->RejectedCount(0) == 0);
    CHECK(items.Count() == 3 && previous.Count() == 2);
}

} // namespace net_compare_tests_file
} // namespace rocks::net::test
